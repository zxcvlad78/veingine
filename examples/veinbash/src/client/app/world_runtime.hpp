#pragma once
#include "client/app/state.hpp"
#include "simulation/world/placement_snap.hpp"

namespace veingine::examples::veinbash::client {
bool create_world(Client &);
bool apply_environment(Client &);
bool place(Client &,unsigned side,float x,float z);
bool place_site(Client &,uint32_t definition,float x,float z);
bool refresh_sites(Client &);
bool refresh_recruits(Client &);
bool refresh_presentation(Client &);
bool refresh_ground(Client &);
PlacementStatus placement_preview(Client &,uint32_t definition,float x,float z,bool initial);
PlacementChoice snap_placement(Client &,uint32_t definition,float x,float z,bool initial);
const char *placement_label(PlacementStatus);
} // namespace veingine::examples::veinbash::client
