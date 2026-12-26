#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/renderer2d/components.hpp"
namespace veingine::renderer2d {
struct RenderScratch;
struct RenderStats {
    uint32_t submitted, culled, unavailable, draw_calls;
    size_t allocated_bytes;
    uint32_t texture_lookups; // actual AssetServer lookups in this pass
    uint32_t atlas_lookups{}; // actual atlas handle resolution attempts (incl. unavailable)
};
RenderScratch *render_create(uint32_t max_visible, const assets::AssetServer *,
                             assets::AssetTypeId texture_type);
void render_destroy(RenderScratch *);
RenderStats render_stats(const RenderScratch *);
// Borrow backend and target. Call after scene hierarchy update, on GL owner
// thread; query current world, no second scene ownership or CPU frame alloc.
// Optional atlas player ECS column and registered atlas asset type. If present,
// per-player UV overrides are sampled from AssetServer; unavailable players
// are omitted without modifying the authored Sprite2D or its texture.
struct AtlasBinding { ecs::EcsComponent player; assets::AssetTypeId type; };
bool render_draw(RenderScratch *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity camera,
                 SpriteInstanceBatch *, int width, int height, graphics::Viewport, graphics::RenderError *, const AtlasBinding *atlas=nullptr);
} // namespace veingine::renderer2d
