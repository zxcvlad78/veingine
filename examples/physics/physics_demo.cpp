#include "../benchmark_util.hpp"
#include "veingine/physics/physics.hpp"
#include "veingine/physics/bullet.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/schedule/schedule.hpp"
#include "veingine/loop/core.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

namespace p=veingine::physics;namespace e=veingine::ecs;namespace s=veingine::scene;
namespace sch=veingine::schedule;namespace loop=veingine::loop;
namespace {
struct Demo {
    e::EcsWorld *ecs{};
    p::PhysicsWorld *physics{};
    sch::Schedule *schedule{};
    s::Hierarchy *hierarchy{};
    uint64_t *samples{},step_ns{};
    uint32_t samples_count{},sample_capacity{};
    e::EcsEntity floor{};
    uint64_t begins{},persists{},ends{};
    bool track_contacts{};
};
void cleanup(Demo &d){
    sch::schedule_destroy(d.schedule);p::physics_destroy(d.physics);s::hierarchy_destroy(d.hierarchy);
    e::ecs_destroy(d.ecs);free(d.samples);
}
bool contact_event(void *opaque,const p::PhysicsContactEvent3D &event){
    auto &d=*static_cast<Demo *>(opaque);
    if(event.a!=d.floor&&event.b!=d.floor)return true;
    switch(event.phase){
    case p::ContactPhase::begin:++d.begins;break;
    case p::ContactPhase::persist:++d.persists;break;
    case p::ContactPhase::end:++d.ends;break;
    }
    return true;
}
bool fixed(e::EcsWorld *world,const sch::SystemFrame &frame,void *user){
    auto &d=*static_cast<Demo *>(user);
    if(world!=d.ecs||frame.phase!=sch::Phase::Fixed||!frame.tick||frame.tick->step_ns!=d.step_ns)return false;
    uint64_t start{},elapsed{};
    if(!veingine::examples::monotonic_ns(&start))return false;
    const auto r=p::physics_step(d.physics);
    if(r.status!=p::PhysicsStatus::ok){fprintf(stderr,"Physics step: %s entity %u/%u\n",p::physics_status_text(r.status),r.entity.index,r.entity.generation);return false;}
    if(d.track_contacts&&p::physics_visit_contact_events(d.physics,contact_event,&d).status!=p::PhysicsStatus::ok)return false;
    if(!veingine::examples::elapsed_ns(start,&elapsed)||d.samples_count>=d.sample_capacity)return false;
    d.samples[d.samples_count++]=elapsed;return true;
}
bool spawn(Demo &d,const s::SceneComponents &scene,const p::PhysicsComponents &ids,
        p::RigidBody3D body,p::Collider3D collider,s::Vec3 at,e::EcsEntity *out){
    if(e::ecs_spawn(d.ecs,{&ids.body,1},out)!=e::ECS_OK)return false;
    s::Transform transform{};transform.translation=at;
    return e::ecs_set(d.ecs,*out,ids.body,&body)==e::ECS_OK&&e::ecs_set(d.ecs,*out,ids.collider,&collider)==e::ECS_OK&&
           e::ecs_set(d.ecs,*out,scene.local,&transform)==e::ECS_OK;
}
bool all_settled(Demo &d,const s::SceneComponents &scene,const p::PhysicsComponents &ids,uint32_t expected){
    e::EcsQuery q{};if(e::ecs_query_begin(d.ecs,{&ids.body,1},{},&q)!=e::ECS_OK)return false;
    e::EcsBatch batch{};e::EcsStatus status{};uint32_t count=0;
    while((status=e::ecs_query_next(&q,&batch))==e::ECS_OK){
        size_t body_stride{},pose_stride{},velocity_stride{};
        const auto *body=static_cast<const p::RigidBody3D *>(e::ecs_batch_column_const(&batch,ids.body,&body_stride));
        const auto *pose=static_cast<const s::Transform *>(e::ecs_batch_column_const(&batch,scene.local,&pose_stride));
        const auto *velocity=static_cast<const p::Velocity3D *>(e::ecs_batch_column_const(&batch,ids.velocity,&velocity_stride));
        if(!body||!pose||!velocity||body_stride!=sizeof(*body)||pose_stride!=sizeof(*pose)||velocity_stride!=sizeof(*velocity))return false;
        for(uint32_t i=0;i<batch.count;++i)if(body[i].motion==p::Motion3D::dynamic_body){
            const auto v=velocity[i].linear;
            if(fabsf(pose[i].translation.y-.4f)>.05f||v.x*v.x+v.y*v.y+v.z*v.z>.01f)return false;
            ++count;
        }
    }
    return status==e::ECS_END&&count==expected;
}
struct Contacts {e::EcsEntity floor;uint32_t count{};};
bool count_contact(void *opaque,const p::PhysicsContact3D &c){
    auto &ctx=*static_cast<Contacts *>(opaque);if(c.a==ctx.floor||c.b==ctx.floor)++ctx.count;return true;
}
}
int main(int argc,char **argv){
    uint32_t bodies=64,ticks=180,release_mm=0;bool track=false;
    for(int i=1;i<argc;++i){
        if(!strcmp(argv[i],"--bodies")&&i+1<argc){if(!veingine::examples::bounded_decimal(argv[++i],10000,&bodies)||!bodies)return 2;}
        else if(!strcmp(argv[i],"--ticks")&&i+1<argc){if(!veingine::examples::bounded_decimal(argv[++i],1000,&ticks)||ticks<180)return 2;}
        else if(!strcmp(argv[i],"--contact-events"))track=true;
        else if(!strcmp(argv[i],"--contact-release-mm")&&i+1<argc){if(!veingine::examples::bounded_decimal(argv[++i],1000,&release_mm))return 2;}
        else return 2;
    }
    if(release_mm&&!track)return 2;
    Demo d{};d.track_contacts=track;d.step_ns=16666667;d.sample_capacity=ticks;
    d.samples=static_cast<uint64_t *>(calloc(ticks,sizeof(uint64_t)));
    d.ecs=e::ecs_create({bodies+1,32,32});d.hierarchy=s::hierarchy_create(bodies+1);
    s::SceneComponents scene{};p::PhysicsComponents ids{};e::EcsEntity first{},floor{};bool ok=false;
    const char *failure="allocate demo resources and register components";
    do{
        if(!d.samples||!d.ecs||!d.hierarchy||s::scene_register(d.ecs,&scene)!=e::ECS_OK||
           p::physics_register(d.ecs,scene,&ids)!=e::ECS_OK||
           e::ecs_reserve(d.ecs,{&ids.body,1},bodies+1)!=e::ECS_OK)break;
        failure="create bounded physics world";
        const uint32_t side=uint32_t(ceil(sqrt(double(bodies))));const float extent=float(side)+2;
        const p::PhysicsConfig cfg{bodies+1,d.step_ns,{0,-9.81f,0},10,{4*extent+10,.01f,extent+1,.01f,100,100,100,20,4,0,0,20,0},track?bodies:0,float(release_mm)*.001f};
        d.physics=p::physics_create(d.ecs,scene,ids,cfg,p::bullet_backend());if(!d.physics)break;
        failure="spawn static floor";
        const p::RigidBody3D ground{p::Motion3D::static_body,0,.7f,0,0,0,1,1};
        if(!spawn(d,scene,ids,ground,{p::Shape3D::box,{extent,.5f,extent},.01f},{0,-.5f,0},&floor))break;
        d.floor=floor;
        const p::RigidBody3D ball{p::Motion3D::dynamic_body,2,.7f,0,.02f,.02f,1,1};
        failure="spawn dynamic bodies";
        uint32_t spawned=0;
        for(;spawned<bodies;++spawned){
            e::EcsEntity entity{};const float x=float(spawned%side)*1.5f-float(side)*.75f,z=float(spawned/side)*1.5f-float(side)*.75f;
            if(!spawn(d,scene,ids,ball,{p::Shape3D::sphere,{.4f,0,0},0},{x,4,z},&entity))break;
            if(!spawned)first=entity;
        }
        if(spawned!=bodies)break;
        failure="queue one-shot real impulse";
        const p::Load3D impulse{{},{},{0,-2,0},{}};
        if(e::ecs_add(d.ecs,first,ids.load,&impulse)!=e::ECS_OK)break;
        failure="create fixed scheduler";
        d.schedule=sch::schedule_create(d.ecs,nullptr,{1,6,0});if(!d.schedule)break;
        sch::Access access[]{{ids.body,sch::AccessMode::Read},{ids.collider,sch::AccessMode::Read},
            {ids.velocity,sch::AccessMode::Write},{scene.local,sch::AccessMode::Write},{scene.parent,sch::AccessMode::Read},{ids.load,sch::AccessMode::Write}};
        for(uint32_t i=1;i<6;++i){const auto a=access[i];uint32_t j=i;while(j&&access[j-1].component>a.component){access[j]=access[j-1];--j;}access[j]=a;}
        sch::SystemId system{};
        // A shared backend is exclusive owner-thread work, never a parallel entity callback.
        if(sch::schedule_add(d.schedule,{sch::Phase::Fixed,fixed,&d,access,6,false,bodies},&system)!=sch::SCHEDULE_OK||
           sch::schedule_compile(d.schedule)!=sch::SCHEDULE_OK)break;
        failure="execute fixed loop and publish scene hierarchy";
        loop::LoopState state{};const auto callbacks=sch::schedule_callbacks(d.schedule);
        if(loop::loop_init(&state,{d.step_ns,d.step_ns,1,0},0)!=loop::LOOP_OK)break;
        for(uint32_t i=1;i<=ticks;++i)if(loop::loop_frame(&state,uint64_t(i)*d.step_ns,callbacks)!=loop::LOOP_OK)break;
        if(state.stats.ticks!=ticks||state.stats.dropped_ns||d.samples_count!=ticks||
           s::hierarchy_update(d.hierarchy,d.ecs,scene)!=s::HIERARCHY_OK)break;
        failure="one-shot load not consumed by schedule";
        const auto *load=static_cast<const p::Load3D *>(e::ecs_get_const(d.ecs,first,ids.load));
        if(!load||load->impulse.y!=0)break;
        failure="first body did not settle on actual floor";
        const auto *actual=static_cast<const s::GlobalTransform *>(e::ecs_get_const(d.ecs,first,scene.global));
        if(!actual||fabsf(actual->matrix.values[13]-.4f)>.05f)break;
        failure="not every actual dynamic body settled";
        if(!all_settled(d,scene,ids,bodies))break;
        failure="missing actual floor contacts";
        Contacts contacts{floor};
        // Exact penetrating/touching contacts exclude positive-separation
        // manifold points. Every body's real position/velocity is independently verified.
        if(p::physics_visit_contacts(d.physics,count_contact,&contacts).status!=p::PhysicsStatus::ok||!contacts.count){
            fprintf(stderr,"Contacts: %u / %u; first y %.6f\n",contacts.count,bodies,double(actual->matrix.values[13]));break;
        }
        // Steady readout excludes initial creation/cold startup, not solver work.
        constexpr uint32_t warmup=20;
        const uint32_t count=ticks-warmup;auto *samples=d.samples+warmup;qsort(samples,count,sizeof(uint64_t),veingine::examples::compare_samples<uint64_t>);
        const auto stats=p::physics_stats(d.physics);
        failure="real contact lifecycle does not match fixed scheduler";
        if(track&&(stats.contact_step!=ticks||d.begins<bodies||!d.persists||d.begins-d.ends!=stats.contact_pairs))break;
        if(track)printf("Contact events: begin=%llu persist=%llu end=%llu active=%u step=%llu\n",
            static_cast<unsigned long long>(d.begins),static_cast<unsigned long long>(d.persists),static_cast<unsigned long long>(d.ends),
            stats.contact_pairs,static_cast<unsigned long long>(stats.contact_step));
        printf("Physics demo: bodies=%u ticks=%u floor_contacts=%u first_y=%.5f core_bytes=%zu fixed_step_p50_us=%.2f p95_us=%.2f\n",
            stats.bodies,ticks,contacts.count,double(actual->matrix.values[13]),stats.core_allocated_bytes,
            double(samples[veingine::examples::percentile_index(count,50)])/1000,
            double(samples[veingine::examples::percentile_index(count,95)])/1000);
        ok=true;
    }while(false);
    if(!ok)fprintf(stderr,"Physics demo failed: %s\n",failure);
    cleanup(d);return ok?0:1;
}
