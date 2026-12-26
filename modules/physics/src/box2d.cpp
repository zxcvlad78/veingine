#include "veingine/physics/box2d.hpp"
#include "polygon_geometry2d.hpp"
#include <box2d/box2d.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>
#include <string.h>

namespace veingine::physics {
namespace {
struct NativeWorld2D {
    b2World *world{};
    b2Body **bodies{};
    b2Joint **joints{};uint32_t joint_capacity{};
    uint32_t *sensor_slots{}; // dense native body index, allocated only on first sensor
    uint32_t *overlap_stamp{},overlap_epoch{},multi_proxy_bodies{},max_children_per_body{};
    b2Vec2 *chain_scratch{};uint32_t chain_vertices{};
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
        for(int32 child=0;child<f->GetShape()->GetChildCount();++child)w.world->QueryAABB(&query,f->GetAABB(child));
    }
}
void destroy(void *opaque){
    auto *w=static_cast<NativeWorld2D *>(opaque);if(!w)return;
    if(w->world&&w->joints)for(uint32_t i=0;i<w->joint_capacity;++i)if(w->joints[i])w->world->DestroyJoint(w->joints[i]);
    delete w->world;free(w->chain_scratch);free(w->joints);free(w->overlap_stamp);free(w->sensor_slots);free(w->bodies);free(w);
}
void *create(const PhysicsConfig2D &config){
    // Native 2.4 clamps per-tick displacement/rotation; do not silently
    // approve authored velocity bounds above those intrinsic limitations.
    const double seconds=double(config.fixed_step_ns)*1e-9;
    if(config.limits.min_extent<b2_linearSlop||config.limits.max_linear_speed*seconds>b2_maxTranslation||
       config.limits.max_angular_speed*seconds>b2_maxRotation)return nullptr;
    auto *w=static_cast<NativeWorld2D *>(calloc(1,sizeof(NativeWorld2D)));
    if(!w)return nullptr;
    w->capacity=config.max_bodies;w->max_children_per_body=config.compounds.max_children_per_body;w->joint_capacity=config.max_constraints;w->velocity_iterations=config.velocity_iterations;w->position_iterations=config.position_iterations;
    w->bodies=static_cast<b2Body **>(calloc(config.max_bodies,sizeof(b2Body *)));
    if(!w->bodies){destroy(w);return nullptr;}
    if(config.chains.max_chains){
        w->chain_vertices=config.chains.max_vertices<config.chains.max_segments+1?config.chains.max_vertices:config.chains.max_segments+1;
        // Native proxy/vertex arrays and dynamic tree backing use signed
        // byte counts. A doubling tree can reserve <4 nodes per proxy.
        const uint64_t proxy_bound=uint64_t(config.max_bodies)+config.compounds.max_children+config.chains.max_segments;
        if(w->chain_vertices>uint32_t(INT32_MAX)/sizeof(b2Vec2)-1||w->chain_vertices>uint32_t(INT32_MAX)/sizeof(b2FixtureProxy)||
            proxy_bound>uint32_t(INT32_MAX)/(4*sizeof(b2TreeNode))){destroy(w);return nullptr;}
        w->chain_scratch=static_cast<b2Vec2 *>(calloc(w->chain_vertices,sizeof(b2Vec2)));
        if(!w->chain_scratch){destroy(w);return nullptr;}
    }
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
        auto *fixture=body->GetFixtureList();const bool sensor=fixture&&fixture->IsSensor(),multiple=fixture&&(fixture->GetNext()||fixture->GetShape()->GetChildCount()>1);
        uint32_t dense=0;
        if(sensor){
            const auto key=fixture->GetUserData().pointer;
            if(!w.sensor_slots||!key||key>w.sensors||w.sensor_slots[key-1]!=slot)return false;
            dense=uint32_t(key-1);
        }
        wake_near(w,body);w.world->DestroyBody(body);w.bodies[slot]=nullptr;
        if(multiple)--w.multi_proxy_bodies;
        if(sensor){
            const auto moved=w.sensor_slots[--w.sensors];
            if(dense!=w.sensors){w.sensor_slots[dense]=moved;w.bodies[moved]->GetFixtureList()->GetUserData().pointer=uintptr_t(dense)+1;}
        }
        return true;
    }catch(...){return false;}
}
// Every fixture has the same body-level material/filter/sensor policy.
// A compound has exactly one native body; native local shapes carry the
// authored offsets, and native mass is derived from their actual geometry.
bool native_polygon(const Polygon2D &source,const Pose2D &pose,b2PolygonShape &shape){
    static_assert(polygon2d_vertex_limit<=b2_maxPolygonVertices);
    Polygon2D local{};
    if(!polygon2d_valid(source)||!detail::polygon_local2(source,pose,&local)||
        !detail::polygon_bounds2(local,b2_linearSlop,sqrtf(FLT_MAX)*.25f,nullptr))return false;
    b2Vec2 vertices[polygon2d_vertex_limit];
    for(uint32_t i=0;i<local.count;++i)vertices[i]=native(local.vertices[i]);
    // The native API may weld/reorder a hull. Only a cyclic change of
    // starting vertex of this already strictly convex author is permitted.
    // Validate before Set (native assertions for degenerate input) and
    // prove the exact authored vertex sequence survives the native hull.
    shape.Set(vertices,int32(local.count));
    if(shape.m_count!=int32(local.count)||!shape.Validate()||!shape.m_centroid.IsValid())return false;
    uint32_t first=0;while(first<local.count&&shape.m_vertices[0]!=vertices[first])++first;
    if(first==local.count)return false;
    for(uint32_t i=0;i<local.count;++i)
        if(shape.m_vertices[i]!=vertices[(i+first)%local.count]||!shape.m_normals[i].IsValid())return false;
    return true;
}
const b2Shape *native_shape(const BackendCompoundChild2D &child,b2PolygonShape &box,b2CircleShape &circle,b2EdgeShape &edge){
    const auto &c=child.collider;const auto &pose=child.local;
    if(!collider2d_valid(c)||!isfinite(pose.position.x)||!isfinite(pose.position.y)||!isfinite(pose.angle))return nullptr;
    if(c.shape==Shape2D::polygon)return child.polygon&&native_polygon(*child.polygon,pose,box)?&box:nullptr;
    if(child.polygon)return nullptr;
    if(c.shape==Shape2D::box){
        box.SetAsBox(c.dimensions.x,c.dimensions.y,native(pose.position),pose.angle);
        // Reject collapsed translated float polygons before native ComputeMass
        // (which requires positive area above native epsilon).
        for(int32 i=0;i<box.m_count;++i){
            const auto v=box.m_vertices[i],u=box.m_vertices[(i+1)%box.m_count],t=box.m_vertices[(i+2)%box.m_count];
            if(!v.IsValid()||!(b2Cross(u-v,t-u)>2*b2_epsilon))return nullptr;
        }
        return &box;
    }
    if(c.shape==Shape2D::circle){circle.m_p=native(pose.position);circle.m_radius=c.dimensions.x;return &circle;}
    if(c.shape!=Shape2D::edge)return nullptr;
    const b2Rot rotation(pose.angle);const auto center=native(pose.position),delta=b2Mul(rotation,b2Vec2(c.dimensions.x,0));
    const auto a=center-delta,b=center+delta;
    if(!a.IsValid()||!b.IsValid()||(a-b).LengthSquared()<b2_linearSlop*b2_linearSlop)return nullptr;
    edge.SetTwoSided(a,b);return &edge;
}
bool sensor_storage(NativeWorld2D &w,bool sensor,bool multiple){
    if(sensor&&!w.sensor_slots){
        w.sensor_slots=static_cast<uint32_t *>(calloc(w.capacity,sizeof(uint32_t)));if(!w.sensor_slots)return false;
    }
    if((sensor||w.sensors)&&(multiple||w.multi_proxy_bodies)&&!w.overlap_stamp){
        w.overlap_stamp=static_cast<uint32_t *>(calloc(w.capacity,sizeof(uint32_t)));if(!w.overlap_stamp)return false;
    }
    return true;
}
bool unit_mass(const b2Shape &shape,float *out){
    b2MassData m{};shape.ComputeMass(&m,1);
    if(!isfinite(m.mass)||m.mass<=0||!m.center.IsValid()||!isfinite(m.I)||m.I<=0)return false;
    *out=m.mass;return true;
}
bool native_mass(b2Body *body,float density,float expected){
    // Fixtures were created at zero density; assign the real uniform
    // density then let native ResetMassData aggregate once. Check native
    // float representability in the same fixture order before it solves.
    float mass=0,inertia=0;b2Vec2 center(0,0);
    for(auto *f=body->GetFixtureList();f;f=f->GetNext()){
        f->SetDensity(density);
        b2MassData m{};f->GetMassData(&m);
        if(!isfinite(m.mass)||m.mass<=0||!m.center.IsValid()||!isfinite(m.I)||m.I<=0)return false;
        mass+=m.mass;center+=m.mass*m.center;inertia+=m.I;
    }
    if(!isfinite(mass)||mass<=0||!isfinite(1.f/mass)||!center.IsValid()||!isfinite(inertia)||
        fabsf(mass-expected)>expected*1e-4f)return false;
    center*=1.f/mass;
    const float com_inertia=inertia-mass*b2Dot(center,center);
    if(!center.IsValid()||!isfinite(com_inertia)||!(com_inertia>0)||!isfinite(1.f/com_inertia))return false;
    body->ResetMassData();
    return isfinite(body->GetMass())&&body->GetMass()>0&&isfinite(body->GetInertia())&&body->GetInertia()>0;
}
bool add_shapes(NativeWorld2D &w,uint32_t slot,const RigidBody2D &body,const BodyState2D &state,
        const BackendCompoundChild2D *children,uint32_t count,bool sensor,const b2ChainShape *chain=nullptr){
    if(slot>=w.capacity||w.bodies[slot]||!rigid_body2d_valid(body)||(!children&&!chain)||!count||(chain&&(count!=1||sensor||body.motion==Motion::dynamic_body)))return false;
    const bool dynamic=body.motion==Motion::dynamic_body,multiple=count>1||(chain&&chain->GetChildCount()>1);
    if(!sensor_storage(w,sensor,multiple))return false;
    double area=0;
    for(uint32_t i=0;i<count;++i){
        b2PolygonShape box;b2CircleShape circle;b2EdgeShape edge;
        const auto *shape=chain?static_cast<const b2Shape *>(chain):native_shape(children[i],box,circle,edge);if(!shape)return false;
        if(dynamic){float m{};if(children[i].collider.shape==Shape2D::edge||!unit_mass(*shape,&m))return false;area+=m;}
    }
    const double density=dynamic?double(body.mass)/area:0;
    if(dynamic&&(!isfinite(density)||density<FLT_MIN||density>FLT_MAX))return false;
    b2BodyDef def;def.type=native_motion(body.motion);def.position=native(state.pose.position);def.angle=state.pose.angle;
    def.linearVelocity.SetZero();def.angularVelocity=0;
    def.linearDamping=body.linear_damping;def.angularDamping=body.angular_damping;def.userData.pointer=uintptr_t(slot)+1;
    b2FixtureDef fixture;fixture.density=0;fixture.friction=body.friction;
    fixture.restitution=body.restitution;fixture.isSensor=sensor;fixture.filter.categoryBits=uint16_t(body.group);fixture.filter.maskBits=uint16_t(body.mask);
    b2Body *created=nullptr;
    try{
        created=w.world->CreateBody(&def);if(!created)return false;
        bool ok=true;
        for(uint32_t i=0;i<count;++i){
            b2PolygonShape box;b2CircleShape circle;b2EdgeShape edge;
            fixture.shape=chain?static_cast<const b2Shape *>(chain):native_shape(children[i],box,circle,edge);
            if(!fixture.shape||!created->CreateFixture(&fixture)){ok=false;break;}
        }
        if(ok&&dynamic)ok=native_mass(created,float(density),body.mass);
        if(!ok){w.world->DestroyBody(created);return false;}
        // ECS velocity is COM velocity. Fixture addition can shift native
        // COM; restore authored linear/angular velocity after mass creation.
        if(body.motion!=Motion::static_body){
            created->SetLinearVelocity(native(state.velocity.linear));created->SetAngularVelocity(state.velocity.angular);
        }
        if(sensor){
            created->GetFixtureList()->GetUserData().pointer=uintptr_t(w.sensors)+1;
            w.sensor_slots[w.sensors++]=slot;
        }
        if(multiple)++w.multi_proxy_bodies;
        w.bodies[slot]=created;wake_near(w,created);return true;
    }catch(...){
        if(w.bodies[slot])remove(&w,slot);else if(created)w.world->DestroyBody(created);
        return false;
    }
}
bool add(void *opaque,uint32_t slot,const RigidBody2D &body,const Collider2D &collider,const BodyState2D &state,bool sensor){
    const BackendCompoundChild2D child{collider,{}};
    return add_shapes(*static_cast<NativeWorld2D *>(opaque),slot,body,state,&child,1,sensor);
}
bool add_polygon(void *opaque,uint32_t slot,const RigidBody2D &body,const BodyState2D &state,const Polygon2D &polygon,bool sensor){
    const BackendCompoundChild2D child{{Shape2D::polygon,{}},{},&polygon};
    return add_shapes(*static_cast<NativeWorld2D *>(opaque),slot,body,state,&child,1,sensor);
}
bool add_chain(void *opaque,uint32_t slot,const RigidBody2D &body,const BodyState2D &state,const assets::ChainData2D &data){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    const bool loop=data.kind==assets::ChainKind2D::loop;
    if(!w.chain_scratch||!data.vertices||data.count<(loop?3u:2u)||data.count>w.chain_vertices||
        (!loop&&data.kind!=assets::ChainKind2D::open)||body.motion==Motion::dynamic_body)return false;
    const auto point=[](assets::ChainPoint2D p){return b2Vec2(p.x,p.y);};
    const auto previous=point(data.previous),next=point(data.next);
    if(!previous.IsValid()||!next.IsValid())return false;
    const auto valid_edge=[](b2Vec2 a,b2Vec2 b){const float d=(a-b).LengthSquared();return isfinite(d)&&d>b2_linearSlop*b2_linearSlop;};
    for(uint32_t i=0;i<data.count;++i){
        w.chain_scratch[i]=point(data.vertices[i]);
        if(!w.chain_scratch[i].IsValid()||(i&&!valid_edge(w.chain_scratch[i-1],w.chain_scratch[i])))return false;
    }
    if(loop?!valid_edge(w.chain_scratch[data.count-1],w.chain_scratch[0]):
        (!valid_edge(previous,w.chain_scratch[0])||!valid_edge(w.chain_scratch[data.count-1],next)))return false;
    try{
        b2ChainShape chain;
        if(loop)chain.CreateLoop(w.chain_scratch,int32(data.count));
        else chain.CreateChain(w.chain_scratch,int32(data.count),previous,next);
        if(chain.GetChildCount()!=int32(data.count)-(loop?0:1))return false;
        return add_shapes(w,slot,body,state,nullptr,1,false,&chain);
    }catch(...){return false;}
}
bool add_compound(void *opaque,uint32_t slot,const RigidBody2D &body,const BodyState2D &state,const BackendCompoundChild2D *children,uint32_t count,bool sensor){
    auto &w=*static_cast<NativeWorld2D *>(opaque);
    return count<=w.max_children_per_body&&add_shapes(w,slot,body,state,children,count,sensor);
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
        const bool dedup=w.multi_proxy_bodies!=0;
        if(dedup){
            if(!w.overlap_stamp)return false;
            if(++w.overlap_epoch==0){memset(w.overlap_stamp,0,size_t(w.capacity)*sizeof(uint32_t));++w.overlap_epoch;}
        }
        for(auto *edge=sensor->GetContactList();edge;edge=edge->next){
            auto *c=edge->contact;auto *fa=c->GetFixtureA(),*fb=c->GetFixtureB();
            if(!c->IsEnabled())continue;
            auto *ba=fa->GetBody(),*bb=fb->GetBody();
            const auto a=body_slot(w,ba),b=body_slot(w,bb);
            if(a==UINT32_MAX||b==UINT32_MAX)return false;
            // Each sensor/solid pair has one sensor edge; each sensor/sensor
            // pair has two. Emit the latter once using the lower native slot.
            if(fa->IsSensor()&&fb->IsSensor()&&slot!=(a<b?a:b))continue;
            const auto other=a==slot?b:a;
            if(dedup&&w.overlap_stamp[other]==w.overlap_epoch)continue;
            if(!b2TestOverlap(fa->GetShape(),c->GetChildIndexA(),fb->GetShape(),c->GetChildIndexB(),ba->GetTransform(),bb->GetTransform()))continue;
            if(dedup)w.overlap_stamp[other]=w.overlap_epoch;
            if(!visitor(user,{a,b}))return true;
        }
    }
    return true;
}

}
Backend2D box2d_backend(){
    return {physics_backend2d_abi,sizeof(Backend2D),physics2d_rays|physics2d_contacts|physics2d_loads|physics2d_sensors|physics2d_ccd|physics2d_constraints|physics2d_edges|physics2d_compound|physics2d_polygons|physics2d_chains,
        create,destroy,add,remove,write,read,step,raycast,contacts,apply,overlaps,configure_ccd,add_constraint,remove_constraint,add_compound,add_polygon,add_chain};
}
} // namespace veingine::physics
