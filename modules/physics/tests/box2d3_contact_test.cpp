#include "fixture2d.hpp"
#include "native_contact_pairs.hpp"
#include "veingine/physics/box2d3.hpp"
#include "../src/box2d3_internal.hpp"

namespace p=veingine::physics;
namespace d=veingine::physics::box2d3_detail;
namespace e=veingine::ecs;
using namespace veingine::physics::test;
namespace {
constexpr uint32_t roots=4;
uint32_t slot(const d::Context &context,b2BodyId body){
    for(uint32_t i=0;i<roots;++i)if(B2_ID_EQUALS(context.bodies[i],body))return i;
    check(false,"actual native body belongs to fixture");return UINT32_MAX;
}
b2Manifold actual_final(b2ShapeId a,b2ShapeId b){
    const auto xa=b2Body_GetTransform(b2Shape_GetBody(a)),xb=b2Body_GetTransform(b2Shape_GetBody(b));
    const auto ta=b2Shape_GetType(a),tb=b2Shape_GetType(b);
    if(ta==b2_circleShape&&tb==b2_circleShape){const auto x=b2Shape_GetCircle(a),y=b2Shape_GetCircle(b);return b2CollideCircles(&x,xa,&y,xb);}
    if(ta==b2_polygonShape&&tb==b2_polygonShape){const auto x=b2Shape_GetPolygon(a),y=b2Shape_GetPolygon(b);return b2CollidePolygons(&x,xa,&y,xb);}
    if(ta==b2_segmentShape&&tb==b2_circleShape){const auto x=b2Shape_GetSegment(a);const auto y=b2Shape_GetCircle(b);return b2CollideSegmentAndCircle(&x,xa,&y,xb);}
    if(ta==b2_segmentShape&&tb==b2_polygonShape){const auto x=b2Shape_GetSegment(a);const auto y=b2Shape_GetPolygon(b);return b2CollideSegmentAndPolygon(&x,xa,&y,xb);}
    check(ta==b2_polygonShape&&tb==b2_circleShape,"native canonical mixed pair");
    const auto x=b2Shape_GetPolygon(a);const auto y=b2Shape_GetCircle(b);
    return b2CollidePolygonAndCircle(&x,xa,&y,xb);
}
struct Witnesses {
    p::BackendContact2D points[24]{};
    bool seen[24]{};
    uint32_t count{},matched{};
};
bool matches(const p::BackendContact2D &a,const p::BackendContact2D &b){
    return a.a==b.a&&a.b==b.b&&a.point.x==b.point.x&&a.point.y==b.point.y&&a.normal_a_to_b.x==b.normal_a_to_b.x&&
        a.normal_a_to_b.y==b.normal_a_to_b.y&&a.separation==b.separation&&a.normal_impulse==b.normal_impulse;
}
bool compare(void *opaque,const p::BackendContact2D &actual){
    auto &w=*static_cast<Witnesses *>(opaque);
    for(uint32_t i=0;i<w.count;++i)if(!w.seen[i]&&matches(w.points[i],actual)){
        w.seen[i]=true;++w.matched;return true;
    }
    check(false,"native final witness and exact stored feature impulse");return false;
}
bool stop(void *opaque,const p::BackendContact2D &){++*static_cast<uint32_t *>(opaque);return false;}
bool collect_witness(void *opaque,const p::BackendContact2D &point){
    auto &out=*static_cast<Witnesses*>(opaque);
    check(out.count<24,"contact cache visit witness capacity");
    out.points[out.count++]=point;return true;
}
void geometry_visit_lifetime(){
    auto cfg=config2_v3(3);const auto backend=p::box2d3_backend();
    auto *w=backend.create(cfg);check(w,"native geometry visit fixture");
    auto &native=*static_cast<d::Context*>(w);
    check(backend.add(w,0,body(p::Motion2D::static_body),rectangle({5,.5f}),{{{0,-.5f},0},{}},false)&&
          backend.add(w,1,body(p::Motion2D::dynamic_body),circle(.5f),{{{-1,2},0},{}},false)&&
          backend.add(w,2,body(p::Motion2D::dynamic_body),circle(.5f),{{{1,2},0},{}},false),"native floor and two dynamic roots");
    for(uint32_t i=0;i<180;++i)check(backend.step(w,1.f/60),"settle real contacts");
    Witnesses before{};check(backend.contacts(w,collect_witness,&before)&&before.count==2,"two actual solved witnesses on one floor");
    b2ShapeId old_shape{};check(b2Body_GetShapes(native.bodies[0],&old_shape,1)==1,"old native shape identity");
    p::BodyState2D state{};check(backend.read(w,0,&state),"read native floor pose");
    const auto original=state;state.pose.position.y-=2;
    check(backend.write(w,0,state,p::physics2d_write_position),"same native shape moved between visits");
    b2ContactData stored[3]{};check(b2Body_GetContactData(native.bodies[1],stored,3)>0,"pre-solve stored feature still present");
    Witnesses separated{};check(backend.contacts(w,collect_witness,&separated)&&!separated.count,"no stale geometry across visits");
    check(backend.write(w,0,original,p::physics2d_write_position),"restore same floor pose without solve");
    Witnesses restored{};check(backend.contacts(w,collect_witness,&restored)&&restored.count==before.count,"restored actual witnesses");
    for(uint32_t i=0;i<before.count;++i)check(matches(before.points[i],restored.points[i]),"exact restored native feature");
    check(backend.remove(w,0)&&backend.add(w,0,body(p::Motion2D::static_body),rectangle({5,.5f}),original,false),"recreate same native root slot");
    b2ShapeId new_shape{};check(b2Body_GetShapes(native.bodies[0],&new_shape,1)==1&&!B2_ID_EQUALS(old_shape,new_shape),"new native shape generation");
    for(uint32_t i=0;i<30;++i)check(backend.step(w,1.f/60),"solve recreated native floor");
    Witnesses recreated{};check(backend.contacts(w,collect_witness,&recreated)&&recreated.count==2,"new native identity actual contacts");
    verify_native_pairs(backend,w,recreated.points,recreated.count);
    backend.destroy(w);puts("Box2D3 visit geometry: pose edit without solve, restored feature and new native generation PASS");
}
void actual_native_oracle(bool edge=false,bool below=false){
    auto cfg=config2_v3(roots);if(below)cfg.gravity.y=-cfg.gravity.y;cfg.max_polygons=edge?1u:0u;
    const auto backend=p::box2d3_backend();auto *opaque=backend.create(cfg);check(opaque,"native contact fixture");
    auto &context=*static_cast<d::Context *>(opaque);
    const float sign=below?-1.f:1.f;
    const auto floor_shape=edge?p::Collider2D{p::Shape2D::edge,{5,0}}:rectangle({5,.5f});
    check(backend.add(opaque,0,body(p::Motion2D::static_body),floor_shape,{{{0,edge?0.f:-.5f},0},{}},false)&&
        backend.add(opaque,1,body(p::Motion2D::dynamic_body),circle(.5f),{{{-2,3*sign},0},{}},false)&&
        backend.add(opaque,3,body(p::Motion2D::dynamic_body),circle(.5f),{{{-2,4.2f*sign},0},{}},false),"actual primitive bodies");
    const p::BodyState2D tilted{{{2,3*sign},.28f},{}};
    const p::Polygon2D bevel{8,{{-.5f,-.3f},{-.3f,-.5f},{.3f,-.5f},{.5f,-.3f},{.5f,.3f},{.3f,.5f},{-.3f,.5f},{-.5f,.3f}}};
    check(edge?backend.add_polygon(opaque,2,body(p::Motion2D::dynamic_body),tilted,bevel,false):
        backend.add(opaque,2,body(p::Motion2D::dynamic_body),rectangle({.5f,.5f}),tilted,false),"actual native polygon shape");
    check(!context.contact_tracking&&!context.contact_slots&&!context.contact_hits,"no contact index in dormant world");
    uint32_t total=0,multiple=0,positive=0,dynamic_pairs=0,segment_circle=0,segment_polygon=0;float point_delta=0;
    for(uint32_t tick=0;tick<240;++tick){
        check(backend.step(opaque,1.f/60.f),"actual native step");
        Witnesses expected{};
        // Independent scan of each actual native dynamic contact adjacency,
        // deduplicated by native shape identity, not adapter dense index.
        for(uint32_t s=1;s<roots;++s){
            b2ContactData data[roots]{};
            const int count=b2Body_GetContactData(context.bodies[s],data,roots);
            check(count>=0&&count<int(roots),"native adjacency count");
            for(int i=0;i<count;++i){
                const auto &native=data[i];
                const uint32_t a=slot(context,b2Shape_GetBody(native.shapeIdA)),b=slot(context,b2Shape_GetBody(native.shapeIdB));
                if(a&&b&&s!=(a<b?a:b))continue;
                const auto final=actual_final(native.shapeIdA,native.shapeIdB);
                uint32_t emitted=0;
                for(int j=0;j<final.pointCount;++j){
                    const auto &point=final.points[j];if(point.separation>0){++positive;continue;}
                    for(int k=0;k<native.manifold.pointCount;++k){
                        const auto &solved=native.manifold.points[k];if(solved.id!=point.id)continue;
                        point_delta=fmaxf(point_delta,hypotf(point.point.x-solved.point.x,point.point.y-solved.point.y));
                        check(expected.count<24,"native expected bound");
                        expected.points[expected.count++]={a,b,{point.point.x,point.point.y},{final.normal.x,final.normal.y},
                            point.separation,solved.normalImpulse};
                        ++emitted;break;
                    }
                }
                if(emitted>1)++multiple;
                if(emitted&&a&&b)++dynamic_pairs;
                if(emitted&&b2Shape_GetType(native.shapeIdA)==b2_segmentShape){
                    if(b2Shape_GetType(native.shapeIdB)==b2_circleShape)++segment_circle;
                    if(b2Shape_GetType(native.shapeIdB)==b2_polygonShape)++segment_polygon;
                }
            }
        }
        check(backend.contacts(opaque,compare,&expected)&&expected.matched==expected.count,"all native contact feature witnesses exactly matched");
        verify_native_pairs(backend,opaque,expected.points,expected.count);
        total+=expected.count;
    }
    check(context.contact_tracking&&context.contact_count==3&&context.contact_capacity==3&&
        context.contact_hit_capacity<roots&&total&&multiple&&positive&&dynamic_pairs&&point_delta>.001f,
        "real multi-point/positive/dynamic contact coverage and current pose correction");
    if(edge)check(segment_circle&&segment_polygon,"both actual segment contact types solved");
    uint32_t visits=0;check(backend.contacts(opaque,stop,&visits)&&visits==1,"native early stop");
    check(backend.remove(opaque,2)&&context.contact_count==2&&context.contact_slots[1]==3,"dense dynamic middle remove");
    check(backend.add(opaque,2,body(p::Motion2D::dynamic_body),circle(.4f),{{{3,2},0},{}},false)&&
        context.contact_count==3&&context.contact_slots[2]==2,"dynamic index slot reuse");
    printf("Box2D3 contact oracle edge=%d below=%d: actual %u witnesses, %u multi-point pairs, %u positive excluded, %u dynamic pairs, max point correction %.6fm\n",
        int(edge),int(below),total,multiple,positive,dynamic_pairs,double(point_delta));
    backend.destroy(opaque);
}
void compound_oracle(){
    auto cfg=config2_v3(roots);cfg.compounds={3,6,2};
    const auto backend=p::box2d3_backend();auto *w=backend.create(cfg);check(w,"actual compound contact oracle");
    auto &c=*static_cast<d::Context *>(w);
    const p::BackendCompoundChild2D floor[]{{rectangle({.5f,.5f}),{{-.15f,0},0},nullptr},{rectangle({.5f,.5f}),{{.15f,0},0},nullptr}};
    const p::BackendCompoundChild2D balls[]{{circle(.3f),{{-.15f,0},0},nullptr},{circle(.3f),{{.15f,0},0},nullptr}};
    check(backend.add_compound(w,0,body(p::Motion2D::static_body),{{{},0},{}},floor,2,false)&&
        backend.add_compound(w,1,body(p::Motion2D::dynamic_body),{{{0,.75f},0},{}},balls,2,false)&&
        backend.add_compound(w,2,body(p::Motion2D::dynamic_body),{{{0,1.3f},0},{}},balls,2,false),"actual six native fixtures");
    uint32_t total=0,dynamic=0,max_adjacency=0;
    for(uint32_t tick=0;tick<120;++tick){
        check(backend.step(w,1.f/60.f),"native compound solve");
        Witnesses expected{};
        for(uint32_t root=1;root<3;++root){
            b2ContactData data[16]{};
            const int count=b2Body_GetContactData(c.bodies[root],data,16);
            check(count>=0&&count<16,"bounded actual native shape adjacency");
            const int capacity=b2Body_GetContactCapacity(c.bodies[root]);
            if(uint32_t(capacity)>max_adjacency)max_adjacency=uint32_t(capacity);
            for(int i=0;i<count;++i){
                const auto &native=data[i];
                const uint32_t a=slot(c,b2Shape_GetBody(native.shapeIdA)),b=slot(c,b2Shape_GetBody(native.shapeIdB));
                if(a&&b&&root!=(a<b?a:b))continue;
                const auto final=actual_final(native.shapeIdA,native.shapeIdB);
                for(int j=0;j<final.pointCount;++j){
                    const auto &point=final.points[j];if(point.separation>0)continue;
                    for(int k=0;k<native.manifold.pointCount;++k){
                        const auto &solved=native.manifold.points[k];if(solved.id!=point.id)continue;
                        check(expected.count<24,"native expected bound");
                        expected.points[expected.count++]={a,b,{point.point.x,point.point.y},{final.normal.x,final.normal.y},point.separation,solved.normalImpulse};
                        if(a&&b)++dynamic;
                        break;
                    }
                }
            }
        }
        check(backend.contacts(w,compare,&expected)&&expected.matched==expected.count,"all real compound shape-pair witnesses once");
        if(tick==60)c.seen_epoch=UINT32_MAX;
        verify_native_pairs(backend,w,expected.points,expected.count);
        total+=expected.count;
    }
    check(total&&dynamic&&max_adjacency>roots-1&&c.contact_hit_capacity>=max_adjacency,"actual compound adjacency exceeds root count");
    printf("Box2D3 compound contact oracle: %u exact witnesses, %u dynamic/dynamic, max actual adjacency %u (root cap %u)\n",total,dynamic,max_adjacency,roots);
    backend.destroy(w);
}
struct Seen {p::PhysicsContact2D contacts[16]{};uint32_t count{};};
bool record_contact(void *opaque,const p::PhysicsContact2D &point){
    auto &s=*static_cast<Seen *>(opaque);
    check(s.count<16&&point.separation<=0&&point.normal_impulse>=0,"actual finite nonpositive manifold");
    s.contacts[s.count++]=point;return true;
}
Seen raw(p::PhysicsWorld2D *w){Seen s{};check(p::physics2d_visit_contacts(w,record_contact,&s).status==p::PhysicsStatus::ok,"raw contacts");return s;}
struct Events {p::PhysicsContactEvent2D values[16]{};uint32_t count{},begin{},persist{},end{};};
bool record_event(void *opaque,const p::PhysicsContactEvent2D &ev){
    auto &s=*static_cast<Events *>(opaque);check(s.count<16,"event capacity");s.values[s.count++]=ev;
    switch(ev.phase){case p::ContactPhase::begin:++s.begin;break;case p::ContactPhase::persist:++s.persist;break;case p::ContactPhase::end:++s.end;break;}
    return true;
}
Events events(p::PhysicsWorld2D *w){Events s{};check(p::physics2d_visit_contact_events(w,record_event,&s).status==p::PhysicsStatus::ok,"history");return s;}
bool pair(const p::PhysicsContactEvent2D &x,e::EcsEntity a,e::EcsEntity b){return (x.a==a&&x.b==b)||(x.a==b&&x.b==a);}
void actual_ecs_contacts(){
    auto f=fixture();auto cfg=config2_v3(3);cfg.max_contact_pairs=3;
    const auto floor=spawn2(f,body(p::Motion2D::static_body),rectangle({5,.5f}),{0,-.5f});
    auto ball=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,.45f});
    const auto gap=spawn2(f,body(p::Motion2D::static_body),circle(.2f),{8,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"actual ECS solid contact world");
    check(!raw(w).count&&!events(w).count,"no pre-step contact");
    steps2(w,1);auto ev=events(w);
    check(raw(w).count==1&&ev.begin==1&&pair(ev.values[0],floor,ball),"native solved final contact begin");
    steps2(w,180);auto s=raw(w);ev=events(w);
    check(s.count==1&&ev.persist==1&&pair(ev.values[0],floor,ball)&&s.contacts[0].normal_impulse>0&&fabsf(s.contacts[0].point.y)<.01f,"resting actual cached impulse");
    const auto old=ball;check(e::ecs_despawn(f.ecs,ball)==e::ECS_OK,"old contacting entity removed");
    Seen stale{};const auto r=p::physics2d_visit_contacts(w,record_contact,&stale);
    check(r.status==p::PhysicsStatus::stale&&r.entity==old&&!stale.count,"stale native contact rejected");
    ball=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,.45f});
    check(ball.index==old.index&&ball.generation!=old.generation,"recycled ECS index");
    steps2(w,1);ev=events(w);
    check(ev.count==2&&ev.begin==1&&ev.end==1&&raw(w).count==1,"new exact contact generation and historical end");
    for(uint32_t i=0;i<ev.count;++i)check(pair(ev.values[i],floor,ev.values[i].phase==p::ContactPhase::end?old:ball),"exact generation event");
    check(e::ecs_add(f.ecs,floor,f.ids.sensor2d,nullptr)==e::ECS_OK,"actual floor sensor toggle");steps2(w,1);
    check(!raw(w).count&&events(w).end==1&&e::ecs_alive(f.ecs,gap),"no fabricated contact for sensor");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void compare_events(const Events &a,const Events &b){
    check(a.count==b.count,"twin event count");
    for(uint32_t i=0;i<a.count;++i)
        check(a.values[i].a==b.values[i].a&&a.values[i].b==b.values[i].b&&a.values[i].phase==b.values[i].phase,"exact ordered generation-qualified event");
}
void twin_history(){
    Fixture f[2]{fixture(),fixture()};
    p::PhysicsWorld2D *w[2]{};
    e::EcsEntity floor[2]{},mover[2]{};
    auto cfg=config2_v3(4);cfg.max_contact_pairs=8;cfg.max_overlap_pairs=8;
    for(uint32_t i=0;i<2;++i){
        floor[i]=spawn2(f[i],body(p::Motion2D::static_body),rectangle({5,.5f}),{0,-.5f});
        mover[i]=spawn2(f[i],body(p::Motion2D::dynamic_body),rectangle({.5f,.5f}),{0,.45f});
        spawn2(f[i],body(p::Motion2D::dynamic_body),circle(.4f),{2,.35f});
        auto sensor=spawn2(f[i],body(p::Motion2D::static_body),rectangle({4,2}),{0,1});
        check(e::ecs_add(f[i].ecs,sensor,f[i].ids.sensor2d,nullptr)==e::ECS_OK,"twin sensor");
        auto backend=p::box2d3_backend();
        if(i){backend.capabilities&=~p::physics2d_contact_pairs;backend.contact_pairs=nullptr;}
        w[i]=p::physics2d_create(f[i].ecs,f[i].scene,f[i].ids,cfg,backend);check(w[i],"twin world");
    }
    uint32_t begin=0,persist=0,end=0,raw_count=0,overlap_count=0;
    for(uint32_t tick=0;tick<300;++tick){
        for(uint32_t i=0;i<2;++i){
            if(tick==70){
                const auto old=mover[i];check(e::ecs_despawn(f[i].ecs,old)==e::ECS_OK,"twin despawn");
                mover[i]=spawn2(f[i],body(p::Motion2D::dynamic_body),rectangle({.5f,.5f}),{0,.45f});
                check(mover[i].index==old.index&&mover[i].generation!=old.generation,"twin generation reuse");
            }
            if(tick==140)check(e::ecs_add(f[i].ecs,floor[i],f[i].ids.sensor2d,nullptr)==e::ECS_OK,"twin floor becomes sensor");
            if(tick==141)check(e::ecs_remove(f[i].ecs,floor[i],f[i].ids.sensor2d)==e::ECS_OK,"twin floor becomes solid");
            steps2(w[i],1);
        }
        const auto a=events(w[0]),b=events(w[1]);compare_events(a,b);
        begin+=a.begin;persist+=a.persist;end+=a.end;
        Events overlaps[2]{};
        for(uint32_t i=0;i<2;++i)check(p::physics2d_visit_overlap_events(w[i],record_event,&overlaps[i]).status==p::PhysicsStatus::ok,"twin overlap events");
        compare_events(overlaps[0],overlaps[1]);overlap_count+=overlaps[0].count;
        const auto x=raw(w[0]),y=raw(w[1]);check(x.count==y.count,"twin raw count");raw_count+=x.count;
        for(uint32_t j=0;j<x.count;++j){
            const auto &u=x.contacts[j],&v=y.contacts[j];
            check(u.a==v.a&&u.b==v.b&&u.point.x==v.point.x&&u.point.y==v.point.y&&
                u.normal_a_to_b.x==v.normal_a_to_b.x&&u.normal_a_to_b.y==v.normal_a_to_b.y&&
                u.separation==v.separation&&u.normal_impulse==v.normal_impulse,"twin raw feature exactly equal");
        }
        const auto t0=pose(f[0],mover[0]),t1=pose(f[1],mover[1]);
        const auto v0=velocity2(f[0],mover[0]),v1=velocity2(f[1],mover[1]);
        check(t0.translation.x==t1.translation.x&&t0.translation.y==t1.translation.y&&v0.linear.x==v1.linear.x&&v0.linear.y==v1.linear.y&&v0.angular==v1.angular,"twin motion equal");
    }
    check(begin&&persist&&end&&raw_count&&overlap_count,"twin real event coverage");
    printf("Pair history twin: begin=%u persist=%u end=%u raw=%u overlaps=%u\n",begin,persist,end,raw_count,overlap_count);
    for(uint32_t i=0;i<2;++i){p::physics2d_destroy(w[i]);e::ecs_destroy(f[i].ecs);}
}
void speculative_and_capacity(bool fallback){
    auto backend=p::box2d3_backend();
    if(fallback){backend.capabilities&=~p::physics2d_contact_pairs;backend.contact_pairs=nullptr;}
    auto f=fixture();auto cfg=config2_v3(2);cfg.gravity={};cfg.max_contact_pairs=1;
    spawn2(f,body(p::Motion2D::static_body),rectangle({4,.5f}),{0,-.5f});
    spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,.502f});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"speculative positive gap");
    steps2(w,1);check(!raw(w).count&&!events(w).count,"positive speculative point not a solved penetration");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
    f=fixture();cfg=config2_v3(3);cfg.max_contact_pairs=1;
    spawn2(f,body(p::Motion2D::static_body),rectangle({4,.5f}),{0,-.5f});
    const auto b=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{-2,.45f});
    spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{2,.45f});
    p::Load2D load{};load.impulse={.1f,0};check(e::ecs_add(f.ecs,b,f.ids.load2d,&load)==e::ECS_OK,"pending authored load");
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"bounded contact history");
    const auto before=pose(f,b);const auto result=p::physics2d_step(w);const auto stats=p::physics2d_stats(w);
    const auto *pending=static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,b,f.ids.load2d));
    check(result.status==p::PhysicsStatus::contact_capacity&&stats.faulted&&!stats.contact_step&&!stats.contact_pairs&&
        pose(f,b).translation.y==before.translation.y&&velocity2(f,b).linear.x==0&&pending&&pending->impulse.x==.1f,"contact history overflow atomic");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
}
int main(){geometry_visit_lifetime();actual_native_oracle();actual_native_oracle(true,false);actual_native_oracle(true,true);compound_oracle();actual_ecs_contacts();twin_history();speculative_and_capacity(false);speculative_and_capacity(true);puts("Box2D3 contact feature semantics PASS");}
