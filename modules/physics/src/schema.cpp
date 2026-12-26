#include "veingine/physics/schema.hpp"
#include "veingine/assets/mesh.hpp"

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
constexpr schema::Property velocity_fields[]{
    VECTOR(Velocity3D,"linear.x","Linear X (m/s)",linear,x),VECTOR(Velocity3D,"linear.y","Linear Y (m/s)",linear,y),
    VECTOR(Velocity3D,"linear.z","Linear Z (m/s)",linear,z),VECTOR(Velocity3D,"angular.x","Angular X (rad/s)",angular,x),
    VECTOR(Velocity3D,"angular.y","Angular Y (rad/s)",angular,y),VECTOR(Velocity3D,"angular.z","Angular Z (rad/s)",angular,z)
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
bool valid_body(const void *p){return p&&rigid_body_valid(*static_cast<const RigidBody3D *>(p));}
bool valid_collider(const void *p){return p&&collider_valid(*static_cast<const Collider3D *>(p));}
bool valid_mesh(const void *p){return p&&static_cast<const MeshColliderSource3D *>(p)->path[0]!=0;}
bool valid_velocity(const void *p){return p&&velocity_valid(*static_cast<const Velocity3D *>(p));}
bool valid_load(const void *p){return p&&load_valid(*static_cast<const Load3D *>(p));}
bool valid_constraint(const void *p){return p&&constraint_valid(*static_cast<const Constraint3D *>(p));}
constexpr Velocity3D rest{};
constexpr Load3D unloaded{};
constexpr schema::Schema body{"physics.body3d","Rigid body 3D",body_fields,nullptr,
    {sizeof(RigidBody3D),alignof(RigidBody3D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(body_fields)/sizeof(*body_fields)),false,valid_body};
constexpr schema::Schema collider{"physics.collider3d","Collider 3D",collider_fields,nullptr,
    {sizeof(Collider3D),alignof(Collider3D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(collider_fields)/sizeof(*collider_fields)),false,valid_collider};
constexpr schema::Schema mesh{"physics.mesh_collider_source3d","Collision mesh source",mesh_fields,nullptr,
    {sizeof(MeshColliderSource3D),alignof(MeshColliderSource3D),ecs::ECS_SPARSE},uint32_t(sizeof(mesh_fields)/sizeof(*mesh_fields)),false,valid_mesh};
constexpr schema::Schema compound_child{"physics.compound_child3d","Compound collider child",nullptr,nullptr,{0,1,ecs::ECS_SPARSE},0,false};
constexpr schema::Schema velocity{"physics.velocity3d","Velocity 3D",velocity_fields,&rest,
    {sizeof(Velocity3D),alignof(Velocity3D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(velocity_fields)/sizeof(*velocity_fields)),false,valid_velocity};
constexpr schema::Schema constraint{"physics.constraint3d","Constraint 3D",constraint_fields,nullptr,
    {sizeof(Constraint3D),alignof(Constraint3D),ecs::ECS_SPARSE},uint32_t(sizeof(constraint_fields)/sizeof(*constraint_fields)),false,valid_constraint};
constexpr schema::Schema load{"physics.load3d","Fixed-step load 3D",load_fields,&unloaded,
    {sizeof(Load3D),alignof(Load3D),ecs::ECS_SPARSE},uint32_t(sizeof(load_fields)/sizeof(*load_fields)),false,valid_load};
}
const schema::Schema &rigid_body_schema(){return body;}
const schema::Schema &collider_schema(){return collider;}
const schema::Schema &mesh_collider_source_schema(){return mesh;}
const schema::Schema &compound_child_schema(){return compound_child;}
const schema::Schema &velocity_schema(){return velocity;}
const schema::Schema &load_schema(){return load;}
const schema::Schema &constraint_schema(){return constraint;}
} // namespace veingine::physics
