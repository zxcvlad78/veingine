#include "fixture2d.hpp"
namespace p=veingine::physics;namespace e=veingine::ecs;namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
p::OverlapQuery2D volume(p::Collider2D shape,p::Vec2 at={},float angle=0){return {shape,{at,angle},1,1};}
uint32_t query(p::PhysicsWorld2D *w,const p::OverlapQuery2D &q,p::PhysicsVolumeHit2D *out,uint32_t cap,e::EcsEntity ignore={}){
    uint32_t count=UINT32_MAX;const auto r=p::physics2d_query_overlap(w,q,out,cap,&count,ignore);
    if(r.status!=p::PhysicsStatus::ok)fprintf(stderr,"volume query: %s\n",p::physics_status_text(r.status));
    check(r.status==p::PhysicsStatus::ok&&count<=cap,"actual native volume query");return count;
}
bool contains(const p::PhysicsVolumeHit2D *hits,uint32_t count,e::EcsEntity ent,bool sensor=false){
    for(uint32_t i=0;i<count;++i)if(hits[i].entity==ent&&hits[i].sensor==sensor)return true;
    return false;
}
void primitives_filters_capacity(){
    auto f=fixture();auto cfg=config2(5);cfg.gravity={};cfg.max_query_hits=4;
    const auto left=spawn2(f,body(p::Motion::static_body),circle(.4f),{-2,0});
    const auto center=spawn2(f,body(p::Motion::static_body),rectangle({.3f,.6f}),{0,0});
    const auto filtered=spawn2(f,body(p::Motion::static_body,2,2),circle(.4f),{-1,0});
    const auto sensor=spawn2(f,body(p::Motion::static_body),circle(.3f),{1,0});
    check(e::ecs_add(f.ecs,sensor,f.ids.sensor2d,nullptr)==e::ECS_OK,"actual sensor");
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());
    check(w&&p::physics2d_stats(w).query_capacity==4,"bounded result scratch");steps2(w,1);
    auto q=volume(circle(3));p::PhysicsVolumeHit2D hits[8]{};uint32_t n=query(w,q,hits,8);
    check(n==2&&hits[0].entity==left&&hits[1].entity==center&&!hits[0].sensor&&!hits[1].sensor,"actual unique solid roots sorted by entity; filtered and sensor excluded");
    q.sensors=p::SensorRayMode::include;n=query(w,q,hits,8);
    check(n==3&&contains(hits,n,sensor,true)&&contains(hits,n,left)&&contains(hits,n,center),"include actual sensor");
    q.sensors=p::SensorRayMode::only;n=query(w,q,hits,8);
    check(n==1&&hits[0].entity==sensor&&hits[0].sensor&&!query(w,q,hits,8,sensor),"sensor-only exact ignore");
    q.sensors=p::SensorRayMode::include;n=query(w,q,hits,8,center);
    check(n==2&&contains(hits,n,left)&&contains(hits,n,sensor,true),"exact ignored solid root");
    q.group=q.mask=2;check(query(w,q,hits,8)==1&&hits[0].entity==filtered,"mutual filters");
    q.group=q.mask=1;q.sensors=p::SensorRayMode::exclude;
    p::PhysicsVolumeHit2D untouched[4]{};for(auto &h:untouched)h={left,true};
    unsigned char before[sizeof(untouched)];memcpy(before,untouched,sizeof(before));uint32_t count=77;
    const auto failed=p::physics2d_query_overlap(w,q,untouched,1,&count);
    check(failed.status==p::PhysicsStatus::query_capacity&&count==77&&!memcmp(before,untouched,sizeof(before))&&!p::physics2d_stats(w).faulted,
        "caller capacity failure leaves full output bytes and count unchanged, world not faulted");
    check(p::physics2d_query_overlap(w,q,nullptr,0,&count).status==p::PhysicsStatus::query_capacity&&count==77,"zero caller cap actual hit");
    auto miss=volume(circle(.1f),{20,0});check(p::physics2d_query_overlap(w,miss,nullptr,0,&count).status==p::PhysicsStatus::ok&&!count,"zero-capacity empty query");
    count=77;
    check(p::physics2d_query_overlap(w,q,nullptr,1,&count).status==p::PhysicsStatus::invalid&&count==77,"invalid null output");
    check(p::physics2d_query_overlap(w,q,untouched,4,reinterpret_cast<uint32_t *>(untouched)).status==p::PhysicsStatus::invalid&&!memcmp(before,untouched,sizeof(before)),"count/output alias forbidden");
    auto invalid=q;invalid.shape.dimensions.x=-1;check(p::physics2d_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::invalid&&count==77,"invalid dimensions");
    invalid=q;invalid.pose.angle=NAN;check(p::physics2d_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::invalid,"invalid angle");
    invalid=q;invalid.group=65536;check(p::physics2d_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::invalid,"invalid native mask width");
    invalid=q;invalid.shape={p::Shape2D::compound,{}};check(p::physics2d_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::unsupported,"no fake compound query volume");
    invalid=q;invalid.shape={p::Shape2D::chain,{}};check(p::physics2d_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::unsupported,"no fake chain query volume");
    q.mask=0;check(!query(w,q,hits,8),"explicit empty mask");q.mask=1;
    check(e::ecs_despawn(f.ecs,left)==e::ECS_OK,"despawn actual root before step");
    check(p::physics2d_query_overlap(w,q,untouched,4,&count).status==p::PhysicsStatus::stale&&count==77&&!memcmp(before,untouched,sizeof(before)),"stale hit transactional");
    check(p::physics2d_query_overlap(w,q,untouched,4,&count,left).status==p::PhysicsStatus::stale,"stale ignore");
    const auto reused=spawn2(f,body(p::Motion::static_body),circle(.4f),{-2,0});
    check(reused.index==left.index&&reused.generation!=left.generation&&p::physics2d_query_overlap(w,q,untouched,4,&count).status==p::PhysicsStatus::stale,"native old generation cannot resolve recycled ECS slot");
    steps2(w,1);n=query(w,q,hits,8);check(n==2&&contains(hits,n,reused)&&contains(hits,n,center),"actual rebound source");
    p::physics2d_destroy(w);cfg.max_query_hits=1;
    w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"smaller configured scratch");steps2(w,1);
    check(p::physics2d_query_overlap(w,q,untouched,4,&count).status==p::PhysicsStatus::query_capacity&&count==77&&!memcmp(before,untouched,sizeof(before)),"configured capacity independently enforced");
    check(query(w,q,hits,8,center)==1&&hits[0].entity==reused,"retry succeeds within bounded limit");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void convex_and_compound(){
    auto f=fixture();auto cfg=config2(6);cfg.gravity={};cfg.max_query_hits=6;cfg.compounds={1,2,2};cfg.max_polygons=1;
    const auto root=spawn2(f,body(p::Motion::static_body),{p::Shape2D::compound,{}},{0,0});
    for(uint32_t i=0;i<2;++i){
        e::EcsEntity child{};const s::Parent relation{root};s::Transform local{};local.translation.x=i?2.f:-2.f;
        const auto shape=rectangle({.4f,.4f});
        check(e::ecs_spawn(f.ecs,{&f.ids.compound_child2d,1},&child)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.ids.collider2d,&shape)==e::ECS_OK&&
            e::ecs_set(f.ecs,child,f.scene.local,&local)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.scene.parent,&relation)==e::ECS_OK,"actual compound children");
    }
    const auto corner=spawn2(f,body(p::Motion::static_body),circle(.05f),{8.85f,.85f});
    const auto inside=spawn2(f,body(p::Motion::static_body),circle(.05f),{8.1f,.1f});
    const auto right=spawn2(f,body(p::Motion::static_body),circle(.05f),{12.6f,0});
    const auto up=spawn2(f,body(p::Motion::static_body),circle(.05f),{12,.6f});
    const auto target=spawn2(f,body(p::Motion::static_body),{p::Shape2D::polygon,{}},{16,0});
    const p::Polygon2D triangle{3,{{0,0},{1,0},{0,1}}};
    check(e::ecs_add(f.ecs,target,f.ids.polygon2d,&triangle)==e::ECS_OK,"actual polygon target");
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d_backend());check(w,"actual compound volume world without sensors");steps2(w,1);
    p::PhysicsVolumeHit2D hits[8]{};
    auto q=volume(circle(.6f));check(!query(w,q,hits,8),"compound AABB gap empty");
    q=volume(rectangle({2.5f,.5f}));check(query(w,q,hits,8)==1&&hits[0].entity==root,"two real child overlaps emit one root");
    q=volume(circle(.2f),{2,0});check(query(w,q,hits,8)==1&&hits[0].entity==root,"later actual child hit independent of others");
    q=volume({p::Shape2D::polygon,{}},{8,0});q.polygon=&triangle;
    check(query(w,q,hits,8)==1&&hits[0].entity==inside,"true triangle query excludes AABB corner");
    q=volume(rectangle({.5f,.5f}),{8.5f,.5f});check(query(w,q,hits,8)==2&&contains(hits,2,corner)&&contains(hits,2,inside),"actual enclosing box differs");
    q=volume(rectangle({.7f,.1f}),{12,0});check(query(w,q,hits,8)==1&&hits[0].entity==right,"horizontal actual box");
    q.pose.angle=1.57079632679f;check(query(w,q,hits,8)==1&&hits[0].entity==up,"rotated actual box");
    q=volume(circle(.1f),{16.85f,.85f});check(!query(w,q,hits,8),"polygon target enclosing corner empty");
    q.pose.position={16.1f,.1f};check(query(w,q,hits,8)==1&&hits[0].entity==target,"polygon target exact interior");
    auto bad=triangle;bad.vertices[2]={2,0};q=volume({p::Shape2D::polygon,{}},{8,0});q.polygon=&bad;uint32_t n=99;
    check(p::physics2d_query_overlap(w,q,hits,8,&n).status==p::PhysicsStatus::invalid&&n==99,"degenerate polygon query rejected");
    q.polygon=nullptr;check(p::physics2d_query_overlap(w,q,hits,8,&n).status==p::PhysicsStatus::invalid,"missing polygon source");
    q=volume(circle(.2f));q.polygon=&triangle;check(p::physics2d_query_overlap(w,q,hits,8,&n).status==p::PhysicsStatus::invalid,"unused polygon source rejected");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void moving_snapshot(){
    auto a=fixture(),b=fixture();auto cfg=config2(3);cfg.gravity={};cfg.max_query_hits=3;cfg.max_contact_pairs=3;
    auto setup=[](Fixture &f,e::EcsEntity *kin){
        spawn2(f,body(p::Motion::static_body),rectangle({.1f,2}),{2,0});
        const auto ent=spawn2(f,body(p::Motion::dynamic_body),circle(.25f),{-2,0},7,0,{{60,0},0});
        *kin=spawn2(f,body(p::Motion::kinematic_body),circle(.25f),{-2,3},7,0,{{60,0},0});return ent;
    };
    e::EcsEntity ka{},kb{};const auto ea=setup(a,&ka),eb=setup(b,&kb);
    auto *wa=p::physics2d_create(a.ecs,a.scene,a.ids,cfg,p::box2d_backend()),*wb=p::physics2d_create(b.ecs,b.scene,b.ids,cfg,p::box2d_backend());
    check(wa&&wb,"actual moving worlds");steps2(wa,1);steps2(wb,1);
    p::PhysicsVolumeHit2D hits[4]{};
    auto q=volume(circle(.15f),{-1,0});check(query(wb,q,hits,4)==1&&hits[0].entity==eb&&!query(wb,q,hits,4,eb),"committed native dynamic pose and ignore");
    q.pose.position={-2,0};check(!query(wb,q,hits,4),"old native dynamic pose misses");
    q.pose.position={-1,3};check(query(wb,q,hits,4)==1&&hits[0].entity==kb,"committed native kinematic pose");
    for(uint32_t i=0;i<10;++i){
        steps2(wa,1);steps2(wb,1);
        const auto pos=pose(b,eb);q.pose.position={pos.translation.x,pos.translation.y};check(contains(hits,query(wb,q,hits,4),eb),"actual overlapping body");
        const auto x=pose(a,ea),y=pose(b,eb);const auto va=velocity2(a,ea),vb=velocity2(b,eb);
        check(x.translation.x==y.translation.x&&x.translation.y==y.translation.y&&va.linear.x==vb.linear.x&&va.linear.y==vb.linear.y&&
            p::physics2d_stats(wa).contact_pairs==p::physics2d_stats(wb).contact_pairs,"query interleaving leaves native trajectory and committed contacts unchanged");
    }
    p::physics2d_destroy(wa);p::physics2d_destroy(wb);e::ecs_destroy(a.ecs);e::ecs_destroy(b.ecs);
}
bool duplicate(void *,const p::OverlapQuery2D &,uint32_t,p::BackendVolumeVisitor2D cb,void *user){return cb(user,0)?(cb(user,0),true):true;}
bool bad_slot(void *,const p::OverlapQuery2D &,uint32_t,p::BackendVolumeVisitor2D cb,void *user){cb(user,UINT32_MAX);return true;}
bool bad_backend(void *,const p::OverlapQuery2D &,uint32_t,p::BackendVolumeVisitor2D,void *){return false;}
bool bad_filter(void *,const p::OverlapQuery2D &,uint32_t,p::BackendVolumeVisitor2D cb,void *user){cb(user,0);return true;}
void optional_backend_fault(){
    auto f=fixture();auto cfg=config2(2);cfg.gravity={};cfg.max_query_hits=2;
    const auto ent=spawn2(f,body(p::Motion::static_body),circle(.4f),{0,0});
    auto native=p::box2d_backend();native.capabilities&=~p::physics2d_volume_queries;native.query_overlap=nullptr;
    check(!p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native),"configured query storage requires real backend capability");
    cfg.max_query_hits=0;auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native);check(w,"optional absent backend world");steps2(w,1);
    auto q=volume(circle(.2f));p::PhysicsVolumeHit2D out[2]{{ent,true},{ent,true}};unsigned char before[sizeof(out)];memcpy(before,out,sizeof(out));uint32_t n=77;
    check(p::physics2d_query_overlap(w,q,out,2,&n).status==p::PhysicsStatus::unsupported&&n==77&&!memcmp(before,out,sizeof(out)),"disabled optional capability preserved output");
    const auto disabled_bytes=p::physics2d_stats(w).core_allocated_bytes;
    p::physics2d_destroy(w);cfg.max_query_hits=2;
    using Fn=decltype(native.query_overlap);const Fn probes[]{duplicate,bad_slot,bad_filter,bad_backend};
    for(uint32_t i=0;i<4;++i){
        native=p::box2d_backend();native.query_overlap=probes[i];w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,native);check(w,"trusted backend fault fixture");steps2(w,1);
        check(p::physics2d_stats(w).core_allocated_bytes==disabled_bytes+2*sizeof(p::PhysicsVolumeHit2D),"only configured result-stage memory added");
        q.mask=i==2?0:1;
        check(p::physics2d_query_overlap(w,q,out,2,&n).status==p::PhysicsStatus::backend_failed&&p::physics2d_stats(w).faulted&&n==77&&!memcmp(before,out,sizeof(out)),"duplicate/malformed slot or filtered native result faults atomically");
        p::physics2d_destroy(w);
    }
    e::ecs_destroy(f.ecs);
}
}
int main(){primitives_filters_capacity();convex_and_compound();moving_snapshot();optional_backend_fault();puts("Native 2D overlap volume geometry / bounded transaction PASS");}
