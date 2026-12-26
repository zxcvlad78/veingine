#include "veingine/physics/box2d.hpp"
#include <box2d/box2d.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>

namespace veingine::physics {
namespace {
struct NativeWorld2D {
    b2World *world{};
    b2Body **bodies{};
    b2Joint **joints{};uint32_t joint_capacity{};
    uint32_t *sensor_slots{}; // dense native fixture index, allocated only on first sensor
    uint32_t capacity{},velocity_iterations{},position_iterations{},sensors{};
    bool stepped{};
};
b2Vec2 native(Vec2 v){return {v.x,v.y};}
Vec2 engine(b2Vec2 v){return {v.x,v.y};}
b2BodyType native_motion(Motion m){
    switch(m){case Motion::static_body:return b2_staticBody;case Motion::dynamic_body:return b2_dynamicBody;
    case Motion::kinematic_body:return b2_kinematicBody;default:return b2_staticBody;}
}
uint32_t body_slot(const NativeWorld2D &w,b2Body *body){
    const auto id=body->GetUserData().pointer;
    if(!id||id>w.capacity||w.bodies[id-1]!=body)return UINT32_MAX;
    return uint32_t(id-1);
}
bool matches_filter(const b2Filter &f,uint32_t group,uint32_t mask){
    return (uint32_t(f.categoryBits)&mask)&&(uint32_t(f.maskBits)&group);
}
// Box2D owns the callback interfaces; these scoped adapters hold no engine
// authority or heap allocation. Wake only native broad-phase neighbours on edits.
struct WakeQuery final : b2QueryCallback {
    b2Body *source{};
    b2Filter filter{};
    bool ReportFixture(b2Fixture *fixture) override {
        auto *body=fixture->GetBody();
        if(body!=source&&!fixture->IsSensor()&&body->GetType()==b2_dynamicBody&&!body->IsAwake()&&
           matches_filter(fixture->GetFilterData(),filter.categoryBits,filter.maskBits))body->SetAwake(true);
        return true;
    }
};
void wake_near(NativeWorld2D &w,b2Body *body){
    if(!w.stepped)return;
    for(auto *f=body->GetFixtureList();f;f=f->GetNext()){
        if(f->IsSensor())continue;
        WakeQuery query;query.source=body;query.filter=f->GetFilterData();
        w.world->QueryAABB(&query,f->GetAABB(0));
    }
}
void destroy(void *opaque){
    auto *w=static_cast<NativeWorld2D *>(opaque);if(!w)return;
    if(w->world&&w->joints)for(uint32_t i=0;i<w->joint_capacity;++i)if(w->joints[i])w->world->DestroyJoint(w->joints[i]);
    delete w->world;free(w->joints);free(w->sensor_slots);free(w->bodies);free(w);
}
void *create(const PhysicsConfig2D &config){
    // Native 2.4 clamps per-tick displacement/rotation; do not silently
    // approve authored velocity bounds above those intrinsic limitations.
    const double seconds=double(config.fixed_step_ns)*1e-9;
    if(config.limits.min_extent<b2_linearSlop||config.limits.max_linear_speed*seconds>b2_maxTranslation||
       config.limits.max_angular_speed*seconds>b2_maxRotation)return nullptr;
    auto *w=static_cast<NativeWorld2D *>(calloc(1,sizeof(NativeWorld2D)));
    if(!w)return nullptr;
    w->capacity=config.max_bodies;w->joint_capacity=config.max_constraints;w->velocity_iterations=config.velocity_iterations;w->position_iterations=config.position_iterations;
    w->bodies=static_cast<b2Body **>(calloc(config.max_bodies,sizeof(b2Body *)));
    if(!w->bodies){destroy(w);return nullptr;}
    if(w->joint_capacity){
        if(w->joint_capacity>SIZE_MAX/sizeof(b2Joint *)){destroy(w);return nullptr;}
        w->joints=static_cast<b2Joint **>(calloc(w->joint_capacity,sizeof(b2Joint *)));
        if(!w->joints){destroy(w);return nullptr;}
    }
    try {w->world=new b2World(native(config.gravity));} catch(...){destroy(w);return nullptr;}
    return w;
}
bool remove(void *opaque,uint32_t slot){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    if(slot>=w.capacity||!w.bodies[slot])return false;
    try{
        auto *body=w.bodies[slot];
        // Core must retire all exact attached native joints first.
        if(body->GetJointList())return false;
        auto *fixture=body->GetFixtureList();const bool sensor=fixture&&fixture->IsSensor();
        uint32_t dense=0;
        if(sensor){
            const auto key=fixture->GetUserData().pointer;
            if(!w.sensor_slots||!key||key>w.sensors||w.sensor_slots[key-1]!=slot)return false;
            dense=uint32_t(key-1);
        }
        wake_near(w,body);w.world->DestroyBody(body);w.bodies[slot]=nullptr;
        if(sensor){
            const auto moved=w.sensor_slots[--w.sensors];
            if(dense!=w.sensors){w.sensor_slots[dense]=moved;w.bodies[moved]->GetFixtureList()->GetUserData().pointer=uintptr_t(dense)+1;}
        }
        return true;
    }catch(...){return false;}
}
float density_for(const b2Shape &shape,const RigidBody2D &b){
    if(b.motion!=Motion2D::dynamic_body)return 0;
    b2MassData unit{};shape.ComputeMass(&unit,1);
    const double density=double(b.mass)/unit.mass;
    if(!isfinite(unit.mass)||unit.mass<=0||!isfinite(density)||density<FLT_MIN||density>FLT_MAX)return -1;
    b2MassData actual{};shape.ComputeMass(&actual,float(density));
    if(!isfinite(actual.mass)||actual.mass<=0||!isfinite(actual.I)||actual.I<=0)return -1;
    return float(density);
}
bool add(void *opaque,uint32_t slot,const RigidBody2D &body,const Collider2D &collider,const BodyState2D &state,bool sensor){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    if(slot>=w.capacity||w.bodies[slot]||!rigid_body2d_valid(body)||!collider2d_valid(collider))
        return false;
    if(sensor&&!w.sensor_slots){
        w.sensor_slots=static_cast<uint32_t *>(calloc(w.capacity,sizeof(uint32_t)));
        if(!w.sensor_slots)return false;
    }
    b2PolygonShape box;b2CircleShape circle;const b2Shape *shape{};
    if(collider.shape==Shape2D::box){box.SetAsBox(collider.dimensions.x,collider.dimensions.y);shape=&box;}
    else{circle.m_radius=collider.dimensions.x;shape=&circle;}
    const float density=density_for(*shape,body);if(density<0)return false;
    b2BodyDef def;def.type=native_motion(body.motion);def.position=native(state.pose.position);def.angle=state.pose.angle;
    def.linearVelocity=native(state.velocity.linear);def.angularVelocity=state.velocity.angular;
    def.linearDamping=body.linear_damping;def.angularDamping=body.angular_damping;def.userData.pointer=uintptr_t(slot)+1;
    b2FixtureDef fixture;fixture.shape=shape;fixture.density=density;fixture.friction=body.friction;
    fixture.restitution=body.restitution;fixture.isSensor=sensor;fixture.filter.categoryBits=uint16_t(body.group);fixture.filter.maskBits=uint16_t(body.mask);
    try {
        auto *created=w.world->CreateBody(&def);if(!created)return false;w.bodies[slot]=created;
        auto *native_fixture=created->CreateFixture(&fixture);
        if(!native_fixture){remove(&w,slot);return false;}
        if(sensor){
            native_fixture->GetUserData().pointer=uintptr_t(w.sensors)+1;
            w.sensor_slots[w.sensors++]=slot;
        }
        if(body.motion==Motion2D::dynamic_body&&
           (!isfinite(created->GetMass())||created->GetMass()<=0||!isfinite(created->GetInertia())||created->GetInertia()<=0)){
            remove(&w,slot);return false;
        }
        wake_near(w,created);return true;
    }catch(...){if(w.bodies[slot])remove(&w,slot);return false;}
}
bool write(void *opaque,uint32_t slot,const BodyState2D &state,uint32_t changes){
    auto &w=*static_cast<NativeWorld2D *>(opaque);if(slot>=w.capacity||!w.bodies[slot])return false;
    auto *body=w.bodies[slot];
    try{
        const auto old=body->GetPosition();
        const auto position=(changes&physics2d_write_position)?native(state.pose.position):old;
        const float old_angle=body->GetAngle(),angle=(changes&physics2d_write_rotation)?state.pose.angle:old_angle;
        const bool moved=position.x!=old.x||position.y!=old.y||angle!=old_angle;
        if(moved){wake_near(w,body);body->SetTransform(position,angle);wake_near(w,body);}
        if(body->GetType()!=b2_staticBody){
            if(moved)body->SetAwake(true);
            if(changes&physics2d_write_velocity){
                body->SetLinearVelocity(native(state.velocity.linear));body->SetAngularVelocity(state.velocity.angular);
            }
        }
        return true;
    }catch(...){return false;}
}
bool read(void *opaque,uint32_t slot,BodyState2D *out){
    auto &w=*static_cast<NativeWorld2D *>(opaque);if(slot>=w.capacity||!w.bodies[slot]||!out)return false;
    auto *body=w.bodies[slot];
    *out={{engine(body->GetPosition()),body->GetAngle()},{engine(body->GetLinearVelocity()),body->GetAngularVelocity()}};
    return true;
}
bool configure_ccd(void *opaque,uint32_t slot,bool enabled){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    if(slot>=w.capacity||!w.bodies[slot])return false;
    auto *body=w.bodies[slot];
    if(enabled&&(body->GetType()!=b2_dynamicBody||!body->GetFixtureList()||body->GetFixtureList()->IsSensor()))return false;
    if(body->IsBullet()!=enabled)body->SetBullet(enabled);
    return true;
}
bool add_constraint(void *opaque,uint32_t slot,uint32_t a,uint32_t b,const Constraint2D &p){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    if(slot>=w.joint_capacity||!w.joints||w.joints[slot]||a==b||a>=w.capacity||b>=w.capacity||
        !w.bodies[a]||!w.bodies[b]||!constraint2d_valid(p))return false;
    auto *body_a=w.bodies[a],*body_b=w.bodies[b];
    if(body_a->GetType()!=b2_dynamicBody&&body_b->GetType()!=b2_dynamicBody)return false;
    try{
        b2Joint *joint=nullptr;
        if(p.kind==ConstraintKind2D::distance){
            if(p.length<b2_linearSlop)return false;
            b2DistanceJointDef def;def.bodyA=body_a;def.bodyB=body_b;def.collideConnected=p.collide_connected;
            def.localAnchorA=native(p.anchor_a);def.localAnchorB=native(p.anchor_b);
            def.length=def.minLength=def.maxLength=p.length;def.stiffness=0;def.damping=0;
            joint=w.world->CreateJoint(&def);
        }else if(p.kind==ConstraintKind2D::revolute){
            b2RevoluteJointDef def;def.bodyA=body_a;def.bodyB=body_b;def.collideConnected=p.collide_connected;
            def.localAnchorA=native(p.anchor_a);def.localAnchorB=native(p.anchor_b);def.referenceAngle=p.reference_angle;
            def.enableLimit=p.enable_limit;def.lowerAngle=p.lower_angle;def.upperAngle=p.upper_angle;
            def.enableMotor=p.enable_motor;def.motorSpeed=p.motor_speed;def.maxMotorTorque=p.max_motor_torque;
            joint=w.world->CreateJoint(&def);
        }
        if(!joint)return false;
        w.joints[slot]=joint;
        // Box2D CreateJoint does not wake. Newly inserted/revised constraints
        // must participate even for previously sleeping endpoint bodies.
        if(body_a->GetType()!=b2_staticBody)body_a->SetAwake(true);
        if(body_b->GetType()!=b2_staticBody)body_b->SetAwake(true);
        return true;
    }catch(...){return false;}
}
bool remove_constraint(void *opaque,uint32_t slot){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    if(slot>=w.joint_capacity||!w.joints||!w.joints[slot])return false;
    try{
        auto *joint=w.joints[slot];auto *a=joint->GetBodyA(),*b=joint->GetBodyB();
        const bool suppressed=!joint->GetCollideConnected();
        w.world->DestroyJoint(joint);w.joints[slot]=nullptr;
        // DestroyJoint flags extant contacts, but pairs suppressed by a
        // joint may have no native contact yet. Touch one actual endpoint's
        // proxies so Box2D can discover them again, still using its genuine
        // remaining-joint and fixture mask filtering.
        if(suppressed){
            auto *dynamic=a->GetType()==b2_dynamicBody?a:b;
            for(auto *f=dynamic->GetFixtureList();f;f=f->GetNext())f->Refilter();
        }
        return true;
    }catch(...){return false;}
}
bool step(void *opaque,float seconds){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    try{w.world->Step(seconds,int32(w.velocity_iterations),int32(w.position_iterations));w.stepped=true;return true;}catch(...){return false;}
}
bool apply(void *opaque,uint32_t slot,const Load2D &load){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    if(slot>=w.capacity||!w.bodies[slot]||w.bodies[slot]->GetType()!=b2_dynamicBody)return false;
    auto &b=*w.bodies[slot];
    if(load.force.x!=0||load.force.y!=0)b.ApplyForceToCenter(native(load.force),true);
    if(load.torque!=0)b.ApplyTorque(load.torque,true);
    if(load.impulse.x!=0||load.impulse.y!=0)b.ApplyLinearImpulseToCenter(native(load.impulse),true);
    if(load.angular_impulse!=0)b.ApplyAngularImpulse(load.angular_impulse,true);
    return true;
}
struct RayQuery final : b2RayCastCallback {
    NativeWorld2D *w{};const Ray2D *ray{};BackendHit2D *out{};bool valid{true};
    float ReportFixture(b2Fixture *fixture,const b2Vec2 &p,const b2Vec2 &n,float fraction) override {
        if(!sensor_ray_matches(ray->sensors,fixture->IsSensor())||!matches_filter(fixture->GetFilterData(),ray->group,ray->mask))return -1;
        const auto slot=body_slot(*w,fixture->GetBody());
        if(slot==UINT32_MAX){valid=false;return 0;}
        if(!out->hit||fraction<out->fraction||
           (fraction==out->fraction&&slot<out->slot))*out={slot,fraction,engine(p),engine(n),true};
        return fraction;
    }
};
bool raycast(void *opaque,const Ray2D &ray,BackendHit2D *out){
    auto &w=*static_cast<NativeWorld2D *>(opaque);if(!out)return false;
    *out={};RayQuery cb;cb.w=&w;cb.ray=&ray;cb.out=out;
    try{w.world->RayCast(&cb,native(ray.from),native(ray.to));return cb.valid;}catch(...){return false;}
}
bool contacts(void *opaque,BackendContactVisitor2D visitor,void *user){
    auto &w=*static_cast<NativeWorld2D *>(opaque);if(!visitor)return false;
    for(auto *c=w.world->GetContactList();c;c=c->GetNext()){
        if(!c->IsTouching()||!c->IsEnabled()||c->GetFixtureA()->IsSensor()||c->GetFixtureB()->IsSensor())continue;
        const auto a=body_slot(w,c->GetFixtureA()->GetBody()),b=body_slot(w,c->GetFixtureB()->GetBody());
        if(a==UINT32_MAX||b==UINT32_MAX)return false;
        const auto *m=c->GetManifold();b2WorldManifold world{};c->GetWorldManifold(&world);
        for(int32 i=0;i<m->pointCount;++i){
            if(world.separations[i]>0)continue;
            const BackendContact2D p{a,b,engine(world.points[i]),engine(world.normal),world.separations[i],m->points[i].normalImpulse};
            if(!visitor(user,p))return true;
        }
    }
    return true;
}
bool overlaps(void *opaque,BackendOverlapVisitor2D visitor,void *user){
    auto &w=*static_cast<NativeWorld2D *>(opaque);if(!visitor)return false;
    if(!w.sensors)return true;
    if(!w.sensor_slots)return false;
    // Dense sensors own their native contact edges. Do not iterate every
    // unrelated solid contact in the world. The native broad-phase graph
    // updates at the end of Step; IsTouching may describe the pre-integration
    // pose, so use the same Box2D overlap primitive at final native poses.
    for(uint32_t i=0;i<w.sensors;++i){
        const auto slot=w.sensor_slots[i];
        if(slot>=w.capacity||!w.bodies[slot])return false;
        auto *sensor=w.bodies[slot];
        for(auto *edge=sensor->GetContactList();edge;edge=edge->next){
            auto *c=edge->contact;auto *fa=c->GetFixtureA(),*fb=c->GetFixtureB();
            if(!c->IsEnabled())continue;
            auto *ba=fa->GetBody(),*bb=fb->GetBody();
            const auto a=body_slot(w,ba),b=body_slot(w,bb);
            if(a==UINT32_MAX||b==UINT32_MAX)return false;
            // Each sensor/solid pair has one sensor edge; each sensor/sensor
            // pair has two. Emit the latter once using the lower native slot.
            if(fa->IsSensor()&&fb->IsSensor()&&slot!=(a<b?a:b))continue;
            if(!b2TestOverlap(fa->GetShape(),c->GetChildIndexA(),fb->GetShape(),c->GetChildIndexB(),ba->GetTransform(),bb->GetTransform()))continue;
            if(!visitor(user,{a,b}))return true;
        }
    }
    return true;
}

}
Backend2D box2d_backend(){
    return {physics_backend2d_abi,sizeof(Backend2D),physics2d_rays|physics2d_contacts|physics2d_loads|physics2d_sensors|physics2d_ccd|physics2d_constraints,
        create,destroy,add,remove,write,read,step,raycast,contacts,apply,overlaps,configure_ccd,add_constraint,remove_constraint};
}
} // namespace veingine::physics
