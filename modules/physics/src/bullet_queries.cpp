#include "bullet_internal.hpp"
#include <math.h>
#include <float.h>
namespace veingine::physics::bullet_detail {
namespace {
struct SensorTouch final : btCollisionWorld::ContactResultCallback {
    bool touching{},valid{true};
    btScalar addSingleResult(btManifoldPoint &point,const btCollisionObjectWrapper *,int,int,
                             const btCollisionObjectWrapper *,int,int) override {
        const auto distance=point.getDistance();
        if(!isfinite(float(distance)))valid=false;
        else if(distance<=0)touching=true;
        return 0;
    }
};
}
bool native_touching(btCollisionWorld &world,btCollisionObject &a,btCollisionObject &b,bool *out){
    SensorTouch touch;world.contactPairTest(&a,&b,touch);
    if(!touch.valid)return false;
    *out=touch.touching;return true;
}
namespace {
// Same native geometry and margin convention for casts and fixed volumes.
// Query primitives live on the stack, never register a fake world body.
template<class Query> bool with_query_shape(const Collider3D &c,Query query){
    switch(c.shape){
    case Shape3D::box:{btBoxShape shape(vector(c.dimensions));shape.setMargin(c.convex_margin);return query(shape);}
    case Shape3D::sphere:{btSphereShape shape(c.dimensions.x);return query(shape);}
    case Shape3D::capsule_y:{btCapsuleShape shape(c.dimensions.x,2*c.dimensions.y);return query(shape);}
    default:return false;
    }
}
}
struct SensorRay final : btCollisionWorld::ClosestRayResultCallback {
    SensorRayMode mode;
    SensorRay(const btVector3 &from,const btVector3 &to,SensorRayMode m):ClosestRayResultCallback(from,to),mode(m){}
    bool needsCollision(btBroadphaseProxy *proxy) const override {
        const auto *body=static_cast<const btCollisionObject *>(proxy->m_clientObject);
        return body&&sensor_ray_matches(mode,!body->hasContactResponse())&&ClosestRayResultCallback::needsCollision(proxy);
    }
};
bool raycast(void *opaque,const Ray3D &ray,BackendHit3D *out){
    auto &w=*static_cast<BulletWorld *>(opaque);if(!out||!sensor_ray_valid(ray.sensors))return false;
    const auto from=vector(ray.from),to=vector(ray.to);
    SensorRay cb(from,to,ray.sensors);
    cb.m_collisionFilterGroup=int(ray.group);cb.m_collisionFilterMask=int(ray.mask);
    try {w.world->rayTest(from,to,cb);}catch(...){return false;}
    if(!cb.hasHit()){*out={};return true;}
    const int slot=cb.m_collisionObject->getUserIndex();
    if(slot<0||uint32_t(slot)>=w.capacity||w.slots[slot].body!=cb.m_collisionObject)return false;
    *out={uint32_t(slot),float(cb.m_closestHitFraction),vector(cb.m_hitPointWorld),vector(cb.m_hitNormalWorld),true};
    return true;
}
struct ConvexSweep final : btCollisionWorld::ClosestConvexResultCallback {
    SensorRayMode mode;
    const btCollisionObject *ignore;
    ConvexSweep(const btVector3 &from,const btVector3 &to,SensorRayMode m,const btCollisionObject *ignored)
        :ClosestConvexResultCallback(from,to),mode(m),ignore(ignored){}
    bool needsCollision(btBroadphaseProxy *proxy) const override {
        const auto *body=static_cast<const btCollisionObject *>(proxy->m_clientObject);
        return body&&body!=ignore&&sensor_ray_matches(mode,!body->hasContactResponse())&&ClosestConvexResultCallback::needsCollision(proxy);
    }
};
bool sweep(void *opaque,const Sweep3D &query,uint32_t ignored_slot,BackendHit3D *out){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(!out||!sensor_ray_valid(query.sensors)||!collider_valid(query.shape))return false;
    btCollisionObject *ignored=nullptr;
    if(ignored_slot!=UINT32_MAX){
        if(ignored_slot>=w.capacity||!w.slots[ignored_slot].body)return false;
        ignored=w.slots[ignored_slot].body;
    }
    const auto from=transform({query.from,query.rotation}),to=transform({query.to,query.rotation});
    ConvexSweep cb(from.getOrigin(),to.getOrigin(),query.sensors,ignored);
    cb.m_collisionFilterGroup=int(query.group);cb.m_collisionFilterMask=int(query.mask);
    try{
        if(!with_query_shape(query.shape,[&](btConvexShape &shape){w.world->convexSweepTest(&shape,from,to,cb,0);return true;}))return false;
    }catch(...){return false;}
    if(!cb.hasHit()){*out={};return true;}
    const int slot=cb.m_hitCollisionObject->getUserIndex();
    if(slot<0||uint32_t(slot)>=w.capacity||w.slots[slot].body!=cb.m_hitCollisionObject)return false;
    *out={uint32_t(slot),float(cb.m_closestHitFraction),vector(cb.m_hitPointWorld),vector(cb.m_hitNormalWorld),true};return true;
}

namespace {
// A native primitive's origin is a genuine interior point. For an
// unambiguous strict containment witness, no dispatcher/algorithm allocation
// or GJK iteration is needed. Never assume a hull/mesh/compound origin is
// interior. Boundary cases and uncertain shapes always use Bullet itself.
bool primitive_center_inside(const btCollisionObject &source,const btCollisionObject &target){
    const int kind=target.getCollisionShape()->getShapeType();
    if(kind!=BOX_SHAPE_PROXYTYPE&&kind!=SPHERE_SHAPE_PROXYTYPE&&kind!=CAPSULE_SHAPE_PROXYTYPE)return false;
    const auto &a=source.getWorldTransform(),&b=target.getWorldTransform();
    const double x=double(b.getOrigin().x())-a.getOrigin().x(),y=double(b.getOrigin().y())-a.getOrigin().y(),z=double(b.getOrigin().z())-a.getOrigin().z();
    const auto *shape=source.getCollisionShape();
    const auto &basis=a.getBasis();
    // Bound float-native orientation/support rounding conservatively in SI
    // length units. All coordinate subtraction/dots here use double; the
    // factor covers native basis and support operations, never expands shape.
    const double span=fabs(x)+fabs(y)+fabs(z);
    if(shape->getShapeType()==SPHERE_SHAPE_PROXYTYPE){
        const double radius=static_cast<const btSphereShape *>(shape)->getRadius();
        const double inner=radius-32*double(FLT_EPSILON)*(span+radius);
        return inner>0&&x*x+y*y+z*z<inner*inner;
    }
    const double lx=x*basis[0][0]+y*basis[1][0]+z*basis[2][0];
    const double ly=x*basis[0][1]+y*basis[1][1]+z*basis[2][1];
    const double lz=x*basis[0][2]+y*basis[1][2]+z*basis[2][2];
    if(shape->getShapeType()==BOX_SHAPE_PROXYTYPE){
        const auto half=static_cast<const btBoxShape *>(shape)->getHalfExtentsWithoutMargin();
        const double guard=32*double(FLT_EPSILON)*(span+half.x()+half.y()+half.z());
        return fabs(lx)+guard<half.x()&&fabs(ly)+guard<half.y()&&fabs(lz)+guard<half.z();
    }
    if(shape->getShapeType()==CAPSULE_SHAPE_PROXYTYPE){
        const auto *capsule=static_cast<const btCapsuleShape *>(shape);
        const double radius=capsule->getRadius(),half=capsule->getHalfHeight();
        const double dy=fmax(0.,fabs(ly)-half);
        const double inner=radius-32*double(FLT_EPSILON)*(span+radius+half);
        return inner>0&&lx*lx+dy*dy+lz*lz<inner*inner;
    }
    return false;
}
struct RootVolume final : btBroadphaseAabbCallback {
    BulletWorld *w{};btCollisionObject *source{};const OverlapQuery3D *query{};
    BackendVolumeVisitor visitor{};void *user{};uint32_t ignored{};
    bool valid{true},stopped{};
    bool process(const btBroadphaseProxy *proxy) override {
        // Bullet 3.24's DBVT traversal may continue enumerating nodes after
        // a false return. Never perform another narrow-phase or emit after stop.
        if(stopped||!valid)return false;
        auto *body=static_cast<btCollisionObject *>(proxy->m_clientObject);
        if(!body){valid=false;return false;}
        if(!sensor_ray_matches(query->sensors,!body->hasContactResponse())||
           !(uint32_t(proxy->m_collisionFilterGroup)&query->mask)||!(uint32_t(proxy->m_collisionFilterMask)&query->group))return true;
        const int index=body->getUserIndex();
        if(index<0||uint32_t(index)>=w->capacity||w->slots[index].body!=body||body->getBroadphaseHandle()!=proxy){valid=false;return false;}
        if(uint32_t(index)==ignored)return true;
        // A DBVT proxy identifies a rigid-body root, even for triangle or
        // compound geometry. Test its real narrow phase once; multiple
        // children/contact points still emit exactly one root.
        bool touching=primitive_center_inside(*source,*body);
        if(!touching&&!native_touching(*w->world,*source,*body,&touching)){valid=false;return false;}
        if(touching&&!visitor(user,uint32_t(index))){stopped=true;return false;}
        return true;
    }
};
}
bool query_overlap(void *opaque,const OverlapQuery3D &query,uint32_t ignored,BackendVolumeVisitor visitor,void *user){
    auto &w=*static_cast<BulletWorld *>(opaque);
    if(!w.volume_queries||!visitor||w.failed||!query.group||!sensor_ray_valid(query.sensors)||!collider_valid(query.shape)||
       (ignored!=UINT32_MAX&&(ignored>=w.capacity||!w.slots[ignored].body)))return false;
    if(!query.mask)return true;
    const auto at=transform(query.pose);
    try{
        return with_query_shape(query.shape,[&](btConvexShape &shape){
            btCollisionObject source;source.setCollisionShape(&shape);source.setWorldTransform(at);
            btVector3 lo,hi;shape.getAabb(at,lo,hi);
            RootVolume cb;cb.w=&w;cb.source=&source;cb.query=&query;cb.visitor=visitor;cb.user=user;cb.ignored=ignored;
            w.broadphase->aabbTest(lo,hi,cb);
            return cb.valid;
        });
    }catch(...){return false;}
}
} // namespace veingine::physics::bullet_detail
