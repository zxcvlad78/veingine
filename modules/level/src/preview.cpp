#include "veingine/level/preview.hpp"
#include "document_detail.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdlib.h>
#include <string.h>

namespace veingine::level {
namespace {
constexpr uint32_t none = UINT32_MAX;
struct Link {
    ObjectId id, parent;
    ecs::EcsEntity entity;
    uint32_t first_child, next_sibling;
};
struct Entry {
    ecs::EcsEntity entity;
    uint32_t parent, link;
    scene::Matrix4 local;
    scene::GlobalTransform original, candidate;
    bool invertible;
};
} // namespace
struct Preview {
    Link *links;
    Entry *entries;
    uint32_t max, count;
    Document *doc;
    ecs::EcsWorld *world;
    ecs::EcsComponent global;
    uint64_t revision, identity;
    scene::Matrix4 parent;
    bool busy;
};

Preview *preview_create(uint32_t max_objects) {
    if (!max_objects || max_objects == none || size_t(max_objects) > SIZE_MAX / sizeof(Link) ||
        size_t(max_objects) > SIZE_MAX / sizeof(Entry))
        return nullptr;
    auto *p = static_cast<Preview *>(calloc(1, sizeof(Preview)));
    if (!p)
        return nullptr;
    p->max = max_objects;
    p->links = static_cast<Link *>(malloc(size_t(max_objects) * sizeof(Link)));
    p->entries = static_cast<Entry *>(malloc(size_t(max_objects) * sizeof(Entry)));
    if (!p->links || !p->entries) {
        preview_destroy(p);
        return nullptr;
    }
    return p;
}
void preview_destroy(Preview *p) {
    if (!p || p->busy)
        return;
    free(p->links);
    free(p->entries);
    free(p);
}
static uint32_t link_index(const Preview *p, uint32_t count, ObjectId id) {
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (p->links[mid].id < id)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < count && p->links[lo].id == id ? lo : none;
}
bool preview_begin(Preview *p, Document *doc, ObjectId selected) {
    if (!p || p->busy)
        return false;
    p->count = 0;
    p->doc = nullptr;
    if (!doc || doc->preview_active || !selected || document_count(doc) > p->max)
        return false;
    auto *world = document_world(doc);
    if (!world)
        return false;
    const auto &ids = document_scene(doc);
    const uint32_t object_count = document_count(doc);
    for (uint32_t i = 0; i < object_count; ++i) {
        Object object{};
        ecs::EcsEntity entity{};
        if (!document_object_at(doc, i, &object) || !object.id || (i && p->links[i - 1].id >= object.id) ||
            !document_entity(doc, object.id, &entity))
            return false;
        p->links[i] = {object.id, object.parent, entity, none, none};
    }
    const uint32_t root = link_index(p, object_count, selected);
    if (root == none)
        return false;
    for (uint32_t i = 0; i < object_count; ++i) {
        if (!p->links[i].parent)
            continue;
        const uint32_t parent = link_index(p, object_count, p->links[i].parent);
        if (parent == none)
            return false;
        p->links[i].next_sibling = p->links[parent].first_child;
        p->links[parent].first_child = i;
    }
    scene::Matrix4 parent{};
    if (p->links[root].parent) {
        const auto parent_index = link_index(p, object_count, p->links[root].parent);
        const auto *global = static_cast<const scene::GlobalTransform *>(
            ecs::ecs_get_const(world, p->links[parent_index].entity, ids.global));
        if (!global || !scene::matrix_affine(global->matrix))
            return false;
        parent = global->matrix;
    } else if (!scene::transform_matrix(scene::Transform{}, &parent))
        return false;
    uint32_t count = 1;
    p->entries[0] = {};
    p->entries[0].entity = p->links[root].entity;
    p->entries[0].parent = none;
    p->entries[0].link = root;
    for (uint32_t i = 0; i < count; ++i) {
        auto &entry = p->entries[i];
        const auto *local =
            static_cast<const scene::Transform *>(ecs::ecs_get_const(world, entry.entity, ids.local));
        const auto *global =
            static_cast<const scene::GlobalTransform *>(ecs::ecs_get_const(world, entry.entity, ids.global));
        if (!local || !global || !scene::transform_matrix(*local, &entry.local) ||
            !scene::matrix_affine(global->matrix))
            return false;
        entry.original = *global;
        entry.invertible = scene::matrix_invertible(global->matrix);
        for (uint32_t child = p->links[entry.link].first_child; child != none;
             child = p->links[child].next_sibling) {
            if (count >= object_count)
                return false; // Document hierarchy is validated acyclic.
            auto &next = p->entries[count++];
            next = {};
            next.entity = p->links[child].entity;
            next.parent = i;
            next.link = child;
        }
    }
    p->doc = doc;
    p->world = world;
    p->global = ids.global;
    p->revision = document_revision(doc);
    p->identity = doc->identity;
    p->parent = parent;
    p->count = count;
    return true;
}
static bool restore(Preview *p, Document *doc, uint32_t count) {
    if (doc->identity != p->identity || document_world(doc) != p->world ||
        document_revision(doc) != p->revision)
        return false; // Contract violation: do not overwrite newly authored state.
    bool ok = true;
    for (uint32_t i = 0; i < count; ++i) {
        const auto &entry = p->entries[i];
        auto *global = static_cast<scene::GlobalTransform *>(ecs::ecs_get(p->world, entry.entity, p->global));
        if (global)
            *global = entry.original;
        else
            ok = false;
    }
    return ok;
}
PreviewResult preview_apply(Preview *p, Document *doc, const scene::Transform &proposed,
                            PreviewVisitor visitor, void *user) {
    if (!p || p->busy || !doc || doc->preview_active || !visitor || p->doc != doc || !p->count ||
        p->identity != doc->identity || p->world != document_world(doc) ||
        p->revision != document_revision(doc))
        return PreviewResult::unavailable;
    scene::Matrix4 root_local{};
    if (!scene::transform_matrix(proposed, &root_local))
        return PreviewResult::unavailable;
    // Complete validation before publishing any derived data.
    for (uint32_t i = 0; i < p->count; ++i) {
        auto &entry = p->entries[i];
        const auto *current = static_cast<const scene::GlobalTransform *>(
            ecs::ecs_get_const(p->world, entry.entity, p->global));
        const auto &parent = i ? p->entries[entry.parent].candidate.matrix : p->parent;
        if (!current || memcmp(current, &entry.original, sizeof(*current)) ||
            !scene::matrix_compose(parent, i ? entry.local : root_local, &entry.candidate.matrix) ||
            !scene::matrix_affine(entry.candidate.matrix) ||
            (entry.invertible && !scene::matrix_invertible(entry.candidate.matrix)))
            return PreviewResult::unavailable;
    }
    // Prevent any document mutation/replacement and any normal structural ECS
    // API from invalidating the snapshot while derived globals are published.
    if (!ecs::ecs_lock_structure(p->world))
        return PreviewResult::unavailable;
    p->busy = doc->preview_active = true;
    for (uint32_t i = 0; i < p->count; ++i) {
        const auto &entry = p->entries[i];
        auto *global = static_cast<scene::GlobalTransform *>(ecs::ecs_get(p->world, entry.entity, p->global));
        if (!global) {
            const bool restored = restore(p, doc, i);
            p->busy = doc->preview_active = false;
            ecs::ecs_unlock_structure(p->world);
            return restored ? PreviewResult::unavailable : PreviewResult::restoration_failed;
        }
        *global = entry.candidate;
    }
    const bool visited = visitor(user);
    const bool restored = restore(p, doc, p->count);
    p->busy = doc->preview_active = false;
    ecs::ecs_unlock_structure(p->world);
    if (!restored)
        return PreviewResult::restoration_failed;
    return visited ? PreviewResult::completed : PreviewResult::visitor_failed;
}
} // namespace veingine::level
