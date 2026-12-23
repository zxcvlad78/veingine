#pragma once
#include "client/app/state.hpp"

namespace veingine::examples::veinbash::client {
void text(Client &,float x,float y,const char *,ui::UiColor,float scale=.8f);
void tile(Client &,ui::UiRect,ui::UiColor fill,ui::UiColor edge);
// Called while the existing authoritative fog traversal has the actual live
// marker inputs; no second ECS/deposit scan in HUD rendering.
bool minimap_observe_deposit(Client &,ecs::EcsEntity,const LogisticsAccess &,FogCell,bool observed);
bool minimap_observe_entity(Client &,ecs::EcsEntity,ecs::EcsEntity owner,const scene::Transform &,bool building,float width,float depth);
bool update_minimap_marks(Client &);
void minimap_viewport(Client &,ui::UiRect,ui::UiColor);
void world_overlay(Client &);
bool hud(Client &);
} // namespace veingine::examples::veinbash::client
