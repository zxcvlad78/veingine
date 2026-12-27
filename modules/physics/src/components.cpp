#include "veingine/physics/components.hpp"
#include "veingine/physics/schema.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
#include <float.h>

namespace veingine::physics {
ecs::EcsStatus physics_register(ecs::EcsWorld *w,const scene::SceneComponents &scene_ids,PhysicsComponents *out) {
    if(!out||!scene::scene_components_valid(w,scene_ids))return ecs::ECS_INVALID;
    const ecs::EcsComponentDesc descs[]{
        rigid_body_schema().storage,collider_schema().storage,velocity_schema().storage,load_schema().storage,
        constraint_schema().storage,{sizeof(ConstraintBodies3D),alignof(ConstraintBodies3D),ecs::ECS_SPARSE},mesh_collider_source_schema().storage,compound_child_schema().storage,
        rigid_body2d_schema().storage,collider2d_schema().storage,velocity2d_schema().storage,load2d_schema().storage,sensor2d_schema().storage,sensor_schema().storage,ccd_schema().storage,ccd2d_schema().storage,constraint2d_schema().storage,compound_child2d_schema().storage,polygon2d_schema().storage,chain_collider_source2d_schema().storage,ccd_linear_cast_schema().storage
    };
    static_assert(sizeof(descs)/sizeof(*descs)==physics_component_count);
    const scene::Transform identity{};
    const ecs::EcsBundleRequirement req[]{
        {0,1,true,collider_schema().initial},{0,2,true,velocity_schema().initial},{0,scene_ids.local,false,&identity},
        {3,0,true,rigid_body_schema().initial},{4,5,true,nullptr},{6,1,true,collider_schema().initial},
        {7,1,true,collider_schema().initial},{7,scene_ids.local,false,&identity},
        {8,9,true,collider2d_schema().initial},{8,10,true,velocity2d_schema().initial},{8,scene_ids.local,false,&identity},{11,8,true,rigid_body2d_schema().initial},
        {12,8,true,rigid_body2d_schema().initial},{13,0,true,rigid_body_schema().initial},{14,0,true,rigid_body_schema().initial},{15,8,true,rigid_body2d_schema().initial},{16,5,true,nullptr},{17,9,true,collider2d_schema().initial},{17,scene_ids.local,false,&identity},{18,9,true,collider2d_schema().initial},{19,9,true,collider2d_schema().initial},{20,0,true,rigid_body_schema().initial}
    };
    ecs::EcsComponent ids[sizeof(descs)/sizeof(*descs)]{};
    const auto status=ecs::ecs_register_bundle(w,descs,sizeof(descs)/sizeof(*descs),req,sizeof(req)/sizeof(*req),ids);
    if(status==ecs::ECS_OK)*out={ids[0],ids[1],ids[2],ids[3],ids[4],ids[5],ids[6],ids[7],ids[8],ids[9],ids[10],ids[11],ids[12],ids[13],ids[14],ids[15],ids[16],ids[17],ids[18],ids[19],ids[20]};
    return status;
}
bool physics_components_valid(const ecs::EcsWorld *w,const scene::SceneComponents &s,const PhysicsComponents &p) {
    const ecs::EcsComponent ids[]{p.body,p.collider,p.velocity,p.load,p.constraint,p.constraint_bodies,p.mesh_source,p.compound_child,p.body2d,p.collider2d,p.velocity2d,p.load2d,p.sensor2d,p.sensor,p.ccd,p.ccd2d,p.constraint2d,p.compound_child2d,p.polygon2d,p.chain_source2d,p.ccd_linear_cast};
    const uint32_t count=sizeof(ids)/sizeof(*ids);
    for(uint32_t i=0;i<count;++i)for(uint32_t j=0;j<i;++j)if(ids[i]==ids[j])return false;
    return scene::scene_components_valid(w,s)&&
        ecs::ecs_component_matches(w,p.body,rigid_body_schema().storage)&&
        ecs::ecs_component_matches(w,p.collider,collider_schema().storage)&&
        ecs::ecs_component_matches(w,p.velocity,velocity_schema().storage)&&
        ecs::ecs_component_matches(w,p.load,load_schema().storage)&&
        ecs::ecs_component_matches(w,p.constraint,constraint_schema().storage)&&
        ecs::ecs_component_matches(w,p.constraint_bodies,{sizeof(ConstraintBodies3D),alignof(ConstraintBodies3D),ecs::ECS_SPARSE})&&
        ecs::ecs_component_matches(w,p.mesh_source,mesh_collider_source_schema().storage)&&
        ecs::ecs_component_matches(w,p.compound_child,compound_child_schema().storage)&&
        ecs::ecs_component_matches(w,p.body2d,rigid_body2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.collider2d,collider2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.velocity2d,velocity2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.load2d,load2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.sensor2d,sensor2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.sensor,sensor_schema().storage)&&
        ecs::ecs_component_matches(w,p.ccd,ccd_schema().storage)&&
        ecs::ecs_component_matches(w,p.ccd2d,ccd2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.constraint2d,constraint2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.compound_child2d,compound_child2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.polygon2d,polygon2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.chain_source2d,chain_collider_source2d_schema().storage)&&
        ecs::ecs_component_matches(w,p.ccd_linear_cast,ccd_linear_cast_schema().storage);
}
bool rigid_body_valid(const RigidBody3D &b) {
    if(!isfinite(b.mass)||!isfinite(b.friction)||!isfinite(b.restitution)||
       b.friction<0||b.restitution<0||b.restitution>1||!b.group||
       !isfinite(b.linear_damping)||b.linear_damping<0||b.linear_damping>1||
       !isfinite(b.angular_damping)||b.angular_damping<0||b.angular_damping>1)return false;
    switch(b.motion) {
    case Motion3D::dynamic_body: if(!(b.mass>0))return false;break;
    case Motion3D::static_body:case Motion3D::kinematic_body: if(b.mass!=0)return false;break;
    default:return false;
    }
    return true;
}
bool collider_valid(const Collider3D &c){
    const auto d=c.dimensions;
    if(!isfinite(d.x)||!isfinite(d.y)||!isfinite(d.z)||!isfinite(c.convex_margin)||c.convex_margin<0)return false;
    switch(c.shape) {
    case Shape3D::compound:return d.x==0&&d.y==0&&d.z==0&&c.convex_margin==0;
    case Shape3D::triangle_mesh:case Shape3D::convex_mesh:return d.x==0&&d.y==0&&d.z==0;
    case Shape3D::box:return d.x>0&&d.y>0&&d.z>0&&c.convex_margin<fminf(d.x,fminf(d.y,d.z));
    case Shape3D::sphere:return d.x>0&&d.y==0&&d.z==0&&c.convex_margin==0;
    case Shape3D::capsule_y:return d.x>0&&d.y>0&&d.z==0&&c.convex_margin==0;
    default:return false;
    }
}
bool velocity_valid(const Velocity3D &v){
    const auto a=v.linear,b=v.angular;
    return isfinite(a.x)&&isfinite(a.y)&&isfinite(a.z)&&isfinite(b.x)&&isfinite(b.y)&&isfinite(b.z);
}
bool ccd_valid(const Ccd3D &c){
    const double threshold2=double(c.motion_threshold)*c.motion_threshold,radius2=double(c.swept_radius)*c.swept_radius;
    return c.motion_threshold>0&&c.swept_radius>0&&threshold2>=FLT_MIN&&threshold2<FLT_MAX&&radius2>=FLT_MIN&&radius2<FLT_MAX;
}
bool load_valid(const Load3D &l){
    const scene::Vec3 vectors[]{l.force,l.torque,l.impulse,l.angular_impulse};
    for(const auto v:vectors)if(!isfinite(v.x)||!isfinite(v.y)||!isfinite(v.z))return false;
    return true;
}
bool constraint_valid(const Constraint3D &c){
    static_assert(sizeof(bool)==1);
    if(*reinterpret_cast<const unsigned char *>(&c.collide_connected)>1)return false;
    const scene::Vec3 anchors[]{c.anchor_a,c.anchor_b};
    for(const auto a:anchors)if(!isfinite(a.x)||!isfinite(a.y)||!isfinite(a.z))return false;
    const scene::Quaternion rotations[]{c.rotation_a,c.rotation_b};
    for(const auto q:rotations){
        if(c.kind==ConstraintKind3D::point){if(q.x!=0||q.y!=0||q.z!=0||q.w!=1)return false;}
        else if(c.kind==ConstraintKind3D::fixed){
            const double n=double(q.x)*q.x+double(q.y)*q.y+double(q.z)*q.z+double(q.w)*q.w;
            if(!isfinite(n)||n<=0)return false;
        }else return false;
    }
    return true;
}
bool rigid_body2d_valid(const RigidBody2D &b){return rigid_body_valid(b)&&filter2d_valid(b.group,b.mask);}
bool collider2d_valid(const Collider2D &c){
    const auto d=c.dimensions;
    if(!isfinite(d.x)||!isfinite(d.y))return false;
    if(c.shape==Shape2D::compound||c.shape==Shape2D::polygon||c.shape==Shape2D::chain)return d.x==0&&d.y==0;
    return d.x>0&&((c.shape==Shape2D::box&&d.y>0)||((c.shape==Shape2D::circle||c.shape==Shape2D::edge)&&d.y==0));
}
bool velocity2d_valid(const Velocity2D &v){
    return isfinite(v.linear.x)&&isfinite(v.linear.y)&&isfinite(v.angular);
}
bool load2d_valid(const Load2D &l){
    return isfinite(l.force.x)&&isfinite(l.force.y)&&isfinite(l.impulse.x)&&isfinite(l.impulse.y)&&
        isfinite(l.torque)&&isfinite(l.angular_impulse);
}
bool constraint2d_valid(const Constraint2D &v){
    static_assert(sizeof(bool)==1);
    if(*reinterpret_cast<const unsigned char *>(&v.collide_connected)>1||
        *reinterpret_cast<const unsigned char *>(&v.enable_limit)>1||
        *reinterpret_cast<const unsigned char *>(&v.enable_motor)>1)return false;
    if(!isfinite(v.anchor_a.x)||!isfinite(v.anchor_a.y)||!isfinite(v.anchor_b.x)||!isfinite(v.anchor_b.y))return false;
    if(v.kind==ConstraintKind2D::distance)return isfinite(v.length)&&v.length>0&&
        !v.enable_limit&&!v.enable_motor&&v.reference_angle==0&&v.lower_angle==0&&v.upper_angle==0&&v.motor_speed==0&&v.max_motor_torque==0;
    if(v.kind!=ConstraintKind2D::revolute||v.length!=0||!isfinite(v.reference_angle))return false;
    if(v.enable_limit){if(!isfinite(v.lower_angle)||!isfinite(v.upper_angle)||v.lower_angle>v.upper_angle)return false;}
    else if(v.lower_angle!=0||v.upper_angle!=0)return false;
    if(v.enable_motor){if(!isfinite(v.motor_speed)||!isfinite(v.max_motor_torque)||v.max_motor_torque<=0)return false;}
    else if(v.motor_speed!=0||v.max_motor_torque!=0)return false;
    return true;
}
bool physics_body_valid(const RigidBody3D &b,const Collider3D &c){return rigid_body_valid(b)&&collider_valid(c)&&(c.shape!=Shape3D::triangle_mesh||b.motion==Motion3D::static_body);}
} // namespace veingine::physics
