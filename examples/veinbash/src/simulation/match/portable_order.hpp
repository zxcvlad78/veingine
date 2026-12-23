#pragma once
#include "simulation/match/match.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
// One fixed scalar portable request for a single actor. Owner is deliberately
// absent: a trusted local/peer-authority context supplies it. No local entity
// or resource indices travel over the canonical schema field codec.
struct PortableOrderRequest {
    char key[64];
    uint64_t actor,source,target,quantity;
    char resource[128];
    float x,z;
    bool append;
};
extern const schema::Schema portable_order_schema;
enum PortableOrderStatus : uint8_t { PORTABLE_SUBMITTED,PORTABLE_DISABLED,PORTABLE_INVALID,PORTABLE_UNKNOWN_ID };
struct PortableOrderResult {PortableOrderStatus status;OrderResult order;};
PortableOrderResult match_issue_portable(MatchRuntime *,ecs::EcsEntity trusted_owner,const PortableOrderRequest &);
// Canonical field bytes and schema compatibility signature, not a bespoke
// wire codec. Future typed RPC validates this same schema before native call.
PortableOrderResult match_issue_portable_wire(MatchRuntime *,ecs::EcsEntity trusted_owner,uint64_t signature,const void *wire,size_t size);
} // namespace veingine::examples::veinbash
