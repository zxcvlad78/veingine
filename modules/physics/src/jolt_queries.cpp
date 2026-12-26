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
struct SensorFilter final : JPH::BodyFilter {
    SensorRayMode mode{};
    JPH::BodyID ignored{};
    bool ShouldCollide(const JPH::BodyID &id) const override {return id!=ignored;}
    bool ShouldCollideLocked(const JPH::Body &body) const override {
        return sensor_ray_matches(mode,body.IsSensor());
    }
};
struct RootVolume final : JPH::CollideShapeBodyCollector {
    const Context *context{};
    const JPH::Shape *source{};
    JPH::RMat44 pose;
    BackendVolumeVisitor visitor{};
    void *user{};
    const SensorFilter *filter{};
    uint32_t sensor_source{UINT32_MAX};
    bool source_dynamic{},valid{true},stopped{};
    void AddHit(const JPH::BodyID &id) override {
        if(stopped||!valid||!filter->ShouldCollide(id))return;
        JPH::BodyLockRead lock(context->system.GetBodyLockInterface(),id);
        uint32_t slot{};
        if(!lock.SucceededAndIsInBroadPhase()||!body_slot(*context,lock.GetBody(),&slot)){
            valid=false;ForceEarlyOut();return;
        }
        // A genuine primitive center strictly inside another primitive is
        // sufficient overlap evidence. No EPA/manifold needed for such roots.
        // Ambiguous/boundary cases use Jolt's actual narrowphase, not AABBs.
        const auto &body=lock.GetBody();
        if(!filter->ShouldCollideLocked(body))return;
        // Match the existing 3D pair policy: at least one dynamic body
        // and one sensor. Emit a sensor/sensor root pair only once.
        if(sensor_source!=UINT32_MAX&&
           ((!source_dynamic&&!body.IsDynamic())||(body.IsSensor()&&slot<sensor_source)||!linked_collision(*context,sensor_source,slot)))return;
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
    if(!sensor_ray_valid(query.sensors)||!flush_bodies(c))return false;
    SensorFilter sensor_filter;sensor_filter.mode=query.sensors;
    const JPH::RRayCast ray(position(query.from),vec({query.to.x-query.from.x,query.to.y-query.from.y,query.to.z-query.from.z}));
    JPH::RayCastResult hit;
    const JPH::DefaultObjectLayerFilter filter(c.pair_filter,layer(query.group,query.mask));
    try{
        if(c.front_face_triangles){
            JPH::RayCastSettings settings;
            JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> closest;
            c.system.GetNarrowPhaseQuery().CastRay(ray,settings,closest,{},filter,sensor_filter);
            if(!closest.HadHit())return true;
            hit=closest.mHit;
        }else if(!c.system.GetNarrowPhaseQuery().CastRay(ray,hit,{},filter,sensor_filter))return true;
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
    if(c.failed||!out||!sensor_ray_valid(query.sensors)||!collider_valid(query.shape)||!ignored_body(c,ignored,&id))return false;
    *out={};if(!query.mask)return true;
    if(!flush_bodies(c))return false;
    const JPH::DefaultObjectLayerFilter filter(c.pair_filter,layer(query.group,query.mask));
    SensorFilter ignore;ignore.mode=query.sensors;ignore.ignored=id;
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
    if(c.failed||!visitor||!sensor_ray_valid(query.sensors)||!collider_valid(query.shape)||!ignored_body(c,ignored,&id))return false;
    if(!query.mask)return true;
    if(!flush_bodies(c))return false;
    const JPH::DefaultObjectLayerFilter filter(c.pair_filter,layer(query.group,query.mask));
    const auto origin=position(query.pose.translation);
    const auto pose=JPH::RMat44::sRotationTranslation(rotation(query.pose.rotation),origin);
    SensorFilter sensor_filter;sensor_filter.mode=query.sensors;sensor_filter.ignored=id;
    RootVolume collector;collector.context=&c;collector.visitor=visitor;collector.user=user;collector.pose=pose;collector.filter=&sensor_filter;
    try{
        return with_shape(query.shape,[&](const JPH::Shape &shape){
            collector.source=&shape;
            c.system.GetBroadPhaseQuery().CollideAABox(shape.GetWorldSpaceBounds(pose,JPH::Vec3::sOne()),collector,{},filter);
            return collector.valid;
        });
    }catch(...){return false;}
}
namespace {
struct PairVisit {BackendOverlapVisitor visitor{};void *user{};uint32_t source{};};
bool emit_pair(void *opaque,uint32_t slot){
    auto &v=*static_cast<PairVisit *>(opaque);
    return v.visitor(v.user,{v.source,slot});
}
}
bool overlaps(void *opaque,BackendOverlapVisitor visitor,void *user){
    auto &c=*static_cast<Context *>(opaque);
    if(!visitor||!flush_bodies(c))return false;
    try{
        for(uint32_t i=0;i<c.sensor_count;++i){
            const auto slot=c.sensor_slots[i];
            if(!valid_slot(c,slot))return false;
            const auto id=c.slots[slot];
            JPH::BodyLockRead lock(c.system.GetBodyLockInterface(),id);
            if(!lock.SucceededAndIsInBroadPhase())return false;
            const auto &sensor=lock.GetBody();
            uint32_t actual{};
            if(!sensor.IsSensor()||!body_slot(c,sensor,&actual)||actual!=slot||uint32_t(sensor.GetUserData()>>32)!=i+1)return false;
            const auto native_layer=sensor.GetObjectLayer();
            if(!uint32_t(unpack(native_layer)>>32))continue;
            const JPH::RefConst<JPH::Shape> shape=sensor.GetShape();
            const auto pose=sensor.GetCenterOfMassTransform();
            const auto dynamic=sensor.IsDynamic();
            lock.ReleaseLock();
            const JPH::DefaultObjectLayerFilter layer_filter(c.pair_filter,native_layer);
            SensorFilter sensor_filter;sensor_filter.mode=SensorRayMode::include;sensor_filter.ignored=id;
            PairVisit pair{visitor,user,slot};
            RootVolume collector;collector.context=&c;collector.source=shape.GetPtr();collector.pose=pose;
            collector.visitor=emit_pair;collector.user=&pair;collector.filter=&sensor_filter;
            collector.sensor_source=slot;collector.source_dynamic=dynamic;
            c.system.GetBroadPhaseQuery().CollideAABox(shape->GetWorldSpaceBounds(pose,JPH::Vec3::sOne()),collector,{},layer_filter);
            if(!collector.valid)return false;
            if(collector.stopped)return true;
        }
        return true;
    }catch(...){return false;}
}
}
