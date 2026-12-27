#include "box2d3_internal.hpp"
#include "polygon_geometry2d.hpp"
#include <float.h>
#include <math.h>

namespace veingine::physics::box2d3_detail {
namespace {
static_assert(polygon2d_vertex_limit==B2_MAX_POLYGON_VERTICES);
b2BodyType native_motion(Motion m){
    switch(m){
        case Motion::dynamic_body:return b2_dynamicBody;
        case Motion::kinematic_body:return b2_kinematicBody;
        default:return b2_staticBody;
    }
}
struct WakeQuery {b2BodyId source{};};
bool wake_candidate(b2ShapeId shape,void *opaque){
    const auto source=static_cast<const WakeQuery *>(opaque)->source;
    if(b2Shape_IsSensor(shape))return true;
    const auto body=b2Shape_GetBody(shape);
    if(!B2_ID_EQUALS(source,body)&&b2Body_GetType(body)==b2_dynamicBody&&!b2Body_IsAwake(body))
        b2Body_SetAwake(body,true);
    return true;
}
// Cold native shape admission; the actual SDK owns all resident geometry.
// One temporary descriptor, no per-body duplicate geometry storage.
struct Geometry {
    b2ShapeType type{};
    b2Polygon polygon{};
    b2Circle circle{};
    b2Segment segment{};
};
bool polygon_geometry(const Context &c,const Polygon2D &p,b2Polygon *out){
    if(!detail::polygon_bounds2(p,c.min_extent,c.max_extent,nullptr))return false;
    b2Vec2 input[B2_MAX_POLYGON_VERTICES]{};
    for(uint32_t i=0;i<p.count;++i)input[i]=native(p.vertices[i]);
    const auto hull=b2ComputeHull(input,int(p.count));
    if(hull.count!=int(p.count)||!b2ValidateHull(&hull))return false;
    // The pinned SDK welds nearby vertices and removes near-collinear ones.
    // A cyclic reorder is harmless; a different vertex/edge is not.
    uint32_t first=0;
    while(first<p.count&&(input[first].x!=hull.points[0].x||input[first].y!=hull.points[0].y))++first;
    if(first==p.count)return false;
    for(uint32_t i=0;i<p.count;++i){
        const auto v=input[(first+i)%p.count];
        if(v.x!=hull.points[i].x||v.y!=hull.points[i].y)return false;
    }
    *out=b2MakePolygon(&hull,0);
    return out->count==hull.count;
}
bool positive_finite(float v){return isfinite(v)&&v>0;}
bool usable_mass(const b2MassData &m,float *centered_inertia=nullptr){
    if(!positive_finite(m.mass)||!isfinite(1.f/m.mass)||
       !positive_finite(m.rotationalInertia)||!isfinite(m.center.x)||!isfinite(m.center.y))return false;
    // Match native b2UpdateBodyMassData: shape inertia is about origin,
    // native solver subtracts parallel-axis term after weighted COM.
    const auto center=b2MulSV(1.f/m.mass,b2MulAdd(b2Vec2_zero,m.mass,m.center));
    const float inertia=m.rotationalInertia-m.mass*b2Dot(center,center);
    if(!isfinite(center.x)||!isfinite(center.y)||!positive_finite(inertia)||!isfinite(1.f/inertia))return false;
    if(centered_inertia)*centered_inertia=inertia;
    return true;
}
// A positive origin-minus-parallel-axis result can still be wrong.
// Bound native representability error against the same SDK integral at
// a translated near-COM origin; 1% is the explicit relative error ceiling.
constexpr float inertia_relative_error=.01f;
bool accurate_polygon_inertia(const b2Polygon &polygon,float density,const b2MassData &mass,float origin_inertia){
    if(mass.center.x==0&&mass.center.y==0)return true;
    const b2Transform centered{{-mass.center.x,-mass.center.y},{1,0}};
    const auto recentered=b2TransformPolygon(centered,&polygon);
    float reference{};
    return usable_mass(b2ComputePolygonMass(&recentered,density),&reference)&&
        fabsf(origin_inertia-reference)<=reference*inertia_relative_error;
}
b2MassData shape_mass(const Geometry &g,float density){
    if(g.type==b2_polygonShape)return b2ComputePolygonMass(&g.polygon,density);
    if(g.type==b2_circleShape)return b2ComputeCircleMass(&g.circle,density);
    return {}; // zero-area native segment, never a dynamic body
}
b2ShapeId create_shape(b2BodyId body,const b2ShapeDef &def,const Geometry &g){
    if(g.type==b2_polygonShape)return b2CreatePolygonShape(body,&def,&g.polygon);
    if(g.type==b2_circleShape)return b2CreateCircleShape(body,&def,&g.circle);
    return b2CreateSegmentShape(body,&def,&g.segment);
}
bool add_geometry(Context &c,uint32_t slot,const RigidBody2D &b,const BodyState2D &state,bool sensor,const Geometry &g){
    if(slot>=c.capacity||live(c,slot)||!rigid_body2d_valid(b))return false;
    const bool dynamic=b.motion==Motion::dynamic_body;
    auto shape_def=b2DefaultShapeDef();shape_def.density=0;
    if(dynamic){
        if(g.type==b2_segmentShape)return false;
        const auto unit=shape_mass(g,1);
        if(!usable_mass(unit))return false;
        const double density=double(b.mass)/unit.mass;
        if(!isfinite(density)||density<FLT_MIN||density>FLT_MAX)return false;
        shape_def.density=float(density);
        const auto actual=shape_mass(g,shape_def.density);
        float inertia{};
        if(!usable_mass(actual,&inertia)||fabsf(actual.mass-b.mass)>b.mass*1e-4f||
           (g.type==b2_polygonShape&&!accurate_polygon_inertia(g.polygon,shape_def.density,actual,inertia)))return false;
    }
    const bool track_solid=c.contact_tracking&&dynamic&&!sensor;
    if((sensor&&!reserve_sensor(c))||(track_solid&&!reserve_contact(c)))return false;
    shape_def.isSensor=sensor;
    // 3.1.1 requires events enabled on BOTH the sensing shape and its
    // visitor. A later sensor can observe an already admitted solid.
    shape_def.enableSensorEvents=true;
    if(sensor)shape_def.userData=reinterpret_cast<void *>(uintptr_t(c.sensor_count)+1);
    else if(track_solid)shape_def.userData=reinterpret_cast<void *>(uintptr_t(c.contact_count)+1);
    shape_def.material.friction=b.friction;shape_def.material.restitution=b.restitution;
    shape_def.filter.categoryBits=b.group;shape_def.filter.maskBits=b.mask;
    auto body_def=b2DefaultBodyDef();
    body_def.type=native_motion(b.motion);body_def.position=native(state.pose.position);
    body_def.rotation=b2MakeRot(state.pose.angle);
    body_def.linearDamping=b.linear_damping;body_def.angularDamping=b.angular_damping;
    body_def.userData=reinterpret_cast<void *>(uintptr_t(slot)+1);
    const auto body=b2CreateBody(c.world,&body_def);
    if(B2_IS_NULL(body))return false;
    const auto shape=create_shape(body,shape_def,g);
    if(B2_IS_NULL(shape)||(dynamic&&(!positive_finite(b2Body_GetMass(body))||!positive_finite(b2Body_GetRotationalInertia(body))))){
        b2DestroyBody(body);return false;
    }
    if(b.motion!=Motion::static_body){
        b2Body_SetLinearVelocity(body,native(state.velocity.linear));
        b2Body_SetAngularVelocity(body,state.velocity.angular);
    }
    c.bodies[slot]=body;
    if(sensor)c.sensor_slots[c.sensor_count++]=slot;
    else if(track_solid)c.contact_slots[c.contact_count++]=slot;
    wake_near(c,body);
    return true;
}

} // namespace
void wake_near(Context &c,b2BodyId body){
    if(!c.stepped)return;
    b2ShapeId shape{};
    if(b2Body_GetShapes(body,&shape,1)!=1||b2Shape_IsSensor(shape))return;
    const auto filter=b2Shape_GetFilter(shape);
    WakeQuery query{body};
    // Do not mutate the broadphase inside its callback: waking a sleeping
    // dynamic body changes solver sets, not its shape proxy.
    b2World_OverlapAABB(c.world,b2Shape_GetAABB(shape),{filter.categoryBits,filter.maskBits},wake_candidate,&query);
}
bool add(void *opaque,uint32_t slot,const RigidBody2D &b,const Collider2D &s,const BodyState2D &state,bool sensor){
    auto &c=*static_cast<Context *>(opaque);
    if(!collider2d_valid(s))return false;
    Geometry g{};
    switch(s.shape){
        case Shape2D::box:g.type=b2_polygonShape;g.polygon=b2MakeBox(s.dimensions.x,s.dimensions.y);break;
        case Shape2D::circle:g.type=b2_circleShape;g.circle={{},s.dimensions.x};break;
        case Shape2D::edge:{
            g.type=b2_segmentShape;g.segment={{-s.dimensions.x,0},{s.dimensions.x,0}};
            const float length_squared=b2DistanceSquared(g.segment.point1,g.segment.point2);
            if(!isfinite(length_squared)||length_squared<=native_linear_slop*native_linear_slop)return false;
            break;
        }
        default:return false;
    }
    return add_geometry(c,slot,b,state,sensor,g);
}
bool add_polygon(void *opaque,uint32_t slot,const RigidBody2D &b,const BodyState2D &state,const Polygon2D &p,bool sensor){
    auto &c=*static_cast<Context *>(opaque);
    Geometry g{};g.type=b2_polygonShape;
    return polygon_geometry(c,p,&g.polygon)&&add_geometry(c,slot,b,state,sensor,g);
}
} // namespace veingine::physics::box2d3_detail
