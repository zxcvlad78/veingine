#include "veingine/assets/server.hpp"
#include "../src/internal.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

using namespace veingine::assets;

static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "AssetServer: %s\n", label);
        exit(1);
    }
}
static uint64_t ns() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC, &t) == 0, "clock");
    return uint64_t(t.tv_sec) * 1000000000 + uint64_t(t.tv_nsec);
}
static AssetConfig config(const char *root = nullptr) {
    return {root, 32, 4, 4, 2, 256, 4096, 1024 * 1024, 256};
}
struct alignas(64) Decoded {
    uint64_t value;
    uint64_t *nested;
};
struct Resident {
    uint64_t value;
};
struct Context {
    pthread_t owner;
    uint32_t decodes, finalizes, destroys, active, peak;
    bool gate;
};
static AssetError decode(const AssetInput &input, AssetArena *arena, void *opaque, void **out) {
    auto &c = *static_cast<Context *>(opaque);
    check(!pthread_equal(pthread_self(), c.owner), "decode executes off owner");
    __atomic_add_fetch(&c.decodes, 1, __ATOMIC_RELAXED);
    const auto active = __atomic_add_fetch(&c.active, 1, __ATOMIC_RELAXED);
    uint32_t peak = __atomic_load_n(&c.peak, __ATOMIC_RELAXED);
    while (active > peak &&
           !__atomic_compare_exchange_n(&c.peak, &peak, active, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
    while (__atomic_load_n(&c.gate, __ATOMIC_ACQUIRE))
        usleep(100);
    __atomic_sub_fetch(&c.active, 1, __ATOMIC_RELAXED);
    if (input.size != 1)
        return {ASSET_DECODE, 99};
    auto *d = static_cast<Decoded *>(asset_allocate(arena, sizeof(Decoded), alignof(Decoded)));
    auto *nested = static_cast<uint64_t *>(asset_allocate(arena, sizeof(uint64_t), alignof(uint64_t)));
    if (!d || !nested)
        return {asset_allocation_status(arena), 0};
    check(reinterpret_cast<uintptr_t>(d) % alignof(Decoded) == 0, "aligned allocation");
    *nested = input.bytes[0] + input.variant;
    *d = {*nested, nested};
    *out = d;
    return {ASSET_OK, 0};
}
static AssetError finalize(const void *opaque, AssetArena *arena, void *user, void **out) {
    auto &c = *static_cast<Context *>(user);
    check(pthread_equal(pthread_self(), c.owner), "finalize owner thread");
    ++c.finalizes;
    const auto &d = *static_cast<const Decoded *>(opaque);
    check(d.value == *d.nested, "nested staging valid");
    auto *value = static_cast<Resident *>(asset_allocate(arena, sizeof(Resident), alignof(Resident)));
    if (!value)
        return {asset_allocation_status(arena), 0};
    *value = {d.value};
    *out = value;
    return d.value == 13 ? AssetError{ASSET_FINALIZE, 13} : AssetError{ASSET_OK, 0};
}
static void destroy(void *opaque, void *user) {
    auto &c = *static_cast<Context *>(user);
    check(pthread_equal(pthread_self(), c.owner) && opaque, "destroy owner thread");
    ++c.destroys;
}
static void drain(AssetServer *s) {
    const auto deadline = ns() + UINT64_C(5000000000);
    while (asset_stats(s).pending && ns() < deadline) {
        asset_pump(s, 1);
        usleep(100);
    }
    check(!asset_stats(s).pending, "async completion timeout");
}
static AssetInfo info(AssetServer *s, AssetHandle h) {
    AssetInfo i{};
    check(asset_info(s, h, &i) == ASSET_OK, "asset info");
    return i;
}
static uint64_t value(AssetServer *s, AssetHandle h, AssetTypeId type) {
    const auto *v = asset_get(s, TypedAssetHandle<Resident>{h, type});
    check(v, "resident value");
    return v->value;
}
static bool same(AssetHandle a, AssetHandle b) {
    return a.owner == b.owner && a.slot == b.slot && a.generation == b.generation;
}
static void write_file(const char *path, uint8_t byte, bool empty = false) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    check(fd >= 0, "fixture open");
    if (!empty)
        check(write(fd, &byte, 1) == 1, "fixture write");
    check(close(fd) == 0, "fixture close");
}
static bool write_byte(FILE *file, void *) { return fputc(42, file) == 42; }

struct PublishRace {
    const char *path;
    const char *symlink_target;
    bool fifo;
};

static bool publish_race(FILE *file, void *user) {
    const auto &race = *static_cast<const PublishRace *>(user);
    // Inject a competing publication between preliminary destination validation
    // and final atomic commit. No sleeps or nondeterministic thread schedules.
    if (race.fifo)
        check(mkfifo(race.path, 0600) == 0, "competing FIFO");
    else if (race.symlink_target)
        check(symlink(race.symlink_target, race.path) == 0, "competing symlink");
    else
        write_file(race.path, 73);
    return write_byte(file, nullptr);
}

static bool byte_at(const char *path, uint8_t expected) {
    const int fd = open_regular_readonly(path);
    uint8_t byte{};
    const bool ok = fd >= 0 && read(fd, &byte, 1) == 1 && byte == expected && read(fd, &byte, 1) == 0;
    return fd >= 0 && close(fd) == 0 && ok;
}

static void file_contract() {
    char dir[] = "/tmp/vein-file-contract-XXXXXX";
    check(mkdtemp(dir), "file contract fixture");
    char path[512], original[512], target[512];
    snprintf(path, sizeof(path), "%s/asset", dir);
    snprintf(original, sizeof(original), "%s/original", dir);
    snprintf(target, sizeof(target), "%s/publish", dir);
    write_file(path, 17);

    // Reopen must use the exact previously pinned inode, not a second lookup
    // of the name: the original name has now become a FIFO.
    const int pinned = open(path, O_PATH | O_CLOEXEC);
    check(pinned >= 0 && rename(path, original) == 0 && mkfifo(path, 0600) == 0,
          "replace pinned regular path with FIFO");
    const int fd = detail::reopen_regular(pinned);
    uint8_t byte{};
    check(fd >= 0 && read(fd, &byte, 1) == 1 && byte == 17 && close(fd) == 0,
          "read exact pin, not new FIFO");
    errno = 0;
    check(open_regular_readonly(path) < 0 && errno == EINVAL && unlink(path) == 0,
          "direct lookup rejects replacement FIFO");

    // Conversely, a special-file pin cannot become regular merely because
    // the pathname is replaced before reopening.
    check(mkfifo(path, 0600) == 0, "FIFO pin fixture");
    const int special = open(path, O_PATH | O_CLOEXEC);
    check(special >= 0 && unlink(path) == 0 && rename(original, path) == 0,
          "replace pinned FIFO path with regular");
    errno = 0;
    check(detail::reopen_regular(special) < 0 && errno == EINVAL && byte_at(path, 17),
          "FIFO pin rejected, regular replacement not opened");

    check(write_file_atomic(target, true, write_byte, nullptr) && byte_at(target, 42) &&
          unlink(target) == 0, "normal atomic create");
    PublishRace race{target, nullptr, false};
    for (unsigned kind = 0; kind < 3; ++kind) {
        race.symlink_target = kind == 1 ? path : nullptr;
        race.fifo = kind == 2;
        errno = 0;
        check(!write_file_atomic(target, true, publish_race, &race) && errno == EEXIST,
              "atomic create loses competing destination without clobber");
        struct stat st{};
        check(lstat(target, &st) == 0 &&
                  (kind == 0 ? S_ISREG(st.st_mode) && byte_at(target, 73) :
                   kind == 1 ? S_ISLNK(st.st_mode) && byte_at(path, 17) : S_ISFIFO(st.st_mode)),
              "competing destination intact");
        check(unlink(target) == 0, "competing destination cleanup");
    }
    // A sequential check-then-rename would overwrite this competing FIFO.
    // Replace mode revalidates after the callback (not a general filesystem CAS).
    race = {target, nullptr, true};
    check(!write_file_atomic(target, false, publish_race, &race) && errno == EINVAL,
          "replace refuses special file created during callback");
    struct stat status{};
    check(lstat(target, &status) == 0 && S_ISFIFO(status.st_mode) && unlink(target) == 0,
          "replacement FIFO intact");
    check(unlink(path) == 0, "original source cleanup");
    // All rejected publications must remove their temporary siblings;
    // rmdir also catches an unexpected staging leak.
    check(rmdir(dir) == 0, "no staging files leaked after rejected publication");
}

static void lifecycle() {
    char dir[] = "/tmp/vein-assets-XXXXXX";
    check(mkdtemp(dir), "fixture dir");
    char path[512], symlink_path[512], symlink_dir[512], fifo[512];
    snprintf(path, sizeof(path), "%s/asset", dir);
    snprintf(symlink_path, sizeof(symlink_path), "%s/escape", dir);
    snprintf(symlink_dir, sizeof(symlink_dir), "%s/escape-dir", dir);
    snprintf(fifo, sizeof(fifo), "%s/fifo", dir);
    write_file(path, 7);
    check(symlink("/etc/passwd", symlink_path) == 0 && symlink("/etc", symlink_dir) == 0 &&
              mkfifo(fifo, 0600) == 0,
          "fixture special files");
    // The explicit direct-path utility follows a caller-selected symlink
    // but opens for data only after validating the pinned inode.
    char direct_link[512];
    snprintf(direct_link, sizeof(direct_link), "%s/direct-link", dir);
    check(symlink("asset", direct_link) == 0, "direct symlink fixture");
    const int fd = open_regular_readonly(direct_link);
    uint8_t first{};
    check(fd >= 0 && (fcntl(fd, F_GETFD) & FD_CLOEXEC) &&
              (fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDONLY &&
              read(fd, &first, 1) == 1 && first == 7 && close(fd) == 0,
          "direct regular-file symlink opens read-only, close-on-exec");
    const int regular = open_regular_readonly(path);
    check(regular >= 0 && close(regular) == 0, "direct regular close");
    check(open_regular_readonly(fifo) == -1 && errno == EINVAL &&
              open_regular_readonly(dir) == -1 && errno == EINVAL &&
              open_regular_readonly("/dev/null") == -1 && errno == EINVAL &&
              open_regular_readonly(nullptr) == -1 && errno == EINVAL,
          "direct FIFO/directory/device and invalid path rejected before data open");
    check(unlink(direct_link) == 0, "direct symlink cleanup");
    Context c{};
    c.owner = pthread_self();
    auto *s = asset_server_create(config(dir));
    auto *other = asset_server_create(config());
    check(s && other, "servers");
    AssetTypeId type{}, raw{}, foreign{}, untagged{};
    static const unsigned char resident_tag{}, decoded_tag{};
    check(asset_register(s, {decode, finalize, destroy, &c, &resident_tag}, &type) == ASSET_OK &&
              asset_register(s, {decode, nullptr, nullptr, &c, &decoded_tag}, &raw) == ASSET_OK &&
              asset_register(other, {decode, finalize, destroy, &c, &resident_tag}, &foreign) == ASSET_OK &&
              asset_register(s, {decode, nullptr, nullptr, &c}, &untagged) == ASSET_OK,
          "custom loaders");
    check(asset_type_valid(s, type) && asset_type_valid(s, untagged) && !asset_type_valid(s, foreign) &&
              !asset_type_valid(s, {type.owner, UINT32_MAX}) && asset_type_matches(s, type, &resident_tag) &&
              asset_type_matches(s, raw, &decoded_tag) && !asset_type_matches(s, type, &decoded_tag) &&
              !asset_type_matches(s, untagged, nullptr) && !asset_type_matches(s, untagged, &resident_tag) &&
              !asset_type_matches(s, foreign, &resident_tag) &&
              asset_type_matches(other, foreign, &resident_tag),
          "owner-local native schema declarations");
    AssetHandle a{}, alias{}, variant{}, mem{}, cpu{}, invalid{};
    __atomic_store_n(&c.gate, true, __ATOMIC_RELEASE);
    const uint8_t local = 8;
    check(asset_request(s, type, "asset", 0, &a) == ASSET_OK &&
              asset_request(s, type, "./x//../asset", 0, &alias) == ASSET_OK && same(a, alias),
          "inflight dedup");
    check(asset_request(s, type, "asset", 1, &variant) == ASSET_OK && !same(a, variant) &&
              asset_request_memory(s, type, "asset", 0, &local, 1, &mem) == ASSET_OK && !same(a, mem) &&
              asset_request(s, raw, "asset", 0, &cpu) == ASSET_OK,
          "key includes source,type,variant");
    check(asset_request(s, type, "new", 0, &invalid) == ASSET_LIMIT &&
              asset_request(s, foreign, "asset", 0, &invalid) == ASSET_INVALID &&
              asset_request(s, type, "../asset", 0, &invalid) == ASSET_INVALID &&
              asset_request(s, type, "/asset", 0, &invalid) == ASSET_INVALID &&
              asset_request(s, type, "a\\b", 0, &invalid) == ASSET_INVALID,
          "bounds/path/foreign validation");
    const auto deadline = ns() + UINT64_C(5000000000);
    while (__atomic_load_n(&c.peak, __ATOMIC_RELAXED) < 2 && ns() < deadline)
        usleep(100);
    check(__atomic_load_n(&c.peak, __ATOMIC_RELAXED) == 2, "independent workers");
    check(asset_get(s, a, type) == nullptr && info(s, a).references == 2 && info(s, a).pending &&
              asset_pump(s, 8) == 0,
          "loading publication boundary");
    __atomic_store_n(&c.gate, false, __ATOMIC_RELEASE);
    drain(s);
    check(c.decodes == 4 && c.finalizes == 3 && value(s, a, type) == 7 && value(s, variant, type) == 8 &&
              value(s, mem, type) == 8,
          "four actual loads");
    const auto *decoded = static_cast<const Decoded *>(asset_get(s, cpu, raw));
    check(decoded && decoded->nested && *decoded->nested == 7, "CPU-only arena retention");
    check(!asset_get(s, a, raw) && !asset_get(other, a, foreign) && asset_retain(other, a) == ASSET_STALE,
          "typed and owner identity");
    const auto *previous = asset_get(s, a, type);
    write_file(path, 13);
    check(asset_reload(s, a) == ASSET_OK && asset_reload(s, a) == ASSET_BUSY &&
              asset_get(s, a, type) == previous && info(s, a).pending,
          "ready during reload");
    drain(s);
    check(asset_get(s, a, type) == previous && info(s, a).revision == 1 &&
              info(s, a).error.status == ASSET_FINALIZE && info(s, a).error.detail == 13 && c.destroys == 1,
          "failed finalize rollback, old version survives");
    write_file(path, 19);
    check(asset_reload(s, a) == ASSET_OK, "reload retry");
    drain(s);
    check(value(s, a, type) == 19 && info(s, a).revision == 2 && c.destroys == 2, "successful swap");
    write_file(path, 0, true);
    check(asset_reload(s, a) == ASSET_OK, "decode failure reload");
    drain(s);
    check(value(s, a, type) == 19 && info(s, a).error.status == ASSET_DECODE && info(s, a).revision == 2,
          "failed decode preserves resident");
    uint8_t updated = 25;
    check(asset_reload_memory(s, mem, &updated, 1) == ASSET_OK && asset_reload(s, mem) == ASSET_INVALID,
          "memory reload");
    updated = 99;
    drain(s);
    check(value(s, mem, type) == 25, "memory copy immutable");
    check(asset_release(s, alias) == ASSET_OK && info(s, a).references == 1 &&
              asset_release(s, a) == ASSET_OK && asset_release(s, a) == ASSET_STALE && !asset_get(s, a, type),
          "release/stale");
    AssetHandle sy{}, syd{}, fi{};
    check(asset_request(s, type, "escape", 0, &sy) == ASSET_OK &&
              asset_request(s, type, "escape-dir/passwd", 0, &syd) == ASSET_OK &&
              asset_request(s, type, "fifo", 0, &fi) == ASSET_OK,
          "special file request");
    drain(s);
    check(info(s, sy).state == ASSET_FAILED && info(s, sy).error.status == ASSET_IO &&
              info(s, syd).state == ASSET_FAILED && info(s, syd).error.status == ASSET_IO &&
              info(s, fi).state == ASSET_FAILED && info(s, fi).error.status == ASSET_IO,
          "final/intermediate symlink and FIFO rejected");
    check(asset_release(s, sy) == ASSET_OK && asset_release(s, syd) == ASSET_OK &&
              asset_release(s, fi) == ASSET_OK && asset_release(s, mem) == ASSET_OK &&
              asset_release(s, cpu) == ASSET_OK && asset_release(s, variant) == ASSET_OK &&
              asset_stats(s).payload_bytes == 0 && asset_stats(s).entries == 0,
          "all lifetime bytes reclaimed");

    // Releasing pending jobs never publishes/finalizes; retaining via key before
    // completion reuses work, never the released handle's generation.
    __atomic_store_n(&c.gate, true, __ATOMIC_RELEASE);
    AssetHandle canceled{}, revived{}, revived_alias{};
    check(asset_request_memory(s, type, "cancel", 0, &local, 1, &canceled) == ASSET_OK &&
              asset_request_memory(s, type, "revive", 0, &local, 1, &revived) == ASSET_OK &&
              asset_release(s, canceled) == ASSET_OK && asset_release(s, revived) == ASSET_OK &&
              asset_request_memory(s, type, "revive", 0, nullptr, 0, &revived_alias) == ASSET_OK &&
              revived.slot == revived_alias.slot && !same(revived, revived_alias) &&
              asset_retain(s, revived) == ASSET_STALE && asset_release(s, revived) == ASSET_STALE &&
              asset_retain(s, canceled) == ASSET_STALE,
          "cancel/revive");
    const auto f_before = c.finalizes;
    __atomic_store_n(&c.gate, false, __ATOMIC_RELEASE);
    drain(s);
    check(c.finalizes == f_before + 1 && asset_get(s, canceled, type) == nullptr &&
              value(s, revived_alias, type) == 8 && asset_get(s, revived, type) == nullptr,
          "cancel skips owner finalize; earlier handle remains stale");
    check(asset_release(s, revived_alias) == ASSET_OK && asset_stats(s).payload_bytes == 0,
          "revived release");
    // Repeated churn exercises open-address deletion and generation reuse.
    for (unsigned round = 0; round < 128; ++round) {
        char keys[4][32];
        AssetHandle h[4]{};
        for (unsigned i = 0; i < 4; ++i) {
            snprintf(keys[i], sizeof(keys[i]), "%u/%u", round, i);
            check(asset_request_memory(s, type, keys[i], 0, &local, 1, &h[i]) == ASSET_OK, "churn request");
        }
        drain(s);
        check(asset_release(s, h[1]) == ASSET_OK && asset_release(s, h[0]) == ASSET_OK, "churn delete");
        AssetHandle hit{};
        check(asset_request_memory(s, type, keys[2], 0, nullptr, 0, &hit) == ASSET_OK && same(hit, h[2]),
              "probe chain survives deletion");
        check(asset_release(s, hit) == ASSET_OK && asset_release(s, h[3]) == ASSET_OK &&
                  asset_release(s, h[2]) == ASSET_OK && asset_stats(s).payload_bytes == 0,
              "churn reclaim");
    }
    asset_server_destroy(other);
    asset_server_destroy(s);
    check(unlink(path) == 0 && unlink(symlink_path) == 0 && unlink(symlink_dir) == 0 && unlink(fifo) == 0 &&
              rmdir(dir) == 0,
          "fixtures cleanup");
}
static void pinned_root() {
    // The path string is not a security anchor. Replacing the directory named
    // by the original config after creation must not redirect reads.
    char root[] = "/tmp/vein-assets-root-XXXXXX";
    check(mkdtemp(root), "root fixture");
    char moved[512], before[512], original[512], replacement[512];
    snprintf(moved, sizeof(moved), "%s-moved", root);
    snprintf(before, sizeof(before), "%s/input", root);
    snprintf(original, sizeof(original), "%s-moved/input", root);
    snprintf(replacement, sizeof(replacement), "%s/input", root);
    write_file(before, 42);
    Context c{};
    c.owner = pthread_self();
    auto *s = asset_server_create(config(root));
    AssetTypeId type{};
    check(s && asset_register(s, {decode, finalize, destroy, &c}, &type) == ASSET_OK, "pinned root server");
    check(rename(root, moved) == 0 && mkdir(root, 0700) == 0, "replace root path");
    write_file(replacement, 52);
    AssetHandle h{};
    check(asset_request(s, type, "input", 0, &h) == ASSET_OK, "request pinned root");
    drain(s);
    check(value(s, h, type) == 42 && asset_release(s, h) == ASSET_OK, "root descriptor retained");
    asset_server_destroy(s);
    check(unlink(original) == 0 && unlink(replacement) == 0 && rmdir(moved) == 0 && rmdir(root) == 0,
          "root fixtures cleanup");
}
static void canceled_queue() {
    Context c{};
    c.owner = pthread_self();
    auto cfg = config();
    cfg.worker_count = 1;
    auto *s = asset_server_create(cfg);
    AssetTypeId type{};
    check(s && asset_register(s, {decode, finalize, destroy, &c}, &type) == ASSET_OK, "cancel setup");
    const uint8_t byte = 17;
    AssetHandle first{}, canceled{}, revived{}, sentinel{}, alias{};
    __atomic_store_n(&c.gate, true, __ATOMIC_RELEASE);
    check(asset_request_memory(s, type, "first", 0, &byte, 1, &first) == ASSET_OK, "first load");
    const auto deadline1 = ns() + UINT64_C(5000000000);
    while (!__atomic_load_n(&c.active, __ATOMIC_RELAXED) && ns() < deadline1)
        usleep(100);
    check(__atomic_load_n(&c.active, __ATOMIC_RELAXED) == 1, "worker blocked");
    check(asset_request_memory(s, type, "skip", 0, &byte, 1, &canceled) == ASSET_OK &&
              asset_release(s, canceled) == ASSET_OK &&
              asset_request_memory(s, type, "revive", 0, &byte, 1, &revived) == ASSET_OK &&
              asset_release(s, revived) == ASSET_OK &&
              asset_request_memory(s, type, "sentinel", 0, &byte, 1, &sentinel) == ASSET_OK,
          "queue cancellation");
    __atomic_store_n(&c.gate, false, __ATOMIC_RELEASE);
    const auto deadline2 = ns() + UINT64_C(5000000000);
    while (__atomic_load_n(&c.decodes, __ATOMIC_RELAXED) < 2 && ns() < deadline2)
        usleep(100);
    // FIFO single worker has reached sentinel: both canceled jobs were skipped.
    check(__atomic_load_n(&c.decodes, __ATOMIC_RELAXED) == 2 &&
              asset_request_memory(s, type, "revive", 0, nullptr, 0, &alias) == ASSET_OK &&
              revived.slot == alias.slot && !same(revived, alias) && asset_retain(s, revived) == ASSET_STALE,
          "revive skipped job with new lease generation");
    check(asset_pump(s, 0) == 0 && c.finalizes == 0, "bounded pump zero");
    check(asset_pump(s, 1) == 1 && c.finalizes == 1, "bounded single completion");
    drain(s);
    check(c.decodes == 3 && c.finalizes == 3 && value(s, alias, type) == 17 &&
              asset_get(s, canceled, type) == nullptr && asset_get(s, revived, type) == nullptr &&
              asset_release(s, revived) == ASSET_STALE,
          "revival reused original source; canceled skipped; old lease stays stale");
    check(asset_release(s, first) == ASSET_OK && asset_release(s, sentinel) == ASSET_OK &&
              asset_release(s, alias) == ASSET_OK && asset_stats(s).payload_bytes == 0,
          "no skipped payload leaks");
    // Destroy with in-flight/queued resources; join and release without finalize.
    check(asset_request_memory(s, type, "shutdown/a", 0, &byte, 1, &first) == ASSET_OK &&
              asset_request_memory(s, type, "shutdown/b", 0, &byte, 1, &sentinel) == ASSET_OK,
          "pending shutdown");
    asset_server_destroy(s);
    check(c.finalizes == 3, "pending shutdown never finalizes");
}
static AssetError foreign_decode(const AssetInput &, AssetArena *, void *, void **out) {
    static uint64_t external;
    *out = &external;
    return {ASSET_OK, 0};
}
static AssetError wrong_finalize(const void *decoded, AssetArena *, void *, void **out) {
    *out = const_cast<void *>(decoded);
    return {ASSET_OK, 0};
}
static AssetError overflow_decode(const AssetInput &, AssetArena *arena, void *, void **out) {
    *out = asset_allocate(arena, SIZE_MAX, 64);
    return {asset_allocation_status(arena), 0};
}
static void bad_outputs() {
    Context c{};
    c.owner = pthread_self();
    auto *s = asset_server_create(config());
    AssetTypeId external{}, wrong{}, overflow{};
    check(s && asset_register(s, {foreign_decode, nullptr, nullptr, nullptr}, &external) == ASSET_OK &&
              asset_register(s, {decode, wrong_finalize, nullptr, &c}, &wrong) == ASSET_OK &&
              asset_register(s, {overflow_decode, nullptr, nullptr, nullptr}, &overflow) == ASSET_OK,
          "bad output setup");
    AssetHandle a{}, b{}, d{};
    const uint8_t byte = 4;
    check(asset_request_memory(s, external, "external", 0, nullptr, 0, &a) == ASSET_OK &&
              asset_request_memory(s, wrong, "wrong", 0, &byte, 1, &b) == ASSET_OK &&
              asset_request_memory(s, overflow, "overflow", 0, nullptr, 0, &d) == ASSET_OK,
          "bad output jobs");
    drain(s);
    check(info(s, a).error.status == ASSET_DECODE && info(s, a).state == ASSET_FAILED &&
              info(s, b).error.status == ASSET_FINALIZE && info(s, b).state == ASSET_FAILED &&
              info(s, d).error.status == ASSET_LIMIT && info(s, d).state == ASSET_FAILED,
          "foreign arena outputs and arithmetic overflow reject");
    check(!asset_get(s, a, external) && !asset_get(s, b, wrong) && asset_release(s, a) == ASSET_OK &&
              asset_release(s, b) == ASSET_OK && asset_release(s, d) == ASSET_OK &&
              asset_stats(s).payload_bytes == 0,
          "invalid output reclaim");
    asset_server_destroy(s);
}
static void raw_bytes() {
    auto cfg = config();
    auto *s = asset_server_create(cfg);
    check(s, "raw byte server");
    auto loader = raw_bytes_asset_loader();
    AssetTypeId type{}, other{};
    check(loader.type_tag && asset_register(s, loader, &type) == ASSET_OK &&
              asset_register(s, {loader.decode, nullptr, nullptr, nullptr}, &other) == ASSET_OK &&
              asset_type_matches(s, type, raw_bytes_asset_loader().type_tag) &&
              !asset_type_matches(s, other, loader.type_tag),
          "raw byte payload type identity");
    uint8_t bytes[] = {7, 0, 255, 42};
    AssetHandle handle{}, empty{};
    check(asset_request_memory(s, type, "bytes", 0, bytes, sizeof(bytes), &handle) == ASSET_OK &&
              asset_request_memory(s, type, "empty", 0, nullptr, 0, &empty) == ASSET_OK,
          "raw byte requests");
    memset(bytes, 0, sizeof(bytes));
    drain(s);
    const auto *raw = asset_get(s, TypedAssetHandle<RawBytes>{handle, type});
    const auto *zero = asset_get(s, TypedAssetHandle<RawBytes>{empty, type});
    check(raw && raw->size == sizeof(bytes) && raw->bytes[0] == 7 && raw->bytes[1] == 0 &&
              raw->bytes[2] == 255 && raw->bytes[3] == 42 && zero && !zero->size && !zero->bytes,
          "raw bytes own immutable copy including empty");
    check(asset_reload_memory(s, handle, bytes, sizeof(bytes)) == ASSET_OK, "raw byte reload");
    memset(bytes, 1, sizeof(bytes));
    drain(s);
    raw = asset_get(s, TypedAssetHandle<RawBytes>{handle, type});
    check(raw && raw->size == sizeof(bytes) && !raw->bytes[0] && !raw->bytes[3],
          "raw byte reload independent source");
    check(asset_release(s, empty) == ASSET_OK && asset_release(s, handle) == ASSET_OK &&
              !asset_get(s, TypedAssetHandle<RawBytes>{handle, type}) && !asset_stats(s).payload_bytes,
          "raw byte release reclaims arena");
    asset_server_destroy(s);

    cfg.max_payload_bytes = 128;
    s = asset_server_create(cfg);
    check(s && asset_register(s, loader, &type) == ASSET_OK, "raw byte limited server");
    uint8_t limited[96]{};
    check(asset_request_memory(s, type, "limited", 0, limited, sizeof(limited), &handle) == ASSET_OK,
          "raw byte source fits initial budget");
    drain(s);
    check(info(s, handle).state == ASSET_FAILED && info(s, handle).error.status == ASSET_LIMIT &&
              !asset_get(s, TypedAssetHandle<RawBytes>{handle, type}) &&
              asset_stats(s).payload_bytes == sizeof("limited"),
          "raw byte decode budget failure retains only the live entry key");
    check(asset_release(s, handle) == ASSET_OK && !asset_stats(s).payload_bytes, "raw byte failed release");
    asset_server_destroy(s);
}
static AssetError oversize(const AssetInput &, AssetArena *arena, void *, void **out) {
    *out = asset_allocate(arena, 1000000, 64);
    return {*out ? ASSET_OK : asset_allocation_status(arena), 0};
}
static void limits() {
    AssetConfig cfg = config();
    cfg.max_payload_bytes = 128;
    cfg.max_assets = 2;
    cfg.max_pending = 2;
    cfg.worker_count = 1;
    auto *s = asset_server_create(cfg);
    check(s, "budget server");
    AssetTypeId t{};
    check(asset_register(s, {oversize, nullptr, nullptr, nullptr}, &t) == ASSET_OK, "oversize loader");
    AssetHandle a{}, b{};
    uint8_t bytes[128]{};
    check(asset_request_memory(s, t, "b", 0, bytes, sizeof(bytes), &b) == ASSET_LIMIT &&
              asset_stats(s).payload_bytes == 0 && asset_stats(s).entries == 0,
          "failed enqueue rolls back");
    check(asset_request_memory(s, t, "a", 0, nullptr, 0, &a) == ASSET_OK, "oversize async");
    drain(s);
    check(info(s, a).state == ASSET_FAILED && info(s, a).error.status == ASSET_LIMIT &&
              asset_stats(s).payload_peak <= cfg.max_payload_bytes,
          "allocator budget enforced");
    check(asset_release(s, a) == ASSET_OK && asset_stats(s).payload_bytes == 0, "budget reclaim");
    asset_server_destroy(s);
}
static AssetError integer_decode(const AssetInput &in, AssetArena *arena, void *, void **out) {
    if (in.size != sizeof(uint64_t))
        return {ASSET_DECODE, 0};
    auto *v = static_cast<uint64_t *>(asset_allocate(arena, sizeof(uint64_t), alignof(uint64_t)));
    if (!v)
        return {asset_allocation_status(arena), 0};
    memcpy(v, in.bytes, sizeof(*v));
    *out = v;
    return {ASSET_OK, 0};
}
static void adaptive_arena_budget() {
    constexpr uint32_t count=128;
    AssetConfig cfg{nullptr,count,1,16,2,64,64,8192,4096};
    auto *s=asset_server_create(cfg);AssetTypeId t{};
    check(s&&asset_register(s,{integer_decode,nullptr,nullptr,nullptr},&t)==ASSET_OK,"adaptive tiny resources setup");
    AssetHandle handles[count]{};
    for(uint32_t base=0;base<count;base+=cfg.max_pending){
        for(uint32_t i=base;i<base+cfg.max_pending;++i){
            char path[32];snprintf(path,sizeof(path),"small/%u",i);
            const uint64_t value=i;
            check(asset_request_memory(s,t,path,0,&value,sizeof(value),handles+i)==ASSET_OK,"tiny source under actual budget");
        }
        drain(s);
    }
    const auto stats=asset_stats(s);
    check(stats.ready==count&&!stats.failed&&stats.payload_bytes<cfg.max_payload_bytes&&
          stats.payload_peak<=cfg.max_payload_bytes,"all real resident resources fit actual budget");
    for(uint32_t i=0;i<count;++i){
        const auto *v=static_cast<const uint64_t *>(asset_get(s,handles[i],t));
        check(v&&*v==i&&reinterpret_cast<uintptr_t>(v)%alignof(uint64_t)==0,"tiny resource value/alignment");
        check(asset_release(s,handles[i])==ASSET_OK,"release tiny resource");
    }
    check(!asset_stats(s).payload_bytes,"adaptive blocks reclaimed");
    asset_server_destroy(s);

    cfg.max_assets=2;cfg.max_pending=2;cfg.worker_count=1;cfg.max_payload_bytes=32*1024;
    cfg.arena_initial_block_bytes=cfg.arena_block_bytes+1;
    check(!asset_server_create(cfg),"reject invalid initial reserve");
    cfg.arena_initial_block_bytes=cfg.arena_block_bytes;
    s=asset_server_create(cfg);const uint64_t value=42;AssetHandle h{};
    check(s&&asset_register(s,{integer_decode,nullptr,nullptr,nullptr},&t)==ASSET_OK&&
          asset_request_memory(s,t,"eager",0,&value,sizeof(value),&h)==ASSET_OK,"explicit eager reserve");
    drain(s);
    check(asset_stats(s).payload_bytes>=cfg.arena_block_bytes&&
          info(s,h).state==ASSET_READY,"configured eager allocation retained");
    check(asset_release(s,h)==ASSET_OK&&!asset_stats(s).payload_bytes,"eager blocks reclaimed");
    asset_server_destroy(s);

    cfg.max_payload_bytes=128; // full reserve forbidden, exact allocation still fits
    s=asset_server_create(cfg);
    check(s&&asset_register(s,{integer_decode,nullptr,nullptr,nullptr},&t)==ASSET_OK&&
          asset_request_memory(s,t,"fallback",0,&value,sizeof(value),&h)==ASSET_OK,"eager budget fallback");
    drain(s);
    check(info(s,h).state==ASSET_READY&&*static_cast<const uint64_t *>(asset_get(s,h,t))==value&&
          asset_stats(s).payload_peak<=cfg.max_payload_bytes,"exact fallback preserves resource under budget");
    check(asset_release(s,h)==ASSET_OK&&!asset_stats(s).payload_bytes,"fallback blocks reclaimed");
    asset_server_destroy(s);
}
static AssetError allocate_then_reject(const AssetInput &, AssetArena *arena, void *, void **) {
    auto *p = asset_allocate(arena, 700, 8);
    if (!p)
        return {asset_allocation_status(arena), 0};
    memset(p, 0, 700);
    return {ASSET_DECODE, 17};
}
static void rejected_decode_reclaims_before_pump() {
    auto cfg = config();
    cfg.max_payload_bytes = 1024;
    cfg.arena_block_bytes = 768;
    cfg.worker_count = 1;
    auto *s = asset_server_create(cfg);
    AssetTypeId rejected{}, valid{};
    AssetHandle a{}, b{};
    const uint64_t data = 21;
    check(s && asset_register(s, {allocate_then_reject, nullptr, nullptr, nullptr}, &rejected) == ASSET_OK &&
              asset_register(s, {integer_decode, nullptr, nullptr, nullptr}, &valid) == ASSET_OK,
          "budget rejection setup");
    check(asset_request_memory(s, rejected, "bad", 0, &data, sizeof(data), &a) == ASSET_OK,
          "decode failure request");
    const auto deadline = ns() + UINT64_C(5000000000);
    // Workers finish source/arena reclamation without owner completion pump.
    // Before processing the rejected result, only the normalized key remains.
    while (asset_stats(s).payload_bytes != sizeof("bad") && ns() < deadline)
        usleep(100);
    check(asset_stats(s).pending == 1 && asset_stats(s).payload_bytes == sizeof("bad"),
          "rejected decoder releases unusable staging immediately");
    check(asset_request_memory(s, valid, "good", 0, &data, sizeof(data), &b) == ASSET_OK,
          "valid job uses reclaimed capacity");
    drain(s);
    check(info(s, a).error.status == ASSET_DECODE && info(s, a).error.detail == 17 &&
              info(s, b).state == ASSET_READY &&
              *static_cast<const uint64_t *>(asset_get(s, b, valid)) == data,
          "reclaimed budget prevents unrelated failure");
    check(asset_release(s, a) == ASSET_OK && asset_release(s, b) == ASSET_OK &&
              asset_stats(s).payload_bytes == 0 && asset_pump(s, 100) == 0,
          "idle cleanup");
    asset_server_destroy(s);
}
static int compare_u64(const void *a, const void *b) {
    const auto x = *static_cast<const uint64_t *>(a), y = *static_cast<const uint64_t *>(b);
    return (x > y) - (x < y);
}
static void benchmark() {
    constexpr uint32_t count = 10000;
    AssetConfig cfg{nullptr, count, 1, 128, 2, 64, 64, 8 * 1024 * 1024, 32};
    auto *s = asset_server_create(cfg);
    AssetTypeId type{};
    check(s && asset_register(s, {integer_decode, nullptr, nullptr, nullptr}, &type) == ASSET_OK,
          "benchmark setup");
    auto *handles = static_cast<AssetHandle *>(malloc(count * sizeof(AssetHandle)));
    check(handles, "benchmark handles");
    const auto load_begin = ns();
    for (uint32_t i = 0; i < count; ++i) {
        char path[32];
        snprintf(path, sizeof(path), "asset/%u", i);
        const uint64_t val = i;
        for (;;) {
            auto status = asset_request_memory(s, type, path, 0, &val, sizeof(val), &handles[i]);
            if (status == ASSET_OK)
                break;
            check(status == ASSET_LIMIT, "benchmark request");
            asset_pump(s, 128);
        }
    }
    drain(s);
    const auto load_ns = ns() - load_begin;
    const auto stats = asset_stats(s);
    constexpr uint32_t repetitions = 20, visits = 1000000;
    uint64_t samples[repetitions]{}, checksum = 0;
    for (uint32_t run = 0; run < repetitions; ++run) {
        const auto start = ns();
        for (uint32_t i = 0; i < visits; ++i) {
            const uint32_t index = (i * 7919u) % count;
            const auto *val = static_cast<const uint64_t *>(asset_get(s, handles[index], type));
            check(val, "benchmark get");
            checksum += *val;
        }
        samples[run] = ns() - start;
    }
    qsort(samples, repetitions, sizeof(uint64_t), compare_u64);
    const auto after = asset_stats(s);
    check(checksum && stats.payload_bytes == after.payload_bytes &&
              stats.metadata_bytes == after.metadata_bytes && stats.publications == count,
          "hot get allocation-free");
    printf("AssetServer CPU: %u unique resources, load %.2f ms; %u x %u lookups p50 %.2f ns p95 %.2f ns; "
           "metadata %zu bytes, payload %zu bytes, peak %zu bytes, checksum %llu\n",
           count, double(load_ns) / 1e6, repetitions, visits, double(samples[repetitions / 2]) / visits,
           double(samples[repetitions * 95 / 100 - 1]) / visits, stats.metadata_bytes, stats.payload_bytes,
           stats.payload_peak, static_cast<unsigned long long>(checksum));
    for (uint32_t i = 0; i < count; ++i)
        check(asset_release(s, handles[i]) == ASSET_OK, "benchmark release");
    check(asset_stats(s).payload_bytes == 0, "benchmark reclaim");
    free(handles);
    asset_server_destroy(s);
}
static void type_ready_epochs(){
    auto *s=asset_server_create(config());
    auto *foreign=asset_server_create(config());
    check(s&&foreign,"type epoch servers");
    AssetTypeId a{},b{},x{};
    check(asset_register(s,raw_bytes_asset_loader(),&a)==ASSET_OK&&
          asset_register(s,raw_bytes_asset_loader(),&b)==ASSET_OK&&
          asset_register(foreign,raw_bytes_asset_loader(),&x)==ASSET_OK,
          "two actual independent registered loaders share native tag");
    check(asset_type_ready_revision(s,a)==1&&asset_type_ready_revision(s,b)==1&&
          !asset_type_ready_revision(s,x)&&!asset_type_ready_revision(s,{})&&
          !asset_type_ready_revision(nullptr,a),"exact dynamic owner/index admission");
    const uint8_t bytes[]{1,2};
    AssetHandle h{},other{};
    check(asset_request_memory(s,a,"a",0,bytes,2,&h)==ASSET_OK&&
          asset_type_ready_revision(s,a)==1,"no pending publication epoch change");
    drain(s);
    check(asset_type_ready_revision(s,a)==2&&asset_type_ready_revision(s,b)==1&&asset_ready_revision(s)==2,
          "only exact type and global advance");
    check(asset_request_memory(s,b,"b",0,bytes,2,&other)==ASSET_OK,"same tag second type");
    drain(s);
    check(asset_type_ready_revision(s,a)==2&&asset_type_ready_revision(s,b)==2&&asset_ready_revision(s)==3,
          "same native tag does not alias registered type epochs");
    check(asset_retain(s,h)==ASSET_OK&&asset_release(s,h)==ASSET_OK&&asset_type_ready_revision(s,a)==2,
          "non-final release doesn't change epoch");
    const void *pin{};
    check(asset_pin_ready(s,h,a,&pin)==ASSET_OK&&pin&&asset_release(s,h)==ASSET_OK&&
          asset_type_ready_revision(s,a)==2&&asset_unpin(s,h)==ASSET_OK&&
          asset_type_ready_revision(s,a)==3&&asset_type_ready_revision(s,b)==2,
          "last pin retirement changes exact type only");
    // Simulate exhausted 64-bit lifetime; no alias on wrap.
    s->types[b.index-1].ready_revision=UINT64_MAX;
    check(asset_reload_memory(s,other,bytes,2)==ASSET_OK,"admit wrap fixture");
    drain(s);
    check(!asset_type_ready_revision(s,b)&&asset_type_ready_revision(s,a)==3&&
          asset_release(s,other)==ASSET_OK&&!asset_type_ready_revision(s,b),
          "exhausted type epoch remains disabled, global independent");
    check(asset_server_destroy(s)==ASSET_OK&&asset_server_destroy(foreign)==ASSET_OK,"type epoch cleanup");
}
static void pin_to_reference(){
    auto *s=asset_server_create(config());AssetTypeId type{},wrong{};
    check(s&&asset_register(s,raw_bytes_asset_loader(),&type)==ASSET_OK&&
          asset_register(s,raw_bytes_asset_loader(),&wrong)==ASSET_OK,"pin demotion server");
    const uint8_t bytes=1;AssetHandle h{};
    check(asset_request_memory(s,type,"demotion",0,&bytes,1,&h)==ASSET_OK,"pin demotion asset");
    drain(s);const auto epoch=asset_ready_revision(s);
    const void *value{};
    check(asset_pin_ready(s,h,type,&value)==ASSET_OK&&value&&info(s,h).references==2&&
          asset_reload_memory(s,h,&bytes,1)==ASSET_BUSY,"pin blocks reload");
    check(asset_pin_to_reference(s,h,wrong)==ASSET_INVALID&&info(s,h).references==2&&
          asset_reload_memory(s,h,&bytes,1)==ASSET_BUSY,"wrong type preserves pin");
    check(asset_pin_to_reference(s,h,type)==ASSET_OK&&info(s,h).references==2&&
          asset_ready_revision(s)==epoch&&asset_unpin(s,h)==ASSET_INVALID,"pin transfers existing ref without mutation");
    check(asset_reload_memory(s,h,&bytes,1)==ASSET_OK,"demoted pin allows real reload");drain(s);
    check(info(s,h).revision==2&&asset_release(s,h)==ASSET_OK&&info(s,h).references==1,"one ordinary ref remains");
    check(asset_pin_ready(s,h,type,&value)==ASSET_OK&&asset_release(s,h)==ASSET_OK&&
          info(s,h).references==1&&asset_pin_to_reference(s,h,type)==ASSET_OK&&info(s,h).references==1&&
          asset_release(s,h)==ASSET_OK&&asset_server_destroy(s)==ASSET_OK,"last pin converts and retires normally");
}
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--benchmark")) {
        benchmark();
        return 0;
    }
    check(argc == 1, "arguments");
    file_contract();
    lifecycle();
    pinned_root();
    canceled_queue();
    bad_outputs();
    limits();
    raw_bytes();
    type_ready_epochs();
    pin_to_reference();
    rejected_decode_reclaims_before_pump();
    adaptive_arena_budget();
    puts("AssetServer: real asynchronous file and memory loading, custom types, lifetime, reload, budget, "
         "path and worker tests passed");
}
