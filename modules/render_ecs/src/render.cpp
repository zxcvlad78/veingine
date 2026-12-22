#include "internal.hpp"
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace veingine::render_ecs {
ecs::EcsStatus render_register(ecs::EcsWorld *w, const scene::SceneComponents &scene, RenderComponents *out) {
    if (!w || !out)
        return ecs::ECS_INVALID;
    RenderComponents ids{};
    ids.scene = scene;
    const ecs::EcsComponentDesc descs[] = {
        {sizeof(Camera2D), alignof(Camera2D), ecs::ECS_ARCHETYPE},
        {sizeof(Sprite2D), alignof(Sprite2D), ecs::ECS_ARCHETYPE},
        {sizeof(Camera3D), alignof(Camera3D), ecs::ECS_ARCHETYPE},
        {sizeof(MeshRenderer), alignof(MeshRenderer), ecs::ECS_ARCHETYPE},
        {sizeof(DirectionalLight), alignof(DirectionalLight), ecs::ECS_ARCHETYPE},
        {sizeof(Visibility), alignof(Visibility), ecs::ECS_SPARSE}};
    ecs::EcsComponent *slots[]{&ids.camera2d, &ids.sprite, &ids.camera3d,
                               &ids.mesh,     &ids.light,  &ids.visibility};
    const scene::Transform identity{};
    for (unsigned i = 0; i < 6; ++i) {
        auto status = ecs::ecs_register(w, descs[i], slots[i]);
        if (status != ecs::ECS_OK)
            return status;
        if (i < 5) {
            status = ecs::ecs_require(w, *slots[i], scene.local, &identity);
            if (status != ecs::ECS_OK)
                return status;
        }
    }
    *out = ids;
    return ecs::ECS_OK;
}
static bool account(size_t &n, size_t count, size_t bytes) {
    if (count > (SIZE_MAX - n) / bytes)
        return false;
    n += count * bytes;
    return true;
}
RenderScratch *render_create(RenderConfig cfg) {
    if (!cfg.max_sprites && !cfg.max_meshes)
        return nullptr;
    size_t bytes = sizeof(RenderScratch);
    if (!account(bytes, cfg.max_sprites, sizeof(SpriteKey) + 2 * sizeof(renderer2d::SpriteInstance)) ||
        !account(bytes, cfg.max_meshes, sizeof(MeshKey) + 2 * sizeof(renderer3d::Instance3D)))
        return nullptr;
    auto *r = static_cast<RenderScratch *>(calloc(1, sizeof(RenderScratch)));
    if (!r)
        return nullptr;
    r->config = cfg;
    r->stats.allocated_bytes = bytes;
    if (cfg.max_sprites) {
        r->sprites = static_cast<SpriteKey *>(malloc(size_t(cfg.max_sprites) * sizeof(SpriteKey)));
        r->sprite_instances = static_cast<renderer2d::SpriteInstance *>(
            malloc(size_t(cfg.max_sprites) * sizeof(renderer2d::SpriteInstance)));
        r->sprite_sorted = static_cast<renderer2d::SpriteInstance *>(
            malloc(size_t(cfg.max_sprites) * sizeof(renderer2d::SpriteInstance)));
    }
    if (cfg.max_meshes) {
        r->meshes = static_cast<MeshKey *>(malloc(size_t(cfg.max_meshes) * sizeof(MeshKey)));
        r->mesh_instances = static_cast<renderer3d::Instance3D *>(
            malloc(size_t(cfg.max_meshes) * sizeof(renderer3d::Instance3D)));
        r->mesh_sorted = static_cast<renderer3d::Instance3D *>(
            malloc(size_t(cfg.max_meshes) * sizeof(renderer3d::Instance3D)));
    }
    if ((cfg.max_sprites && (!r->sprites || !r->sprite_instances || !r->sprite_sorted)) ||
        (cfg.max_meshes && (!r->meshes || !r->mesh_instances || !r->mesh_sorted))) {
        render_destroy(r);
        return nullptr;
    }
    return r;
}
void render_destroy(RenderScratch *r) {
    if (!r)
        return;
    free(r->sprites);
    free(r->sprite_instances);
    free(r->sprite_sorted);
    free(r->meshes);
    free(r->mesh_instances);
    free(r->mesh_sorted);
    free(r);
}
RenderStats render_stats(const RenderScratch *r) { return r ? r->stats : RenderStats{}; }
namespace detail {
bool visible(const ecs::EcsWorld *w, ecs::EcsEntity entity, const RenderComponents &ids) {
    const auto *v = static_cast<const Visibility *>(ecs::ecs_get_const(w, entity, ids.visibility));
    return !v || v->visible;
}
bool fail(graphics::RenderError *error, const char *reason) {
    if (error)
        snprintf(error->message, sizeof(error->message), "%s", reason);
    return false;
}
} // namespace detail
} // namespace veingine::render_ecs
