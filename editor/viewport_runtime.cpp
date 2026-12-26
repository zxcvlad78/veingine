#include "viewport_internal.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/level/asset_reference.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <string.h>
#include <stdlib.h>

namespace veingine::editor {
using namespace viewport_detail;
namespace {
constexpr uint32_t pump_budget = 4;
static void release_binding(Viewport *v, Binding &b) {
    if (b.asset.generation)
        assets::asset_release_typed(v->assets,b.asset,v->mesh_type);
    b.asset = {};
}
static void release_all(Viewport *v) {
    for (uint32_t i = 0; i < v->count; ++i)
        release_binding(v, v->bindings[i]);
    v->count = 0;
}
} // namespace

bool viewport_unbind(Viewport *v) {
    if (!v) return false;
    // The Document object itself remains live while attached. Its current
    // world-generation token distinguishes even recycled world addresses.
    if (v->document && v->world_generation == veingine::level::document_world_generation(v->document)) {
        auto *world = veingine::level::document_world(v->document);
        // A locked world cannot safely detach. Probe the owner-thread barrier
        // before any removal, then release it for the structural operations.
        if (!ecs::ecs_lock_structure(world)) return false;
        ecs::ecs_unlock_structure(world);
        v->synced = v->pick_valid = false;
        for (uint32_t i = 0; i < v->count; ++i) {
            const auto e = v->bindings[i].entity;
            if (ecs::ecs_alive(world,e) && ecs::ecs_has(world,e,v->ids.mesh) &&
                ecs::ecs_remove(world,e,v->ids.mesh) != ecs::ECS_OK) return false;
        }
        if (ecs::ecs_alive(world,v->camera) && ecs::ecs_despawn(world,v->camera) != ecs::ECS_OK) return false;
        if (ecs::ecs_alive(world,v->light) && ecs::ecs_despawn(world,v->light) != ecs::ECS_OK) return false;
    }
    release_all(v);
    v->reload_head=v->reload_count=v->reload_submit_failed=0;
    if (v->runtime && v->runtime->attached == v) v->runtime->attached = nullptr;
    v->runtime = nullptr;
    v->document = nullptr;
    v->world = nullptr;
    v->world_generation = 0;
    v->ids = {};
    v->camera = v->light = {};
    v->synced = v->pick_valid = false;
    v->drag = {};
    v->marker_count = v->bounds_count = 0;
    v->stats = {};
    return true;
}
bool viewport_bind(Viewport *v, veingine::level::Document *doc, ViewportRuntime *runtime, graphics::RenderError *error) {
    if (!v || !doc || !runtime || veingine::level::document_count(doc) > v->max)
        return fail(error, "invalid viewport document");
    auto *world = veingine::level::document_world(doc);
    const auto generation = veingine::level::document_world_generation(doc);
    if (!world || !generation)
        return fail(error, "document has no ECS world");
    if (runtime->attached && runtime->attached != v)
        return fail(error, "document already has an attached viewport");
    if (v->document == doc && v->world_generation == generation) {
        if (v->runtime != runtime) return fail(error,"document runtime companion mismatch");
        if (ecs::ecs_alive(world,v->camera) && ecs::ecs_alive(world,v->light)) return true;
        // A runtime entity was removed by the caller: detach remnants, then
        // recreate with the same registered bundle, never register again.
        if (!viewport_unbind(v)) return fail(error,"detach damaged editor runtime failed");
    }
    if (runtime->world_generation != generation) {
        // The previous world was replaced; no pointer from that world is used.
        if (runtime->attached == v && !viewport_unbind(v)) return fail(error,"detach replaced world failed");
        *runtime = {};
        runtime->world_generation = generation;
    }
    const auto capacity = ecs::ecs_config(world);
    const auto stats = ecs::ecs_stats(world);
    if (capacity.max_entities - stats.entities < 2)
        return fail(error, "document has insufficient runtime entity capacity");
    if (!runtime->registered) {
        if (capacity.max_components - stats.components < renderer3d::runtime_component_count ||
            capacity.max_archetypes - stats.archetypes < 2)
            return fail(error,"document has insufficient runtime renderer capacity");
        if (renderer3d::render_register(world, veingine::level::document_scene(doc), &runtime->ids) != ecs::ECS_OK)
            return fail(error, "document runtime renderer registration failed");
        // Even a later OOM/spawn failure retains the reusable registration;
        // retry uses exactly these IDs, not another irreversible bundle.
        runtime->registered = true;
    }
    const auto ids = runtime->ids;
    ecs::EcsEntity camera{}, light_entity{};
    const renderer3d::DirectionalLight light{{.75f, .75f, .75f}, {.25f, .25f, .25f}};
    scene::Transform transform{};
    transform.rotation = orbit_rotation(-.55f, .75f);
    if (ecs::ecs_reserve(world,{&ids.camera,1},1)!=ecs::ECS_OK ||
        ecs::ecs_reserve(world,{&ids.light,1},1)!=ecs::ECS_OK ||
        ecs::ecs_spawn(world, {&ids.camera, 1}, &camera) != ecs::ECS_OK ||
        ecs::ecs_spawn(world, {&ids.light, 1}, &light_entity) != ecs::ECS_OK ||
        ecs::ecs_set(world, light_entity, ids.light, &light) != ecs::ECS_OK ||
        !set_root_transform(world, ids.scene, light_entity, transform) ||
        !viewport_unbind(v)) {
        if (ecs::ecs_alive(world, light_entity)) ecs::ecs_despawn(world, light_entity);
        if (ecs::ecs_alive(world, camera)) ecs::ecs_despawn(world, camera);
        return fail(error, "document runtime camera/light initialization failed");
    }
    v->world = world;
    v->document = doc;
    v->runtime = runtime;
    v->world_generation = generation;
    runtime->attached = v;
    v->ids = ids;
    v->camera = camera;
    v->light = light_entity;
    v->camera_dirty = v->markers_dirty = v->gizmo_dirty = true;
    return true;
}

static bool apply_binding(Viewport *v, Binding &b, graphics::RenderError *error) {
    const auto *g = static_cast<const scene::GlobalTransform *>(
        ecs::ecs_get_const(v->world, b.entity, v->ids.scene.global));
    b.transform_valid = g && scene::matrix_invertible(g->matrix);
    // Singular authored transforms are valid scene data, but cannot supply a
    // normal matrix. Retain the origin and resource lease, not a broken draw.
    if (!b.path[0] || !b.transform_valid) {
        if (ecs::ecs_has(v->world, b.entity, v->ids.mesh) &&
            ecs::ecs_remove(v->world, b.entity, v->ids.mesh) != ecs::ECS_OK)
            return fail(error, "remove editor mesh component failed");
        return true;
    }
    if (!b.asset.generation && (b.request == assets::ASSET_BUSY || b.request == assets::ASSET_LIMIT)) {
        schema::AssetReferenceLease lease{};
        const auto result=level::document_asset_reference_request(v->document,b.id,
            level::document_mesh_asset_field(),v->asset_kinds,0,&lease,v->mesh_type);
        b.request=result.asset.status;
        if(result.status==schema::AssetReferenceStatus::ok)b.asset=lease.handle;
        // The binding's native type is constant for this viewport. Its one
        // owned reference is released through the exact-type AssetServer API.
    }
    // Pending/failed mesh is not a fabricated replacement; the ECS renderer
    // skips unavailable handles and the viewport still displays its origin marker.
    renderer3d::MeshRenderer mesh{};
    mesh.mesh = b.asset;
    const auto status = ecs::ecs_has(v->world, b.entity, v->ids.mesh)
                            ? ecs::ecs_set(v->world, b.entity, v->ids.mesh, &mesh)
                            : ecs::ecs_add(v->world, b.entity, v->ids.mesh, &mesh);
    return status == ecs::ECS_OK || fail(error, "update editor mesh component failed");
}
static bool sync_document(Viewport *v, veingine::level::Document *doc, graphics::RenderError *error) {
    const uint32_t count = veingine::level::document_count(doc);
    if (count > v->max)
        return fail(error, "viewport object capacity exceeded");
    // Validate the full new snapshot before changing any asset references.
    for (uint32_t i = 0; i < count; ++i) {
        veingine::level::Object object{};
        Binding b{};
        if (!veingine::level::document_object_at(doc, i, &object) || !object.id ||
            (i && object.id <= v->next[i - 1].id) ||
            !veingine::level::document_entity(doc, object.id, &b.entity) ||
            !memchr(object.mesh, 0, sizeof(object.mesh)))
            return fail(error, "invalid document object enumeration");
        b.id = object.id;
        memcpy(b.path, object.mesh, sizeof(b.path));
        b.request = assets::ASSET_BUSY;
        v->next[i] = b;
    }
    // veingine::level::Document enumeration is ordered by stable ID. A linear merge preserves
    // leases on unchanged paths and releases removed/changed paths exactly once.
    uint32_t old = 0;
    for (uint32_t i = 0; i < count; ++i) {
        auto &b = v->next[i];
        while (old < v->count && v->bindings[old].id < b.id)
            release_binding(v, v->bindings[old++]);
        if (old < v->count && v->bindings[old].id == b.id) {
            auto &previous = v->bindings[old++];
            if (!strcmp(previous.path, b.path)) {
                b.asset = previous.asset;
                b.request = previous.request;
                previous.asset = {};
            } else
                release_binding(v, previous);
        }
    }
    while (old < v->count)
        release_binding(v, v->bindings[old++]);
    auto *temp = v->bindings;
    v->bindings = v->next;
    v->next = temp;
    v->count = count;
    // Publish only our runtime mesh components; authored Transform/metadata stay
    // under veingine::level::Document control. Structural changes happen once per edit revision.
    for (uint32_t i = 0; i < count; ++i)
        if (!apply_binding(v, v->bindings[i], error))
            return false;
    v->revision = veingine::level::document_revision(doc);
    v->synced = true;
    v->markers_dirty = v->gizmo_dirty = true;
    return true;
}
static int handle_order(const void *p,const void *q){
    const auto &a=*static_cast<const assets::AssetHandle *>(p),&b=*static_cast<const assets::AssetHandle *>(q);
    if(a.slot!=b.slot)return a.slot<b.slot?-1:1;
    return a.generation<b.generation?-1:a.generation>b.generation?1:0;
}
bool viewport_reload_assets(Viewport *v){
    if(!v||!v->document||v->world_generation!=level::document_world_generation(v->document))return false;
    v->reload_head=v->reload_count=v->reload_submit_failed=0;
    // All handles belong to this viewport's AssetServer. Capture unique
    // generations, not borrowed payloads or additional ownership. A later
    // edit may retire one of them before dispatch; stale handles are skipped.
    for(uint32_t i=0;i<v->count;++i){
        auto &b=v->bindings[i];
        if(b.asset.generation)v->reloads[v->reload_count++]=b.asset;
        else if(b.path[0]){b.request=assets::ASSET_BUSY;v->synced=false;}
    }
    qsort(v->reloads,v->reload_count,sizeof(*v->reloads),handle_order);
    uint32_t count=0;
    for(uint32_t i=0;i<v->reload_count;++i)
        if(!count||handle_order(&v->reloads[count-1],&v->reloads[i]))v->reloads[count++]=v->reloads[i];
    v->reload_count=count;
    v->stats.reloading=count;
    v->stats.reload_failed=0;
    return true;
}
static bool dispatch_reloads(Viewport *v){
    bool changed=false;
    // A previous initial load/reload may still be pending. Preserve the
    // explicit fresh-read request until that operation completes. Queue-full
    // retries happen only while work can free capacity; an exhausted revision
    // or other terminal refusal is reported, not retried forever.
    for(uint32_t n=0;n<pump_budget&&v->reload_head<v->reload_count;++n){
        const auto h=v->reloads[v->reload_head];assets::AssetInfo info{};
        const auto status=assets::asset_info(v->assets,h,&info);
        if(status==assets::ASSET_OK){
            if(info.pending)break;
            const auto result=assets::asset_reload(v->assets,h);
            if(result==assets::ASSET_BUSY||(result==assets::ASSET_LIMIT&&assets::asset_stats(v->assets).pending))break;
            if(result!=assets::ASSET_OK)++v->reload_submit_failed;
        }else if(status!=assets::ASSET_STALE)++v->reload_submit_failed;
        ++v->reload_head;changed=true;
    }
    return changed;
}
static void update_stats(Viewport *v) {
    v->stats.meshes = v->stats.loading = v->stats.failed = 0;
    v->stats.reloading=v->reload_count-v->reload_head;
    v->stats.reload_failed=v->reload_submit_failed;
    const bool jobs_pending = assets::asset_stats(v->assets).pending != 0;
    for (uint32_t i = 0; i < v->count; ++i) {
        const auto &b = v->bindings[i];
        if (!b.path[0])
            continue;
        if (!b.transform_valid) {
            ++v->stats.failed;
            continue;
        }
        assets::AssetInfo info{};
        if (b.asset.generation && assets::asset_info(v->assets, b.asset, &info) == assets::ASSET_OK) {
            if (info.state == assets::ASSET_READY){
                ++v->stats.meshes;
                if(info.pending)++v->stats.reloading;
                else if(info.error.status!=assets::ASSET_OK)++v->stats.reload_failed;
            }
            else if (info.pending)
                ++v->stats.loading;
            else
                ++v->stats.failed;
        } else if (jobs_pending && (b.request == assets::ASSET_BUSY || b.request == assets::ASSET_LIMIT))
            ++v->stats.loading;
        else
            ++v->stats.failed;
    }
}
bool viewport_detail::refresh_scene(Viewport *v,level::Document *doc,graphics::RenderError *error){
    const bool pumped = assets::asset_pump(v->assets, pump_budget)!=0 || v->asset_pumped_elsewhere;
    v->asset_pumped_elsewhere=false;
    bool changed=false;
    if (!v->synced || v->revision != veingine::level::document_revision(doc)) {
        if (!sync_document(v, doc, error))
            return false;
        changed=true;
    } else if (pumped) {
        v->markers_dirty = v->gizmo_dirty = true; // newly ready geometry changes bounds
        // A bounded queue may have been full during an edit. Retry only after
        // completions free capacity; never restart failed disk/format requests each frame.
        for (uint32_t i = 0; i < v->count; ++i) {
            auto &b = v->bindings[i];
            if (b.path[0] && b.transform_valid && !b.asset.generation &&
                (b.request == assets::ASSET_BUSY || b.request == assets::ASSET_LIMIT) &&
                !apply_binding(v, b, error))
                return false;
        }
        changed=true;
    }
    changed=dispatch_reloads(v)||changed;
    if(changed)update_stats(v);
    return true;
}
bool viewport_asset_kind_supported(const Viewport *v,const char *kind){
    return v&&assets::asset_kind_catalog_find(v->asset_kinds,kind).index!=0;
}
schema::AssetReferenceResult viewport_asset_request(Viewport *v,const schema::Property &field,
    const char *path,schema::AssetReferenceLease *out){
    return schema::asset_reference_request(v?v->asset_kinds:nullptr,field,path,0,out);
}
schema::AssetReferenceResult viewport_asset_poll(Viewport *v,const schema::Property &field,
    const char *path,const schema::AssetReferenceLease &lease){
    using Status=schema::AssetReferenceStatus;
    auto result=schema::asset_reference_ready(v?v->asset_kinds:nullptr,field,path,0,lease);
    if(v&&result.status==Status::waiting){
        // Bounded owner-thread finalize; normal draw also pumps this server.
        if(assets::asset_pump(v->assets,1))v->asset_pumped_elsewhere=true;
        result=schema::asset_reference_ready(v->asset_kinds,field,path,0,lease);
    }
    return result;
}
void viewport_asset_release(Viewport *v,schema::AssetReferenceLease *lease){
    if(v)schema::asset_reference_release(v->asset_kinds,lease);
}

} // namespace veingine::editor
