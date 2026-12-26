#include "jolt_internal.hpp"
#include <Jolt/Math/DVec3.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollector.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>
#include <math.h>
#include <float.h>

namespace veingine::physics::jolt_detail {
namespace {
using namespace JPH;
struct Plane {
    DVec3 point{DVec3::sZero()},normal{DVec3::sZero()};
    bool valid{};
};
inline Plane face_plane(const CollideShapeResult &hit){
    if(hit.mShape2Face.size()!=3)return {};
    const DVec3 a(hit.mShape2Face[0]),b(hit.mShape2Face[1]),c(hit.mShape2Face[2]);
    const auto normal=(b-a).Cross(c-a);
    const double squared=normal.LengthSq();
    if(!(squared>0)||!isfinite(squared))return {};
    return {a,normal,true};
}
inline bool witness(const CollideShapeResult &hit,const Plane &p,DVec3Arg center){
    if(!p.valid)return false;
    const auto projection=center-p.normal*(p.normal.Dot(center-p.point)/p.normal.LengthSq());
    // The projected sphere centre must actually lie on this triangle, not
    // merely close to its supporting infinite plane.
    for(uint32_t i=0;i<3;++i){
        const DVec3 a(hit.mShape2Face[i]),b(hit.mShape2Face[(i+1)%3]);
        if(p.normal.Dot((b-a).Cross(projection-a))<0)return false;
    }
    const DVec3 axis(hit.mPenetrationAxis);
    const double nominal=axis.LengthSq()*p.normal.LengthSq();
    constexpr double eps=16*FLT_EPSILON;
    if(!(nominal>0)||!isfinite(nominal)||p.normal.Dot(axis)>=0||p.normal.Cross(axis).LengthSq()>eps*eps*nominal)return false;
    // The existing native point has to be the actual projected contact.
    const double tolerance=eps*fmax(1.,(projection-center).Length());
    return (DVec3(hit.mContactPointOn2)-projection).LengthSq()<=tolerance*tolerance;
}
inline bool same_plane(const Plane &p,const Plane &q,const CollideShapeResult &candidate){
    if(!p.valid||candidate.mShape2Face.size()!=3)return false;
    if(!q.valid||p.normal.Dot(q.normal)<=0)return false;
    // No authored tolerance for joining disparate planes. Deliberately
    // conservative exact equality in double over native decoded geometry.
    for(const auto &v:candidate.mShape2Face)
        if(p.normal.Dot(DVec3(v)-p.point)!=0)return false;
    return true;
}
struct Collector final:CollideShapeCollector{
    CollideShapeCollector *out{};
    const Shape *mesh{};
    DVec3 center;
    static constexpr uint32_t capacity=8;
    CollideShapeResult hits[capacity];
    uint32_t count{};
    bool passthrough{};
    void forward(const CollideShapeResult &hit,const TransformedShape *context=nullptr){
        if(out->ShouldEarlyOut())return;
        out->SetContext(context);
        out->AddHit(hit);UpdateEarlyOutFraction(out->GetEarlyOutFraction());
    }
    void AddHit(const CollideShapeResult &hit)override{
        if(passthrough){forward(hit,GetContext());return;}
        if(count==capacity||GetContext()!=nullptr){
            passthrough=true;
            for(uint32_t i=0;i<count;++i)forward(hits[i]);
            count=0;forward(hit,GetContext());return;
        }
        hits[count++]=hit;
    }
    // Only buffer the native enhanced collector's final results, never
    // replace points, normals, depth or subshape IDs. On overflow stream
    // unchanged SDK output, keeping arbitrary authored mesh complexity valid.
    void finish(){
        if(passthrough)return;
        if(count<2){if(count)forward(hits[0]);return;}
        Plane planes[capacity];const PhysicsMaterial *materials[capacity]{};bool supports[capacity]{},discard[capacity]{};
        for(uint32_t i=0;i<count;++i){
            planes[i]=face_plane(hits[i]);
            supports[i]=witness(hits[i],planes[i],center);
            if(planes[i].valid)materials[i]=mesh->GetMaterial(hits[i].mSubShapeID2);
        }
        for(uint32_t i=0;i<count;++i)if(supports[i]&&!discard[i]){
            auto best=i;
            for(uint32_t j=i+1;j<count;++j)if(supports[j]&&!discard[j]&&same_plane(planes[i],planes[j],hits[j])&&
                materials[i]==materials[j]&&hits[j].mPenetrationDepth>hits[best].mPenetrationDepth)best=j;
            for(uint32_t j=0;j<count;++j)if(j!=best&&!discard[j]&&same_plane(planes[best],planes[j],hits[j])&&
                materials[best]==materials[j]&&
                hits[j].mPenetrationDepth<=hits[best].mPenetrationDepth+16*FLT_EPSILON*fmaxf(1.f,fabsf(hits[best].mPenetrationDepth)))discard[j]=true;
        }
        for(uint32_t i=0;i<count;++i)if(!discard[i])forward(hits[i]);
    }
};
}
// Native enhanced internal-edge removal can accept a near-face edge hit
// within its 1-degree threshold. Averaging that hit with the true sphere
// projection produces lateral impulse on a planar seam. For sphere/mesh
// pairs only, omit redundant candidates on the *same* exact oriented plane
// when a native face witness actually supports the sphere. Other planes,
// material boundaries, real unsupported edges and all other shape pairs
// retain the SDK's original collision path.
void collide_mesh(const JPH::Body &a,const JPH::Body &b,JPH::Mat44Arg t1,JPH::Mat44Arg t2,
                  JPH::CollideShapeSettings &settings,JPH::CollideShapeCollector &out,const JPH::ShapeFilter &filter){
    if(a.GetShape()->GetSubType()!=JPH::EShapeSubType::Sphere||b.GetShape()->GetType()!=JPH::EShapeType::Mesh||
       !b.IsStatic()||a.IsSensor()||b.IsSensor()||out.GetContext()!=nullptr){
        JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(a,b,t1,t2,settings,out,filter);return;
    }
    Collector collector;collector.out=&out;collector.mesh=b.GetShape();collector.center=JPH::DVec3(t1.GetTranslation());
    collector.ResetEarlyOutFraction(out.GetEarlyOutFraction());
    JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(a,b,t1,t2,settings,collector,filter);
    collector.finish();
}
} // namespace veingine::physics::jolt_detail
