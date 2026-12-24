#pragma once
#include "content/content.hpp"
#include "remote_service.hpp"
namespace veingine::examples::veinbash::remote {
enum class HaulState:uint8_t {none,searching,ready,empty,denied};
struct HaulInput {
    const Content *content;uint64_t source,quantity,tick;
    uint32_t resource,remaining;HaulState state;bool outstanding;
};
// Select an actual owned stock building. Ctrl selects the next stocked
// authored resource. Only a sampled server reply makes a resource ready.
bool haul_select(HaulInput &,const Content &,const server::Projection &,uint64_t source,bool cycle);
bool haul_poll(HaulInput &,server::RemoteClient *);
bool haul_poll(HaulInput &,server::RemoteService *);
const char *haul_resource(const HaulInput &);
bool haul_intent(const HaulInput &,const server::Projection &,uint64_t destination,PortableOrderRequest *);
}
