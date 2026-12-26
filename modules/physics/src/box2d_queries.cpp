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
        auto *proxy=static_cast<const b2FixtureProxy *>(phase->GetUserData(id));
        if(!proxy||!proxy->fixture||proxy->proxyId!=id){valid=false;return false;}
        auto *fixture=proxy->fixture;
        if(!sensor_ray_matches(query->sensors,fixture->IsSensor())||
           !matches_filter(fixture->GetFilterData(),query->group,query->mask))return true;
        auto *body=fixture->GetBody();const auto slot=body_slot(*w,body);
        if(slot==UINT32_MAX){valid=false;return false;}
        if(slot==ignored)return true;
        const auto *shape=fixture->GetShape();const int32 child=proxy->childIndex;
        if(child<0||child>=shape->GetChildCount()){valid=false;return false;}
        const auto transform=body->GetTransform();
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
    const auto bound=[](float a,float b,float d){return fmaxf(fabsf(a),fabsf(b))+fabsf(d);};
    cb.padding={b2_polygonRadius+4*FLT_EPSILON*bound(cb.start_aabb.lowerBound.x,cb.start_aabb.upperBound.x,delta.x),
        b2_polygonRadius+4*FLT_EPSILON*bound(cb.start_aabb.lowerBound.y,cb.start_aabb.upperBound.y,delta.y)};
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
} // namespace veingine::physics::detail
