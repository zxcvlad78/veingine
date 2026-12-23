#pragma once
#include "client/app/state.hpp"

namespace veingine::examples::veinbash::client {
void choose_building(Client &,ecs::EcsEntity);
bool contains(const Client &,ecs::EcsEntity);
bool selectable(void *,ecs::EcsEntity);
void select_one(Client &,ecs::EcsEntity,bool add);
void select_box(Client &,float x,float y,bool add);
void select_type(Client &,ecs::EcsEntity,bool add);
void choose_deposit(Client &,uint32_t);
ui::UiRect minimap(const Client &);
void pan_to(Client &,float x,float z);
void focus_selection(Client &);
bool group_command(Client &,uint32_t group,bool ctrl,bool shift);
void minimap_world(Client &,ui::UiRect,float x,float y,float *gx,float *gz);
ecs::EcsEntity portrait_subject(const Client &);
} // namespace veingine::examples::veinbash::client
