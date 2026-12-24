#pragma once
#include "veingine/ecs/types.hpp"
namespace veingine::examples::veinbash {
// Each native checkpoint owner declares its actual runtime component IDs.
// The enclosing cold composition capture rejects unknown attached state.
struct CheckpointComponents {uint8_t *present;uint32_t count;};
inline bool checkpoint_claim(CheckpointComponents m,ecs::EcsComponent id){
    if(!m.present||id>=m.count)return false;
    m.present[id]=1;return true;
}
}
