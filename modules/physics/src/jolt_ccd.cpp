#include "jolt_internal.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <float.h>
namespace veingine::physics::jolt_detail {
bool configure_linear_cast(void *opaque,uint32_t slot,bool enabled){
    auto &c=*static_cast<Context *>(opaque);
    if(c.failed||!c.linear_cast_enabled||!valid_slot(c,slot))return false;
    try{
        const auto id=c.slots[slot];
        {
            JPH::BodyLockRead lock(c.system.GetBodyLockInterface(),id);
            if(!lock.Succeeded())return false;
            const auto &body=lock.GetBody();
            if(!body.IsDynamic()||body.IsSensor())return false;
            const auto *shape=body.GetShape();
            const auto type=shape->GetSubType();
            if(type!=JPH::EShapeSubType::Box&&type!=JPH::EShapeSubType::Sphere&&type!=JPH::EShapeSubType::Capsule)return false;
            const double radius=shape->GetInnerRadius();
            const auto &settings=c.system.GetPhysicsSettings();
            const double threshold=radius*settings.mLinearCastThreshold;
            if(enabled&&(!(radius>0)||!(threshold*threshold>=FLT_MIN&&threshold*threshold<FLT_MAX)))return false;
        }
        // Setting motion quality on the actual native BodyID updates Jolt's
        // active CCD bookkeeping, including a not-yet-inserted native body.
        // No flush/recreation, no velocity modification or proxy shape.
        const auto quality=enabled?JPH::EMotionQuality::LinearCast:JPH::EMotionQuality::Discrete;
        auto &b=c.system.GetBodyInterface();b.SetMotionQuality(id,quality);
        return b.GetMotionQuality(id)==quality;
    }catch(...){return false;}
}
} // namespace veingine::physics::jolt_detail
