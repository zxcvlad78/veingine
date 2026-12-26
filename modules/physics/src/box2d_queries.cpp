#include "box2d_internal.hpp"
#include <box2d/b2_distance.h>
#include <math.h>
#include <float.h>
namespace veingine::physics::detail {
namespace {
bool closer(const BackendHit2D &out,uint32_t slot,float fraction,b2Vec2 point,b2Vec2 normal){
    if(!out.hit||fraction<out.fraction)return true;
    if(fraction!=out.fraction)return false;
    if(slot!=out.slot)return slot<out.slot;
    if(point.x!=out.position.x)return point.x<out.position.x;
    if(point.y!=out.position.y)return point.y<out.position.y;
    if(normal.x!=out.normal.x)return normal.x<out.normal.x;
    return normal.y<out.normal.y;
}
struct RayQuery final : b2RayCastCallback {
    NativeWorld2D *w{};const Ray2D *ray{};BackendHit2D *out{};bool valid{true};
    float ReportFixture(b2Fixture *fixture,const b2Vec2 &p,const b2Vec2 &n,float fraction) override {
        if(!sensor_ray_matches(ray->sensors,fixture->IsSensor())||!matches_filter(fixture->GetFilterData(),ray->group,ray->mask))return -1;
        const auto slot=body_slot(*w,fixture->GetBody());
        if(slot==UINT32_MAX){valid=false;return 0;}
        if(closer(*out,slot,fraction,p,n))*out={slot,fraction,engine(p),engine(n),true};
        return fraction;
    }
};
enum class CandidateKind : uint8_t {skip,accept,invalid};
struct Candidate {b2Body *body{};const b2Shape *shape{};int32 child{};uint32_t slot{};};
CandidateKind candidate(const NativeWorld2D &w,const b2BroadPhase &phase,int32 id,
        uint32_t group,uint32_t mask,SensorRayMode sensors,uint32_t ignored,Candidate *out){
    auto *proxy=static_cast<const b2FixtureProxy *>(phase.GetUserData(id));
    if(!proxy||!proxy->fixture||proxy->proxyId!=id)return CandidateKind::invalid;
    auto *fixture=proxy->fixture;
    if(!sensor_ray_matches(sensors,fixture->IsSensor())||!matches_filter(fixture->GetFilterData(),group,mask))return CandidateKind::skip;
    auto *body=fixture->GetBody();const auto slot=body_slot(w,body);
    if(slot==UINT32_MAX)return CandidateKind::invalid;
    if(slot==ignored)return CandidateKind::skip;
    const auto *shape=fixture->GetShape();const int32 child=proxy->childIndex;
    if(child<0||child>=shape->GetChildCount())return CandidateKind::invalid;
    *out={body,shape,child,slot};return CandidateKind::accept;
}
b2Vec2 query_padding(const b2AABB &start,b2Vec2 delta){
    const auto bound=[](float a,float b,float d){return fmaxf(fabsf(a),fabsf(b))+fabsf(d);};
    return {b2_polygonRadius+4*FLT_EPSILON*bound(start.lowerBound.x,start.upperBound.x,delta.x),
        b2_polygonRadius+4*FLT_EPSILON*bound(start.lowerBound.y,start.upperBound.y,delta.y)};
}
b2AABB swept_bounds(const b2AABB &start,b2Vec2 translation,float first,float last,b2Vec2 padding){
    const b2Vec2 a=first*translation,b=last*translation;
    b2AABB result;
    result.lowerBound=b2Min(start.lowerBound+a,start.lowerBound+b)-padding;
    result.upperBound=b2Max(start.upperBound+a,start.upperBound+b)+padding;
    return result;
}
uint32_t subdivisions(const b2AABB &start,b2Vec2 delta,b2Vec2 padding,int32 proxies){
    if(proxies<=1)return 1;
    // Splitting axis-aligned or short sweeps only adds tree traversals.
    // For a diagonal, bound swept-box overcoverage by source thickness;
    // further cap traversals at sqrt(actual proxy count), balancing native
    // tree traversal and the candidates in the swept AABB. No world scan.
    const double width=double(start.upperBound.x)-start.lowerBound.x+2*padding.x;
    const double height=double(start.upperBound.y)-start.lowerBound.y+2*padding.y;
    const double ratio=fmin(fabs(double(delta.x))/width,fabs(double(delta.y))/height);
    return ratio>1?uint32_t(fmin(ceil(ratio),ceil(sqrt(double(proxies))))):1u;
}
// Each real native broad-phase proxy identifies exactly one fixture child.
// No repeated fixture-wide chain scan, temporary entities or query heap cache.
struct SweepQuery {
    const NativeWorld2D *w{};const b2BroadPhase *phase{};const Sweep2D *query{};
    const b2Shape *source{};b2ShapeCastInput input{};b2AABB start_aabb{},initial_bounds{},previous{};
    b2Vec2 padding{};uint32_t ignored{};BackendHit2D *out{};bool valid{true},has_previous{};
    bool QueryCallback(int32 id){
        // The translated slice AABBs are monotonic on each axis. A fixed
        // native fat proxy overlaps a contiguous interval of slice indices.
        // If it overlapped the preceding actual queried box, it was already
        // visited. This deduplicates without a stamp array or fixture scan.
        if(has_previous&&b2TestOverlap(previous,phase->GetFatAABB(id)))return true;
        Candidate hit_candidate{};
        const auto kind=candidate(*w,*phase,id,query->group,query->mask,query->sensors,ignored,&hit_candidate);
        if(kind==CandidateKind::skip)return true;
        if(kind==CandidateKind::invalid){valid=false;return false;}
        const auto shape=hit_candidate.shape;const auto child=hit_candidate.child;const auto slot=hit_candidate.slot;
        const auto transform=hit_candidate.body->GetTransform();
        b2AABB target{};shape->ComputeAABB(&target,transform,child);
        // The native chain AABB is vertex-only; also preserve the native
        // shape-cast tolerance when pruning other fixture bounds.
        const b2Vec2 skin(b2_polygonRadius,b2_polygonRadius);
        target.lowerBound-=skin;target.upperBound+=skin;
        // Prune by the current closest fraction using ONLY broad-phase
        // bounds. Keep full translation for narrow-phase, no fraction rescale.
        const float fraction=out->hit?out->fraction:1.f;
        const auto shortened=swept_bounds(start_aabb,input.translationB,0,fraction,padding);
        if(!b2TestOverlap(shortened,target))return true;
        // Native distance overlap with shape radii; do not fabricate a zero
        // fraction/normal for penetration. Skip this child, not whole root.
        if(b2TestOverlap(initial_bounds,target)&&b2TestOverlap(shape,child,source,0,transform,input.transformB))return true;
        input.proxyA.Set(shape,child);input.transformA=transform;
        b2ShapeCastOutput hit{};
        if(!b2ShapeCast(&hit,&input))return true;
        if(!isfinite(hit.lambda)||hit.lambda<0||hit.lambda>1||!hit.point.IsValid()||!hit.normal.IsValid()||hit.normal.LengthSquared()==0){
            valid=false;return false;
        }
        if(closer(*out,slot,hit.lambda,hit.point,hit.normal))
            *out={slot,hit.lambda,engine(hit.point),engine(hit.normal),true};
        return true;
    }
};
// A genuine sufficient overlap proof, never an AABB verdict. The first
// native distance-proxy vertex is on/in the real target child. If that
// witness is strictly INSIDE the actual query's convex core (not its box),
// the two geometries intersect. Keep a conservative native skin/rounding
// margin; all inconclusive cases still use native GJK overlap.
bool strict_witness(const b2Shape &source,const b2Transform &pose,const Candidate &target,float margin){
    b2DistanceProxy proxy;proxy.Set(target.shape,target.child);
    const auto point=b2MulT(pose,b2Mul(target.body->GetTransform(),proxy.GetVertex(0)));
    if(source.GetType()==b2Shape::e_circle){
        const auto &circle=static_cast<const b2CircleShape &>(source);
        const float radius=circle.m_radius-margin;const auto delta=point-circle.m_p;
        return radius>0&&delta.LengthSquared()<radius*radius;
    }
    if(source.GetType()!=b2Shape::e_polygon)return false;
    const auto &polygon=static_cast<const b2PolygonShape &>(source);
    for(int32 i=0;i<polygon.m_count;++i){
        if(!(b2Dot(polygon.m_normals[i],point-polygon.m_vertices[i])<-margin))return false;
    }
    return true;
}
struct VolumeQuery {
    NativeWorld2D *w{};const b2BroadPhase *phase{};const OverlapQuery2D *query{};
    const b2Shape *source{};b2Transform pose{};
    BackendVolumeVisitor2D visitor{};void *user{};uint32_t ignored{},remaining{};float inner_margin{};bool dedup{},valid{true};
    bool QueryCallback(int32 id){
        Candidate c{};
        const auto kind=candidate(*w,*phase,id,query->group,query->mask,query->sensors,ignored,&c);
        if(kind==CandidateKind::skip)return true;
        if(kind==CandidateKind::invalid){valid=false;return false;}
        if(dedup&&w->overlap_stamp[c.slot]==w->overlap_epoch)return true;
        // Only stamp on an actual hit. A different child of the same
        // compound or chain can overlap even when this child does not.
        if(!strict_witness(*source,pose,c,inner_margin)&&!b2TestOverlap(c.shape,c.child,source,0,c.body->GetTransform(),pose))return true;
        if(dedup)w->overlap_stamp[c.slot]=w->overlap_epoch;
        // If every possible root is emitted, no later proxy can add a
        // result. Particularly useful for a query covering one giant chain.
        --remaining;return visitor(user,c.slot)&&remaining!=0;
    }
};

}
bool native_raycast2(void *opaque,const Ray2D &ray,BackendHit2D *out){
    auto &w=*static_cast<NativeWorld2D *>(opaque);if(!out)return false;
    *out={};RayQuery cb;cb.w=&w;cb.ray=&ray;cb.out=out;
    try{w.world->RayCast(&cb,native(ray.from),native(ray.to));return cb.valid;}catch(...){return false;}
}
bool native_sweep2(void *opaque,const Sweep2D &query,uint32_t ignored_slot,BackendHit2D *out){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    if(!out||!sensor_ray_valid(query.sensors)||!filter2d_valid(query.group,query.mask)||
       (ignored_slot!=UINT32_MAX&&(ignored_slot>=w.capacity||!w.bodies[ignored_slot]))||
       (query.shape.shape!=Shape2D::box&&query.shape.shape!=Shape2D::circle&&query.shape.shape!=Shape2D::polygon))return false;
    b2PolygonShape box;b2CircleShape circle;b2EdgeShape edge;
    const auto *shape=native_shape({query.shape,{},query.polygon},box,circle,edge);
    if(!shape)return false;
    SweepQuery cb{};cb.w=&w;cb.phase=&w.world->GetContactManager().m_broadPhase;
    cb.query=&query;cb.source=shape;cb.ignored=ignored_slot;cb.out=out;
    cb.input.proxyB.Set(shape,0);
    cb.input.transformB.Set(native(query.from),query.angle);cb.input.translationB=native(query.to)-native(query.from);
    shape->ComputeAABB(&cb.start_aabb,cb.input.transformB,0);
    if(!cb.start_aabb.IsValid())return false;
    // Native float translation/interpolation and shape-cast skin tolerance.
    // A constant conservative pad keeps adjacent boxes overlapping even on
    // a rounding boundary, and monotonicity (dedup proof) remains intact.
    const auto delta=cb.input.translationB;
    cb.padding=query_padding(cb.start_aabb,delta);
    cb.initial_bounds=swept_bounds(cb.start_aabb,delta,0,0,cb.padding);
    if(!cb.initial_bounds.IsValid()||!swept_bounds(cb.start_aabb,delta,0,1,cb.padding).IsValid())return false;
    const auto slices=subdivisions(cb.start_aabb,delta,cb.padding,cb.phase->GetProxyCount());
    *out={};
    try{
        for(uint32_t i=0;i<slices;++i){
            const float first=float(i)/float(slices),last=float(i+1)/float(slices);
            const auto swept=swept_bounds(cb.start_aabb,delta,first,last,cb.padding);
            cb.phase->Query(&cb,swept);
            if(!cb.valid)return false;
            // All proxies that could have a hit at/before this boundary
            // have been considered. Full native cast fractions are retained.
            if(out->hit&&out->fraction<=last)break;
            cb.previous=swept;cb.has_previous=true;
        }
        return true;
    }catch(...){return false;}
}
bool native_volume2(void *opaque,const OverlapQuery2D &query,uint32_t ignored_slot,BackendVolumeVisitor2D visitor,void *user){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    if(!w.volume_queries||!visitor||!sensor_ray_valid(query.sensors)||!filter2d_valid(query.group,query.mask)||
       (ignored_slot!=UINT32_MAX&&(ignored_slot>=w.capacity||!w.bodies[ignored_slot]))||
       (query.shape.shape!=Shape2D::box&&query.shape.shape!=Shape2D::circle&&query.shape.shape!=Shape2D::polygon))return false;
    b2PolygonShape box;b2CircleShape circle;b2EdgeShape edge;
    const auto *shape=native_shape({query.shape,{},query.polygon},box,circle,edge);if(!shape)return false;
    VolumeQuery cb{};cb.w=&w;cb.phase=&w.world->GetContactManager().m_broadPhase;cb.query=&query;
    cb.source=shape;cb.visitor=visitor;cb.user=user;cb.ignored=ignored_slot;
    cb.pose.Set(native(query.pose.position),query.pose.angle);
    b2AABB bounds{};shape->ComputeAABB(&bounds,cb.pose,0);
    if(!bounds.IsValid())return false;
    const auto pad=query_padding(bounds,b2Vec2_zero);cb.inner_margin=fmaxf(pad.x,pad.y);bounds.lowerBound-=pad;bounds.upperBound+=pad;
    if(!bounds.IsValid())return false;
    cb.remaining=uint32_t(w.world->GetBodyCount())-(ignored_slot!=UINT32_MAX?1u:0u);
    if(!cb.remaining||!query.mask)return true;
    cb.dedup=w.multi_proxy_bodies!=0;
    if(cb.dedup&&!begin_overlap_epoch(w))return false;
    try{cb.phase->Query(&cb,bounds);return cb.valid;}catch(...){return false;}
}
} // namespace veingine::physics::detail
