#include "../benchmark_util.hpp"
#include "veingine/physics/physics2d.hpp"
#include "veingine/physics/box2d.hpp"
#include "veingine/physics/box2d3.hpp"
#include "veingine/assets/server.hpp"
#include <unistd.h>
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/schedule/schedule.hpp"
#include "veingine/loop/core.hpp"
#include "veingine/jobs/async.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

namespace a=veingine::assets;namespace p=veingine::physics;namespace e=veingine::ecs;namespace s=veingine::scene;
namespace sch=veingine::schedule;namespace loop=veingine::loop;namespace ex=veingine::examples;namespace j=veingine::jobs;
namespace {
constexpr float radius=.5f;
p::Backend2D selected_backend(){
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
    return p::box2d3_backend();
#else
    return p::box2d_backend();
#endif
}
// Authored benchmark fixture, not a game content default. Flat bottom
// with actual bevelled corners: native octagon rather than a box proxy.
constexpr p::Polygon2D octagon{8,{{-.3f,-radius},{.3f,-radius},{radius,-.2f},{radius,.2f},
    {.3f,radius},{-.3f,radius},{-radius,.2f},{-radius,-.2f}}};
void configure_substeps(p::PhysicsConfig2D &config,uint32_t substeps){
    if(!substeps)return;
    config.velocity_iterations=config.position_iterations=0;config.native_substeps=substeps;
    config.limits.max_angular_speed=40; // authored fixture, below native angular cap
}
struct Expected {e::EcsEntity body{},floor{},sensor{};float x{},y{},z{};uint32_t contacts{},overlaps{},expected_contacts{},support_mask{};};
struct EventCounts {uint64_t begin{},persist{},end{},digest{14695981039346656037ull};};
struct Demo {
    j::JobPool jobs{};
    e::EcsWorld *ecs{};p::PhysicsWorld2D *physics{};sch::Schedule *schedule{};s::Hierarchy *hierarchy{};
    a::AssetServer *assets{};a::AssetHandle chain_asset{};a::ChainImportLimits2D chain_import{};
    Expected *expected{};e::EcsEntity *floors{};uint64_t *samples{},*solver{},*adapter{},*consumer{},*sweep_samples{},*volume_samples{},step_ns{};
    p::PhysicsVolumeHit2D *volume_hits{};
    uint32_t count{},capacity{},ticks{},sensors{},sweep_count{},volume_count{};
    EventCounts contact_events{},overlap_events{};bool track_contacts{},compound{},events_valid{true},event_digest{};
};
uint64_t solver_ns{};
bool measured_step(void *context,float seconds){
    uint64_t start{};return ex::monotonic_ns(&start)&&selected_backend().step(context,seconds)&&ex::elapsed_ns(start,&solver_ns);
}
void cleanup(Demo &d){
    sch::schedule_destroy(d.schedule);p::physics2d_destroy(d.physics);
    if(j::job_pool_close(&d.jobs).status!=j::job_ok)abort();
    if(d.assets){if(d.chain_asset.generation)a::asset_release(d.assets,d.chain_asset);a::asset_server_destroy(d.assets);}
    s::hierarchy_destroy(d.hierarchy);e::ecs_destroy(d.ecs);
    free(d.expected);free(d.floors);free(d.samples);free(d.solver);free(d.adapter);free(d.consumer);free(d.sweep_samples);free(d.volume_samples);free(d.volume_hits);
}
bool prepare_chain_floor(Demo &d,uint32_t columns,float spacing,a::AssetTypeId *type,p::ChainColliderSource2D *source){
    const uint32_t count=columns+1;
    d.chain_import={count,0}; // strictly monotonic fixture, no pair scan
    const size_t size=a::chain2d_asset_size(count);
    // One encoded source plus normalized points/arena overhead; cap
    // is derived from the actual benchmark author count.
    if(!size||size>(SIZE_MAX-4096)/3)return false;
    d.assets=a::asset_server_create({nullptr,1,1,1,1,128,size,3*size+4096,1024});
    if(!d.assets||a::asset_register(d.assets,a::chain2d_source_loader(&d.chain_import),type)!=a::ASSET_OK)return false;
    auto *points=static_cast<a::ChainPoint2D *>(calloc(count,sizeof(a::ChainPoint2D)));auto *bytes=malloc(size);
    if(!points||!bytes){free(points);free(bytes);return false;}
    const float half=float(columns)*spacing*.5f;
    for(uint32_t i=0;i<count;++i)points[i]={half-float(i)*spacing,0};
    const a::ChainData2D chain{points,count,a::ChainKind2D::open,{half+1,0},{-half-1,0}};
    memcpy(source->path,"lane.chain",sizeof("lane.chain"));
    const bool ok=a::chain2d_asset_encode(bytes,size,chain,d.chain_import)&&
        a::asset_request_memory(d.assets,*type,source->path,0,bytes,size,&d.chain_asset)==a::ASSET_OK;
    free(points);free(bytes);if(!ok)return false;
    for(uint32_t i=0;i<5000&&a::asset_stats(d.assets).pending;++i){a::asset_pump(d.assets,1);usleep(1000);}
    source->handle=d.chain_asset;return a::asset_get(d.assets,d.chain_asset,*type)!=nullptr;
}
const Expected *expected_pair(const Demo &d,e::EcsEntity a,e::EcsEntity b,bool sensor){
    if(a.index>=d.capacity||b.index>=d.capacity)return nullptr;
    const auto &x=d.expected[a.index],&y=d.expected[b.index];
    if(x.body.generation&&x.body==a&&(sensor?x.sensor:x.floor)==b)return &x;
    if(y.body.generation&&y.body==b&&(sensor?y.sensor:y.floor)==a)return &y;
    return nullptr;
}
bool event(Demo &d,const p::PhysicsContactEvent2D &e,bool sensor){
    if(!expected_pair(d,e.a,e.b,sensor)){d.events_valid=false;return false;}
    auto &counts=sensor?d.overlap_events:d.contact_events;
    if(d.event_digest){
        const uint32_t words[]{d.count,e.a.index,e.a.generation,e.b.index,e.b.generation,uint32_t(e.phase)};
        for(const auto word:words){counts.digest^=word;counts.digest*=1099511628211ull;}
    }
    switch(e.phase){case p::ContactPhase::begin:++counts.begin;break;case p::ContactPhase::persist:++counts.persist;break;
    case p::ContactPhase::end:++counts.end;break;}
    return true;
}
bool contact_event(void *opaque,const p::PhysicsContactEvent2D &e){return event(*static_cast<Demo *>(opaque),e,false);}
bool overlap_event(void *opaque,const p::PhysicsOverlapEvent2D &e){return event(*static_cast<Demo *>(opaque),e,true);}
bool fixed(e::EcsWorld *world,const sch::SystemFrame &frame,void *opaque){
    auto &d=*static_cast<Demo *>(opaque);
    if(world!=d.ecs||frame.phase!=sch::Phase::Fixed||!frame.tick||frame.tick->step_ns!=d.step_ns||d.count>=d.ticks)return false;
    uint64_t start{},elapsed{},physics_elapsed{};if(!ex::monotonic_ns(&start))return false;
    solver_ns=0;const auto r=p::physics2d_step(d.physics);
    if(r.status!=p::PhysicsStatus::ok){fprintf(stderr,"2D fixed: %s entity=%u/%u\n",p::physics_status_text(r.status),r.entity.index,r.entity.generation);return false;}
    if(d.solver&&(!ex::elapsed_ns(start,&physics_elapsed)||physics_elapsed<solver_ns))return false;
    if(d.track_contacts&&p::physics2d_visit_contact_events(d.physics,contact_event,&d).status!=p::PhysicsStatus::ok)return false;
    if(d.sensors&&p::physics2d_visit_overlap_events(d.physics,overlap_event,&d).status!=p::PhysicsStatus::ok)return false;
    if(!d.events_valid||!ex::elapsed_ns(start,&elapsed)||elapsed<solver_ns)return false;
    d.samples[d.count]=elapsed;
    if(d.solver){
        if(elapsed<physics_elapsed)return false;
        d.solver[d.count]=solver_ns;d.adapter[d.count]=physics_elapsed-solver_ns;
        d.consumer[d.count]=elapsed-physics_elapsed;
    }
    ++d.count;return true;
}
bool spawn(Demo &d,const s::SceneComponents &scene,const p::PhysicsComponents &ids,
        p::RigidBody2D body,p::Collider2D collider,s::Vec3 at,e::EcsEntity *out){
    if(e::ecs_spawn(d.ecs,{&ids.body2d,1},out)!=e::ECS_OK)return false;
    s::Transform transform{};transform.translation=at;
    return e::ecs_set(d.ecs,*out,ids.body2d,&body)==e::ECS_OK&&e::ecs_set(d.ecs,*out,ids.collider2d,&collider)==e::ECS_OK&&
        e::ecs_set(d.ecs,*out,scene.local,&transform)==e::ECS_OK;
}
struct ContactCheck {Demo *d;uint32_t contacts{};bool valid{true};};
bool contact(void *opaque,const p::PhysicsContact2D &c){
    auto &t=*static_cast<ContactCheck *>(opaque);auto &d=*t.d;
    const e::EcsEntity bodies[]{c.a,c.b};
    for(const auto body:bodies){
        if(body.index>=d.capacity){t.valid=false;return false;}
        auto &x=d.expected[body.index];
        if(x.body!=body||!x.body.generation)continue;
        const auto other=body==c.a?c.b:c.a;
        const float normal=body==c.a?-c.normal_a_to_b.y:c.normal_a_to_b.y;
        if(other!=x.floor||normal<.99f||fabsf(c.point.y-(x.y-radius))>.03f){t.valid=false;return false;}
        if(d.compound)x.support_mask|=c.point.x<x.x?1u:2u;
        ++x.contacts;++t.contacts;return true;
    }
    t.valid=false;return false;
}
bool overlap(void *opaque,const p::PhysicsOverlap2D &o){
    auto &t=*static_cast<ContactCheck *>(opaque);auto &d=*t.d;
    const auto *x=expected_pair(d,o.a,o.b,true);
    if(!x||o.sensor_a==o.sensor_b){t.valid=false;return false;}
    const auto actor=o.sensor_a?o.b:o.a;
    if(x->body!=actor){t.valid=false;return false;}
    ++d.expected[actor.index].overlaps;++t.contacts;return true;
}
double percentile(uint64_t *samples,uint32_t count,unsigned pctl){
    constexpr uint32_t warmup=20;
    qsort(samples+warmup,count-warmup,sizeof(uint64_t),ex::compare_samples<uint64_t>);
    return double(samples[warmup+ex::percentile_index(count-warmup,pctl)])/1000;
}
struct ProbeTimes {double cold{},p50{},p95{};};
ProbeTimes summarize_probes(uint64_t *samples,uint32_t count){
    const auto cold=samples[0];qsort(samples,count,sizeof(uint64_t),ex::compare_samples<uint64_t>);
    return {double(cold)/1000,double(samples[ex::percentile_index(count,50)])/1000,double(samples[ex::percentile_index(count,95)])/1000};
}
bool verify_sweeps(Demo &d){
    if(!d.sweep_count)return true;
    uint32_t verified=0;
    for(uint32_t i=0;i<d.capacity&&verified<d.sweep_count;++i){
        const auto &x=d.expected[i];if(!x.body.generation)continue;
        // Real nearest terrain geometry, ignoring only the owning actor.
        // Query outside fixed tick, no write or fabricated floor identity.
        constexpr float probe_radius=.2f,above=1.5f,below=.5f;
        const float floor_y=x.y-radius;
        const p::Sweep2D query{{p::Shape2D::circle,{probe_radius,0}},
            {x.x,floor_y+above},{x.x,floor_y-below},0,1,1};
        p::PhysicsHit2D hit{};uint64_t start{},elapsed{};
        if(!ex::monotonic_ns(&start)||p::physics2d_sweep(d.physics,query,&hit,x.body).status!=p::PhysicsStatus::ok||
            !ex::elapsed_ns(start,&elapsed)||!hit.hit||hit.entity!=x.floor||hit.sensor||
            fabsf(hit.position.y-floor_y)>.03f||hit.normal.y<.98f||fabsf(hit.fraction-(above-probe_radius)/(above+below))>.015f)return false;
        d.sweep_samples[verified++]=elapsed;
    }
    if(verified!=d.sweep_count)return false;
    const auto t=summarize_probes(d.sweep_samples,verified);
    printf("Sweeps2D: verified=%u cold_us=%.2f p50_us=%.2f p95_us=%.2f\n",verified,t.cold,t.p50,t.p95);
    return true;
}

bool verify_volumes(Demo &d){
    if(!d.volume_count)return true;
    uint32_t verified=0;
    for(uint32_t i=0;i<d.capacity&&verified<d.volume_count;++i){
        const auto &x=d.expected[i];if(!x.body.generation)continue;
        constexpr float probe_radius=.1f;
        const p::OverlapQuery2D q{{p::Shape2D::circle,{probe_radius,0}},{{x.x,x.y},0},1,1};
        p::PhysicsVolumeHit2D hit{};uint32_t count{};uint64_t start{},elapsed{};
        if(!ex::monotonic_ns(&start)||p::physics2d_query_overlap(d.physics,q,&hit,1,&count).status!=p::PhysicsStatus::ok||
           !ex::elapsed_ns(start,&elapsed)||count!=1||hit.entity!=x.body||hit.sensor)return false;
        d.volume_samples[verified++]=elapsed;
    }
    if(verified!=d.volume_count)return false;
    const auto t=summarize_probes(d.volume_samples,verified);
    printf("Volumes2D: verified=%u cold_us=%.2f p50_us=%.2f p95_us=%.2f\n",verified,t.cold,t.p50,t.p95);
    return true;
}
// Query-only fixture with ONE real variable-length native chain. Tests
// localized casts over very long terrain, independent of solver load.
int long_chain_queries(uint32_t segments,uint32_t probes,bool volume,uint32_t substeps){
    Demo d{};d.ecs=e::ecs_create({1,s::scene_component_count+p::physics_component_count,24});d.sweep_count=probes;
    d.sweep_samples=static_cast<uint64_t *>(calloc(probes,sizeof(uint64_t)));
    constexpr float spacing=.1f,probe_radius=.02f,height=1;
    const float half=float(segments)*spacing*.5f,extent=half+2;
    bool ok=false;
    do{
        s::SceneComponents scene{};p::PhysicsComponents ids{};
        if(!d.ecs||!d.sweep_samples||s::scene_register(d.ecs,&scene)!=e::ECS_OK||p::physics_register(d.ecs,scene,&ids)!=e::ECS_OK)break;
        a::AssetTypeId type{};p::ChainColliderSource2D source{};
        if(!prepare_chain_floor(d,segments,spacing,&type,&source))break;
        p::PhysicsConfig2D cfg{1,16666667,{},8,3,{extent+10,.01f,extent,.01f,100,100,80,100,4,0,0,0,0}};
        cfg.chains={d.assets,type,1,segments+1,segments};cfg.max_query_hits=volume?1u:0u;configure_substeps(cfg,substeps);
        d.physics=p::physics2d_create(d.ecs,scene,ids,cfg,selected_backend());
        const p::RigidBody2D ground{p::Motion::static_body,0,.7f,0,0,0,1,1};
        e::EcsEntity ent{};
        if(!d.physics||!spawn(d,scene,ids,ground,{p::Shape2D::chain,{}},{},&ent)||
           e::ecs_add(d.ecs,ent,ids.chain_source2d,&source)!=e::ECS_OK||p::physics2d_step(d.physics).status!=p::PhysicsStatus::ok)break;
        const auto stats=p::physics2d_stats(d.physics);if(stats.bodies!=1||stats.chains!=1||stats.chain_segments!=segments)break;
        uint64_t all_start{},all_elapsed{};if(!ex::monotonic_ns(&all_start))break;
        uint32_t verified=0;
        for(uint32_t i=0;i<probes;++i){
            // Evenly cover real authored child centers, including the last
            // segment. Repeated passes use the same actual geometry.
            const uint32_t child=probes>=segments?i%segments:uint32_t(uint64_t(i)*(segments-1)/(probes>1?probes-1:1));
            const float x=half-(float(child)+.5f)*spacing;
            const p::Sweep2D query{{p::Shape2D::circle,{probe_radius,0}},{x,height},{x,-height},0,1,1};
            uint64_t start{},elapsed{};
            if(volume){
                // Wide volume covers the real entire chain, but there is
                // exactly one native root no matter how many child edges.
                const p::OverlapQuery2D q{{p::Shape2D::box,{half+.5f,.2f}},{{},0},1,1};
                p::PhysicsVolumeHit2D hit{};uint32_t count{};
                if(!ex::monotonic_ns(&start)||p::physics2d_query_overlap(d.physics,q,&hit,1,&count).status!=p::PhysicsStatus::ok||
                   !ex::elapsed_ns(start,&elapsed)||count!=1||hit.entity!=ent||hit.sensor)break;
            }else{
                p::PhysicsHit2D hit{};
                if(!ex::monotonic_ns(&start)||p::physics2d_sweep(d.physics,query,&hit).status!=p::PhysicsStatus::ok||
                    !ex::elapsed_ns(start,&elapsed)||hit.entity!=ent||!hit.hit||hit.sensor||
                    fabsf(hit.position.y)>.03f||hit.normal.y<.98f||fabsf(hit.fraction-(height-probe_radius)/(2*height))>.015f)break;
            }
            d.sweep_samples[i]=elapsed;++verified;
        }
        if(verified!=probes||!ex::elapsed_ns(all_start,&all_elapsed))break;
        const auto t=summarize_probes(d.sweep_samples,verified);
        printf("Long chain %s: native_bodies=1 native_segments=%u verified=%u core_bytes=%zu asset_payload_bytes=%zu cold_us=%.2f p50_us=%.2f p95_us=%.2f total_ms=%.3f\n",
            volume?"volumes":"sweeps",segments,verified,stats.core_allocated_bytes,a::asset_stats(d.assets).payload_bytes,t.cold,t.p50,t.p95,double(all_elapsed)/1e6);
        ok=true;
    }while(false);
    cleanup(d);return ok?0:1;
}

int grid_queries(uint32_t side,uint32_t probes,bool volume,uint32_t substeps){
    const uint32_t bodies=side*(side-1)+1;Demo d{};d.ecs=e::ecs_create({bodies,s::scene_component_count+p::physics_component_count,24});
    d.sweep_samples=static_cast<uint64_t *>(calloc(probes,sizeof(uint64_t)));
    if(volume)d.volume_hits=static_cast<p::PhysicsVolumeHit2D *>(calloc(bodies,sizeof(p::PhysicsVolumeHit2D)));
    constexpr float spacing=2,target_radius=.25f,probe_radius=.2f;
    const float half=float(side)*spacing*.5f;
    bool ok=false;
    do{
        s::SceneComponents scene{};p::PhysicsComponents ids{};
        if(!d.ecs||!d.sweep_samples||(volume&&!d.volume_hits)||s::scene_register(d.ecs,&scene)!=e::ECS_OK||p::physics_register(d.ecs,scene,&ids)!=e::ECS_OK)break;
        p::PhysicsConfig2D cfg{bodies,16666667,{},8,3,{half+10,.01f,half+2,.01f,100,100,80,100,4,0,0,0,0}};
        cfg.max_query_hits=volume?bodies:0;configure_substeps(cfg,substeps);
        d.physics=p::physics2d_create(d.ecs,scene,ids,cfg,selected_backend());if(!d.physics)break;
        const p::RigidBody2D ground{p::Motion::static_body,0,.7f,0,0,0,1,1};
        const p::Collider2D circle{p::Shape2D::circle,{target_radius,0}};
        uint32_t created=0;
        for(uint32_t row=0;row<side;++row)for(uint32_t col=0;col<side;++col){
            if(col==row)continue; // actual empty diagonal corridor
            e::EcsEntity ent{};
            if(spawn(d,scene,ids,ground,circle,{(float(col)+.5f)*spacing-half,(float(row)+.5f)*spacing-half,0},&ent))++created;
        }
        e::EcsEntity target{};
        if(created!=bodies-1||!spawn(d,scene,ids,ground,circle,{half,half,0},&target)||
           p::physics2d_step(d.physics).status!=p::PhysicsStatus::ok||p::physics2d_stats(d.physics).bodies!=bodies)break;
        const auto stats=p::physics2d_stats(d.physics);
        const p::Sweep2D query{{p::Shape2D::circle,{probe_radius,0}},{-half,-half},{half,half},0,1,1};
        const float distance=2*half*sqrtf(2.f);
        // Box2D native shape-cast tolerance (skin). Verify a real witness
        // close to target and distance against the analytic circle geometry.
        const float expected=1-(target_radius+probe_radius)/distance;
        uint64_t all_start{},all_elapsed{};if(!ex::monotonic_ns(&all_start))break;
        uint32_t verified=0;
        for(uint32_t i=0;i<probes;++i){
            uint64_t start{},elapsed{};
            if(volume){
                const p::OverlapQuery2D q{{p::Shape2D::box,{half+1,half+1}},{{},0},1,1};
                uint32_t count{};
                if(!ex::monotonic_ns(&start)||p::physics2d_query_overlap(d.physics,q,d.volume_hits,bodies,&count).status!=p::PhysicsStatus::ok||
                   !ex::elapsed_ns(start,&elapsed)||count!=bodies)break;
                uint32_t checked=0;
                for(uint32_t j=0;j<count;++j){
                    const auto &hit=d.volume_hits[j];
                    if(hit.sensor||!e::ecs_alive(d.ecs,hit.entity)||!e::ecs_has(d.ecs,hit.entity,ids.body2d)||
                        (j&&d.volume_hits[j-1].entity.index>=hit.entity.index))break;
                    ++checked;
                }
                if(checked!=bodies)break;
            }else{
                p::PhysicsHit2D hit{};
                if(!ex::monotonic_ns(&start)||p::physics2d_sweep(d.physics,query,&hit).status!=p::PhysicsStatus::ok||
                    !ex::elapsed_ns(start,&elapsed)||hit.entity!=target||!hit.hit||hit.sensor||
                    fabsf(hit.fraction-expected)*distance>.03f||hit.normal.x>-.6f||hit.normal.y>-.6f||
                    fabsf(hypotf(hit.position.x-half,hit.position.y-half)-target_radius)>.03f)break;
            }
            d.sweep_samples[i]=elapsed;++verified;
        }
        if(verified!=probes||!ex::elapsed_ns(all_start,&all_elapsed))break;
        const auto t=summarize_probes(d.sweep_samples,verified);
        printf("%s: real_static_bodies=%u verified=%u core_bytes=%zu cold_us=%.2f p50_us=%.2f p95_us=%.2f total_ms=%.3f\n",
            volume?"Grid volumes":"Diagonal sweeps",bodies,verified,stats.core_allocated_bytes,t.cold,t.p50,t.p95,double(all_elapsed)/1e6);
        ok=true;
    }while(false);
    cleanup(d);return ok?0:1;
}

void report_profile(Demo &d,bool profile,uint32_t workers,uint32_t capacity){
    if(workers)printf("Shared jobs: additional_workers=%u participants=%u task_and_range_capacity=%u\n",workers,workers+1,capacity);
    if(profile)printf("Profile: actual_backend_step_p50_us=%.2f adapter_p50_us=%.2f event_consumer_p50_us=%.2f backend_p95_us=%.2f adapter_p95_us=%.2f event_consumer_p95_us=%.2f\n",
        percentile(d.solver,d.ticks,50),percentile(d.adapter,d.ticks,50),percentile(d.consumer,d.ticks,50),
        percentile(d.solver,d.ticks,95),percentile(d.adapter,d.ticks,95),percentile(d.consumer,d.ticks,95));
}

}
int main(int argc,char **argv){
    uint32_t bodies=64,ticks=180,sensor_stride=0,ccd_stride=0,polygon_stride=0,sweep_probes=0,long_chain_segments=0,diagonal_side=0,volume_probes=0,substeps=0,job_workers=0;bool profile=false,track_contacts=false,joints=false,compound=false,polygon_reorder=false,chain_floor=false,edge_floor=false,volume_bench=false,raw_history=false,event_digest=false,interleave_lanes=false;
    for(int i=1;i<argc;++i){
        if(!strcmp(argv[i],"--bodies")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&bodies)||!bodies)return 2;}
        else if(!strcmp(argv[i],"--ticks")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&ticks)||ticks<180)return 2;}
        else if(!strcmp(argv[i],"--jobs-workers")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],UINT32_MAX,&job_workers)||!job_workers)return 2;}
        else if(!strcmp(argv[i],"--substeps")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&substeps)||!substeps)return 2;}
        else if(!strcmp(argv[i],"--sensor-stride")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&sensor_stride)||!sensor_stride)return 2;}
        else if(!strcmp(argv[i],"--polygon-stride")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&polygon_stride)||!polygon_stride)return 2;}
        else if(!strcmp(argv[i],"--volume-benchmark")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],316,&diagonal_side)||diagonal_side<2)return 2;volume_bench=true;}
        else if(!strcmp(argv[i],"--chain-volume-benchmark")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&long_chain_segments)||!long_chain_segments)return 2;volume_bench=true;}
        else if(!strcmp(argv[i],"--volume-probes")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&volume_probes)||!volume_probes)return 2;}
        else if(!strcmp(argv[i],"--diagonal-sweep-benchmark")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],316,&diagonal_side)||diagonal_side<2)return 2;}
        else if(!strcmp(argv[i],"--chain-sweep-benchmark")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&long_chain_segments)||!long_chain_segments)return 2;}
        else if(!strcmp(argv[i],"--sweep-probes")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&sweep_probes)||!sweep_probes)return 2;}
        else if(!strcmp(argv[i],"--ccd-stride")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&ccd_stride)||!ccd_stride)return 2;}
        else if(!strcmp(argv[i],"--polygon-reorder"))polygon_reorder=true;
        else if(!strcmp(argv[i],"--distance-joints"))joints=true;
        else if(!strcmp(argv[i],"--compound"))compound=true;
        else if(!strcmp(argv[i],"--chain-floor"))chain_floor=true;
        else if(!strcmp(argv[i],"--edge-floor"))edge_floor=true;
        else if(!strcmp(argv[i],"--contact-events"))track_contacts=true;
        else if(!strcmp(argv[i],"--raw-history"))raw_history=true;
        else if(!strcmp(argv[i],"--event-digest"))event_digest=true;
        else if(!strcmp(argv[i],"--interleave-lanes"))interleave_lanes=true;
        else if(!strcmp(argv[i],"--profile-solver"))profile=true;else return 2;
    }
    if(interleave_lanes&&(joints||diagonal_side||long_chain_segments))return 2;
    const auto capabilities=selected_backend().capabilities;
    uint32_t job_capacity=0;
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
    if(job_workers)job_capacity=p::box2d3_required_job_capacity(job_workers);
#endif
    if(job_workers&&(!job_capacity||long_chain_segments||diagonal_side)){fprintf(stderr,"Shared jobs unsupported for selected benchmark or worker count\n");return 2;}
    const bool native_substeps=capabilities&p::physics2d_substep_solver;
    const bool native_contacts=capabilities&p::physics2d_contacts,native_sensors=capabilities&p::physics2d_sensors;
    if(bool(substeps)!=native_substeps||(track_contacts&&!native_contacts)||(sensor_stride&&!native_sensors)||
       (joints&&!(capabilities&p::physics2d_constraints))||(compound&&!(capabilities&p::physics2d_compound))||
       (polygon_stride&&!(capabilities&p::physics2d_polygons))||
       ((chain_floor||long_chain_segments)&&!(capabilities&p::physics2d_chains))||
       (edge_floor&&!(capabilities&p::physics2d_edges))||
       (sweep_probes&&!(capabilities&p::physics2d_sweeps))||(volume_probes&&!(capabilities&p::physics2d_volume_queries))||
       (ccd_stride&&!(capabilities&p::physics2d_ccd))){
        fprintf(stderr,"Requested configuration or feature is not supported by the selected backend\n");return 2;
    }
    if(long_chain_segments||diagonal_side){const auto probes=volume_bench?volume_probes:sweep_probes;
        if(!probes||(volume_bench?sweep_probes:volume_probes)||(long_chain_segments&&diagonal_side)||joints||sensor_stride||ccd_stride||polygon_stride||track_contacts||compound||chain_floor||edge_floor)return 2;
        return long_chain_segments?long_chain_queries(long_chain_segments,probes,volume_bench,substeps):grid_queries(diagonal_side,probes,volume_bench,substeps);}
    if((chain_floor&&edge_floor)||(joints&&(sensor_stride||ccd_stride||polygon_stride||track_contacts||compound||chain_floor||edge_floor||sweep_probes||volume_probes))||(polygon_reorder&&!polygon_stride)||sweep_probes>bodies||volume_probes>bodies||(compound&&volume_probes))return 2;
    // Independent horizontal lanes. Each row has a real static Box2D
    // floor; no giant-coordinate single line or artificial clamping.
    const uint32_t columns=uint32_t(ceil(sqrt(double(bodies)))),rows=(bodies+columns-1)/columns;
    const uint32_t sensors=sensor_stride?(bodies+sensor_stride-1)/sensor_stride:0,native_bodies=joints?bodies*2:bodies+rows+sensors;
    constexpr uint32_t fixtures_per_compound=2;
    const uint32_t total=joints?bodies*3:native_bodies+(compound?bodies*fixtures_per_compound:0),ccd_count=ccd_stride?(bodies+ccd_stride-1)/ccd_stride:0;
    const uint32_t polygon_roots=polygon_stride?(bodies+polygon_stride-1)/polygon_stride:0;
    const uint32_t fixture_count=compound?fixtures_per_compound:1,polygons=polygon_roots*fixture_count,expected_contacts=bodies*fixture_count+polygons;
    const float spacing=compound?3.f:2.f;
    constexpr float lane=6,spawn_height=3,layer=7,child_offset=.6f;
    const float extent=float(columns)*spacing*.5f+1;
    Demo d{};d.capacity=total;d.step_ns=16666667;d.ticks=ticks;d.sensors=sensors;d.track_contacts=track_contacts;d.event_digest=event_digest;d.compound=compound;d.sweep_count=sweep_probes;d.volume_count=volume_probes;
    d.ecs=e::ecs_create({total,s::scene_component_count+p::physics_component_count,24});d.hierarchy=s::hierarchy_create(total);
    d.expected=static_cast<Expected *>(calloc(total,sizeof(Expected)));d.samples=static_cast<uint64_t *>(calloc(ticks,sizeof(uint64_t)));
    if(sweep_probes)d.sweep_samples=static_cast<uint64_t *>(calloc(sweep_probes,sizeof(uint64_t)));
    if(volume_probes)d.volume_samples=static_cast<uint64_t *>(calloc(volume_probes,sizeof(uint64_t)));
    if(profile){d.solver=static_cast<uint64_t *>(calloc(ticks,sizeof(uint64_t)));d.adapter=static_cast<uint64_t *>(calloc(ticks,sizeof(uint64_t)));d.consumer=static_cast<uint64_t *>(calloc(ticks,sizeof(uint64_t)));}
    bool ok=false;const char *failure="allocate owner workspace";
    do{
        s::SceneComponents scene{};p::PhysicsComponents ids{};
        if(!d.ecs||!d.hierarchy||!d.expected||!d.samples||(sweep_probes&&!d.sweep_samples)||(volume_probes&&!d.volume_samples)||(profile&&(!d.solver||!d.adapter||!d.consumer))||
           s::scene_register(d.ecs,&scene)!=e::ECS_OK||p::physics_register(d.ecs,scene,&ids)!=e::ECS_OK)break;
        failure="open shared job pool";
        if(job_workers&&j::job_pool_open(&d.jobs,{job_workers,job_capacity,1,1,0,job_capacity}).status!=j::job_ok)break;
        failure="create real native solver";
        p::PhysicsConfig2D config{native_bodies,d.step_ns,{0,-9.81f},8,3,
            {float(rows)*lane+extent+10,.01f,extent+.5f,.01f,100,100,80,100,4,0,0,0,0},track_contacts?bodies:0,sensors};
        if(compound)config.compounds={bodies,bodies*fixtures_per_compound,fixtures_per_compound};
        config.max_polygons=polygons;config.max_query_hits=volume_probes?1u:0u;
        p::ChainColliderSource2D chain_source{};
        if(chain_floor){
            a::AssetTypeId type{};
            if(!prepare_chain_floor(d,columns,spacing,&type,&chain_source))break;
            config.chains={d.assets,type,rows,columns+1,rows*columns};
        }
        if(joints){config.max_constraints=bodies;config.max_constraint_anchor=2;config.max_constraint_length=2;config.max_constraint_angle=4;}
        configure_substeps(config,substeps);
        if(job_workers)config.job_pool=&d.jobs;
        auto backend=selected_backend();if(raw_history){backend.capabilities&=~p::physics2d_contact_pairs;backend.contact_pairs=nullptr;}if(profile)backend.step=measured_step;
        d.physics=p::physics2d_create(d.ecs,scene,ids,config,backend);if(!d.physics)break;
        const p::RigidBody2D ground{p::Motion2D::static_body,0,.7f,0,0,0,1,1};
        // Filter sensor regions from other static scenery in both solvers;
        // Box2D3 can generate static/static sensory overlaps.
        constexpr uint32_t region_group=2;
        const p::RigidBody2D region{p::Motion2D::static_body,0,.7f,0,0,0,region_group,1};
        const p::RigidBody2D ball{p::Motion2D::dynamic_body,2,.7f,0,.02f,.02f,1,sensors?1u|region_group:1u};
        failure="spawn actual ECS bodies and independent lanes";
        uint32_t spawned=0,spawned_sensors=0;e::EcsEntity first_polygon{};
        const p::Collider2D floor_shape=chain_floor?p::Collider2D{p::Shape2D::chain,{}}:
            edge_floor?p::Collider2D{p::Shape2D::edge,{extent,0}}:p::Collider2D{p::Shape2D::box,{extent,.5f}};
        const auto make_floor=[&](uint32_t row,e::EcsEntity *floor){
            const float floor_y=float(row)*lane;
            return spawn(d,scene,ids,ground,floor_shape,{0,(chain_floor||edge_floor)?floor_y:floor_y-.5f,layer},floor)&&
                (!chain_floor||e::ecs_add(d.ecs,*floor,ids.chain_source2d,&chain_source)==e::ECS_OK);
        };
        // Same physical lanes, but interleaved entity creation across them:
        // exercise real non-monotonic generation-qualified contact keys.
        if(interleave_lanes){
            d.floors=static_cast<e::EcsEntity *>(calloc(rows,sizeof(e::EcsEntity)));if(!d.floors)break;
            uint32_t row=0;for(;row<rows;++row)if(!make_floor(row,&d.floors[row]))break;
            if(row!=rows)break;
        }
        if(joints){
            constexpr float joint_spacing=4,joint_length=1;
            const p::Collider2D fixture{p::Shape2D::circle,{.2f,0}};
            p::Constraint2D joint{};joint.kind=p::ConstraintKind2D::distance;joint.length=joint_length;
            for(uint32_t i=0;i<bodies;++i){
                const float px=(float(i%columns)+.5f-float(columns)*.5f)*joint_spacing,py=float(i/columns)*joint_spacing;
                e::EcsEntity fixed_body{},bob{},link{};
                if(!spawn(d,scene,ids,ground,fixture,{px,py,layer},&fixed_body)||
                    !spawn(d,scene,ids,ball,fixture,{px+joint_length,py,layer},&bob)||
                    e::ecs_spawn(d.ecs,{&ids.constraint2d,1},&link)!=e::ECS_OK)break;
                const p::ConstraintBodies relation{fixed_body,bob};
                if(e::ecs_set(d.ecs,link,ids.constraint2d,&joint)!=e::ECS_OK||
                    e::ecs_set(d.ecs,link,ids.constraint_bodies,&relation)!=e::ECS_OK)break;
                d.expected[bob.index]={bob,fixed_body,{},px,py,layer,0,0};++spawned;
            }
        }else for(uint32_t outer=0;outer<(interleave_lanes?columns:rows);++outer){
            e::EcsEntity row_floor{};
            if(!interleave_lanes&&!make_floor(outer,&row_floor))break;
            for(uint32_t inner=0;inner<(interleave_lanes?rows:columns)&&spawned<bodies;++inner){
                const uint32_t y=interleave_lanes?inner:outer,x=interleave_lanes?outer:inner;
                if(uint64_t(y)*columns+x>=bodies)continue;
                const auto floor=interleave_lanes?d.floors[y]:row_floor;
                const float floor_y=float(y)*lane,px=(float(x)+.5f-float(columns)*.5f)*spacing;
                e::EcsEntity ent{};
                const bool polygon=polygon_stride&&spawned%polygon_stride==0;
                const p::Collider2D shape=polygon?p::Collider2D{p::Shape2D::polygon,{}}:p::Collider2D{p::Shape2D::circle,{radius,0}};
                const p::Collider2D root_shape=compound?p::Collider2D{p::Shape2D::compound,{}}:shape;
                if(!spawn(d,scene,ids,ball,root_shape,{px,floor_y+spawn_height,layer},&ent)||ent.index>=total)break;
                if(compound){
                    bool complete=true;
                    for(uint32_t i=0;i<fixtures_per_compound;++i){
                        e::EcsEntity child{};
                        const s::Parent relation{ent};s::Transform local{};local.translation.x=i?child_offset:-child_offset;
                        if(e::ecs_spawn(d.ecs,{&ids.compound_child2d,1},&child)!=e::ECS_OK||
                            e::ecs_set(d.ecs,child,ids.collider2d,&shape)!=e::ECS_OK||
                            e::ecs_set(d.ecs,child,scene.local,&local)!=e::ECS_OK||
                            e::ecs_set(d.ecs,child,scene.parent,&relation)!=e::ECS_OK||
                            (polygon&&e::ecs_add(d.ecs,child,ids.polygon2d,&octagon)!=e::ECS_OK)){complete=false;break;}
                        if(polygon&&!first_polygon.generation)first_polygon=child;
                    }
                    if(!complete)break;
                }else if(polygon){
                    if(e::ecs_add(d.ecs,ent,ids.polygon2d,&octagon)!=e::ECS_OK)break;
                    if(!first_polygon.generation)first_polygon=ent;
                }
                if(ccd_stride&&spawned%ccd_stride==0&&e::ecs_add(d.ecs,ent,ids.ccd2d,nullptr)!=e::ECS_OK)break;
                e::EcsEntity zone{};
                if(sensor_stride&&spawned%sensor_stride==0){
                    // Exactly one native non-response fixture for each selected
                    // lane body. Its authored half-extents enclose the resting
                    // circle, without reaching neighbouring circles.
                    if(!spawn(d,scene,ids,region,{p::Shape2D::box,{radius+.1f,radius+.1f}},
                        {px,floor_y+radius,layer},&zone)||e::ecs_add(d.ecs,zone,ids.sensor2d,nullptr)!=e::ECS_OK)break;
                    ++spawned_sensors;
                }
                d.expected[ent.index]={ent,floor,zone,px,floor_y+radius,layer,0,0,fixture_count*(polygon?2u:1u)};++spawned;
            }
        }
        if(spawned!=bodies||spawned_sensors!=sensors)break;
        // Real sparse-set swap-removal and append permutes the authored
        // source pool, without changing any geometry or native body.
        if(polygon_reorder&&(polygons<2||!first_polygon.generation||
            e::ecs_remove(d.ecs,first_polygon,ids.polygon2d)!=e::ECS_OK||
            e::ecs_add(d.ecs,first_polygon,ids.polygon2d,&octagon)!=e::ECS_OK))break;
        failure="compile real schedule with 2D and 3D authority reads";
        sch::Access access[]{{ids.body2d,sch::AccessMode::Read},{ids.collider2d,sch::AccessMode::Read},{ids.velocity2d,sch::AccessMode::Write},
            {scene.local,sch::AccessMode::Write},{scene.parent,sch::AccessMode::Read},{ids.load2d,sch::AccessMode::Write},
            {ids.body,sch::AccessMode::Read},{ids.compound_child,sch::AccessMode::Read},{ids.compound_child2d,sch::AccessMode::Read},{ids.polygon2d,sch::AccessMode::Read},{ids.chain_source2d,sch::AccessMode::Read},{ids.sensor2d,sch::AccessMode::Read},{ids.ccd2d,sch::AccessMode::Read},{ids.constraint2d,sch::AccessMode::Read},{ids.constraint,sch::AccessMode::Read},{ids.constraint_bodies,sch::AccessMode::Read}};
        constexpr uint32_t access_count=sizeof(access)/sizeof(*access);
        d.schedule=sch::schedule_create(d.ecs,nullptr,{1,access_count,0});if(!d.schedule)break;
        for(uint32_t i=1;i<access_count;++i){const auto a=access[i];uint32_t j=i;while(j&&access[j-1].component>a.component){access[j]=access[j-1];--j;}access[j]=a;}
        sch::SystemId system{};
        if(sch::schedule_add(d.schedule,{sch::Phase::Fixed,fixed,&d,access,access_count,false,bodies},&system)!=sch::SCHEDULE_OK||
           sch::schedule_compile(d.schedule)!=sch::SCHEDULE_OK)break;
        failure="execute actual fixed loop and scene hierarchy";
        loop::LoopState state{};const auto callbacks=sch::schedule_callbacks(d.schedule);
        if(loop::loop_init(&state,{d.step_ns,d.step_ns,1,0},0)!=loop::LOOP_OK)break;
        for(uint32_t i=1;i<=ticks;++i)if(loop::loop_frame(&state,uint64_t(i)*d.step_ns,callbacks)!=loop::LOOP_OK)break;
        if(state.stats.ticks!=ticks||state.stats.dropped_ns||d.count!=ticks||s::hierarchy_update(d.hierarchy,d.ecs,scene)!=s::HIERARCHY_OK)break;
        if(joints){
            failure="every actual bound distance and moving bob";
            const auto stats=p::physics2d_stats(d.physics);
            if(stats.bodies!=native_bodies||stats.constraints!=bodies||stats.orphaned_constraints||stats.faulted)break;
            uint32_t verified=0;float max_error=0;
            for(uint32_t i=0;i<total;++i){
                const auto &x=d.expected[i];if(!x.body.generation)continue;
                const auto *t=static_cast<const s::GlobalTransform *>(e::ecs_get_const(d.ecs,x.body,scene.global));
                if(!t||t->matrix.values[14]!=x.z)break;
                const float dx=t->matrix.values[12]-x.x,dy=t->matrix.values[13]-x.y;
                const float err=fabsf(hypotf(dx,dy)-1);if(err>max_error)max_error=err;
                if(err>.025f||fabsf(dy)<.1f)break;
                ++verified;
            }
            if(verified!=bodies){fprintf(stderr,"verified actual joints %u/%u error %.6f\n",verified,bodies,double(max_error));break;}
            printf("Physics2D joints: dynamic=%u anchors=%u joints=%u ticks=%u verified=%u max_distance_error_m=%.6f core_bytes=%zu ECS_allocated_bytes=%zu fixed_step_p50_us=%.2f p95_us=%.2f\n",
                bodies,bodies,stats.constraints,ticks,verified,double(max_error),stats.core_allocated_bytes,e::ecs_stats(d.ecs).allocated_bytes,percentile(d.samples,ticks,50),percentile(d.samples,ticks,95));
            report_profile(d,profile,job_workers,job_capacity);
            ok=true;break;
        }
        failure="actual floor-contact manifold and all dynamic transforms";
        ContactCheck c{&d};
        // Native v3 final features can be separated/unmatched on one
        // side even for a stationary compound. Verify every root and
        // report actual support sides, never synthesize a missing point.
        const bool variable_native_witnesses=native_substeps&&(edge_floor||chain_floor||compound);
        const uint32_t minimum_contacts=variable_native_witnesses?bodies:expected_contacts;
        if(native_contacts&&(p::physics2d_visit_contacts(d.physics,contact,&c).status!=p::PhysicsStatus::ok||!c.valid||
           c.contacts<minimum_contacts||c.contacts>expected_contacts)){
            fprintf(stderr,"Contacts: %u/%u valid=%d\n",c.contacts,expected_contacts,int(c.valid));break;
        }
        ContactCheck overlaps{&d};
        if(native_sensors&&(p::physics2d_visit_overlaps(d.physics,overlap,&overlaps).status!=p::PhysicsStatus::ok||
           !overlaps.valid||overlaps.contacts!=sensors)){
            fprintf(stderr,"Overlaps: %u/%u valid=%d\n",overlaps.contacts,sensors,int(overlaps.valid));break;
        }
        uint32_t checked=0,both_support_sides=0;float max_x_error=0,max_y_error=0,max_speed=0;
        for(uint32_t i=0;i<total;++i){
            const auto &x=d.expected[i];if(!x.body.generation)continue;
            const auto *t=static_cast<const s::GlobalTransform *>(e::ecs_get_const(d.ecs,x.body,scene.global));
            const auto *v=static_cast<const p::Velocity2D *>(e::ecs_get_const(d.ecs,x.body,ids.velocity2d));
            if(!t||!v||(native_contacts&&(x.contacts<(variable_native_witnesses?1u:x.expected_contacts)||x.contacts>x.expected_contacts||(compound&&!variable_native_witnesses&&x.support_mask!=3)))||(native_sensors&&x.overlaps!=uint32_t(x.sensor.generation!=0))||fabsf(t->matrix.values[12]-x.x)>.03f||fabsf(t->matrix.values[13]-x.y)>.03f||
               t->matrix.values[14]!=x.z||fabsf(v->linear.x)>.03f||fabsf(v->linear.y)>.03f||fabsf(v->angular)>.03f){
                if(t&&v)fprintf(stderr,"Root %u support=%u mask=%u expected=%u pos_delta=(%.6f %.6f) speed=(%.6f %.6f %.6f)\n",
                    i,x.contacts,x.support_mask,x.expected_contacts,double(t->matrix.values[12]-x.x),double(t->matrix.values[13]-x.y),
                    double(v->linear.x),double(v->linear.y),double(v->angular));
                break;
            }
            if(!native_contacts){
                // Support is verified with native surface rays, never a
                // fabricated manifold/count. Start inside the sphere for the
                // floor ray (native ray ignores initial overlaps).
                p::PhysicsHit2D ball_hit{},floor_hit{};
                if(p::physics2d_raycast(d.physics,{{x.x,x.y+2},{x.x,x.y},1,1},&ball_hit).status!=p::PhysicsStatus::ok||
                   ball_hit.entity!=x.body||p::physics2d_raycast(d.physics,{{x.x,x.y},{x.x,x.y-1},1,1},&floor_hit).status!=p::PhysicsStatus::ok||
                   floor_hit.entity!=x.floor||fabsf(floor_hit.position.y-(x.y-radius))>.03f)break;
            }
            if(compound&&x.support_mask==3)++both_support_sides;
            max_x_error=fmaxf(max_x_error,fabsf(t->matrix.values[12]-x.x));
            max_y_error=fmaxf(max_y_error,fabsf(t->matrix.values[13]-x.y));
            max_speed=fmaxf(max_speed,hypotf(v->linear.x,v->linear.y));
            ++checked;
        }
        if(checked!=bodies){fprintf(stderr,"Verified bodies %u/%u\n",checked,bodies);break;}
        const auto stats=p::physics2d_stats(d.physics);
        if(stats.bodies!=native_bodies||stats.faulted||stats.sensors!=sensors||stats.ccd_bodies!=ccd_count||
           stats.compounds!=(compound?bodies:0)||stats.compound_children!=(compound?bodies*fixtures_per_compound:0)||stats.polygons!=polygons||stats.chains!=(chain_floor?rows:0)||stats.chain_segments!=(chain_floor?rows*columns:0)||
           (track_contacts&&(stats.contact_step!=ticks||stats.contact_pairs!=bodies||
            d.contact_events.begin!=d.contact_events.end+bodies))||
           (sensors&&(stats.overlap_step!=ticks||stats.overlap_pairs!=sensors||
            d.overlap_events.begin!=d.overlap_events.end+sensors)))break;
        failure="actual closest native swept probes";if(!verify_sweeps(d))break;
        failure="actual local native volume probes";if(!verify_volumes(d))break;
        printf("CCD2D: enabled=%u; compound roots=%u fixtures=%u polygons=%u reordered=%d\n",stats.ccd_bodies,stats.compounds,stats.compound_children,stats.polygons,int(polygon_reorder));
        if(compound&&native_contacts)printf("Compound2D: actual final support both_sides=%u one_side=%u\n",both_support_sides,checked-both_support_sides);
        if(edge_floor)printf("Terrain2D: actual finite two-sided edges=%u\n",rows);
        if(chain_floor)printf("Terrain2D: shared AssetServer payload=%zu B chains=%u native_segments=%u\n",a::asset_stats(d.assets).payload_bytes,stats.chains,stats.chain_segments);
        if(track_contacts||sensors)printf("Events2D: sensors=%u raw_overlaps=%u contacts_begin=%llu contacts_persist=%llu contacts_end=%llu overlaps_begin=%llu overlaps_persist=%llu overlaps_end=%llu\n",
            sensors,overlaps.contacts,(unsigned long long)d.contact_events.begin,(unsigned long long)d.contact_events.persist,
            (unsigned long long)d.contact_events.end,(unsigned long long)d.overlap_events.begin,
            (unsigned long long)d.overlap_events.persist,(unsigned long long)d.overlap_events.end);
        if(event_digest)printf("Event digest: contact=%016llx overlap=%016llx\n",(unsigned long long)d.contact_events.digest,(unsigned long long)d.overlap_events.digest);
        if(native_contacts)printf("Physics2D demo: dynamic=%u floors=%u ticks=%u floor_contacts=%u verified=%u core_bytes=%zu ECS_allocated_bytes=%zu fixed_step_p50_us=%.2f p95_us=%.2f\n",
            bodies,rows,ticks,c.contacts,checked,stats.core_allocated_bytes,e::ecs_stats(d.ecs).allocated_bytes,percentile(d.samples,ticks,50),percentile(d.samples,ticks,95));
        else printf("Physics2D substeps=%u: dynamic=%u floors=%u ticks=%u floor_contacts=unsupported supporting_rays=%u verified=%u core_bytes=%zu ECS_allocated_bytes=%zu fixed_step_p50_us=%.2f p95_us=%.2f max_us=%.2f max_x_error=%.6f max_y_error=%.6f max_speed=%.6f\n",
            substeps,bodies,rows,ticks,checked,checked,stats.core_allocated_bytes,e::ecs_stats(d.ecs).allocated_bytes,
            percentile(d.samples,ticks,50),percentile(d.samples,ticks,95),percentile(d.samples,ticks,100),double(max_x_error),double(max_y_error),double(max_speed));
        report_profile(d,profile,job_workers,job_capacity);
        ok=true;
    }while(false);
    if(!ok)fprintf(stderr,"Physics2D demo failed: %s\n",failure);
    cleanup(d);return ok?0:1;
}
