#pragma once
#include "remote_assets.hpp"
#include "remote_service.hpp"
namespace veingine::examples::veinbash::remote {
enum class PlacementMode:uint8_t {none,headquarters,site};
struct PlacementInput {
    const Content *content;const EconomyContent *economy;const StartSite *start;
    uint32_t plan;PlacementMode mode;uint64_t sequence;server::RemoteOrderState reported;
};
bool placement_bind(PlacementInput *,const ClientAssets &,const char *player);
bool placement_begin(PlacementInput &,PlacementMode);
const char *placement_prefab(const PlacementInput &);
bool placement_queue(PlacementInput &,server::RemoteService *,float x,float z);
const server::ProjectedEntity *placement_headquarters(const PlacementInput &,const server::Projection &);
bool placement_pending(const PlacementInput &);
const char *placement_poll(PlacementInput &,const server::RemoteService *);
}
