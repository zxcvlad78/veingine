#pragma once
#include "hud.hpp"
#include "order_input.hpp"
namespace veingine::examples::veinbash::remote {
struct CommandInput {
    PlacementInput placement{};HaulInput haul{};ProductionInput production{};
    HudAction mode{HUD_ACTION_COUNT};uint64_t latest_order{};
};
HudAction keyboard_action(const ClientConfig &,SDL_Scancode);
bool issue_actor_order(server::RemoteService *,OrderKind,PortableOrderRequest &,uint64_t *);
bool command_action(CommandInput &,const EconomyContent &,const server::Projection &,server::RemoteService *,uint64_t selection,HudAction,char *,size_t);
bool command_target(CommandInput &,const server::Projection &,server::RemoteService *,uint64_t selection,uint64_t *delivery,const ContextOrderPick &,char *,size_t);
}
