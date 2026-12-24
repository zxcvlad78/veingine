#pragma once
#include "haul_input.hpp"
namespace veingine::examples::veinbash::remote {
struct ContextOrderPick {
    uint64_t own,hostile,deposit;float x,z;bool ground,haul,append;
};
enum class ContextOrderStatus:uint8_t {ready,actor,target,stock,delivery,ground};
// Presentation-only context selection using the current immutable projection.
// One canonical PortableOrderRequest; native Match remains the sole authority.
ContextOrderStatus context_order(const server::Projection &,uint64_t actor,const HaulInput &,uint64_t *delivery,
                                 const ContextOrderPick &,PortableOrderRequest *);
}
