#include "mesh_test_fixture.hpp"
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
using namespace veingine::physics::test;
namespace {
p::OverlapQuery3D volume(p::Collider3D shape,s::Vec3 at={}){return {shape,{at,{0,0,0,1}},1,1};}
uint32_t query(p::PhysicsWorld *w,const p::OverlapQuery3D &q,p::PhysicsVolumeHit3D *out,uint32_t cap,e::EcsEntity ignore={}){
    uint32_t n=77;const auto r=p::physics_query_overlap(w,q,out,cap,&n,ignore);
    if(r.status!=p::PhysicsStatus::ok)fprintf(stderr,"query: %s (%u/%u)\n",p::physics_status_text(r.status),r.entity.index,r.entity.generation);
    check(r.status==p::PhysicsStatus::ok,"real native overlap");return n;
}
bool contains(const p::PhysicsVolumeHit3D *h,uint32_t n,e::EcsEntity ent,bool sensor=false){
    for(uint32_t i=0;i<n;++i)if(h[i].entity==ent&&h[i].sensor==sensor)return true;
    return false;
}
void primitives_filters_capacity(){
    auto f=fixture();auto cfg=config(4);cfg.gravity={};cfg.max_query_hits=4;
    const auto left=spawn(f,body(p::Motion::static_body),sphere(.4f),{-2,0,0});
    const auto center=spawn(f,body(p::Motion::static_body),box({.4f,.4f,.4f}),{0,0,0});
    const auto sensor=spawn(f,body(p::Motion::static_body),sphere(.4f),{2,0,0});
    const auto filtered=spawn(f,body(p::Motion::static_body,0x80000000u,0x80000000u),sphere(.4f),{0,2,0});
    check(e::ecs_add(f.ecs,sensor,f.ids.sensor,nullptr)==e::ECS_OK,"actual sensor");
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w&&p::physics_stats(w).query_capacity==4,"optional volume budget");steps(w,1);
    auto q=volume(sphere(3));p::PhysicsVolumeHit3D hits[8]{};uint32_t n=query(w,q,hits,8);
    check(n==2&&hits[0].entity==left&&hits[1].entity==center&&!hits[0].sensor&&!hits[1].sensor,"unique sorted solid roots");
    q.sensors=p::SensorRayMode::include;n=query(w,q,hits,8);
    check(n==3&&contains(hits,n,sensor,true)&&contains(hits,n,left)&&contains(hits,n,center),"include actual sensor");
    q.sensors=p::SensorRayMode::only;n=query(w,q,hits,8);
    check(n==1&&hits[0].entity==sensor&&hits[0].sensor&&!query(w,q,hits,8,sensor),"sensor-only exact ignore");
    q.sensors=p::SensorRayMode::include;n=query(w,q,hits,8,center);
    check(n==2&&contains(hits,n,left)&&contains(hits,n,sensor,true),"exact ignored solid root");
    q.group=q.mask=0x80000000u;check(query(w,q,hits,8)==1&&hits[0].entity==filtered,"all 32 filter bits bilateral");
    q.group=q.mask=1;q.sensors=p::SensorRayMode::exclude;
    auto boundary=volume(sphere(.1f),{-2.5f,0,0});
    check(query(w,boundary,hits,8)==1&&hits[0].entity==left,"actual touching sphere, no positive margin");
    boundary.pose.translation.x=-2.5001f;check(!query(w,boundary,hits,8),"positive separation excluded");
    p::PhysicsVolumeHit3D untouched[4]{};for(auto &h:untouched)h={left,true};
    unsigned char before[sizeof(untouched)];memcpy(before,untouched,sizeof(before));uint32_t count=77;
    const auto failed=p::physics_query_overlap(w,q,untouched,1,&count);
    check(failed.status==p::PhysicsStatus::query_capacity&&count==77&&!memcmp(before,untouched,sizeof(before))&&!p::physics_stats(w).faulted,"caller capacity failure atomic");
    check(p::physics_query_overlap(w,q,nullptr,0,&count).status==p::PhysicsStatus::query_capacity&&count==77,"zero capacity actual hit");
    auto miss=volume(sphere(.1f),{20,0,0});check(p::physics_query_overlap(w,miss,nullptr,0,&count).status==p::PhysicsStatus::ok&&!count,"zero capacity empty query");
    count=77;
    check(p::physics_query_overlap(w,q,nullptr,1,&count).status==p::PhysicsStatus::invalid&&count==77,"null output invalid");
    check(p::physics_query_overlap(w,q,untouched,4,&count,{1,0}).status==p::PhysicsStatus::invalid&&count==77,"non-null index without generation invalid");
    check(p::physics_query_overlap(w,q,untouched,4,reinterpret_cast<uint32_t *>(untouched)).status==p::PhysicsStatus::invalid&&!memcmp(before,untouched,sizeof(before)),"count/output alias forbidden");
    auto invalid=q;invalid.shape.dimensions.x=-1;check(p::physics_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::invalid&&count==77,"invalid shape");
    invalid=q;invalid.pose.rotation={0,0,0,0};check(p::physics_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::invalid,"invalid quaternion");
    invalid=q;invalid.pose.translation.x=NAN;check(p::physics_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::invalid,"nonfinite pose");
    invalid=q;invalid.sensors=p::SensorRayMode(255);check(p::physics_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::invalid,"invalid sensor mode");
    invalid=q;invalid.shape={p::Shape3D::compound,{},0};check(p::physics_query_overlap(w,invalid,untouched,4,&count).status==p::PhysicsStatus::unsupported,"no fake compound query");
    q.mask=0;check(!query(w,q,hits,8),"explicit empty mask");q.mask=1;
    check(e::ecs_despawn(f.ecs,left)==e::ECS_OK,"despawn root before sync");
    check(p::physics_query_overlap(w,q,untouched,4,&count).status==p::PhysicsStatus::stale&&count==77&&!memcmp(before,untouched,sizeof(before)),"stale actual target atomic");
    check(p::physics_query_overlap(w,q,untouched,4,&count,left).status==p::PhysicsStatus::stale,"stale ignored root");
    const auto reused=spawn(f,body(p::Motion::static_body),sphere(.4f),{-2,0,0});
    check(reused.index==left.index&&reused.generation!=left.generation&&p::physics_query_overlap(w,q,untouched,4,&count).status==p::PhysicsStatus::stale,"native old generation cannot resolve recycled slot");
    steps(w,1);n=query(w,q,hits,8);check(n==2&&contains(hits,n,reused)&&contains(hits,n,center),"actual rebound source");
    p::physics_destroy(w);cfg.max_query_hits=1;
    w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"smaller configured scratch");steps(w,1);
    check(p::physics_query_overlap(w,q,untouched,4,&count).status==p::PhysicsStatus::query_capacity&&count==77&&!memcmp(before,untouched,sizeof(before)),"configured capacity independently enforced");
    check(query(w,q,hits,8,center)==1&&hits[0].entity==reused,"retry succeeds");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
}
void actual_mesh_and_compound(){
    auto f=fixture();const auto as=assets();
    constexpr char tetra[]="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    constexpr char triangle[]="v 0 0 0\nv 0 0 3\nv 3 0 0\nf 1 2 3\n";
    const auto hull_source=request_mesh(as,"volume-hull.obj",tetra,sizeof(tetra)-1),tri_source=request_mesh(as,"volume-triangle.obj",triangle,sizeof(triangle)-1);
    const auto hull=spawn_mesh(f,source("volume-hull.obj",hull_source),{p::Shape3D::convex_mesh,{},0},{8,0,0});
    const auto tri=spawn_mesh(f,source("volume-triangle.obj",tri_source),{p::Shape3D::triangle_mesh,{},0},{12,0,0});
    const auto root=spawn(f,body(p::Motion::static_body),{p::Shape3D::compound,{},0},{0,0,0});
    for(uint32_t i=0;i<2;++i){
        e::EcsEntity child{};const s::Parent relation{root};s::Transform local{};local.translation.x=i?2.f:-2.f;
        const auto shape=box({.4f,.4f,.4f});
        check(e::ecs_spawn(f.ecs,{&f.ids.compound_child,1},&child)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.ids.collider,&shape)==e::ECS_OK&&
              e::ecs_set(f.ecs,child,f.scene.local,&local)==e::ECS_OK&&e::ecs_set(f.ecs,child,f.scene.parent,&relation)==e::ECS_OK,"actual compound children");
    }
    const auto corner=spawn(f,body(p::Motion::static_body),sphere(.05f),{20.85f,.85f,.85f});
    const auto inside=spawn(f,body(p::Motion::static_body),sphere(.05f),{20.1f,.1f,.1f});
    const auto right=spawn(f,body(p::Motion::static_body),sphere(.05f),{24.6f,0,0});
    const auto up=spawn(f,body(p::Motion::static_body),sphere(.05f),{24,.6f,0});
    auto cfg=mesh_config(as,7,2,1);cfg.gravity={};cfg.max_query_hits=7;cfg.compounds={1,2,2};
    auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,p::bullet_backend());check(w,"actual compound/asset mesh world");steps(w,1);
    p::PhysicsVolumeHit3D hits[8]{};
    auto q=volume(sphere(.6f));check(!query(w,q,hits,8),"compound AABB gap empty");
    q.pose.translation.x=-2;check(query(w,q,hits,8)==1&&hits[0].entity==root,"actual compound child");
    q=volume(box({3,.5f,.5f}));check(query(w,q,hits,8)==1&&hits[0].entity==root,"multiple actual compound child contacts emit one root");
    q=volume(sphere(.1f),{8.8f,.8f,.8f});check(!query(w,q,hits,8),"tetrahedron empty bounding corner");
    q.pose.translation={8.15f,.15f,.15f};check(query(w,q,hits,8)==1&&hits[0].entity==hull,"inside actual convex hull");
    q=volume(sphere(.25f),{14.6f,.1f,2.6f});check(!query(w,q,hits,8),"triangle empty bounding corner");
    q.pose.translation={12.5f,.1f,.5f};check(query(w,q,hits,8)==1&&hits[0].entity==tri,"actual triangle surface");
    q.pose.translation.y=.26f;check(!query(w,q,hits,8),"positive separation not counted");
    q=volume(sphere(1),{20,0,0});const auto n=query(w,q,hits,8);check(n==1&&contains(hits,n,inside)&&!contains(hits,n,corner),"sphere actual corner exclusion");
    q=volume(box({.8f,.15f,.15f}),{24,0,0});check(query(w,q,hits,8)==1&&hits[0].entity==right,"actual oriented box");
    q.pose.rotation={0,0,1,1};check(query(w,q,hits,8)==1&&hits[0].entity==up,"normalized rotated box");
    q=volume({p::Shape3D::capsule_y,{.15f,.7f,0},0},{24,0,0});check(query(w,q,hits,8)==1&&hits[0].entity==up,"actual capsule");
    q.pose.rotation={0,0,1,1};check(query(w,q,hits,8)==1&&hits[0].entity==right,"actual rotated capsule");
    p::physics_destroy(w);e::ecs_destroy(f.ecs);
    check(a::asset_release(as.server,hull_source)==a::ASSET_OK&&a::asset_release(as.server,tri_source)==a::ASSET_OK,"release source assets");a::asset_server_destroy(as.server);
}
void moving_snapshot(){
    auto a=fixture(),b=fixture();auto cfg=config(3);cfg.gravity={};cfg.max_contact_pairs=2;cfg.max_query_hits=3;
    auto setup=[](Fixture &f){
        spawn(f,body(p::Motion::static_body),box({.05f,2,2}),{0,0,0});
        const auto ent=spawn(f,body(p::Motion::dynamic_body),sphere(.15f),{-2,0,0});
        const p::Ccd3D ccd{.1f,.15f};const p::Velocity3D v{{60,0,0},{}};
        check(e::ecs_add(f.ecs,ent,f.ids.ccd,&ccd)==e::ECS_OK&&e::ecs_set(f.ecs,ent,f.ids.velocity,&v)==e::ECS_OK,"same actual fixture");
        return ent;
    };
    const auto ea=setup(a),eb=setup(b);auto *wa=p::physics_create(a.ecs,a.scene,a.ids,cfg,p::bullet_backend());auto *wb=p::physics_create(b.ecs,b.scene,b.ids,cfg,p::bullet_backend());
    check(wa&&wb,"two independent native worlds");steps(wa,1);steps(wb,1);
    p::PhysicsVolumeHit3D hits[4]{};auto q=volume(sphere(.1f),{-1,0,0});
    check(query(wb,q,hits,4)==1&&hits[0].entity==eb&&!query(wb,q,hits,4,eb),"committed native moving target and ignore");
    q.pose.translation.x=-2;check(!query(wb,q,hits,4),"old native pose misses");
    for(uint32_t i=0;i<20;++i){
        steps(wa,1);steps(wb,1);q.pose.translation=pose(b,eb).translation;check(contains(hits,query(wb,q,hits,4),eb),"actual overlapping moving body");
        const auto pa=pose(a,ea),pb=pose(b,eb);const auto va=velocity(a,ea),vb=velocity(b,eb);
        check(!memcmp(&pa,&pb,sizeof(pa))&&!memcmp(&va,&vb,sizeof(va))&&p::physics_stats(wa).contact_pairs==p::physics_stats(wb).contact_pairs,"query interleaving does not alter native trajectory/pairs");
    }
    p::physics_destroy(wa);p::physics_destroy(wb);e::ecs_destroy(a.ecs);e::ecs_destroy(b.ecs);
}
bool duplicate(void *,const p::OverlapQuery3D &,uint32_t,p::BackendVolumeVisitor cb,void *user){return cb(user,0)?(cb(user,0),true):true;}
bool bad_slot(void *,const p::OverlapQuery3D &,uint32_t,p::BackendVolumeVisitor cb,void *user){cb(user,UINT32_MAX);return true;}
bool bad_backend(void *,const p::OverlapQuery3D &,uint32_t,p::BackendVolumeVisitor,void *){return false;}
bool filtered(void *,const p::OverlapQuery3D &,uint32_t,p::BackendVolumeVisitor cb,void *user){cb(user,0);return true;}
void optional_backend_fault(){
    auto f=fixture();auto cfg=config(2);cfg.gravity={};cfg.max_query_hits=2;
    const auto ent=spawn(f,body(p::Motion::static_body),sphere(.4f),{});
    auto native=p::bullet_backend();auto bad=native;bad.query_overlap=nullptr;
    check(!p::physics_backend_valid(bad),"advertised capability without callback invalid");
    bad=native;bad.version--;check(!p::physics_backend_valid(bad),"old ABI rejected");
    cfg.max_query_hits=3;check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,native),"query budget cannot exceed body capacity");cfg.max_query_hits=2;
    native.capabilities&=~p::physics_volume_queries;native.query_overlap=nullptr;
    check(!p::physics_create(f.ecs,f.scene,f.ids,cfg,native),"configured query storage requires real backend capability");
    cfg.max_query_hits=0;auto *w=p::physics_create(f.ecs,f.scene,f.ids,cfg,native);check(w,"optional absent backend world");steps(w,1);
    auto q=volume(sphere(.2f));p::PhysicsVolumeHit3D out[2]{{ent,true},{ent,true}};unsigned char before[sizeof(out)];memcpy(before,out,sizeof(out));uint32_t n=77;
    check(p::physics_query_overlap(w,q,out,2,&n).status==p::PhysicsStatus::unsupported&&n==77&&!memcmp(before,out,sizeof(out)),"disabled optional capability preserves output");
    const auto disabled_bytes=p::physics_stats(w).core_allocated_bytes;
    p::physics_destroy(w);cfg.max_query_hits=2;
    using Fn=decltype(native.query_overlap);const Fn probes[]{duplicate,bad_slot,filtered,bad_backend};
    for(uint32_t i=0;i<4;++i){
        native=p::bullet_backend();native.query_overlap=probes[i];w=p::physics_create(f.ecs,f.scene,f.ids,cfg,native);check(w,"trusted backend failure fixture");steps(w,1);
        check(p::physics_stats(w).core_allocated_bytes==disabled_bytes+2*sizeof(p::PhysicsVolumeHit3D),"only configured result-stage memory added");
        q.mask=i==2?0:1;
        check(p::physics_query_overlap(w,q,out,2,&n).status==p::PhysicsStatus::backend_failed&&p::physics_stats(w).faulted&&n==77&&!memcmp(before,out,sizeof(out)),"duplicate/malformed slot/filter/native fault atomic");
        p::physics_destroy(w);
    }
    e::ecs_destroy(f.ecs);
}
}
int main(){primitives_filters_capacity();actual_mesh_and_compound();moving_snapshot();optional_backend_fault();puts("Native 3D overlap geometry / bounded transaction PASS");}
