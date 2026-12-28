#include "fixture2d.hpp"
#include "veingine/physics/box2d3.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/jobs/async.hpp"
#include "veingine/threading/atomic.hpp"

namespace p=veingine::physics;
namespace e=veingine::ecs;
using namespace veingine::physics::test;
namespace {
void config_contract(){
    check(p::box2d3_required_job_capacity(1)==4,"installed native job budget helper");
    auto f=fixture();
    const auto backend=p::box2d3_backend();
    check(p::physics2d_backend_valid(backend)&&backend.capabilities==
        (p::physics2d_substep_solver|p::physics2d_loads|p::physics2d_rays|p::physics2d_ccd|p::physics2d_sweeps|p::physics2d_volume_queries|p::physics2d_sensors|p::physics2d_contacts|p::physics2d_constraints|p::physics2d_edges|p::physics2d_polygons|p::physics2d_compound|p::physics2d_chains|p::physics2d_contact_pairs|p::physics2d_shared_jobs),"exact implemented capability mask");
    auto malformed=backend;malformed.contact_pairs=nullptr;
    check(!p::physics2d_backend_valid(malformed),"pair capability requires callback");
    malformed=backend;malformed.capabilities&=~p::physics2d_contact_pairs;
    check(!p::physics2d_backend_valid(malformed),"pair callback requires capability");
    malformed=backend;malformed.capabilities&=~p::physics2d_contacts;malformed.contacts=nullptr;
    check(!p::physics2d_backend_valid(malformed),"pair capability requires raw contacts");
    const auto reject=[&](const p::PhysicsConfig2D &c){check(!p::physics2d_create(f.ecs,f.scene,f.ids,c,backend),"reject incompatible solver configuration");};
    reject(config2(2));
    auto cfg=config2_v3(2);auto bad=cfg;bad.position_iterations=3;reject(bad);
    bad=cfg;bad.native_substeps=0;reject(bad);
    bad=cfg;bad.limits.max_angular_speed=80;reject(bad);
    bad=cfg;bad.limits.max_linear_speed=1000;reject(bad);
    auto old=backend;--old.version;
    check(!p::physics2d_create(f.ecs,f.scene,f.ids,cfg,old),"old ABI rejected");
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,backend);check(w,"actual native v3 world");
    p::PhysicsHit2D hit{};
    check(p::physics2d_raycast(w,{{0,1},{0,-1},1,1,p::SensorRayMode::include},&hit).status==p::PhysicsStatus::ok&&!hit.hit,"empty sensor-inclusive query");
    auto ent=spawn2(f,body(p::Motion2D::static_body),{p::Shape2D::edge,{1,0}},{});
    check(p::physics2d_step(w).status==p::PhysicsStatus::ok&&p::physics2d_stats(w).bodies==1&&ray2(w,{0,1},{0,-1}).entity==ent,"native finite edge admitted");
    check(e::ecs_despawn(f.ecs,ent)==e::ECS_OK,"remove finite edge");
    ent=spawn2(f,body(p::Motion2D::static_body),circle(.4f),{});
    check(e::ecs_add(f.ecs,ent,f.ids.sensor2d,nullptr)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::ok&&p::physics2d_stats(w).sensors==1,"native sensor supported");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void floor_rays_and_lifecycle(veingine::jobs::JobPool *pool=nullptr){
    auto f=fixture();auto cfg=config2_v3(4);cfg.job_pool=pool;
    auto floor=spawn2(f,body(p::Motion2D::static_body),rectangle({8,.5f}),{0,-.5f});
    auto ball=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,3},12);
    auto filtered=spawn2(f,body(p::Motion2D::dynamic_body,2,2),circle(.4f),{4,3});
    auto slanted=spawn2(f,body(p::Motion2D::static_body),rectangle({1,.25f}),{-4,2},1,1.57079632679f);
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"native v3 floor test");
    steps2(w,180);
    const auto t=pose(f,ball);
    check(fabsf(t.translation.y-.5f)<.03f&&t.translation.z==12&&fabsf(velocity2(f,ball).linear.y)<.03f,"actual circle collision, preserve Z");
    check(pose(f,filtered).translation.y<-10,"native collision filter");
    const auto h=ray2(w,{0,3},{0,-2});
    check(h.entity==ball&&fabsf(h.position.y-(t.translation.y+.5f))<.025f&&h.normal.y>.99f,"actual native circle ray");
    check(!ray2(w,{-3.4f,4},{-3.4f,1.1f}).hit&&ray2(w,{-4,4},{-4,1.1f}).entity==slanted,"actual rotated box ray");
    check(!ray2(w,{0,3},{0,-2},2,2).hit&&!ray2(w,{0,3},{0,-2},1,0).hit,"ray mask");
    check(ray2(w,{0,t.translation.y},{0,-2}).entity==floor,"initial overlap ignored");
    auto moved=pose(f,floor);moved.translation.y=-2.5f;
    check(e::ecs_set(f.ecs,floor,f.scene.local,&moved)==e::ECS_OK,"move sleeping support");steps2(w,1);
    check(velocity2(f,ball).linear.y<-.1f,"moved support wakes");
    steps2(w,180);
    check(fabsf(pose(f,ball).translation.y+1.5f)<.03f,"settle on relocated support");
    check(e::ecs_despawn(f.ecs,floor)==e::ECS_OK,"erase floor");
    p::PhysicsHit2D stale{};
    check(p::physics2d_raycast(w,{{0,-1.5f},{0,-4},1,1},&stale).status==p::PhysicsStatus::stale,"retired floor ray denies stale ECS handle");
    steps2(w,1);
    check(velocity2(f,ball).linear.y<-.1f&&p::physics2d_stats(w).bodies==3,"removed support wakes");
    const auto replacement=spawn2(f,body(p::Motion2D::static_body),circle(.6f),{0,4});
    check(replacement.index==floor.index&&replacement.generation!=floor.generation,"recycled ECS index");
    steps2(w,1);check(ray2(w,{0,6},{0,2}).entity==replacement&&p::physics2d_stats(w).bodies==4,"generation-qualified native slot");
    printf("Box2D3 floor y=%.5f; wake/edit/recycle PASS\n",double(t.translation.y));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void loads_and_motion(veingine::jobs::JobPool *pool=nullptr){
    auto f=fixture();auto cfg=config2_v3(2);cfg.job_pool=pool;cfg.gravity={};
    const auto rotor=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,0},33);
    const auto mover=spawn2(f,body(p::Motion2D::kinematic_body),rectangle({.4f,.4f}),{-5,-5},2,0,{{2,0},.5f});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"v3 load world");
    p::Load2D l{};l.impulse={4,0};l.angular_impulse=.25f;
    check(e::ecs_add(f.ecs,rotor,f.ids.load2d,&l)==e::ECS_OK,"author impulse");steps2(w,1);
    auto v=velocity2(f,rotor);
    check(fabsf(v.linear.x-2)<.0001f&&fabsf(v.angular-1)<.0001f,"actual native circle mass and inertia");
    const auto *consumed=static_cast<const p::Load2D *>(e::ecs_get_const(f.ecs,rotor,f.ids.load2d));
    check(consumed&&!consumed->impulse.x&&!consumed->angular_impulse,"consume once");
    const auto before=pose(f,rotor);
    l.force.x=cfg.limits.max_force+1;
    check(e::ecs_set(f.ecs,rotor,f.ids.load2d,&l)==e::ECS_OK&&p::physics2d_step(w).status==p::PhysicsStatus::invalid_load&&
        pose(f,rotor).translation.x==before.translation.x&&consumed->impulse.x==4,"invalid load rejected atomically");
    l={};check(e::ecs_set(f.ecs,rotor,f.ids.load2d,&l)==e::ECS_OK,"clear load");steps2(w,59);
    const auto t=pose(f,rotor),k=pose(f,mover);
    check(fabsf(t.translation.x-2)<.002f&&t.translation.z==33&&fabsf(t.rotation.z-sinf(.5f))<.002f,"actual native velocity rotation");
    check(fabsf(k.translation.x+3)<.002f&&fabsf(k.rotation.z-sinf(.25f))<.002f&&k.translation.z==2,"kinematic integration");
    l.force={12,0};l.torque=.75f;
    check(e::ecs_set(f.ecs,rotor,f.ids.load2d,&l)==e::ECS_OK,"author force");steps2(w,1);
    v=velocity2(f,rotor);
    check(fabsf(v.linear.x-2.1f)<.001f&&fabsf(v.angular-1.05f)<.001f,"force and torque");
    steps2(w,1);check(fabsf(velocity2(f,rotor).linear.x-2.1f)<.001f,"no repeated force");
    // Authored velocity-only edits retain native rotation. V3 stores sin/cos,
    // not winding, so compare physical orientation, not a fictional angle.
    steps2(w,420);const auto prior=pose(f,rotor);
    v=velocity2(f,rotor);v.linear.y=1;
    check(e::ecs_set(f.ecs,rotor,f.ids.velocity2d,&v)==e::ECS_OK,"velocity-only edit");steps2(w,1);
    const auto after=pose(f,rotor);
    const float cos_delta=prior.rotation.z*after.rotation.z+prior.rotation.w*after.rotation.w;
    check(fabsf(fabsf(cos_delta)-cosf(v.angular*float(double(cfg.fixed_step_ns)*.5e-9)))<.001f,"native rotation preserved across turns");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void ccd(veingine::jobs::JobPool *pool=nullptr){
    auto f=fixture();auto cfg=config2_v3(2);cfg.job_pool=pool;cfg.gravity={};
    const auto wall=spawn2(f,body(p::Motion2D::static_body),rectangle({.0051f,.6f}),{0,0});
    const auto shot=spawn2(f,body(p::Motion2D::dynamic_body),circle(.1f),{-.5f,0},7,0,{{70,0},0});
    cfg.limits.min_extent=.0051f;
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"native thin static CCD");
    steps2(w,1);const float stop=pose(f,shot).translation.x;
    check(stop<-.05f&&stop>-.5f&&p::physics2d_stats(w).ccd_bodies==0,"default continuous static stops");
    check(e::ecs_add(f.ecs,shot,f.ids.ccd2d,nullptr)==e::ECS_OK,"opt into native bullet");
    auto t=pose(f,shot);t.translation.x=-.5f;
    p::Velocity2D v{{70,0},0};
    check(e::ecs_set(f.ecs,shot,f.scene.local,&t)==e::ECS_OK&&e::ecs_set(f.ecs,shot,f.ids.velocity2d,&v)==e::ECS_OK,"reset projectile");
    steps2(w,1);check(p::physics2d_stats(w).ccd_bodies==1&&pose(f,shot).translation.x<-.05f,"actual native bullet tag");
    check(e::ecs_remove(f.ecs,shot,f.ids.ccd2d)==e::ECS_OK,"remove bullet");steps2(w,1);
    check(!p::physics2d_stats(w).ccd_bodies,"bullet cleared");
    (void)wall;
    printf("Box2D3 default thin static CCD x=%.5f\n",double(stop));
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}
void dynamic_ccd(veingine::jobs::JobPool *pool=nullptr){
    auto f=fixture();auto cfg=config2_v3(2);cfg.job_pool=pool;cfg.gravity={};cfg.native_substeps=1;
    auto heavy=body(p::Motion2D::dynamic_body);heavy.mass=100;
    const auto target=spawn2(f,heavy,rectangle({.02f,.6f}),{0,0});
    const auto mover=spawn2(f,body(p::Motion2D::dynamic_body),circle(.06f),{-.6f,0},7,0,{{90,0},0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"native v3 dynamic CCD");
    steps2(w,1);
    const float control=pose(f,mover).translation.x;
    const auto reset=[&](){
        auto t=pose(f,mover);t.translation.x=-.6f;t.translation.y=0;t.rotation={0,0,0,1};
        const p::Velocity2D v{{90,0},0};
        auto q=pose(f,target);q.translation.x=q.translation.y=0;q.rotation={0,0,0,1};
        const p::Velocity2D zero{};
        check(e::ecs_set(f.ecs,mover,f.scene.local,&t)==e::ECS_OK&&
            e::ecs_set(f.ecs,mover,f.ids.velocity2d,&v)==e::ECS_OK&&
            e::ecs_set(f.ecs,target,f.scene.local,&q)==e::ECS_OK&&
            e::ecs_set(f.ecs,target,f.ids.velocity2d,&zero)==e::ECS_OK,"reset CCD bodies");
    };
    reset();check(e::ecs_add(f.ecs,mover,f.ids.ccd2d,nullptr)==e::ECS_OK,"dynamic bullet");
    steps2(w,1);const float enabled=pose(f,mover).translation.x;
    printf("v3 dynamic CCD control %.6f enabled %.6f target velocity %.6f\n",double(control),double(enabled),double(velocity2(f,target).linear.x));
    check(control>.7f&&enabled<-.025f&&enabled>-.6f&&p::physics2d_stats(w).ccd_bodies==1,"native dynamic-dynamic bullet differs from discrete");
    check(e::ecs_remove(f.ecs,mover,f.ids.ccd2d)==e::ECS_OK,"clear bullet policy");reset();steps2(w,1);
    check(pose(f,mover).translation.x>.7f&&!p::physics2d_stats(w).ccd_bodies,"native bullet reset");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}

void native_slot_and_ray_tie(){
    const auto backend=p::box2d3_backend();const auto cfg=config2_v3(2);
    void *context=backend.create(cfg);check(context,"native handle fixture");
    const auto b=body(p::Motion2D::static_body,32768,32768);
    const p::BodyState2D state{{{0,0},.3f},{}};
    const auto shape=circle(.5f);
    check(backend.add(context,1,b,shape,state,false)&&backend.add(context,0,b,shape,state,false)&&
        !backend.add(context,0,b,shape,state,false)&&!backend.add(context,2,b,shape,state,false),"exact bounded native slot admission");
    p::BackendHit2D hit{};
    const p::Ray2D ray{{0,3},{0,-3},32768,32768};
    check(backend.raycast(context,ray,&hit)&&hit.hit&&hit.slot==0,"equal-fraction native hit selects lowest live slot");
    check(backend.raycast(context,{{0,3},{0,-3},1,1},&hit)&&!hit.hit,"highest authored category bit and bilateral mask");
    check(backend.remove(context,0)&&!backend.remove(context,0)&&!backend.read(context,0,nullptr),"removed slot is not a native body");
    check(backend.raycast(context,ray,&hit)&&hit.hit&&hit.slot==1,"native surviving hit identity");
    auto replacement=state;replacement.pose.position={3,0};
    check(backend.add(context,0,b,shape,replacement,false)&&backend.raycast(context,{{3,3},{3,-3},32768,32768},&hit)&&
        hit.hit&&hit.slot==0,"slot reused for exact new native body");
    backend.destroy(context);
}

void ecs_queries(veingine::jobs::JobPool *pool=nullptr){
    auto f=fixture();auto cfg=config2_v3(5);cfg.job_pool=pool;cfg.gravity={};cfg.max_query_hits=3;
    const auto a=spawn2(f,body(p::Motion2D::static_body),circle(.5f),{-4,0});
    const auto b=spawn2(f,body(p::Motion2D::dynamic_body),circle(.5f),{0,0});
    const auto c=spawn2(f,body(p::Motion2D::kinematic_body),rectangle({.2f,.6f}),{4,0},7,.6f);
    const auto d=spawn2(f,body(p::Motion2D::static_body),circle(.5f),{8,0});
    const auto filtered=spawn2(f,body(p::Motion2D::static_body,2,2),circle(.5f),{12,0});
    auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"native ECS query world");steps2(w,1);
    const p::OverlapQuery2D broad{rectangle({20,2}),{{},0},1,1};
    p::PhysicsVolumeHit2D output[4]{{filtered,true},{filtered,true},{filtered,true},{filtered,true}},prior[4]{};
    memcpy(prior,output,sizeof(output));uint32_t count=77;
    check(p::physics2d_query_overlap(w,broad,output,4,&count).status==p::PhysicsStatus::query_capacity&&count==77&&
        !memcmp(output,prior,sizeof(output))&&!p::physics2d_stats(w).faulted,"world budget preserves caller output");
    check(p::physics2d_query_overlap(w,broad,output,2,&count,a).status==p::PhysicsStatus::query_capacity&&count==77&&
        !memcmp(output,prior,sizeof(output)),"caller budget preserves caller output");
    check(p::physics2d_query_overlap(w,broad,output,4,&count,a).status==p::PhysicsStatus::ok&&count==3&&
        output[0].entity==b&&output[1].entity==c&&output[2].entity==d&&!output[0].sensor&&!output[1].sensor&&!output[2].sensor,
        "true native roots sorted by ECS index, exact ignored/filter");
    // Native 3.1.1 uses true shape distance with a documented .5mm
    // tolerance; demonstrate the actual boundary rather than a fake AABB.
    const p::OverlapQuery2D near{circle(.5f),{{-2.9998f,0},0},1,1};
    const p::OverlapQuery2D outside{circle(.5f),{{-2.999f,0},0},1,1};
    check(p::physics2d_query_overlap(w,near,output,4,&count).status==p::PhysicsStatus::ok&&count==1&&output[0].entity==a&&
        p::physics2d_query_overlap(w,outside,output,4,&count).status==p::PhysicsStatus::ok&&!count,"native overlap tolerance boundary");
    const p::OverlapQuery2D miss{circle(.1f),{{30,0},0},1,1};
    check(p::physics2d_query_overlap(w,miss,nullptr,0,&count).status==p::PhysicsStatus::ok&&!count,"zero capacity actual miss");
    const p::Polygon2D triangle{3,{{-.4f,-.2f},{.9f,-.2f},{-.4f,.7f}}};
    const p::OverlapQuery2D polygon{{p::Shape2D::polygon,{}},{{4,0},.8f},1,1,p::SensorRayMode::exclude,&triangle};
    check(p::physics2d_query_overlap(w,polygon,output,4,&count).status==p::PhysicsStatus::ok&&count==1&&output[0].entity==c,
        "oriented strict polygon query on native rotated box");
    p::Sweep2D sweep{circle(.2f),{-7,0},{10,0},0,1,1};
    p::PhysicsHit2D hit{};
    check(p::physics2d_sweep(w,sweep,&hit).status==p::PhysicsStatus::ok&&hit.entity==a&&fabsf(hit.fraction-2.3f/17)<.005f&&hit.normal.x<-.99f,
        "native true swept radius and surface");
    check(p::physics2d_sweep(w,sweep,&hit,a).status==p::PhysicsStatus::ok&&hit.entity==b,"native ignored nearest");
    sweep.from={-4,0};
    check(p::physics2d_sweep(w,sweep,&hit).status==p::PhysicsStatus::ok&&hit.entity==b,"initial overlap ignored");
    sweep.shape=rectangle({.3f,.6f});sweep.angle=.7f;
    check(p::physics2d_sweep(w,sweep,&hit).status==p::PhysicsStatus::ok&&hit.entity==b,"rotated box cast");
    sweep.shape={p::Shape2D::polygon,{}};sweep.polygon=&triangle;
    check(p::physics2d_sweep(w,sweep,&hit).status==p::PhysicsStatus::ok&&hit.entity==b,"polygon cast");
    check(e::ecs_despawn(f.ecs,c)==e::ECS_OK,"retire native query root");
    const auto recycled=spawn2(f,body(p::Motion2D::static_body),circle(.3f),{20,0});
    check(recycled.index==c.index&&recycled.generation!=c.generation,"recycle query index");
    memcpy(prior,output,sizeof(output));count=77;
    check(p::physics2d_query_overlap(w,polygon,output,4,&count).status==p::PhysicsStatus::stale&&count==77&&!memcmp(output,prior,sizeof(output)),
        "stale native result never publishes replacement");
    check(p::physics2d_query_overlap(w,broad,output,4,&count,recycled).status==p::PhysicsStatus::stale&&count==77,
        "new generation not yet committed");
    steps2(w,1);
    check(p::physics2d_query_overlap(w,polygon,output,4,&count).status==p::PhysicsStatus::ok&&!count,"old geometry retired");
    const p::OverlapQuery2D fresh{circle(.2f),{{20,0},0},1,1};
    check(p::physics2d_query_overlap(w,fresh,output,4,&count).status==p::PhysicsStatus::ok&&count==1&&output[0].entity==recycled&&
        p::physics2d_query_overlap(w,fresh,output,4,&count,recycled).status==p::PhysicsStatus::ok&&!count,
        "exact new root and ignore after commit");
    p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
}

namespace th=veingine::threading;
struct Owners {th::AtomicWord32 ready[2]{},done[2]{};};
void world_owner(Owners &o,uint32_t index){
    for(uint32_t round=1;round<=8;++round){
        auto f=fixture();auto cfg=config2_v3(1);
        auto *w=p::physics2d_create(f.ecs,f.scene,f.ids,cfg,p::box2d3_backend());check(w,"independent v3 world");
        const auto ent=spawn2(f,body(p::Motion2D::dynamic_body),circle(.4f),{float(index),4});
        th::atomic_store_release(o.ready[index],round);
        while(th::atomic_load_acquire(o.ready[1-index])<round)th::yield();
        steps2(w,30);
        const auto t=pose(f,ent);
        check(t.translation.x==float(index)&&t.translation.y>1&&t.translation.y<3&&velocity2(f,ent).linear.y<0,"independent native gravity");
        check(ray2(w,{float(index),4},{float(index),0}).entity==ent,"independent native ray");
        p::physics2d_destroy(w);e::ecs_destroy(f.ecs);
        th::atomic_store_release(o.done[index],round);
        while(th::atomic_load_acquire(o.done[1-index])<round)th::yield();
    }
}
void *worker(void *user){world_owner(*static_cast<Owners *>(user),1);return nullptr;}
void world_lifecycle(){
    Owners o{};th::Thread thread{};
    check(!th::thread_start(&thread,worker,&o),"parallel native world owner");
    world_owner(o,0);check(!th::thread_join(&thread),"join native world owner");
    const auto backend=p::box2d3_backend();const auto cfg=config2_v3(1);
    // Pinned SDK world registry has 128 slots. Exhaustion is a recoverable
    // null-world result, not a partially admitted context or a leaked slot.
    constexpr uint32_t native_world_limit=128;
    void *contexts[native_world_limit]{};
    for(auto &c:contexts){c=backend.create(cfg);check(c,"allocate native world registry slot");}
    check(!backend.create(cfg),"native registry exhaustion");
    backend.destroy(contexts[0]);contexts[0]=backend.create(cfg);check(contexts[0],"native world generation reclaimed");
    for(auto c:contexts)backend.destroy(c);
    puts("Box2D3 16 concurrent independent worlds, native registry exhaustion/reuse PASS");
}

}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--shared-jobs")){
        namespace j=veingine::jobs; j::JobPool pool{};
        constexpr uint32_t workers=1;const auto capacity=p::box2d3_required_job_capacity(workers);
        check(j::job_pool_open(&pool,{workers,capacity,1,1,0,capacity}).status==j::job_ok,"shared test pool");
        floor_rays_and_lifecycle(&pool);loads_and_motion(&pool);ccd(&pool);dynamic_ccd(&pool);ecs_queries(&pool);
        check(j::job_pool_close(&pool).status==j::job_ok,"shared test pool closes");puts("Box2D3 shared jobs same floor/filters/loads/CCD/queries contracts PASS");return 0;
    }
    check(argc==1,"valid test option");config_contract();floor_rays_and_lifecycle();loads_and_motion();ccd();dynamic_ccd();native_slot_and_ray_tie();ecs_queries();world_lifecycle();puts("Box2D3 ECS primitive adapter PASS");
}
