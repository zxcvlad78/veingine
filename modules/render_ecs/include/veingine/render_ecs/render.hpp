#pragma once
#include "veingine/render_ecs/components.hpp"
namespace veingine::render_ecs {
struct RenderScratch;
struct RenderConfig {
    uint32_t max_sprites, max_meshes;
};
struct RenderStats {
    uint32_t submitted, culled, draw_calls;
    size_t allocated_bytes;
};
RenderScratch *render_create(RenderConfig);
void render_destroy(RenderScratch *);
RenderStats render_stats(const RenderScratch *);
// Borrow backend and target. Call after scene hierarchy update, on GL owner
// thread; query current world, no second scene ownership or CPU frame alloc.
bool render_2d(RenderScratch *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity camera,
               renderer2d::SpriteInstanceBatch *, int width, int height, graphics::Viewport,
               graphics::RenderError *);
bool render_3d(RenderScratch *, ecs::EcsWorld *, const RenderComponents &, ecs::EcsEntity camera,
               ecs::EcsEntity light, const renderer3d::LitProgram &, const renderer3d::DirectionalShadow *,
               graphics::RenderError *);
} // namespace veingine::render_ecs
