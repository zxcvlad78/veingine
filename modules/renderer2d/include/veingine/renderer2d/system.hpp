#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/renderer2d/components.hpp"
namespace veingine::renderer2d {
struct RenderScratch;
struct RenderStats {
    uint32_t submitted, culled, unavailable, draw_calls;
    size_t allocated_bytes;
    uint32_t texture_lookups; // actual AssetServer lookups in this pass
};
RenderScratch *render_create(uint32_t max_visible, const assets::AssetServer *,
                             assets::AssetTypeId texture_type);
void render_destroy(RenderScratch *);
RenderStats render_stats(const RenderScratch *);
// Borrow backend and target. Call after scene hierarchy update, on GL owner
// thread; query current world, no second scene ownership or CPU frame alloc.
bool render_draw(RenderScratch *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity camera,
                 SpriteInstanceBatch *, int width, int height, graphics::Viewport, graphics::RenderError *);
} // namespace veingine::renderer2d
