#include "box2d3_internal.hpp"
#include <math.h>

namespace veingine::physics::box2d3_detail {
namespace {
bool valid_point(b2Vec2 v,float extent){
    return isfinite(v.x)&&isfinite(v.y)&&double(v.x)*v.x+double(v.y)*v.y<=double(extent)*extent;
}
bool valid_edge(b2Vec2 a,b2Vec2 b){
    const float d=b2DistanceSquared(a,b);
    return isfinite(d)&&d>native_linear_slop*native_linear_slop;
}
}
bool add_chain(void *opaque,uint32_t slot,const RigidBody2D &b,const BodyState2D &state,const assets::ChainData2D &data){
    auto &c=*static_cast<Context *>(opaque);
    const bool loop=data.kind==assets::ChainKind2D::loop;
    if(slot>=c.capacity||live(c,slot)||!rigid_body2d_valid(b)||b.motion==Motion::dynamic_body||
       !data.vertices||(!loop&&data.kind!=assets::ChainKind2D::open)||data.count<(loop?4u:2u)||
       data.count>c.chain_vertex_limit||c.chain_roots>=c.chain_root_limit)return false;
    // 3.1.1 creates n-3 real open segments. First and last supplied
    // points are the actual authored ghost neighbours, not fixtures.
    const uint32_t segments=data.count-(loop?0u:1u),points=data.count+(loop?0u:2u);
    if(segments>c.chain_segment_limit-c.chain_segments||
       !reserve_buffer(c.chain_points,c.chain_point_capacity,points,c.chain_vertex_limit+2)||
       (segments>1&&!reserve_buffer(c.shape_scratch,c.shape_scratch_capacity,segments,c.chain_segment_limit)))return false;
    if(loop){
        if(data.previous.x!=0||data.previous.y!=0||data.next.x!=0||data.next.y!=0)return false;
    }else{
        c.chain_points[0]={data.previous.x,data.previous.y};
        c.chain_points[points-1]={data.next.x,data.next.y};
    }
    for(uint32_t i=0;i<data.count;++i)c.chain_points[i+(loop?0u:1u)]={data.vertices[i].x,data.vertices[i].y};
    for(uint32_t i=0;i<points;++i)if(!valid_point(c.chain_points[i],c.max_extent)||
        (i&&!valid_edge(c.chain_points[i-1],c.chain_points[i])))return false;
    if(loop&&!valid_edge(c.chain_points[points-1],c.chain_points[0]))return false;
    const auto body=create_native_body(c,slot,b,state,RootKind::chain);
    if(B2_IS_NULL(body))return false;
    auto material=b2DefaultSurfaceMaterial();material.friction=b.friction;material.restitution=b.restitution;
    auto def=b2DefaultChainDef();def.points=c.chain_points;def.count=int(points);def.isLoop=loop;
    def.materials=&material;def.materialCount=1;
    def.filter.categoryBits=b.group;def.filter.maskBits=b.mask;def.enableSensorEvents=true;
    const auto chain=b2CreateChain(body,&def);
    if(B2_IS_NULL(chain)||b2Chain_GetSegmentCount(chain)!=int(segments)||b2Body_GetShapeCount(body)!=int(segments)){
        b2DestroyBody(body);return false;
    }
    // Native chain owns the cloned geometry; no separate chain lease
    // or native handle array. Body destruction retires the whole chain.
    b2Body_ApplyMassFromShapes(body);
    set_native_velocity(body,b.motion,state.velocity);
    c.bodies[slot]=body;++c.chain_roots;c.chain_segments+=segments;
    if(segments>1)++c.multi_shape_bodies;
    wake_near(c,body);
    return true;
}
} // namespace veingine::physics::box2d3_detail
