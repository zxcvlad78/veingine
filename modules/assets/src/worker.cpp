#include "veingine/assets/file_io.hpp"
#include "veingine/assets/file_metadata.hpp"
#include "internal.hpp"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <unistd.h>

namespace veingine::assets::detail {
void queue_push(Queue &q, uint32_t capacity, uint32_t value) {
    q.items[q.write] = value;
    q.write = q.write + 1 == capacity ? 0 : q.write + 1;
    ++q.count;
}
uint32_t queue_pop(Queue &q, uint32_t capacity) {
    const auto v = q.items[q.read];
    q.read = q.read + 1 == capacity ? 0 : q.read + 1;
    --q.count;
    return v;
}
void free_work_payload(AssetServer *s, Work &w) {
    budget_free(s, w.input, w.input_size);
    w.input = nullptr;
    w.input_size = 0;
    arena_clear(&w.arena);
    w.decoded = nullptr;
}
static AssetError read_pack(AssetServer *s,Work &work,const PackEntry *entry){
    if(!entry)return {ASSET_IO,ENOENT};
    if(entry->size>s->config.max_source_bytes||entry->size>SIZE_MAX)return {ASSET_LIMIT,0};
    const size_t size=size_t(entry->size);
    if(size){
        AssetStatus status;work.input=static_cast<uint8_t *>(budget_alloc(s,size,&status));
        if(!work.input)return {status,0};
        work.input_size=size;
    }
    return asset_pack_read_entry(s->pack,entry,work.input,size);
}
static AssetError read_file(AssetServer *s, Work &work, const char *path, WatchWork *watch) {
    const int fd = reopen_regular(open_confined_path(s->root_fd, path, O_PATH | O_CLOEXEC));
    if (fd < 0)
        return {ASSET_IO, errno};
    FileMetadata before{}, after{};
    if (file_observe(fd, before) < 0) {
        const int error = errno;
        close(fd);
        return {ASSET_IO, error};
    }
    if (!before.regular || before.data.size < 0) {
        close(fd);
        return {ASSET_IO, EINVAL};
    }
    if (uintmax_t(before.data.size) > s->config.max_source_bytes || uintmax_t(before.data.size) > SIZE_MAX) {
        close(fd);
        return {ASSET_LIMIT, 0};
    }
    if(watch&&watch->compare&&file_same_snapshot(watch->snapshot,before)){
        close(fd);watch->observed=true;watch->unchanged=true;return {ASSET_OK,0};
    }
    const size_t size = size_t(before.data.size);
    if (size) {
        AssetStatus status;
        work.input = static_cast<uint8_t *>(budget_alloc(s, size, &status));
        if (!work.input) {
            close(fd);
            return {status, 0};
        }
        work.input_size = size;
    }
    if (!file_read_exact(fd, work.input, size)) {
        const int error = errno;
        close(fd);
        return {ASSET_IO, error};
    }
    const int rc = file_observe(fd, after);
    const int error = errno;
    close(fd);
    if (rc < 0)
        return {ASSET_IO, error};
    if (!file_same_size_and_times(before, after))
        return {ASSET_IO, EAGAIN};
    if(watch){watch->snapshot=after;watch->observed=true;}
    return {ASSET_OK, 0};
}
void *worker(void *opaque) {
    auto *s = static_cast<AssetServer *>(opaque);
    for (;;) {
        sync_or_abort(threading::mutex_lock(&s->mutex));
        while (!s->stopping && !s->jobs.count)
            sync_or_abort(threading::condition_wait(&s->available, &s->mutex));
        if (s->stopping) {
            sync_or_abort(threading::mutex_unlock(&s->mutex));
            return nullptr;
        }
        const uint32_t index = queue_pop(s->jobs, s->config.max_pending);
        sync_or_abort(threading::mutex_unlock(&s->mutex));
        auto &w = s->work[index];
        if (threading::atomic_load_acquire(w.cancel_requested)) {
            // Last reference disappeared while the job was queued. A key hit
            // may revive it before the owner processes this completion. Keep
            // the untouched memory payload until the owner decides.
            w.skipped = true;
        } else {
            const auto &m = s->meta[w.slot];
            const auto &loader = s->types[s->slots[w.slot].type - 1].loader;
            auto *watch=watch_work(s->watch,index);
            w.result = m.memory?AssetError{ASSET_OK,0}:s->pack?
                read_pack(s,w,m.borrowed?m.entry:nullptr):read_file(s,w,m.key,watch);
            if (w.result.status == ASSET_OK && !(watch&&watch->unchanged)) {
                const AssetInput input{w.input, w.input_size, metadata_key(m), m.variant};
                try {
                    w.result = loader.decode(input, &w.arena, loader.user, &w.decoded);
                } catch (...) {
                    w.result = {ASSET_CALLBACK_EXCEPTION, ASSET_CALLBACK_DECODE};
                }
                if (w.result.status == ASSET_OK && !arena_owns(&w.arena, w.decoded))
                    w.result = {ASSET_DECODE, 0};
            }
            // A rejected decode cannot publish an object. Free its scratch
            // immediately instead of consuming global payload capacity until
            // the next owner pump. Decoders never own external handles.
            if (w.result.status != ASSET_OK) {
                arena_clear(&w.arena);
                w.decoded = nullptr;
            }
            // Source buffers never enter the resident lifetime.
            budget_free(s, w.input, w.input_size);
            w.input = nullptr;
            w.input_size = 0;
        }
        sync_or_abort(threading::mutex_lock(&s->mutex));
        queue_push(s->completed, s->config.max_pending, index);
        if(s->completion_waiting)
            sync_or_abort(threading::condition_signal(&s->completion));
        sync_or_abort(threading::mutex_unlock(&s->mutex));
    }
}
} // namespace veingine::assets::detail
