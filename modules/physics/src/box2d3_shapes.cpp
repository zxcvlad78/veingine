#include "box2d3_internal.hpp"
#include "polygon_geometry2d.hpp"
#include <float.h>
#include <math.h>

namespace veingine::physics::box2d3_detail {
// Cold native shape admission; the actual SDK owns all resident geometry.
// One temporary descriptor, no per-body duplicate geometry storage.
struct Geometry {
    b2ShapeType type{};
    b2Polygon polygon{};
    b2Circle circle{};
    b2Segment segment{};
};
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
bool density_for_mass(double mass,float expected,float *out){
    if(!isfinite(mass)||mass<=0)return false;
    const double density=double(expected)/mass;
    if(!isfinite(density)||density<FLT_MIN||density>FLT_MAX)return false;
    *out=float(density);return true;
}
bool single_density(const Geometry &g,float mass,float *out){
    if(g.type==b2_segmentShape)return false;
    const auto unit=shape_mass(g,1);
    if(!usable_mass(unit)||!density_for_mass(unit.mass,mass,out))return false;
    const auto actual=shape_mass(g,*out);
    float inertia{};
    if(!usable_mass(actual,&inertia)||fabsf(actual.mass-mass)>mass*1e-4f)return false;
    if(g.type==b2_polygonShape)return accurate_polygon_inertia(g.polygon,*out,actual,inertia);
    // Offset circles need the same representability check as polygons.
    if(g.circle.center.x==0&&g.circle.center.y==0)return true;
    const b2Circle centered{{},g.circle.radius};
    const float ref=b2ComputeCircleMass(&centered,*out).rotationalInertia;
    return positive_finite(ref)&&fabsf(inertia-ref)<=ref*inertia_relative_error;
}
bool compound_density(const Geometry *g,uint32_t count,float expected,float *out){
    double unit_mass=0;
    for(uint32_t i=0;i<count;++i){
        if(g[i].type==b2_segmentShape)return false;
        const auto m=shape_mass(g[i],1);
        if(!positive_finite(m.mass))return false;
        unit_mass+=m.mass;
    }
    if(!density_for_mass(unit_mass,expected,out))return false;
    // SDK inserts fixtures at the head; b2UpdateBodyMassData accumulates
    // in reverse author order. Validate exact float accumulation before
    // any native body/shape is created.
    float mass=0,inertia=0; b2Vec2 weighted{};
    for(uint32_t i=count;i>0;--i){
        const auto m=shape_mass(g[i-1],*out);
        if(!positive_finite(m.mass)||!positive_finite(m.rotationalInertia)||
           !isfinite(m.center.x)||!isfinite(m.center.y))return false;
        mass+=m.mass;weighted=b2MulAdd(weighted,m.mass,m.center);inertia+=m.rotationalInertia;
    }
    if(!positive_finite(mass)||!isfinite(1.f/mass)||fabsf(mass-expected)>expected*1e-4f)return false;
    const auto center=b2MulSV(1.f/mass,weighted);
    inertia-=mass*b2Dot(center,center);
    if(!isfinite(center.x)||!isfinite(center.y)||!positive_finite(inertia)||!isfinite(1.f/inertia))return false;
    if(center.x==0&&center.y==0)return true;
    // Re-evaluate the same SDK shape integrals about the aggregate COM.
    // These are origin inertias in the translated frame, already summed.
    double reference=0;
    const b2Transform shift{{-center.x,-center.y},{1,0}};
    for(uint32_t i=0;i<count;++i){
        const auto &shape=g[i]; b2MassData local{};
        if(shape.type==b2_circleShape){auto circle=shape.circle;circle.center=b2Sub(circle.center,center);local=b2ComputeCircleMass(&circle,*out);}
        else{const auto polygon=b2TransformPolygon(shift,&shape.polygon);local=b2ComputePolygonMass(&polygon,*out);}
        if(!positive_finite(local.rotationalInertia))return false;
        reference+=local.rotationalInertia;
    }
    return isfinite(reference)&&reference>0&&fabs(double(inertia)-reference)<=reference*inertia_relative_error;
}
bool add_geometries(Context &c,uint32_t slot,const RigidBody2D &b,const BodyState2D &state,bool sensor,const Geometry *g,uint32_t count,bool compound){
    if(slot>=c.capacity||live(c,slot)||!rigid_body2d_valid(b)||!count)return false;
    const bool dynamic=b.motion==Motion::dynamic_body;
    auto shape_def=b2DefaultShapeDef();shape_def.density=0;shape_def.updateBodyMass=count==1;
    if(dynamic&&!(count==1?single_density(*g,b.mass,&shape_def.density):compound_density(g,count,b.mass,&shape_def.density)))return false;
    const bool track_solid=c.contact_tracking&&dynamic&&!sensor;
    if((sensor&&!reserve_sensor(c))||(track_solid&&!reserve_contact(c)))return false;
    shape_def.isSensor=sensor;
    // 3.1.1 requires events enabled on BOTH the sensing shape and its
    // visitor. A later sensor can observe an already admitted solid.
    shape_def.enableSensorEvents=true;

    shape_def.material.friction=b.friction;shape_def.material.restitution=b.restitution;
    shape_def.filter.categoryBits=b.group;shape_def.filter.maskBits=b.mask;
    const auto body=create_native_body(c,slot,b,state,compound?RootKind::compound:RootKind::primitive);
    if(B2_IS_NULL(body))return false;
    b2ShapeId shape{};
    for(uint32_t i=0;i<count;++i){
        shape=create_shape(body,shape_def,g[i]);
        if(B2_IS_NULL(shape)){b2DestroyBody(body);return false;}
    }
    if(count>1)b2Body_ApplyMassFromShapes(body);
    if(dynamic&&(!positive_finite(b2Body_GetMass(body))||!positive_finite(b2Body_GetRotationalInertia(body)))){
        b2DestroyBody(body);return false;
    }
    set_native_velocity(body,b.motion,state.velocity);
    c.bodies[slot]=body;
    // SDK head shape is the last created fixture; its user-data owns the
    // root dense index. No per-root secondary index array.
    if(sensor){b2Shape_SetUserData(shape,reinterpret_cast<void *>(uintptr_t(c.sensor_count)+1));c.sensor_slots[c.sensor_count++]=slot;}
    else if(track_solid){b2Shape_SetUserData(shape,reinterpret_cast<void *>(uintptr_t(c.contact_count)+1));c.contact_slots[c.contact_count++]=slot;}
    if(compound){++c.compound_roots;c.compound_children+=count;if(count>1)++c.multi_shape_bodies;}
    wake_near(c,body);
    return true;
}

} // namespace
b2BodyId create_native_body(Context &c,uint32_t slot,const RigidBody2D &b,const BodyState2D &state,RootKind kind){
    auto def=b2DefaultBodyDef();def.type=native_motion(b.motion);def.position=native(state.pose.position);
    def.rotation=b2MakeRot(state.pose.angle);def.linearDamping=b.linear_damping;def.angularDamping=b.angular_damping;
    def.userData=body_key(slot,kind);
    return b2CreateBody(c.world,&def);
}
void set_native_velocity(b2BodyId body,Motion motion,const Velocity2D &velocity){
    if(motion==Motion::static_body)return;
    b2Body_SetLinearVelocity(body,native(velocity.linear));b2Body_SetAngularVelocity(body,velocity.angular);
}
void wake_near(Context &c,b2BodyId body){
    if(!c.stepped)return;
    b2ShapeId single{},*shapes{};
    const int count=root_shapes(c,body,&single,&shapes);
    if(!count||b2Shape_IsSensor(shapes[0]))return;
    WakeQuery query{body};
    // Waking changes solver sets, not proxy data: visit each actual child.
    for(int i=0;i<count;++i){
        const auto filter=b2Shape_GetFilter(shapes[i]);
        b2World_OverlapAABB(c.world,b2Shape_GetAABB(shapes[i]),{filter.categoryBits,filter.maskBits},wake_candidate,&query);
    }
}
namespace {
bool make_geometry(Context &c,const BackendCompoundChild2D &child,Geometry *g){
    const auto &s=child.collider;const auto &local=child.local;
    if(!collider2d_valid(s)||!isfinite(local.position.x)||!isfinite(local.position.y)||!isfinite(local.angle))return false;
    const b2Transform transform{native(local.position),b2MakeRot(local.angle)};
    switch(s.shape){
        case Shape2D::box:
            if(child.polygon)return false;
            g->type=b2_polygonShape;
            g->polygon=local.angle==0&&local.position.x==0&&local.position.y==0?
                b2MakeBox(s.dimensions.x,s.dimensions.y):b2MakeOffsetBox(s.dimensions.x,s.dimensions.y,transform.p,transform.q);
            return true;
        case Shape2D::circle:
            if(child.polygon)return false;
            g->type=b2_circleShape;g->circle={transform.p,s.dimensions.x};return true;
        case Shape2D::edge:{
            if(child.polygon)return false;
            g->type=b2_segmentShape;
            g->segment={b2TransformPoint(transform,{-s.dimensions.x,0}),b2TransformPoint(transform,{s.dimensions.x,0})};
            const float length_squared=b2DistanceSquared(g->segment.point1,g->segment.point2);
            return isfinite(length_squared)&&length_squared>native_linear_slop*native_linear_slop;
        }
        case Shape2D::polygon:{
            if(!child.polygon)return false;
            g->type=b2_polygonShape;
            if(local.angle==0&&local.position.x==0&&local.position.y==0)return polygon_geometry(c,*child.polygon,&g->polygon);
            Polygon2D transformed{};
            return detail::polygon_local2(*child.polygon,local,&transformed)&&polygon_geometry(c,transformed,&g->polygon);
        }
        default:return false;
    }
}
}
bool add(void *opaque,uint32_t slot,const RigidBody2D &b,const Collider2D &s,const BodyState2D &state,bool sensor){
    auto &c=*static_cast<Context *>(opaque);Geometry g{};
    return make_geometry(c,{s,{},nullptr},&g)&&add_geometries(c,slot,b,state,sensor,&g,1,false);
}
bool add_polygon(void *opaque,uint32_t slot,const RigidBody2D &b,const BodyState2D &state,const Polygon2D &p,bool sensor){
    auto &c=*static_cast<Context *>(opaque);Geometry g{};
    return make_geometry(c,{{Shape2D::polygon,{}},{},&p},&g)&&add_geometries(c,slot,b,state,sensor,&g,1,false);
}
bool add_compound(void *opaque,uint32_t slot,const RigidBody2D &b,const BodyState2D &state,const BackendCompoundChild2D *children,uint32_t count,bool sensor){
    auto &c=*static_cast<Context *>(opaque);
    if(!children||!count||slot>=c.capacity||live(c,slot)||c.compound_roots>=c.compounds.max_compounds||
       count>c.compounds.max_children_per_body||count>c.compounds.max_children-c.compound_children)return false;
    if(!reserve_buffer(c.geometry_scratch,c.geometry_capacity,count,c.compounds.max_children_per_body)||
       (count>1&&!reserve_buffer(c.shape_scratch,c.shape_scratch_capacity,count,c.compounds.max_children_per_body)))return false;
    for(uint32_t i=0;i<count;++i)if(!make_geometry(c,children[i],c.geometry_scratch+i))return false;
    return add_geometries(c,slot,b,state,sensor,c.geometry_scratch,count,true);
}
} // namespace veingine::physics::box2d3_detail
