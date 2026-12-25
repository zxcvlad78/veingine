#pragma once
#include "veingine/renderer3d/system.hpp"
#include "simulation/surface/stains.hpp"
namespace veingine::examples::veinbash {
struct ClientAssets;struct MatchRuntime;struct VisualConfig;
struct ClientStainOverlay;
struct StainOverlayStats {uint32_t marks,draws;uint64_t uploads,revision,cell_reads,due_reads;size_t bytes,gpu_bytes;};
bool client_stain_overlay_create(ClientStainOverlay **,ClientAssets &,MatchRuntime &,const VisualConfig &,ecs::EcsWorld *,uint32_t player,graphics::RenderError *);
void client_stain_overlay_destroy(ClientStainOverlay *);
bool client_stain_overlay_visibility(ClientStainOverlay *,uint32_t cell,bool visible);
bool client_stain_overlay_draw(ClientStainOverlay *,const renderer3d::RenderComponents &,ecs::EcsEntity light,
    const renderer3d::LitProgram &,const renderer3d::DirectionalShadow *,const renderer3d::Matrix4 &,const renderer3d::View3D &,graphics::RenderError *);
StainOverlayStats client_stain_overlay_stats(const ClientStainOverlay *);
}
