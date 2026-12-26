#include "veingine/physics/schema.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/chain2d.hpp"

namespace veingine::physics {
namespace {
#define BODY(key,label,type,field) {key,label,schema::PropertyType::type,offsetof(RigidBody3D,field),0}
constexpr schema::Property body_fields[]{
    BODY("motion","Motion kind",u32,motion),BODY("mass","Mass (kg)",f32,mass),
    BODY("friction","Friction",f32,friction),BODY("restitution","Restitution",f32,restitution),
    BODY("linear_damping","Linear damping",f32,linear_damping),BODY("angular_damping","Angular damping",f32,angular_damping),
    BODY("group","Collision group",u32,group),BODY("mask","Collision mask",u32,mask)
};
#undef BODY
#define VECTOR(T,key,label,vector,axis) {key,label,schema::PropertyType::f32,offsetof(T,vector)+offsetof(scene::Vec3,axis),0}
constexpr schema::Property collider_fields[]{
    {"shape","Shape kind",schema::PropertyType::u32,offsetof(Collider3D,shape),0},
    VECTOR(Collider3D,"dimensions.x","Dimension X (m)",dimensions,x),
    VECTOR(Collider3D,"dimensions.y","Dimension Y (m)",dimensions,y),
    VECTOR(Collider3D,"dimensions.z","Dimension Z (m)",dimensions,z),
    {"convex_margin","Convex margin (m)",schema::PropertyType::f32,offsetof(Collider3D,convex_margin),0}
};
constexpr schema::Property mesh_fields[]{
    {"path","Collision mesh",schema::PropertyType::text,offsetof(MeshColliderSource3D,path),mesh_collider_path_capacity,assets::mesh_asset_kind},
    {"variant","Asset variant",schema::PropertyType::u64,offsetof(MeshColliderSource3D,variant),0}
};
constexpr schema::Property chain_fields[]{
    {"path","Terrain chain",schema::PropertyType::text,offsetof(ChainColliderSource2D,path),mesh_collider_path_capacity,assets::chain2d_asset_kind},
    {"variant","Asset variant",schema::PropertyType::u64,offsetof(ChainColliderSource2D,variant),0}
};
constexpr schema::Property velocity_fields[]{
    VECTOR(Velocity3D,"linear.x","Linear X (m/s)",linear,x),VECTOR(Velocity3D,"linear.y","Linear Y (m/s)",linear,y),
    VECTOR(Velocity3D,"linear.z","Linear Z (m/s)",linear,z),VECTOR(Velocity3D,"angular.x","Angular X (rad/s)",angular,x),
    VECTOR(Velocity3D,"angular.y","Angular Y (rad/s)",angular,y),VECTOR(Velocity3D,"angular.z","Angular Z (rad/s)",angular,z)
};
constexpr schema::Property ccd_fields[]{
    {"motion_threshold","CCD translation threshold (m)",schema::PropertyType::f32,offsetof(Ccd3D,motion_threshold),0},
    {"swept_radius","CCD swept sphere radius (m)",schema::PropertyType::f32,offsetof(Ccd3D,swept_radius),0}
};
constexpr schema::Property load_fields[]{
    VECTOR(Load3D,"force.x","Force X (N)",force,x),VECTOR(Load3D,"force.y","Force Y (N)",force,y),
    VECTOR(Load3D,"force.z","Force Z (N)",force,z),VECTOR(Load3D,"torque.x","Torque X (N*m)",torque,x),
    VECTOR(Load3D,"torque.y","Torque Y (N*m)",torque,y),VECTOR(Load3D,"torque.z","Torque Z (N*m)",torque,z),
    VECTOR(Load3D,"impulse.x","Impulse X (N*s)",impulse,x),VECTOR(Load3D,"impulse.y","Impulse Y (N*s)",impulse,y),
    VECTOR(Load3D,"impulse.z","Impulse Z (N*s)",impulse,z),VECTOR(Load3D,"angular_impulse.x","Angular impulse X (N*m*s)",angular_impulse,x),
    VECTOR(Load3D,"angular_impulse.y","Angular impulse Y (N*m*s)",angular_impulse,y),
    VECTOR(Load3D,"angular_impulse.z","Angular impulse Z (N*m*s)",angular_impulse,z)
};
#define ROTATION(key,label,vector,axis) {key,label,schema::PropertyType::f32,offsetof(Constraint3D,vector)+offsetof(scene::Quaternion,axis),0}
constexpr schema::Property constraint_fields[]{
    {"kind","Constraint kind",schema::PropertyType::u32,offsetof(Constraint3D,kind),0},
    {"collide_connected","Connected bodies collide",schema::PropertyType::boolean,offsetof(Constraint3D,collide_connected),0},
    VECTOR(Constraint3D,"anchor_a.x","Anchor A X (m)",anchor_a,x),VECTOR(Constraint3D,"anchor_a.y","Anchor A Y (m)",anchor_a,y),VECTOR(Constraint3D,"anchor_a.z","Anchor A Z (m)",anchor_a,z),
    VECTOR(Constraint3D,"anchor_b.x","Anchor B X (m)",anchor_b,x),VECTOR(Constraint3D,"anchor_b.y","Anchor B Y (m)",anchor_b,y),VECTOR(Constraint3D,"anchor_b.z","Anchor B Z (m)",anchor_b,z),
    ROTATION("rotation_a.x","Frame A rotation X",rotation_a,x),ROTATION("rotation_a.y","Frame A rotation Y",rotation_a,y),ROTATION("rotation_a.z","Frame A rotation Z",rotation_a,z),ROTATION("rotation_a.w","Frame A rotation W",rotation_a,w),
    ROTATION("rotation_b.x","Frame B rotation X",rotation_b,x),ROTATION("rotation_b.y","Frame B rotation Y",rotation_b,y),ROTATION("rotation_b.z","Frame B rotation Z",rotation_b,z),ROTATION("rotation_b.w","Frame B rotation W",rotation_b,w)
};
#undef ROTATION
#undef VECTOR
#define V2(T,key,label,vector,axis) {key,label,schema::PropertyType::f32,offsetof(T,vector)+offsetof(Vec2,axis),0}
#define F2(T,key,label,field) {key,label,schema::PropertyType::f32,offsetof(T,field),0}
constexpr schema::Property collider2d_fields[]{
    {"shape","Shape kind",schema::PropertyType::u32,offsetof(Collider2D,shape),0},
    V2(Collider2D,"dimensions.x","Dimension X (m)",dimensions,x),V2(Collider2D,"dimensions.y","Dimension Y (m)",dimensions,y)
};
constexpr schema::Property polygon2d_fields[]{
    {"count","Vertex count",schema::PropertyType::u32,offsetof(Polygon2D,count),0},
    V2(Polygon2D,"vertices.0.x","Vertex 1 X (m)",vertices[0],x),V2(Polygon2D,"vertices.0.y","Vertex 1 Y (m)",vertices[0],y),
    V2(Polygon2D,"vertices.1.x","Vertex 2 X (m)",vertices[1],x),V2(Polygon2D,"vertices.1.y","Vertex 2 Y (m)",vertices[1],y),
    V2(Polygon2D,"vertices.2.x","Vertex 3 X (m)",vertices[2],x),V2(Polygon2D,"vertices.2.y","Vertex 3 Y (m)",vertices[2],y),
    V2(Polygon2D,"vertices.3.x","Vertex 4 X (m)",vertices[3],x),V2(Polygon2D,"vertices.3.y","Vertex 4 Y (m)",vertices[3],y),
    V2(Polygon2D,"vertices.4.x","Vertex 5 X (m)",vertices[4],x),V2(Polygon2D,"vertices.4.y","Vertex 5 Y (m)",vertices[4],y),
    V2(Polygon2D,"vertices.5.x","Vertex 6 X (m)",vertices[5],x),V2(Polygon2D,"vertices.5.y","Vertex 6 Y (m)",vertices[5],y),
    V2(Polygon2D,"vertices.6.x","Vertex 7 X (m)",vertices[6],x),V2(Polygon2D,"vertices.6.y","Vertex 7 Y (m)",vertices[6],y),
    V2(Polygon2D,"vertices.7.x","Vertex 8 X (m)",vertices[7],x),V2(Polygon2D,"vertices.7.y","Vertex 8 Y (m)",vertices[7],y)
};
static_assert(sizeof(polygon2d_fields)/sizeof(*polygon2d_fields)==1+2*polygon2d_vertex_limit);
constexpr schema::Property velocity2d_fields[]{
    V2(Velocity2D,"linear.x","Linear X (m/s)",linear,x),V2(Velocity2D,"linear.y","Linear Y (m/s)",linear,y),
    F2(Velocity2D,"angular","Angular (rad/s)",angular)
};
constexpr schema::Property load2d_fields[]{
    V2(Load2D,"force.x","Force X (N)",force,x),V2(Load2D,"force.y","Force Y (N)",force,y),
    V2(Load2D,"impulse.x","Impulse X (N*s)",impulse,x),V2(Load2D,"impulse.y","Impulse Y (N*s)",impulse,y),
    F2(Load2D,"torque","Torque (N*m)",torque),F2(Load2D,"angular_impulse","Angular impulse (N*m*s)",angular_impulse)
};
constexpr schema::Property constraint2d_fields[]{
    {"kind","Constraint kind",schema::PropertyType::u32,offsetof(Constraint2D,kind),0},
    {"collide_connected","Connected bodies collide",schema::PropertyType::boolean,offsetof(Constraint2D,collide_connected),0},
    {"enable_limit","Enable hinge limits",schema::PropertyType::boolean,offsetof(Constraint2D,enable_limit),0},
    {"enable_motor","Enable motor",schema::PropertyType::boolean,offsetof(Constraint2D,enable_motor),0},
    V2(Constraint2D,"anchor_a.x","Anchor A X (m)",anchor_a,x),V2(Constraint2D,"anchor_a.y","Anchor A Y (m)",anchor_a,y),
    V2(Constraint2D,"anchor_b.x","Anchor B X (m)",anchor_b,x),V2(Constraint2D,"anchor_b.y","Anchor B Y (m)",anchor_b,y),
    F2(Constraint2D,"length","Distance (m)",length),F2(Constraint2D,"reference_angle","Reference angle (rad)",reference_angle),
    F2(Constraint2D,"lower_angle","Lower limit (rad)",lower_angle),F2(Constraint2D,"upper_angle","Upper limit (rad)",upper_angle),
    F2(Constraint2D,"motor_speed","Motor speed (rad/s)",motor_speed),F2(Constraint2D,"max_motor_torque","Maximum motor torque (N*m)",max_motor_torque)
};
#undef F2
#undef V2
bool valid_body2d(const void *p){
    return p&&rigid_body2d_valid(*static_cast<const RigidBody2D *>(p));
}
bool valid_polygon2d(const void *p){return p&&polygon2d_valid(*static_cast<const Polygon2D *>(p));}
bool valid_collider2d(const void *p){return p&&collider2d_valid(*static_cast<const Collider2D *>(p));}
bool valid_velocity2d(const void *p){return p&&velocity2d_valid(*static_cast<const Velocity2D *>(p));}
bool valid_load2d(const void *p){return p&&load2d_valid(*static_cast<const Load2D *>(p));}
bool valid_body(const void *p){return p&&rigid_body_valid(*static_cast<const RigidBody3D *>(p));}
bool valid_collider(const void *p){return p&&collider_valid(*static_cast<const Collider3D *>(p));}
bool valid_chain(const void *p){return p&&static_cast<const ChainColliderSource2D *>(p)->path[0]!=0;}
bool valid_mesh(const void *p){return p&&static_cast<const MeshColliderSource3D *>(p)->path[0]!=0;}
bool valid_velocity(const void *p){return p&&velocity_valid(*static_cast<const Velocity3D *>(p));}
bool valid_ccd(const void *p){return p&&ccd_valid(*static_cast<const Ccd3D *>(p));}
bool valid_load(const void *p){return p&&load_valid(*static_cast<const Load3D *>(p));}
bool valid_constraint2d(const void *p){return p&&constraint2d_valid(*static_cast<const Constraint2D *>(p));}
bool valid_constraint(const void *p){return p&&constraint_valid(*static_cast<const Constraint3D *>(p));}
constexpr Velocity3D rest{};
constexpr Load3D unloaded{};
constexpr schema::Schema body{"physics.body3d","Rigid body 3D",body_fields,nullptr,
    {sizeof(RigidBody3D),alignof(RigidBody3D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(body_fields)/sizeof(*body_fields)),false,valid_body};
constexpr schema::Schema collider{"physics.collider3d","Collider 3D",collider_fields,nullptr,
    {sizeof(Collider3D),alignof(Collider3D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(collider_fields)/sizeof(*collider_fields)),false,valid_collider};
constexpr schema::Schema mesh{"physics.mesh_collider_source3d","Collision mesh source",mesh_fields,nullptr,
    {sizeof(MeshColliderSource3D),alignof(MeshColliderSource3D),ecs::ECS_SPARSE},uint32_t(sizeof(mesh_fields)/sizeof(*mesh_fields)),false,valid_mesh};
constexpr schema::Schema chain{"physics.chain_collider_source2d","Terrain chain source",chain_fields,nullptr,
    {sizeof(ChainColliderSource2D),alignof(ChainColliderSource2D),ecs::ECS_SPARSE},uint32_t(sizeof(chain_fields)/sizeof(*chain_fields)),false,valid_chain};
constexpr schema::Schema compound_child{"physics.compound_child3d","Compound collider child",nullptr,nullptr,{0,1,ecs::ECS_SPARSE},0,false};
constexpr schema::Schema velocity{"physics.velocity3d","Velocity 3D",velocity_fields,&rest,
    {sizeof(Velocity3D),alignof(Velocity3D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(velocity_fields)/sizeof(*velocity_fields)),false,valid_velocity};
constexpr schema::Schema constraint{"physics.constraint3d","Constraint 3D",constraint_fields,nullptr,
    {sizeof(Constraint3D),alignof(Constraint3D),ecs::ECS_SPARSE},uint32_t(sizeof(constraint_fields)/sizeof(*constraint_fields)),false,valid_constraint};
constexpr schema::Schema load{"physics.load3d","Fixed-step load 3D",load_fields,&unloaded,
    {sizeof(Load3D),alignof(Load3D),ecs::ECS_SPARSE},uint32_t(sizeof(load_fields)/sizeof(*load_fields)),false,valid_load};
constexpr schema::Schema ccd{"physics.ccd3d","Rigid body CCD 3D",ccd_fields,nullptr,{sizeof(Ccd3D),alignof(Ccd3D),ecs::ECS_SPARSE},uint32_t(sizeof(ccd_fields)/sizeof(*ccd_fields)),false,valid_ccd};
constexpr schema::Schema sensor{"physics.sensor3d","3D sensor",nullptr,nullptr,{0,1,ecs::ECS_SPARSE},0,false};
constexpr schema::Schema ccd_linear_cast{"physics.ccd_linear_cast3d","3D full-shape linear cast CCD",nullptr,nullptr,{0,1,ecs::ECS_SPARSE},0,false};
constexpr schema::Schema ccd2d{"physics.ccd2d","2D dynamic continuous collision",nullptr,nullptr,{0,1,ecs::ECS_SPARSE},0,false};
constexpr schema::Schema constraint2d{"physics.constraint2d","Constraint 2D",constraint2d_fields,nullptr,{sizeof(Constraint2D),alignof(Constraint2D),ecs::ECS_SPARSE},uint32_t(sizeof(constraint2d_fields)/sizeof(*constraint2d_fields)),false,valid_constraint2d};
constexpr schema::Schema compound_child2d{"physics.compound_child2d","2D compound fixture child",nullptr,nullptr,{0,1,ecs::ECS_SPARSE},0,false};
constexpr schema::Schema sensor2d{"physics.sensor2d","2D sensor",nullptr,nullptr,{0,1,ecs::ECS_SPARSE},0,false};
constexpr Velocity2D rest2d{};
constexpr Load2D unloaded2d{};
constexpr schema::Schema body2d{"physics.body2d","Rigid body 2D",body_fields,nullptr,
    {sizeof(RigidBody2D),alignof(RigidBody2D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(body_fields)/sizeof(*body_fields)),false,valid_body2d};
constexpr schema::Schema collider2d{"physics.collider2d","Collider 2D",collider2d_fields,nullptr,
    {sizeof(Collider2D),alignof(Collider2D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(collider2d_fields)/sizeof(*collider2d_fields)),false,valid_collider2d};
constexpr schema::Schema polygon2d{"physics.polygon2d","Convex polygon 2D",polygon2d_fields,nullptr,
    {sizeof(Polygon2D),alignof(Polygon2D),ecs::ECS_SPARSE},uint32_t(sizeof(polygon2d_fields)/sizeof(*polygon2d_fields)),false,valid_polygon2d};
constexpr schema::Schema velocity2d{"physics.velocity2d","Velocity 2D",velocity2d_fields,&rest2d,
    {sizeof(Velocity2D),alignof(Velocity2D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(velocity2d_fields)/sizeof(*velocity2d_fields)),false,valid_velocity2d};
constexpr schema::Schema load2d{"physics.load2d","Fixed-step load 2D",load2d_fields,&unloaded2d,
    {sizeof(Load2D),alignof(Load2D),ecs::ECS_SPARSE},uint32_t(sizeof(load2d_fields)/sizeof(*load2d_fields)),false,valid_load2d};

}
const schema::Schema &rigid_body_schema(){return body;}
const schema::Schema &collider_schema(){return collider;}
const schema::Schema &mesh_collider_source_schema(){return mesh;}
const schema::Schema &compound_child_schema(){return compound_child;}
const schema::Schema &velocity_schema(){return velocity;}
const schema::Schema &load_schema(){return load;}
const schema::Schema &constraint_schema(){return constraint;}
const schema::Schema &rigid_body2d_schema(){return body2d;}
const schema::Schema &collider2d_schema(){return collider2d;}
const schema::Schema &velocity2d_schema(){return velocity2d;}
const schema::Schema &load2d_schema(){return load2d;}
const schema::Schema &sensor2d_schema(){return sensor2d;}
const schema::Schema &sensor_schema(){return sensor;}
const schema::Schema &ccd_schema(){return ccd;}
const schema::Schema &ccd_linear_cast_schema(){return ccd_linear_cast;}
const schema::Schema &ccd2d_schema(){return ccd2d;}
const schema::Schema &constraint2d_schema(){return constraint2d;}
const schema::Schema &compound_child2d_schema(){return compound_child2d;}
const schema::Schema &polygon2d_schema(){return polygon2d;}
const schema::Schema &chain_collider_source2d_schema(){return chain;}
} // namespace veingine::physics
