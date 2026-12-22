#include "document.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <errno.h>
#include <fcntl.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace veingine::editor {
namespace {
struct Metadata {
    ObjectId id;
    char name[64], mesh[192];
};
struct Index {
    ObjectId id;
    ecs::EcsEntity entity;
};
struct State {
    ecs::EcsWorld *world;
    scene::SceneComponents scene;
    scene::Hierarchy *hierarchy;
    ecs::EcsComponent metadata;
    Index *index; // Only stable-ID lookup; authored values live in ECS.
    uint32_t count, capacity;
};
enum class Action : uint8_t { Add, Edit, Remove };
struct Change {
    Action action;
    Object before, after;
};
constexpr unsigned char magic[]{'V', 'E', 'I', 'N', 'D', 'O', 'C', 0};
constexpr uint32_t format_version = 1;
constexpr size_t transform_fields = 10;
constexpr size_t header_size = sizeof(magic) + 2 * sizeof(uint32_t) + sizeof(uint64_t);
constexpr size_t max_record_size = 2 * sizeof(uint64_t) + transform_fields * sizeof(uint32_t) +
                                   2 * sizeof(uint32_t) + sizeof(Object::name) - 1 + sizeof(Object::mesh) - 1;

static void release(State &s) {
    scene::hierarchy_destroy(s.hierarchy);
    ecs::ecs_destroy(s.world);
    free(s.index);
    s = {};
}
static bool create_state(State &s, uint32_t capacity, uint32_t extra_entities, uint32_t extra_components,
                         uint32_t extra_archetypes) {
    if (!capacity || size_t(capacity) > SIZE_MAX / sizeof(Index) || extra_entities > UINT32_MAX - capacity ||
        extra_components > UINT32_MAX - 5 || extra_archetypes > UINT32_MAX - 2 ||
        capacity + extra_entities > UINT32_MAX / 2)
        return false;
    // Four scene components and one metadata component, one authored archetype.
    s.world = ecs::ecs_create({capacity + extra_entities, 5 + extra_components, 2 + extra_archetypes});
    s.hierarchy = scene::hierarchy_create(capacity + extra_entities);
    s.index = static_cast<Index *>(malloc(size_t(capacity) * sizeof(Index)));
    s.capacity = capacity;
    const scene::Transform identity{};
    if (!s.world || !s.hierarchy || !s.index || scene::scene_register(s.world, &s.scene) != ecs::ECS_OK ||
        ecs::ecs_register(s.world, {sizeof(Metadata), alignof(Metadata), ecs::ECS_ARCHETYPE}, &s.metadata) !=
            ecs::ECS_OK ||
        ecs::ecs_require(s.world, s.metadata, s.scene.local, &identity) != ecs::ECS_OK ||
        ecs::ecs_reserve(s.world, {&s.metadata, 1}, capacity) != ecs::ECS_OK) {
        release(s);
        return false;
    }
    return true;
}
static uint32_t lower_bound(const State &s, ObjectId id) {
    uint32_t low = 0, high = s.count;
    while (low < high) {
        const uint32_t mid = low + (high - low) / 2;
        if (s.index[mid].id < id)
            low = mid + 1;
        else
            high = mid;
    }
    return low;
}
static bool find(const State &s, ObjectId id, uint32_t *slot) {
    if (!id)
        return false;
    const uint32_t at = lower_bound(s, id);
    if (at == s.count || s.index[at].id != id)
        return false;
    *slot = at;
    return true;
}
static bool entity_for(const State &s, ObjectId id, ecs::EcsEntity *out) {
    uint32_t at{};
    if (!out || !find(s, id, &at))
        return false;
    *out = s.index[at].entity;
    return true;
}
static const Metadata *metadata(const State &s, ecs::EcsEntity entity) {
    return static_cast<const Metadata *>(ecs::ecs_get_const(s.world, entity, s.metadata));
}
static const scene::Parent *parent(const State &s, ecs::EcsEntity entity) {
    return static_cast<const scene::Parent *>(ecs::ecs_get_const(s.world, entity, s.scene.parent));
}
static bool read_at(const State &s, uint32_t at, Object *out) {
    if (!out || at >= s.count)
        return false;
    const auto entity = s.index[at].entity;
    const auto *meta = metadata(s, entity);
    const auto *local =
        static_cast<const scene::Transform *>(ecs::ecs_get_const(s.world, entity, s.scene.local));
    const auto *link = parent(s, entity);
    if (!meta || !local || !link || meta->id != s.index[at].id)
        return false;
    Object result{};
    result.id = meta->id;
    result.transform = *local;
    if (link->entity.generation) {
        const auto *p = metadata(s, link->entity);
        if (!p)
            return false;
        result.parent = p->id;
    }
    memcpy(result.name, meta->name, sizeof(result.name));
    memcpy(result.mesh, meta->mesh, sizeof(result.mesh));
    *out = result;
    return true;
}
static bool utf8(const char *text, size_t n) {
    const auto *p = reinterpret_cast<const unsigned char *>(text);
    for (size_t i = 0; i < n;) {
        unsigned char c = p[i++];
        if (c < 0x80) {
            if (c < 0x20 || c == 0x7f)
                return false;
            continue;
        }
        uint32_t code{};
        unsigned trailing{};
        uint32_t minimum{};
        if (c >= 0xc2 && c <= 0xdf) {
            code = c & 0x1f;
            trailing = 1;
            minimum = 0x80;
        } else if (c >= 0xe0 && c <= 0xef) {
            code = c & 0x0f;
            trailing = 2;
            minimum = 0x800;
        } else if (c >= 0xf0 && c <= 0xf4) {
            code = c & 7;
            trailing = 3;
            minimum = 0x10000;
        } else
            return false;
        if (trailing > n - i)
            return false;
        for (unsigned j = 0; j < trailing; ++j) {
            const unsigned char x = p[i++];
            if ((x & 0xc0) != 0x80)
                return false;
            code = (code << 6) | (x & 0x3f);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff) ||
            (code >= 0x80 && code <= 0x9f))
            return false;
    }
    return true;
}
static bool string_length(const char *s, size_t capacity, size_t *n) {
    const auto *end = static_cast<const char *>(memchr(s, 0, capacity));
    if (!end)
        return false;
    *n = size_t(end - s);
    return utf8(s, *n);
}
static bool mesh_valid(const char *path, size_t n) {
    if (!n)
        return true;
    size_t start = 0;
    for (size_t i = 0; i <= n; ++i) {
        if (i < n && (path[i] == '\\' || path[i] == ':'))
            return false;
        if (i == n || path[i] == '/') {
            size_t len = i - start;
            if (!len || (len == 1 && path[start] == '.') ||
                (len == 2 && path[start] == '.' && path[start + 1] == '.'))
                return false;
            start = i + 1;
        }
    }
    return true;
}
static bool validated(const Object &input, Object *out) {
    size_t name{}, mesh{};
    scene::Matrix4 matrix{};
    if (!string_length(input.name, sizeof(input.name), &name) || !name ||
        !string_length(input.mesh, sizeof(input.mesh), &mesh) || !mesh_valid(input.mesh, mesh) ||
        !scene::transform_matrix(input.transform, &matrix))
        return false;
    // Canonicalize ignored bytes after NUL, avoiding accidental persistence of stack data.
    Object result{};
    result.id = input.id;
    result.parent = input.parent;
    result.transform = input.transform;
    memcpy(result.name, input.name, name);
    memcpy(result.mesh, input.mesh, mesh);
    *out = result;
    return true;
}
static bool resolve_parent(const State &s, ObjectId id, scene::Parent *link) {
    *link = {};
    return id == 0 || entity_for(s, id, &link->entity);
}
static Metadata make_metadata(const Object &o) {
    Metadata meta{};
    meta.id = o.id;
    memcpy(meta.name, o.name, sizeof(meta.name));
    memcpy(meta.mesh, o.mesh, sizeof(meta.mesh));
    return meta;
}
static bool insert(State &s, const Object &o) {
    if (!o.id || s.count == s.capacity)
        return false;
    const uint32_t at = lower_bound(s, o.id);
    if (at != s.count && s.index[at].id == o.id)
        return false;
    scene::Parent link{};
    scene::GlobalTransform global{};
    if (!resolve_parent(s, o.parent, &link) || !scene::transform_matrix(o.transform, &global.matrix))
        return false;
    if (link.entity.generation) {
        const auto *pg = static_cast<const scene::GlobalTransform *>(
            ecs::ecs_get_const(s.world, link.entity, s.scene.global));
        if (!pg || !scene::matrix_compose(pg->matrix, global.matrix, &global.matrix))
            return false;
    }
    ecs::EcsEntity entity{};
    if (ecs::ecs_spawn(s.world, {&s.metadata, 1}, &entity) != ecs::ECS_OK)
        return false;
    const auto meta = make_metadata(o);
    if (ecs::ecs_set(s.world, entity, s.metadata, &meta) != ecs::ECS_OK ||
        ecs::ecs_set(s.world, entity, s.scene.local, &o.transform) != ecs::ECS_OK ||
        ecs::ecs_set(s.world, entity, s.scene.parent, &link) != ecs::ECS_OK ||
        ecs::ecs_set(s.world, entity, s.scene.global, &global) != ecs::ECS_OK) {
        ecs::ecs_despawn(s.world, entity);
        return false;
    }
    memmove(s.index + at + 1, s.index + at, size_t(s.count - at) * sizeof(Index));
    s.index[at] = {o.id, entity};
    ++s.count;
    return true;
}
static bool edit(State &s, const Object &o) {
    uint32_t at{};
    scene::Parent new_parent{};
    Object before{};
    if (o.id == o.parent || !find(s, o.id, &at) || !read_at(s, at, &before) ||
        !resolve_parent(s, o.parent, &new_parent))
        return false;
    const auto e = s.index[at].entity;
    auto *local = static_cast<scene::Transform *>(ecs::ecs_get(s.world, e, s.scene.local));
    auto *link = static_cast<scene::Parent *>(ecs::ecs_get(s.world, e, s.scene.parent));
    auto *meta = static_cast<Metadata *>(ecs::ecs_get(s.world, e, s.metadata));
    if (!local || !link || !meta)
        return false;
    const scene::Parent previous = *link;
    const bool transform_changed =
        memcmp(local, &o.transform, sizeof(*local)) != 0 || before.parent != o.parent;
    if (transform_changed) {
        *local = o.transform;
        *link = new_parent;
        // Hierarchy publishes no GlobalTransform until the complete traversal succeeds.
        if (scene::hierarchy_update(s.hierarchy, s.world, s.scene) != scene::HIERARCHY_OK) {
            *local = before.transform;
            *link = previous;
            return false;
        }
    }
    *meta = make_metadata(o);
    return true;
}
static bool remove(State &s, ObjectId id) {
    uint32_t at{};
    if (!find(s, id, &at))
        return false;
    const auto e = s.index[at].entity;
    // A runtime child is also a reference to this entity. Traverse contiguous
    // parent columns once rather than performing a sparse lookup per object.
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(s.world, {&s.scene.parent, 1}, {}, &q) != ecs::ECS_OK)
        return false;
    ecs::EcsBatch batch{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&q, &batch)) == ecs::ECS_OK) {
        size_t stride{};
        auto *links =
            static_cast<const scene::Parent *>(ecs::ecs_batch_column(&batch, s.scene.parent, &stride));
        if (!links || stride != sizeof(scene::Parent))
            return false;
        for (uint32_t i = 0; i < batch.count; ++i)
            if (links[i].entity.index == e.index && links[i].entity.generation == e.generation)
                return false;
    }
    if (status != ecs::ECS_END)
        return false;
    if (ecs::ecs_despawn(s.world, e) != ecs::ECS_OK)
        return false;
    --s.count;
    memmove(s.index + at, s.index + at + 1, size_t(s.count - at) * sizeof(Index));
    return true;
}
static bool write_bytes(FILE *file, const void *bytes, size_t n) { return fwrite(bytes, 1, n, file) == n; }
static bool read_bytes(FILE *file, void *bytes, size_t n) { return fread(bytes, 1, n, file) == n; }
static bool write_u32(FILE *file, uint32_t v) {
    unsigned char b[4];
    for (unsigned i = 0; i < sizeof(b); ++i)
        b[i] = static_cast<unsigned char>(v >> (i * 8));
    return write_bytes(file, b, sizeof(b));
}
static bool write_u64(FILE *file, uint64_t v) {
    return write_u32(file, static_cast<uint32_t>(v)) && write_u32(file, static_cast<uint32_t>(v >> 32));
}
static bool read_u32(FILE *file, uint32_t *out) {
    unsigned char b[4]{};
    if (!read_bytes(file, b, sizeof(b)))
        return false;
    uint32_t v = 0;
    for (unsigned i = 0; i < sizeof(b); ++i)
        v |= uint32_t(b[i]) << (i * 8);
    *out = v;
    return true;
}
static bool read_u64(FILE *file, uint64_t *out) {
    uint32_t lo{}, hi{};
    if (!read_u32(file, &lo) || !read_u32(file, &hi))
        return false;
    *out = uint64_t(lo) | (uint64_t(hi) << 32);
    return true;
}
static_assert(sizeof(float) == sizeof(uint32_t) && FLT_RADIX == 2 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128,
              "document format requires IEEE binary32");
static bool write_float(FILE *file, float value) {
    uint32_t bits{};
    memcpy(&bits, &value, sizeof(bits));
    return write_u32(file, bits);
}
static bool read_float(FILE *file, float *value) {
    uint32_t bits{};
    if (!read_u32(file, &bits))
        return false;
    memcpy(value, &bits, sizeof(bits));
    return true;
}
static bool write_string(FILE *file, const char *text, size_t capacity) {
    size_t n{};
    return string_length(text, capacity, &n) && write_u32(file, static_cast<uint32_t>(n)) &&
           write_bytes(file, text, n);
}
static bool read_string(FILE *file, char *out, size_t capacity) {
    uint32_t n{};
    if (!read_u32(file, &n) || n >= capacity || !read_bytes(file, out, n) || memchr(out, 0, n))
        return false;
    out[n] = 0;
    return true;
}
static bool write_object(FILE *file, const Object &o) {
    if (!write_u64(file, o.id) || !write_u64(file, o.parent) || !write_string(file, o.name, sizeof(o.name)) ||
        !write_string(file, o.mesh, sizeof(o.mesh)))
        return false;
    const auto &t = o.transform;
    const float fields[]{t.translation.x, t.translation.y, t.translation.z, t.rotation.x, t.rotation.y,
                         t.rotation.z,    t.rotation.w,    t.scale.x,       t.scale.y,    t.scale.z};
    for (float v : fields)
        if (!write_float(file, v))
            return false;
    return true;
}
static bool read_object(FILE *file, Object *out) {
    Object o{};
    if (!read_u64(file, &o.id) || !read_u64(file, &o.parent) || !read_string(file, o.name, sizeof(o.name)) ||
        !read_string(file, o.mesh, sizeof(o.mesh)))
        return false;
    auto &t = o.transform;
    float *fields[]{&t.translation.x, &t.translation.y, &t.translation.z, &t.rotation.x, &t.rotation.y,
                    &t.rotation.z,    &t.rotation.w,    &t.scale.x,       &t.scale.y,    &t.scale.z};
    for (float *v : fields)
        if (!read_float(file, v))
            return false;
    return validated(o, out);
}
} // namespace

struct Document {
    State state;
    ObjectId next_id;
    uint64_t revision;
    Change *history;
    uint32_t history_limit, history_head, history_count, cursor;
    uint32_t extra_entities, extra_components, extra_archetypes;
};
Document *document_create(uint32_t max_objects, uint32_t history_limit) {
    return document_create(max_objects, history_limit, 0, 0, 0);
}
Document *document_create(uint32_t max_objects, uint32_t history_limit, uint32_t extra_entities,
                          uint32_t extra_components, uint32_t extra_archetypes) {
    if (!max_objects || size_t(history_limit) > SIZE_MAX / sizeof(Change))
        return nullptr;
    auto *d = static_cast<Document *>(calloc(1, sizeof(Document)));
    if (!d)
        return nullptr;
    d->history_limit = history_limit;
    d->extra_entities = extra_entities;
    d->extra_components = extra_components;
    d->extra_archetypes = extra_archetypes;
    d->next_id = 1;
    d->revision = 1;
    if (history_limit)
        d->history = static_cast<Change *>(malloc(size_t(history_limit) * sizeof(Change)));
    if ((history_limit && !d->history) ||
        !create_state(d->state, max_objects, extra_entities, extra_components, extra_archetypes)) {
        document_destroy(d);
        return nullptr;
    }
    return d;
}
void document_destroy(Document *d) {
    if (!d)
        return;
    release(d->state);
    free(d->history);
    free(d);
}
ecs::EcsWorld *document_world(Document *d) { return d ? d->state.world : nullptr; }
const scene::SceneComponents &document_scene(const Document *d) {
    static constexpr scene::SceneComponents empty{};
    return d ? d->state.scene : empty;
}
uint64_t document_revision(const Document *d) { return d ? d->revision : 0; }
uint32_t document_count(const Document *d) { return d ? d->state.count : 0; }
bool document_get(const Document *d, ObjectId id, Object *out) {
    uint32_t at{};
    return d && find(d->state, id, &at) && read_at(d->state, at, out);
}
bool document_object_at(const Document *d, uint32_t at, Object *out) {
    return d && read_at(d->state, at, out);
}
bool document_entity(const Document *d, ObjectId id, ecs::EcsEntity *out) {
    return d && entity_for(d->state, id, out);
}
static bool mutable_document(const Document *d) { return d && d->revision != UINT64_MAX; }
static uint32_t history_slot(const Document *d, uint32_t cursor) {
    return static_cast<uint32_t>((uint64_t(d->history_head) + cursor) % d->history_limit);
}
static void record(Document *d, const Change &c) {
    if (!d->history_limit)
        return;
    d->history_count = d->cursor; // discard redo branch after a new successful edit
    if (d->history_count == d->history_limit) {
        d->history_head = (d->history_head + 1) % d->history_limit;
        --d->history_count;
    }
    d->history[history_slot(d, d->history_count++)] = c;
    d->cursor = d->history_count;
}
bool document_add(Document *d, const Object &input, ObjectId *out) {
    Object o{};
    if (!mutable_document(d) || !out || d->next_id == UINT64_MAX || !validated(input, &o))
        return false;
    o.id = d->next_id;
    if (!insert(d->state, o))
        return false;
    ++d->next_id;
    record(d, {Action::Add, {}, o});
    ++d->revision;
    *out = o.id;
    return true;
}
bool document_edit(Document *d, const Object &input) {
    Object before{}, o{};
    if (!mutable_document(d) || !validated(input, &o) || !document_get(d, o.id, &before))
        return false;
    if (before.parent == o.parent && !strcmp(before.name, o.name) && !strcmp(before.mesh, o.mesh) &&
        !memcmp(&before.transform, &o.transform, sizeof(o.transform)))
        return true; // No-op does not alter history or revision.
    if (!edit(d->state, o))
        return false;
    record(d, {Action::Edit, before, o});
    ++d->revision;
    return true;
}
bool document_remove(Document *d, ObjectId id) {
    Object before{};
    if (!mutable_document(d) || !document_get(d, id, &before) || !remove(d->state, id))
        return false;
    record(d, {Action::Remove, before, {}});
    ++d->revision;
    return true;
}
static bool apply(State &s, const Change &c, bool forward) {
    switch (c.action) {
    case Action::Add:
        return forward ? insert(s, c.after) : remove(s, c.after.id);
    case Action::Edit:
        return edit(s, forward ? c.after : c.before);
    case Action::Remove:
        return forward ? remove(s, c.before.id) : insert(s, c.before);
    }
    return false;
}
bool document_undo(Document *d) {
    if (!mutable_document(d) || !d->cursor ||
        !apply(d->state, d->history[history_slot(d, d->cursor - 1)], false))
        return false;
    --d->cursor;
    ++d->revision;
    return true;
}
bool document_redo(Document *d) {
    if (!mutable_document(d) || d->cursor == d->history_count ||
        !apply(d->state, d->history[history_slot(d, d->cursor)], true))
        return false;
    ++d->cursor;
    ++d->revision;
    return true;
}
static bool regular_or_absent(const char *path) {
    struct stat status{};
    if (lstat(path, &status) == 0)
        return S_ISREG(status.st_mode);
    return errno == ENOENT;
}
bool document_save(const Document *d, const char *path) {
    if (!d || !path || !*path || !regular_or_absent(path))
        return false;
    constexpr char suffix[] = ".tmp.XXXXXX";
    const size_t n = strlen(path);
    if (n > SIZE_MAX - sizeof(suffix))
        return false;
    auto *temp = static_cast<char *>(malloc(n + sizeof(suffix)));
    if (!temp)
        return false;
    memcpy(temp, path, n);
    memcpy(temp + n, suffix, sizeof(suffix));
    const int fd = mkstemp(temp);
    bool ok = false;
    if (fd >= 0) {
        FILE *file = fdopen(fd, "wb");
        if (file) {
            ok = write_bytes(file, magic, sizeof(magic)) && write_u32(file, format_version) &&
                 write_u32(file, d->state.count) && write_u64(file, d->next_id);
            for (uint32_t i = 0; ok && i < d->state.count; ++i) {
                Object o{}, canonical{};
                ok = read_at(d->state, i, &o) && validated(o, &canonical) && write_object(file, canonical);
            }
            if (ok)
                ok = fflush(file) == 0 && fsync(fd) == 0;
            const int closed = fclose(file);
            ok = ok && closed == 0;
            if (ok)
                // Recheck before publication. External concurrent replacement
                // between this check and rename is outside the document's owner-thread contract.
                ok = regular_or_absent(path) && rename(temp, path) == 0;
        } else
            close(fd);
        if (!ok)
            unlink(temp);
    }
    free(temp);
    return ok;
}
bool document_load(Document *d, const char *path) {
    if (!mutable_document(d) || !path || !*path)
        return false;
    const int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return false;
    struct stat info{};
    if (fstat(fd, &info) || !S_ISREG(info.st_mode) || info.st_size < 0 ||
        uint64_t(info.st_size) > header_size + uint64_t(d->state.capacity) * max_record_size) {
        close(fd);
        return false;
    }
    FILE *file = fdopen(fd, "rb");
    if (!file) {
        close(fd);
        return false;
    }
    unsigned char signature[sizeof(magic)]{};
    uint32_t version{}, count{};
    ObjectId next{};
    bool ok = read_bytes(file, signature, sizeof(signature)) && !memcmp(signature, magic, sizeof(magic)) &&
              read_u32(file, &version) && version == format_version && read_u32(file, &count) &&
              count <= d->state.capacity && read_u64(file, &next) && next != 0;
    State staging{};
    ObjectId *parents = nullptr;
    if (ok) {
        ok = create_state(staging, d->state.capacity, d->extra_entities, d->extra_components,
                          d->extra_archetypes);
        if (ok && count) {
            parents = static_cast<ObjectId *>(malloc(size_t(count) * sizeof(ObjectId)));
            ok = parents != nullptr;
        }
    }
    ObjectId previous = 0;
    for (uint32_t i = 0; ok && i < count; ++i) {
        Object o{};
        ok = read_object(file, &o) && o.id > previous && o.id < next && o.parent != o.id;
        if (!ok)
            break;
        previous = o.id;
        parents[i] = o.parent;
        o.parent = 0; // forward parent references resolved after population
        ok = insert(staging, o);
    }
    if (ok)
        ok = fgetc(file) == EOF && !ferror(file);
    if (fclose(file) != 0)
        ok = false;
    for (uint32_t i = 0; ok && i < count; ++i) {
        scene::Parent link{};
        ok = resolve_parent(staging, parents[i], &link) &&
             ecs::ecs_set(staging.world, staging.index[i].entity, staging.scene.parent, &link) == ecs::ECS_OK;
    }
    free(parents);
    if (ok)
        ok = scene::hierarchy_update(staging.hierarchy, staging.world, staging.scene) == scene::HIERARCHY_OK;
    if (!ok) {
        release(staging);
        return false;
    }
    release(d->state);
    d->state = staging;
    d->next_id = next;
    d->history_head = d->history_count = d->cursor = 0;
    ++d->revision;
    return true;
}
} // namespace veingine::editor
