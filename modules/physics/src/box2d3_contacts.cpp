#include "box2d3_internal.hpp"
#include <limits.h>

namespace veingine::physics::box2d3_detail {
namespace {
bool dynamic_shape(const Context &c,uint32_t slot,b2ShapeId *out){
    if(!live(c,slot)||b2Body_GetType(c.bodies[slot])!=b2_dynamicBody)return false;
    return b2Body_GetShapes(c.bodies[slot],out,1)==1&&!b2Shape_IsSensor(*out);
}
bool track_contacts(Context &c){
    if(c.contact_tracking)return true;
    // No contact history: keep zero contact index/scratch for ordinary
    // worlds until a raw visitor explicitly requests native contacts.
    uint32_t count=0;
    for(uint32_t s=0;s<c.capacity;++s){b2ShapeId shape{};if(dynamic_shape(c,s,&shape))++count;}
    if(!reserve_buffer(c.contact_slots,c.contact_capacity,count,c.capacity))return false;
    for(uint32_t s=0;s<c.capacity;++s){
        b2ShapeId shape{};
        if(!dynamic_shape(c,s,&shape))continue;
        b2Shape_SetUserData(shape,reinterpret_cast<void *>(uintptr_t(c.contact_count)+1));
        c.contact_slots[c.contact_count++]=s;
    }
    c.contact_tracking=true;
    return c.contact_count==count;
}
struct ContactGeometry {
    b2ShapeId shape{};b2Transform transform{};b2ShapeType type{};
    union {b2Circle circle;b2Polygon polygon;b2Segment segment;b2ChainSegment chain;};
};
bool load_contact_geometry(ContactGeometry &g,b2ShapeId shape,b2BodyId body){
    if(B2_ID_EQUALS(g.shape,shape))return true;
    g.type=b2Shape_GetType(shape);g.transform=b2Body_GetTransform(body);
    switch(g.type){
    case b2_circleShape:g.circle=b2Shape_GetCircle(shape);break;
    case b2_polygonShape:g.polygon=b2Shape_GetPolygon(shape);break;
    case b2_segmentShape:g.segment=b2Shape_GetSegment(shape);break;
    case b2_chainSegmentShape:g.chain=b2Shape_GetChainSegment(shape);break;
    default:return false;
    }
    g.shape=shape;return true;
}
bool final_manifold(const ContactGeometry &a,const ContactGeometry &b,b2Manifold *out){
    const auto xa=a.transform,xb=b.transform;const auto ta=a.type,tb=b.type;
    if(ta==b2_circleShape&&tb==b2_circleShape){*out=b2CollideCircles(&a.circle,xa,&b.circle,xb);return true;}
    if(ta==b2_polygonShape&&tb==b2_polygonShape){*out=b2CollidePolygons(&a.polygon,xa,&b.polygon,xb);return true;}
    // Native 3.1.1 contact registration canonicalizes mixed pairs.
    if(ta==b2_polygonShape&&tb==b2_circleShape){*out=b2CollidePolygonAndCircle(&a.polygon,xa,&b.circle,xb);return true;}
    if(ta==b2_segmentShape&&tb==b2_circleShape){*out=b2CollideSegmentAndCircle(&a.segment,xa,&b.circle,xb);return true;}
    if(ta==b2_segmentShape&&tb==b2_polygonShape){*out=b2CollideSegmentAndPolygon(&a.segment,xa,&b.polygon,xb);return true;}
    if(ta==b2_chainSegmentShape&&tb==b2_circleShape){*out=b2CollideChainSegmentAndCircle(&a.chain,xa,&b.circle,xb);return true;}
    if(ta==b2_chainSegmentShape&&tb==b2_polygonShape){
        // Public stored contact data does not expose the solver simplex.
        // Re-evaluate the exact native final geometry with a fresh cache,
        // then require the actual stored solved feature ID below.
        b2SimplexCache cache{};
        *out=b2CollideChainSegmentAndPolygon(&a.chain,xa,&b.polygon,xb,&cache);return true;
    }
    return false;
}
}
bool reserve_contact(Context &c){
    return reserve_buffer(c.contact_slots,c.contact_capacity,c.contact_count+1,c.capacity);
}
bool remove_contact(Context &c,uint32_t slot){
    if(!c.contact_tracking||!c.contact_count)return true;
    if(!live(c,slot))return false;
    if(b2Body_GetType(c.bodies[slot])!=b2_dynamicBody)return true;
    b2ShapeId shape{};
    if(b2Body_GetShapes(c.bodies[slot],&shape,1)!=1)return false;
    if(b2Shape_IsSensor(shape))return true;
    const auto key=reinterpret_cast<uintptr_t>(b2Shape_GetUserData(shape));
    if(!key||key>c.contact_count||c.contact_slots[key-1]!=slot)return false;
    const auto index=uint32_t(key-1),last=c.contact_count-1,moved=c.contact_slots[last];
    if(index!=last){
        b2ShapeId other{};
        if(!dynamic_shape(c,moved,&other)||reinterpret_cast<uintptr_t>(b2Shape_GetUserData(other))!=uintptr_t(last)+1)return false;
        b2Shape_SetUserData(other,reinterpret_cast<void *>(key));c.contact_slots[index]=moved;
    }
    --c.contact_count;return true;
}
template<bool pair_only> bool visit_contacts(void *opaque,BackendContactVisitor2D visitor,void *user){
    auto &c=*static_cast<Context *>(opaque);
    if(!visitor||!track_contacts(c))return false;
    // Transforms and native shapes are immutable during this synchronous
    // visit; cache is discarded before any future solve or body edit.
    ContactGeometry geometry_a{},geometry_b{};
    for(uint32_t i=0;i<c.contact_count;++i){
        const uint32_t slot=c.contact_slots[i];
        if(!live(c,slot))return false;
        const auto body=c.bodies[slot];
        const int cap=b2Body_GetContactCapacity(body);
        uint32_t limit=c.capacity-1;
        if(c.multi_shape_bodies){
            const int shape_count=b2Body_GetShapeCount(body);
            if(shape_count<=0||uint32_t(shape_count)>c.shape_budget)return false;
            const uint64_t pairs=uint64_t(shape_count)*(c.shape_budget-uint32_t(shape_count));
            limit=pairs>INT_MAX?uint32_t(INT_MAX):uint32_t(pairs);
        }
        if(cap<0||uint32_t(cap)>limit)return false;
        if(!cap)continue;
        if(!reserve_buffer(c.contact_hits,c.contact_hit_capacity,uint32_t(cap),limit))return false;
        const int count=b2Body_GetContactData(body,c.contact_hits,cap);
        if(count<0||count>cap)return false;
        const bool dedup=pair_only&&c.multi_shape_bodies&&count>1;
        if(dedup&&!begin_seen(c))return false;
        for(int j=0;j<count;++j){
            const auto &native=c.contact_hits[j];
            if(!b2Shape_IsValid(native.shapeIdA)||!b2Shape_IsValid(native.shapeIdB)||
               b2Shape_IsSensor(native.shapeIdA)||b2Shape_IsSensor(native.shapeIdB))return false;
            const auto body_a=b2Shape_GetBody(native.shapeIdA),body_b=b2Shape_GetBody(native.shapeIdB);
            const auto a=body_slot(c,body_a),b=body_slot(c,body_b);
            if(a==UINT32_MAX||b==UINT32_MAX||a==b||(a!=slot&&b!=slot))return false;
            const auto other=a==slot?b:a;
            if(other<slot&&b2Body_GetType(c.bodies[other])==b2_dynamicBody)continue;
            if(dedup&&seen(c,other))continue;
            // Native stored manifold is generated before integration and
            // can be separated/speculative. Re-evaluate the exact native
            // primitives at final poses, and publish only solved feature IDs.
            b2Manifold final{};
            if(!load_contact_geometry(geometry_a,native.shapeIdA,body_a)||!load_contact_geometry(geometry_b,native.shapeIdB,body_b)||
               !final_manifold(geometry_a,geometry_b,&final))return false;
            const auto &stored=native.manifold;
            if(final.pointCount<0||final.pointCount>2||stored.pointCount<0||stored.pointCount>2)return false;
            [[maybe_unused]] bool emitted=false;
            for(int k=0;k<final.pointCount;++k){
                const auto &point=final.points[k];
                if(point.separation>0)continue;
                for(int m=0;m<stored.pointCount;++m){
                    const auto &impulse=stored.points[m];
                    if(impulse.id!=point.id)continue;
                    // The native normalImpulse field is the stored solver
                    // impulse, not totalNormalImpulse or an inferred force.
                    // A newly appearing unsolved feature has no impulse
                    // witness; do not fabricate one.
                    if(!visitor(user,{a,b,engine(point.point),engine(final.normal),point.separation,impulse.normalImpulse}))return true;
                    if constexpr(pair_only){emitted=true;if(dedup)mark_seen(c,other);}
                    break;
                }
                if constexpr(pair_only){if(emitted)break;}
            }
        }
    }
    return true;
}
bool contacts(void *opaque,BackendContactVisitor2D visitor,void *user){
    return visit_contacts<false>(opaque,visitor,user);
}
bool contact_pairs(void *opaque,BackendContactVisitor2D visitor,void *user){
    return visit_contacts<true>(opaque,visitor,user);
}
} // namespace veingine::physics::box2d3_detail
