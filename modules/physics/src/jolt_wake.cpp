#include "jolt_internal.hpp"
#include <Jolt/Physics/Body/BodyLock.h>

namespace veingine::physics::jolt_detail {
namespace {
struct Wake final : JPH::CollideShapeBodyCollector {
    Context *context{};
    uint32_t source{};
    bool valid{true};
    void AddHit(const JPH::BodyID &id) override {
        if(id==context->slots[source])return;
        JPH::BodyLockRead lock(context->system.GetBodyLockInterface(),id);
        uint32_t slot{};
        if(!lock.SucceededAndIsInBroadPhase()||!body_slot(*context,lock.GetBody(),&slot)){
            valid=false;ForceEarlyOut();return;
        }
        const auto &body=lock.GetBody();
        if(!body.IsDynamic()||body.IsActive()||body.IsSensor()||!linked_collision(*context,source,slot))return;
        lock.ReleaseLock();
        context->system.GetBodyInterface().ActivateBody(id);
    }
};
}
bool wake_neighbours(Context &c,uint32_t slot){
    // No scan for initial population, uninstalled bodies or ordinary steps.
    if(!c.has_stepped)return true;
    if(!valid_slot(c,slot))return false;
    try{
        JPH::BodyLockRead lock(c.system.GetBodyLockInterface(),c.slots[slot]);
        if(!lock.Succeeded())return false;
        if(!lock.SucceededAndIsInBroadPhase()||lock.GetBody().IsSensor())return true;
        const auto &body=lock.GetBody();
        auto bounds=body.GetWorldSpaceBounds();
        const auto native_layer=body.GetObjectLayer();
        lock.ReleaseLock();
        // Include Jolt's actual speculative contact band: a sleeping support
        // contact can have a small positive separation from its exact AABB.
        bounds.ExpandBy(JPH::Vec3::sReplicate(c.system.GetPhysicsSettings().mSpeculativeContactDistance));
        const JPH::DefaultObjectLayerFilter filter(c.pair_filter,native_layer);
        Wake collector;collector.context=&c;collector.source=slot;
        c.system.GetBroadPhaseQuery().CollideAABox(bounds,collector,{},filter);
        return collector.valid;
    }catch(...){return false;}
}
} // namespace veingine::physics::jolt_detail
