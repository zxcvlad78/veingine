#include "jolt_internal.hpp"
#include "interior_witness.hpp"
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <math.h>

namespace veingine::physics::jolt_detail {
namespace {
template<class F> bool with_shape(const Collider3D &c,F callback){
    return primitive(c,[&]<class S>(auto... args){
        S native(args...);native.SetEmbedded();
        return callback(native);
    });
}
bool ignored_body(const Context &c,uint32_t slot,JPH::BodyID *id){
    if(slot==UINT32_MAX){*id=JPH::BodyID();return true;}
    if(!valid_slot(c,slot))return false;
    *id=c.slots[slot];return true;
}
bool lookup(const Context &c,JPH::BodyID id,uint32_t *slot){
    const JPH::BodyLockRead lock(c.system.GetBodyLockInterface(),id);
    return lock.SucceededAndIsInBroadPhase()&&body_slot(c,lock.GetBody(),slot);
}
bool primitive_center(const JPH::Shape &s){
    const auto kind=s.GetSubType();
    return kind==JPH::EShapeSubType::Box||kind==JPH::EShapeSubType::Sphere||kind==JPH::EShapeSubType::Capsule;
}
bool center_inside(const JPH::Shape &source,JPH::RMat44Arg pose,const JPH::Body &target){
    if(!primitive_center(*target.GetShape()))return false;
    const auto a=pose.GetTranslation(),b=target.GetCenterOfMassPosition();
    const double x=double(b.GetX())-a.GetX(),y=double(b.GetY())-a.GetY(),z=double(b.GetZ())-a.GetZ();
    const double span=fabs(x)+fabs(y)+fabs(z);
    switch(source.GetSubType()){
    case JPH::EShapeSubType::Sphere:return detail::interior_sphere(x,y,z,static_cast<const JPH::SphereShape &>(source).GetRadius());
    case JPH::EShapeSubType::Box:case JPH::EShapeSubType::Capsule:break;
    default:return false;
    }
    const auto b0=pose.GetAxisX(),b1=pose.GetAxisY(),b2=pose.GetAxisZ();
    const double lx=x*b0.GetX()+y*b0.GetY()+z*b0.GetZ();
    const double ly=x*b1.GetX()+y*b1.GetY()+z*b1.GetZ();
    const double lz=x*b2.GetX()+y*b2.GetY()+z*b2.GetZ();
    if(source.GetSubType()==JPH::EShapeSubType::Box){
        const auto &box=static_cast<const JPH::BoxShape &>(source);
        const auto inner=box.GetHalfExtent()-JPH::Vec3::sReplicate(box.GetConvexRadius());
        return detail::interior_box(lx,ly,lz,span,inner.GetX(),inner.GetY(),inner.GetZ());
    }
    const auto &cap=static_cast<const JPH::CapsuleShape &>(source);
    return detail::interior_capsule(lx,ly,lz,span,cap.GetRadius(),cap.GetHalfHeightOfCylinder());
}
struct Touch final : JPH::CollideShapeCollector {
    JPH::BodyID expected{};
    bool touching{},valid{true};
    void AddHit(const JPH::CollideShapeResult &hit) override {
        if(hit.mBodyID2!=expected||!isfinite(hit.mPenetrationDepth)){valid=false;ForceEarlyOut();}
        else if(hit.mPenetrationDepth>=0){touching=true;ForceEarlyOut();}
    }
};
struct RootVolume final : JPH::CollideShapeBodyCollector {
    const Context *context{};
    const JPH::Shape *source{};
    JPH::RMat44 pose;
    BackendVolumeVisitor visitor{};
    void *user{};
    JPH::BodyID ignored{};
    bool valid{true},stopped{};
    void AddHit(const JPH::BodyID &id) override {
        if(stopped||!valid||id==ignored)return;
        JPH::BodyLockRead lock(context->system.GetBodyLockInterface(),id);
        uint32_t slot{};
        if(!lock.SucceededAndIsInBroadPhase()||!body_slot(*context,lock.GetBody(),&slot)){
            valid=false;ForceEarlyOut();return;
        }
        // A genuine primitive center strictly inside another primitive is
        // sufficient overlap evidence. No EPA/manifold needed for such roots.
        // Ambiguous/boundary cases use Jolt's actual narrowphase, not AABBs.
        const auto &body=lock.GetBody();
        bool touching=center_inside(*source,pose,body);
        if(!touching){
            const auto transformed=body.GetTransformedShape();
            lock.ReleaseLock();
            const auto base=pose.GetTranslation();
            JPH::CollideShapeSettings settings;
            Touch result;result.expected=id;
            transformed.CollideShape(source,JPH::Vec3::sOne(),pose,settings,base,result);
            if(!result.valid){valid=false;ForceEarlyOut();return;}
            touching=result.touching;
        }else lock.ReleaseLock();
        if(touching&&!visitor(user,slot)){stopped=true;ForceEarlyOut();}
    }
};
}
bool raycast(void *opaque,const Ray3D &query,BackendHit3D *out){
    if(!out)return false;
    *out={};
    auto &c=*static_cast<Context *>(opaque);
    if(query.sensors!=SensorRayMode::exclude)return false;
    const JPH::RRayCast ray(position(query.from),vec({query.to.x-query.from.x,query.to.y-query.from.y,query.to.z-query.from.z}));
    JPH::RayCastResult hit;
    const JPH::DefaultObjectLayerFilter filter(c.pair_filter,layer(query.group,query.mask));
    try{
        if(!c.system.GetNarrowPhaseQuery().CastRay(ray,hit,{},filter))return true;
        const JPH::BodyLockRead lock(c.system.GetBodyLockInterface(),hit.mBodyID);
        uint32_t slot{};
        if(!lock.SucceededAndIsInBroadPhase()||!body_slot(c,lock.GetBody(),&slot))return false;
        const auto point=ray.GetPointOnRay(hit.mFraction);
        *out={slot,hit.mFraction,engine_position(point),
            engine_vec(lock.GetBody().GetWorldSpaceSurfaceNormal(hit.mSubShapeID2,point)),true};
        return true;
    }catch(...){return false;}
}
bool sweep(void *opaque,const Sweep3D &query,uint32_t ignored,BackendHit3D *out){
    auto &c=*static_cast<Context *>(opaque);JPH::BodyID id;
    if(!out||query.sensors!=SensorRayMode::exclude||!collider_valid(query.shape)||!ignored_body(c,ignored,&id))return false;
    *out={};if(!query.mask)return true;
    const JPH::DefaultObjectLayerFilter filter(c.pair_filter,layer(query.group,query.mask));
    const JPH::IgnoreSingleBodyFilter ignore(id);
    const auto origin=position(query.from);
    const auto pose=JPH::RMat44::sRotationTranslation(rotation(query.rotation),origin);
    JPH::ShapeCastSettings settings;
    // Include genuine initial intersections, including motion away from a body.
    settings.mBackFaceModeConvex=JPH::EBackFaceMode::CollideWithBackFaces;
    settings.mReturnDeepestPoint=true;
    settings.mUseShrunkenShapeAndConvexRadius=true;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> closest;
    try{
        if(!with_shape(query.shape,[&](const JPH::Shape &native){
            const auto cast=JPH::RShapeCast::sFromWorldTransform(&native,JPH::Vec3::sOne(),pose,
                vec({query.to.x-query.from.x,query.to.y-query.from.y,query.to.z-query.from.z}));
            c.system.GetNarrowPhaseQuery().CastShape(cast,settings,origin,closest,{},filter,ignore);
            return true;
        }))return false;
        if(!closest.HadHit())return true;
        const auto &hit=closest.mHit;uint32_t slot{};
        const auto normal=-hit.mPenetrationAxis;
        const auto length2=normal.LengthSq();
        if(!lookup(c,hit.mBodyID2,&slot)||!isfinite(length2)||!(length2>0))return false;
        *out={slot,hit.mFraction,engine_position(origin+hit.mContactPointOn2),engine_vec(normal/sqrtf(length2)),true};
        return true;
    }catch(...){return false;}
}
bool query_overlap(void *opaque,const OverlapQuery3D &query,uint32_t ignored,BackendVolumeVisitor visitor,void *user){
    auto &c=*static_cast<Context *>(opaque);JPH::BodyID id;
    if(!visitor||query.sensors!=SensorRayMode::exclude||!collider_valid(query.shape)||!ignored_body(c,ignored,&id))return false;
    if(!query.mask)return true;
    const JPH::DefaultObjectLayerFilter filter(c.pair_filter,layer(query.group,query.mask));
    const auto origin=position(query.pose.translation);
    const auto pose=JPH::RMat44::sRotationTranslation(rotation(query.pose.rotation),origin);
    RootVolume collector;collector.context=&c;collector.visitor=visitor;collector.user=user;collector.pose=pose;collector.ignored=id;
    try{
        return with_shape(query.shape,[&](const JPH::Shape &shape){
            collector.source=&shape;
            c.system.GetBroadPhaseQuery().CollideAABox(shape.GetWorldSpaceBounds(pose,JPH::Vec3::sOne()),collector,{},filter);
            return collector.valid;
        });
    }catch(...){return false;}
}
}
