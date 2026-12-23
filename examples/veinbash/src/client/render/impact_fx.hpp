#pragma once
#include "simulation/world/world.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/renderer3d/particle.hpp"

namespace veingine::examples::veinbash {
struct MatchRuntime;
struct ClientImpactFx;
// Visibility callbacks must not mutate/pump the AssetServer inside tick or draw.
using ImpactVisible=bool (*)(void *,float,float);
struct ImpactFxStats {uint64_t events{},emitted{},dropped{};uint32_t live{},submitted{};};
// AssetServer startup only, with graphics context current. Output owns any
// partially initialized particle scratch and its asset leases; destroy output
// before destroying the server, with the original graphics context current.
bool client_impact_fx_load(ClientImpactFx **,assets::AssetServer *,assets::AssetTypeId srgb_type,
                           const char *config,graphics::RenderError *);
bool client_impact_fx_attach(ClientImpactFx *,const World *,const Logistics *);
// Consume only current committed extraction records, once per logistics tick.
bool client_impact_fx_tick(ClientImpactFx *,uint64_t dt_ns,ImpactVisible=nullptr,void *context=nullptr,const MatchRuntime *match=nullptr);
// Draw culls both source and current particle location through current fog.
bool client_impact_fx_draw(ClientImpactFx *,const renderer3d::Matrix4 &,const renderer3d::View3D &,
                           const float lighting[3],graphics::RenderError *,
                           ImpactVisible=nullptr,void *context=nullptr);
ImpactFxStats client_impact_fx_stats(const ClientImpactFx *);
bool client_impact_fx_resource_defined(ClientImpactFx *,uint32_t resource);
void client_impact_fx_destroy(ClientImpactFx *);
} // namespace veingine::examples::veinbash
