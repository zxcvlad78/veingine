#include "veingine/physics/schema.hpp"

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
    {"convex_margin","Box convex margin (m)",schema::PropertyType::f32,offsetof(Collider3D,convex_margin),0}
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
#undef VECTOR
bool valid_body(const void *p){return p&&rigid_body_valid(*static_cast<const RigidBody3D *>(p));}
bool valid_collider(const void *p){return p&&collider_valid(*static_cast<const Collider3D *>(p));}
bool valid_velocity(const void *p){return p&&velocity_valid(*static_cast<const Velocity3D *>(p));}
bool valid_load(const void *p){return p&&load_valid(*static_cast<const Load3D *>(p));}
constexpr Velocity3D rest{};
constexpr Load3D unloaded{};
constexpr schema::Schema body{"physics.body3d","Rigid body 3D",body_fields,nullptr,
    {sizeof(RigidBody3D),alignof(RigidBody3D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(body_fields)/sizeof(*body_fields)),false,valid_body};
constexpr schema::Schema collider{"physics.collider3d","Collider 3D",collider_fields,nullptr,
    {sizeof(Collider3D),alignof(Collider3D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(collider_fields)/sizeof(*collider_fields)),false,valid_collider};
constexpr schema::Schema velocity{"physics.velocity3d","Velocity 3D",velocity_fields,&rest,
    {sizeof(Velocity3D),alignof(Velocity3D),ecs::ECS_ARCHETYPE},uint32_t(sizeof(velocity_fields)/sizeof(*velocity_fields)),false,valid_velocity};
constexpr schema::Schema load{"physics.load3d","Fixed-step load 3D",load_fields,&unloaded,
    {sizeof(Load3D),alignof(Load3D),ecs::ECS_SPARSE},uint32_t(sizeof(load_fields)/sizeof(*load_fields)),false,valid_load};
}
const schema::Schema &rigid_body_schema(){return body;}
const schema::Schema &collider_schema(){return collider;}
const schema::Schema &velocity_schema(){return velocity;}
const schema::Schema &load_schema(){return load;}
} // namespace veingine::physics
