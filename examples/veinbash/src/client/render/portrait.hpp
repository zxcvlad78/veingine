#pragma once
#include "client/render/actor_visuals.hpp"
#include "content/portrait_settings.hpp"
#include "veingine/renderer3d/post.hpp"
#include "veingine/renderer3d/system.hpp"
namespace veingine::examples::veinbash {
// Two independently cached color surfaces share one bounded render scratch
// and actual actor entity list. The optional inspection surface allocates
// only on first valid use and never submits while its modal is closed.
struct PortraitSurface {
    graphics::RenderTarget hdr{},display{};
    ecs::EcsEntity entity{},source{};
    uint64_t rendered_ns{},revision{};
    uint32_t refreshed{},submitted{};
    bool ready{};
};
struct ClientPortrait {
    renderer3d::RenderScratch *scratch{};
    renderer3d::RenderItem *items{};ecs::EcsEntity *children{};uint32_t capacity{};
    PortraitSettings settings{};
    PortraitSurface head{},inspection{};
};
bool client_portrait_create(ClientPortrait *, const ClientAssets &,const PortraitSettings &,graphics::RenderError *);
void client_portrait_destroy(ClientPortrait *);
// Call on owner GL thread after world color/post and hierarchy updates, before
// UI. Empty/stale/invisible selection clears cached identity (fallback art).
// Selected actors borrow live body, tool and cargo state; selected buildings
// borrow their actual ECS model. No duplicate entities, asset loads, sim ticks.
// Restore caller framebuffer/viewport and raster state; mesh backend caches
// are shared and may change, so do not interleave with a world batch.
bool client_portrait_draw(ClientPortrait *,const PresentationWorld &,const renderer3d::RenderComponents &,
                          const ActorVisualComponents &,const ClientAssets &,ecs::EcsComponent lod,
                          const renderer3d::LitProgram &,renderer3d::PostPass *,ecs::EcsEntity selected,
                          bool actor_mode,uint64_t now_ns,double visual_seconds,graphics::RenderError *);
// Both local and remote presentation worlds borrow the actual ECS render
// proxy. Identity is the caller's generational selection key; source is
// the current render proxy. Neither contains or executes simulation state.
bool client_portrait_draw_proxy(ClientPortrait *,ecs::EcsWorld *,const renderer3d::RenderComponents &,
                                const ActorVisualComponents &,const ClientAssets &,ecs::EcsComponent lod,
                                const renderer3d::LitProgram &,renderer3d::PostPass *,ecs::EcsEntity identity,
                                ecs::EcsEntity source,bool actor_mode,uint64_t now_ns,double visual_seconds,graphics::RenderError *);
// Opaque display-encoded sRGB texture, flipped Y when drawing in UI:
// ui_image(...,{0,1,1,-1},id,white). Returns zero if current identity mismatch.
uint32_t client_portrait_texture(const ClientPortrait *,ecs::EcsEntity selected);
// The popup pins its real subject and live inventory revision. Empty subject
// invalidates cached inspection immediately without another render or asset load.
bool client_inspection_draw(ClientPortrait *,const PresentationWorld &,const renderer3d::RenderComponents &,
                            const ActorVisualComponents &,const ClientAssets &,ecs::EcsComponent lod,
                            const renderer3d::LitProgram &,renderer3d::PostPass *,const PortraitInspectionSettings &,
                            ecs::EcsEntity selected,uint64_t revision,uint64_t now_ns,double visual_seconds,graphics::RenderError *);
void client_inspection_clear(ClientPortrait *);
uint32_t client_inspection_texture(const ClientPortrait *,ecs::EcsEntity selected,uint64_t revision);
} // namespace veingine::examples::veinbash
