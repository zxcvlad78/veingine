#include "../benchmark_util.hpp"
#include "mesh_fixtures.hpp"
#include "volume_probes.hpp"
#include "veingine/physics/physics.hpp"
#include "veingine/physics/bullet.hpp"
#include "veingine/physics/jolt.hpp"
#include "veingine/jobs/pool.hpp"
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
namespace j=veingine::jobs;namespace sch=veingine::schedule;namespace loop=veingine::loop;namespace a=veingine::assets;namespace ex=veingine::examples;
namespace {
struct SensorExpected {e::EcsEntity mover{};bool seen{};};
struct Demo {
    e::EcsWorld *ecs{};
    p::PhysicsWorld *physics{};
    j::JobPool jobs{};
    sch::Schedule *schedule{};
    s::Hierarchy *hierarchy{};
    uint64_t *samples{},*solver_samples{},*adapter_samples{},step_ns{};
    uint32_t samples_count{},sample_capacity{};
    e::EcsEntity floor{};
    uint64_t begins{},persists{},ends{};
    bool track_contacts{};
    e::EcsEntity *probe_targets{};uint64_t *probe_samples{};uint32_t sweep_count{};
    SensorExpected *sensor_expected{};uint32_t sensor_count{},sensor_capacity{};uint64_t overlap_begins{},overlap_persists{},overlap_ends{};
    ex::MeshFixture meshes{};
    s::Vec3 *grid_origins{};uint32_t grid_origin_count{};float max_grid_drift{};e::EcsEntity worst_grid_body{};s::Vec3 worst_grid_origin{},worst_grid_position{};
};
void cleanup(Demo &d){
    sch::schedule_destroy(d.schedule);p::physics_destroy(d.physics);s::hierarchy_destroy(d.hierarchy);
    if(j::job_pool_close(&d.jobs).status!=j::job_ok)abort();
    ex::mesh_fixture_destroy(&d.meshes);free(d.grid_origins);free(d.sensor_expected);free(d.probe_targets);free(d.probe_samples);
    e::ecs_destroy(d.ecs);free(d.adapter_samples);free(d.solver_samples);free(d.samples);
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
bool overlap_event(void *opaque,const p::PhysicsContactEvent3D &event){
    auto &d=*static_cast<Demo *>(opaque);
    switch(event.phase){case p::ContactPhase::begin:++d.overlap_begins;break;case p::ContactPhase::persist:++d.overlap_persists;break;case p::ContactPhase::end:++d.overlap_ends;break;}
    return true;
}
struct ActualOverlaps {Demo *demo;uint32_t count{};bool valid{true};};
bool verify_overlap(void *opaque,const p::PhysicsOverlap &pair){
    auto &o=*static_cast<ActualOverlaps *>(opaque);auto &d=*o.demo;
    if(pair.sensor_a==pair.sensor_b){o.valid=false;return false;}
    const auto sensor=pair.sensor_a?pair.a:pair.b,mover=pair.sensor_a?pair.b:pair.a;
    if(sensor.index>=d.sensor_capacity){o.valid=false;return false;}
    auto &expected=d.sensor_expected[sensor.index];
    if(expected.seen||expected.mover!=mover){o.valid=false;return false;}
    expected.seen=true;++o.count;return true;
}
// Optional measurement of the actual backend callback only. Example is an
// exclusive owner-thread simulation, not part of the production hot path.
uint64_t measured_solver_ns{};
bool (*profiled_step)(void *,float){};
bool (*profiled_prepare_mesh)(void *,uint32_t,const p::Collider3D &,const a::MeshData &){};
uint64_t measured_mesh_prepare_ns{};
uint32_t measured_mesh_prepares{};
bool measured_prepare_mesh(void *context,uint32_t slot,const p::Collider3D &collider,const a::MeshData &mesh){
    uint64_t start{},elapsed{};
    if(!ex::monotonic_ns(&start)||!profiled_prepare_mesh(context,slot,collider,mesh)||!ex::elapsed_ns(start,&elapsed)||
        measured_mesh_prepare_ns>UINT64_MAX-elapsed||measured_mesh_prepares==UINT32_MAX)return false;
    measured_mesh_prepare_ns+=elapsed;++measured_mesh_prepares;return true;
}
bool (*profiled_prepare_compound)(void *,uint32_t,const p::BackendCompoundChild3D *,uint32_t){};
uint64_t measured_compound_prepare_ns{};
uint32_t measured_compound_prepares{};
bool measured_prepare_compound(void *context,uint32_t token,const p::BackendCompoundChild3D *children,uint32_t count){
    uint64_t start{},elapsed{};
    if(!ex::monotonic_ns(&start)||!profiled_prepare_compound(context,token,children,count)||!ex::elapsed_ns(start,&elapsed)||
        measured_compound_prepare_ns>UINT64_MAX-elapsed||measured_compound_prepares==UINT32_MAX)return false;
    measured_compound_prepare_ns+=elapsed;++measured_compound_prepares;return true;
}
bool measured_step(void *context,float seconds){
    uint64_t start{};
    if(!veingine::examples::monotonic_ns(&start)||!profiled_step(context,seconds))return false;
    return veingine::examples::elapsed_ns(start,&measured_solver_ns);
}
bool fixed(e::EcsWorld *world,const sch::SystemFrame &frame,void *user){
    auto &d=*static_cast<Demo *>(user);
    if(world!=d.ecs||frame.phase!=sch::Phase::Fixed||!frame.tick||frame.tick->step_ns!=d.step_ns)return false;
    uint64_t start{},elapsed{};
    if(!veingine::examples::monotonic_ns(&start))return false;
    if(d.solver_samples)measured_solver_ns=0;
    const auto r=p::physics_step(d.physics);
    if(r.status!=p::PhysicsStatus::ok){fprintf(stderr,"Physics step: %s entity %u/%u\n",p::physics_status_text(r.status),r.entity.index,r.entity.generation);return false;}
    if(d.track_contacts&&p::physics_visit_contact_events(d.physics,contact_event,&d).status!=p::PhysicsStatus::ok)return false;
    if(d.sensor_count&&p::physics_visit_overlap_events(d.physics,overlap_event,&d).status!=p::PhysicsStatus::ok)return false;
    if(!veingine::examples::elapsed_ns(start,&elapsed)||d.samples_count>=d.sample_capacity)return false;
    if(d.solver_samples){
        if(elapsed<measured_solver_ns)return false;
        d.solver_samples[d.samples_count]=measured_solver_ns;
        d.adapter_samples[d.samples_count]=elapsed-measured_solver_ns;
    }
    d.samples[d.samples_count++]=elapsed;return true;
}
bool spawn(Demo &d,const s::SceneComponents &scene,const p::PhysicsComponents &ids,
        p::RigidBody3D body,p::Collider3D collider,s::Vec3 at,e::EcsEntity *out){
    if(e::ecs_spawn(d.ecs,{&ids.body,1},out)!=e::ECS_OK)return false;
    s::Transform transform{};transform.translation=at;
    return e::ecs_set(d.ecs,*out,ids.body,&body)==e::ECS_OK&&e::ecs_set(d.ecs,*out,ids.collider,&collider)==e::ECS_OK&&
           e::ecs_set(d.ecs,*out,scene.local,&transform)==e::ECS_OK;
}
float mesh_bottom(const a::MeshData &mesh,const s::Matrix4 &matrix,float margin){
    float y=INFINITY;
    for(uint32_t j=0;j<mesh.count;++j){
        const auto *v=a::mesh_vertex(mesh,j).position;
        y=fminf(y,s::transform_point(matrix,{v[0],v[1],v[2]}).y);
    }
    return y-margin;
}
bool all_settled(Demo &d,const s::SceneComponents &scene,const p::PhysicsComponents &ids,uint32_t expected,float expected_y,bool mesh_scene,bool skip_height=false){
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
            float actual_y=pose[i].translation.y,target_y=expected_y;
            if(mesh_scene){
                // A convex prism may legitimately settle on another face.
                // Verify its real transformed source support, not centre height.
                const auto *source=static_cast<const p::MeshColliderSource3D *>(e::ecs_get_const(d.ecs,batch.entities[i],ids.mesh_source));
                const auto *collider=static_cast<const p::Collider3D *>(e::ecs_get_const(d.ecs,batch.entities[i],ids.collider));
                if(!source||!collider)return false;
                const auto *mesh=a::asset_get(d.meshes.server,a::TypedAssetHandle<a::MeshData>{source->handle,d.meshes.type});
                s::Matrix4 matrix{};if(!mesh||!s::transform_matrix(pose[i],&matrix))return false;
                target_y=0;actual_y=mesh_bottom(*mesh,matrix,collider->convex_margin);
            }
            if((!skip_height&&fabsf(actual_y-target_y)>.05f)||v.x*v.x+v.y*v.y+v.z*v.z>.01f){
                fprintf(stderr,"unsettled entity=%u y=%.5f target=%.5f speed=%.5f\n",batch.entities[i].index,double(actual_y),double(target_y),double(sqrtf(v.x*v.x+v.y*v.y+v.z*v.z)));return false;
            }
            if(d.grid_origins){
                const auto index=batch.entities[i].index;if(index>=d.grid_origin_count)return false;
                const auto origin=d.grid_origins[index];const float dx=pose[i].translation.x-origin.x,dz=pose[i].translation.z-origin.z;
                const float drift=sqrtf(dx*dx+dz*dz);
                if(drift>d.max_grid_drift){
                    d.max_grid_drift=drift;d.worst_grid_body=batch.entities[i];
                    d.worst_grid_origin=origin;d.worst_grid_position=pose[i].translation;
                }
            }
            ++count;
        }
    }
    return status==e::ECS_END&&count==expected;
}
bool compound_supports(Demo &d,const s::SceneComponents &scene,const p::PhysicsComponents &ids,uint32_t bodies,uint32_t children){
    const auto capacity=e::ecs_config(d.ecs).max_entities;
    auto *support=static_cast<float *>(malloc(size_t(capacity)*sizeof(float)));if(!support)return false;
    for(uint32_t i=0;i<capacity;++i)support[i]=INFINITY;
    e::EcsQuery q{};e::EcsBatch b{};bool ok=false;
    do{
        if(e::ecs_query_begin(d.ecs,{&ids.compound_child,1},{},&q)!=e::ECS_OK||e::ecs_query_next(&q,&b)!=e::ECS_OK||b.count!=bodies*children)break;
        uint32_t i=0;
        for(;i<b.count;++i){
            const auto entity=b.entities[i];
            const auto *parent=static_cast<const s::Parent *>(e::ecs_get_const(d.ecs,entity,scene.parent));
            const auto *global=static_cast<const s::GlobalTransform *>(e::ecs_get_const(d.ecs,entity,scene.global));
            const auto *source=static_cast<const p::MeshColliderSource3D *>(e::ecs_get_const(d.ecs,entity,ids.mesh_source));
            const auto *collider=static_cast<const p::Collider3D *>(e::ecs_get_const(d.ecs,entity,ids.collider));
            if(!parent||parent->entity.index>=capacity||!global||!source||!collider)break;
            const auto *mesh=a::asset_get(d.meshes.server,a::TypedAssetHandle<a::MeshData>{source->handle,d.meshes.type});
            if(!mesh)break;
            auto &y=support[parent->entity.index];y=fminf(y,mesh_bottom(*mesh,global->matrix,collider->convex_margin));
        }
        if(i!=b.count){fprintf(stderr,"compound support missing actual child data %u/%u\n",i,b.count);break;}
        uint32_t actual=0;
        for(uint32_t j=0;j<capacity;++j)if(isfinite(support[j])){
            if(fabsf(support[j])>.05f){fprintf(stderr,"compound support entity=%u surface_y=%.6f expected=0\n",j,double(support[j]));break;}
            ++actual;
        }
        ok=actual==bodies;if(!ok)fprintf(stderr,"compound support roots checked=%u/%u\n",actual,bodies);
    }while(false);
    free(support);return ok;
}
bool all_joints_held(Demo &d,const s::SceneComponents &scene,const p::PhysicsComponents &ids,uint32_t expected,float *max_error){
    e::EcsQuery q{};if(e::ecs_query_begin(d.ecs,{&ids.constraint,1},{},&q)!=e::ECS_OK)return false;
    e::EcsBatch batch{};if(e::ecs_query_next(&q,&batch)!=e::ECS_OK||batch.count!=expected)return false;
    size_t stride{};const auto *params=static_cast<const p::Constraint3D *>(e::ecs_batch_column_const(&batch,ids.constraint,&stride));
    if(!params||stride!=sizeof(*params))return false;
    *max_error=0;
    for(uint32_t i=0;i<batch.count;++i){
        const auto *r=static_cast<const p::ConstraintBodies3D *>(e::ecs_get_const(d.ecs,batch.entities[i],ids.constraint_bodies));
        if(!r)return false;
        const auto *a=static_cast<const s::GlobalTransform *>(e::ecs_get_const(d.ecs,r->a,scene.global));
        const auto *b=static_cast<const s::GlobalTransform *>(e::ecs_get_const(d.ecs,r->b,scene.global));
        if(!a||!b)return false;
        const auto wa=s::transform_point(a->matrix,params[i].anchor_a),wb=s::transform_point(b->matrix,params[i].anchor_b);
        const float dx=wa.x-wb.x,dy=wa.y-wb.y,dz=wa.z-wb.z;const float error=sqrtf(dx*dx+dy*dy+dz*dz);
        if(!isfinite(error)||error>.05f)return false;
        *max_error=fmaxf(*max_error,error);
    }
    e::EcsBatch end{};return e::ecs_query_next(&q,&end)==e::ECS_END;
}
bool verify_sweeps(Demo &d,const s::SceneComponents &scene,float radius){
    if(!d.sweep_count)return true;
    constexpr float probe_radius=.1f,above=3.f,below=2.f;
    const auto expected=(above-radius-probe_radius)/(above+below);
    for(uint32_t i=0;i<d.sweep_count;++i){
        const auto ent=d.probe_targets[i];const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(d.ecs,ent,scene.local));
        if(!t)return false;
        const auto pos=t->translation;
        const p::Sweep3D query{{p::Shape3D::sphere,{probe_radius,0,0},0},{pos.x,pos.y+above,pos.z},{pos.x,pos.y-below,pos.z},{0,0,0,1},1,1};
        p::PhysicsHit3D hit{};uint64_t start{},elapsed{};
        if(!ex::monotonic_ns(&start)||p::physics_sweep(d.physics,query,&hit).status!=p::PhysicsStatus::ok||
           !ex::elapsed_ns(start,&elapsed)||!hit.hit||hit.sensor||hit.entity!=ent||fabsf(hit.fraction-expected)>.005f||
           fabsf(hit.position.y-(pos.y+radius))>.01f)return false;
        d.probe_samples[i]=elapsed;
    }
    const auto cold=d.probe_samples[0];
    const uint32_t warm=d.sweep_count>1?d.sweep_count-1:1;
    auto *samples=d.probe_samples+(d.sweep_count>1?1:0);
    qsort(samples,warm,sizeof(uint64_t),ex::compare_samples<uint64_t>);
    printf("Sweeps: verified=%u cold_us=%.2f warm_p50_us=%.2f p95_us=%.2f\n",d.sweep_count,double(cold)/1000,
        double(samples[ex::percentile_index(warm,50)])/1000,double(samples[ex::percentile_index(warm,95)])/1000);
    return true;
}
// Deliberate active CCD stress fixture: reset each authored body outside
// the measured fixed-step callback; every burst must cross a genuinely thin
// slab if discrete, or stop at the real surface with native cast enabled.
constexpr float burst_height=.6f,burst_speed=90.f,burst_floor_half=.05f;
bool reset_cast_burst(Demo &d,const s::SceneComponents &scene,const p::PhysicsComponents &ids,uint32_t expected){
    e::EcsQuery q{};if(e::ecs_query_begin(d.ecs,{&ids.body,1},{},&q)!=e::ECS_OK)return false;
    e::EcsBatch b{};e::EcsStatus status{};uint32_t count=0;
    while((status=e::ecs_query_next(&q,&b))==e::ECS_OK){
        size_t body_stride{},pose_stride{},velocity_stride{};
        const auto *body=static_cast<const p::RigidBody3D *>(e::ecs_batch_column_const(&b,ids.body,&body_stride));
        auto *pose=static_cast<s::Transform *>(e::ecs_batch_column(&b,scene.local,&pose_stride));
        auto *velocity=static_cast<p::Velocity3D *>(e::ecs_batch_column(&b,ids.velocity,&velocity_stride));
        if(!body||!pose||!velocity||body_stride!=sizeof(*body)||pose_stride!=sizeof(*pose)||velocity_stride!=sizeof(*velocity))return false;
        for(uint32_t i=0;i<b.count;++i)if(body[i].motion==p::Motion3D::dynamic_body){
            pose[i].translation.y=burst_height;pose[i].rotation={0,0,0,1};velocity[i]={{0,-burst_speed,0},{}};++count;
        }
    }
    return status==e::ECS_END&&count==expected;
}
bool verify_cast_burst(Demo &d,const s::SceneComponents &scene,const p::PhysicsComponents &ids,uint32_t expected,uint32_t ccd_expected,float radius){
    e::EcsQuery q{};if(e::ecs_query_begin(d.ecs,{&ids.body,1},{},&q)!=e::ECS_OK)return false;
    e::EcsBatch b{};e::EcsStatus status{};uint32_t count=0,stopped=0;
    while((status=e::ecs_query_next(&q,&b))==e::ECS_OK){
        size_t body_stride{},pose_stride{},velocity_stride{};
        const auto *body=static_cast<const p::RigidBody3D *>(e::ecs_batch_column_const(&b,ids.body,&body_stride));
        const auto *pose=static_cast<const s::Transform *>(e::ecs_batch_column_const(&b,scene.local,&pose_stride));
        const auto *velocity=static_cast<const p::Velocity3D *>(e::ecs_batch_column_const(&b,ids.velocity,&velocity_stride));
        if(!body||!pose||!velocity||body_stride!=sizeof(*body)||pose_stride!=sizeof(*pose)||velocity_stride!=sizeof(*velocity))return false;
        for(uint32_t i=0;i<b.count;++i)if(body[i].motion==p::Motion3D::dynamic_body){
            const bool cast=e::ecs_has(d.ecs,b.entities[i],ids.ccd_linear_cast);
            const float altitude=pose[i].translation.y,speed=velocity[i].linear.y;
            // Tagless bodies must entirely clear the floor, not merely
            // penetrate it; tagged bodies must retain actual solver response.
            if(cast?(fabsf(altitude-radius)>.05f||fabsf(speed)>.1f):
                    (altitude+radius>=-2*burst_floor_half||speed>-80.f)){
                fprintf(stderr,"Burst body %u cast=%d altitude=%.6f speed=%.6f\n",b.entities[i].index,int(cast),double(altitude),double(speed));return false;
            }
            stopped+=cast;++count;
        }
    }
    return status==e::ECS_END&&count==expected&&stopped==ccd_expected;
}
struct Contacts {e::EcsEntity floor;uint32_t count{};};
bool count_contact(void *opaque,const p::PhysicsContact3D &c){
    auto &ctx=*static_cast<Contacts *>(opaque);if(c.a==ctx.floor||c.b==ctx.floor)++ctx.count;return true;
}
}
int main(int argc,char **argv){
    uint32_t bodies=64,ticks=180,release_mm=0,mesh_shapes=0,mesh_margin_mm=20,triangle_grid=0,compound_children=0,compound_gap_mm=0,sensor_stride=0,ccd_stride=0,ccd_threshold_mm=0,ccd_radius_mm=0,sweep_probes=0,volume_probes=0,volume_broad_repeats=0;bool track=false,profile=false,single_batch=false,compound_mesh=false;
    p::ConstraintKind3D joints=p::ConstraintKind3D::invalid;
    bool use_jolt=false,triangle_front_faces=false,linear_burst=false,linear_penetration_set=false;
    uint32_t linear_stride=0,linear_threshold=0,linear_penetration=0,job_workers=0,job_capacity=0;
    uint32_t grid_reference_bodies=0,grid_first_body=0;
    p::SolverResources3D resources{};

    for(int i=1;i<argc;++i){
        if(!strcmp(argv[i],"--bodies")&&i+1<argc){if(!veingine::examples::bounded_decimal(argv[++i],100000,&bodies)||!bodies)return 2;}
        else if(!strcmp(argv[i],"--ticks")&&i+1<argc){if(!veingine::examples::bounded_decimal(argv[++i],1000,&ticks)||!ticks)return 2;}
        else if(!strcmp(argv[i],"--mesh-shapes")&&i+1<argc){if(!veingine::examples::bounded_decimal(argv[++i],10000,&mesh_shapes)||!mesh_shapes)return 2;}
        else if(!strcmp(argv[i],"--mesh-margin-mm")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&mesh_margin_mm))return 2;}
        else if(!strcmp(argv[i],"--triangle-grid")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],256,&triangle_grid)||!triangle_grid)return 2;}
        else if(!strcmp(argv[i],"--grid-reference-bodies")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&grid_reference_bodies)||!grid_reference_bodies)return 2;}
        else if(!strcmp(argv[i],"--grid-first-body")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],99999,&grid_first_body))return 2;}
        else if(!strcmp(argv[i],"--triangle-front-faces"))triangle_front_faces=true;
        else if(!strcmp(argv[i],"--compound-children")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],8,&compound_children)||!compound_children)return 2;}
        else if(!strcmp(argv[i],"--compound-mesh"))compound_mesh=true;
        else if(!strcmp(argv[i],"--compound-gap-mm")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],10000,&compound_gap_mm)||!compound_gap_mm)return 2;}
        else if(!strcmp(argv[i],"--sensor-stride")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&sensor_stride)||!sensor_stride)return 2;}
        else if(!strcmp(argv[i],"--ccd-stride")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&ccd_stride)||!ccd_stride)return 2;}
        else if(!strcmp(argv[i],"--ccd-threshold-mm")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&ccd_threshold_mm)||!ccd_threshold_mm)return 2;}
        else if(!strcmp(argv[i],"--ccd-radius-mm")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&ccd_radius_mm)||!ccd_radius_mm)return 2;}
        else if(!strcmp(argv[i],"--linear-cast-stride")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&linear_stride)||!linear_stride)return 2;}
        else if(!strcmp(argv[i],"--linear-cast-threshold-permille")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&linear_threshold)||!linear_threshold)return 2;}
        else if(!strcmp(argv[i],"--linear-cast-penetration-permille")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&linear_penetration))return 2;linear_penetration_set=true;}
        else if(!strcmp(argv[i],"--linear-cast-burst"))linear_burst=true;
        else if(!strcmp(argv[i],"--sweep-probes")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&sweep_probes)||!sweep_probes)return 2;}
        else if(!strcmp(argv[i],"--volume-probes")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&volume_probes)||!volume_probes)return 2;}
        else if(!strcmp(argv[i],"--volume-broad-repeats")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&volume_broad_repeats)||!volume_broad_repeats)return 2;}
        else if(!strcmp(argv[i],"--jolt"))use_jolt=true;
        else if(!strcmp(argv[i],"--jobs-workers")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],UINT32_MAX,&job_workers)||!job_workers)return 2;}
        else if(!strcmp(argv[i],"--solver-pairs")&&i+1<argc){
            if(!ex::bounded_decimal(argv[++i],UINT32_MAX,&resources.max_body_pairs)||!resources.max_body_pairs)return 2;
        }
        else if(!strcmp(argv[i],"--solver-contacts")&&i+1<argc){
            if(!ex::bounded_decimal(argv[++i],UINT32_MAX,&resources.max_contact_constraints)||!resources.max_contact_constraints)return 2;
        }
        else if(!strcmp(argv[i],"--solver-scratch-kib")&&i+1<argc){
            uint32_t kib{};if(!ex::bounded_decimal(argv[++i],UINT32_MAX/1024,&kib)||!kib)return 2;
            resources.scratch_bytes=kib*1024;
        }
        else if(!strcmp(argv[i],"--contact-events"))track=true;
        else if(!strcmp(argv[i],"--profile-solver"))profile=true;
        else if(!strcmp(argv[i],"--single-batch"))single_batch=true;
        else if(!strcmp(argv[i],"--contact-release-mm")&&i+1<argc){if(!veingine::examples::bounded_decimal(argv[++i],1000,&release_mm))return 2;}
        else if(!strcmp(argv[i],"--joints")&&i+1<argc&&joints==p::ConstraintKind3D::invalid){
            const char *kind=argv[++i];
            if(!strcmp(kind,"point"))joints=p::ConstraintKind3D::point;
            else if(!strcmp(kind,"fixed"))joints=p::ConstraintKind3D::fixed;
            else return 2;
        }else return 2;
    }
    if((grid_first_body&&!grid_reference_bodies)||(grid_reference_bodies&&(!triangle_grid||bodies>grid_reference_bodies||grid_first_body>grid_reference_bodies-bodies))||
       (triangle_front_faces&&(!triangle_grid||!use_jolt))||
       (triangle_grid&&use_jolt&&!triangle_front_faces)||
       (compound_gap_mm&&!compound_children)||(release_mm&&!track)||mesh_shapes>bodies||(mesh_shapes&&triangle_grid)||(compound_children&&mesh_shapes)||(compound_mesh&&(!compound_children||triangle_grid)))return 2;
    const bool constrained=joints!=p::ConstraintKind3D::invalid;
    if((!linear_burst&&ticks<180)||(linear_burst&&ticks<2)||
       ((linear_stride||linear_threshold||linear_penetration_set||linear_burst)&&
        (!use_jolt||!linear_threshold||!linear_penetration_set||(!linear_stride&&!linear_burst)||ccd_stride||ccd_threshold_mm||ccd_radius_mm||constrained||mesh_shapes||compound_children||sensor_stride))||
       (linear_burst&&(triangle_grid||sweep_probes||volume_probes||volume_broad_repeats||track)))return 2;
    if(job_workers){
#if defined(VEINGINE_PHYSICS_HAS_JOLT)
        job_capacity=p::jolt_required_job_capacity(job_workers);
#endif
        if(!use_jolt||job_capacity!=job_workers){fprintf(stderr,"Shared jobs unsupported for selected backend or worker count\n");return 2;}
    }
    if(use_jolt){
#if !defined(VEINGINE_PHYSICS_HAS_JOLT)
        fprintf(stderr,"Jolt backend was not configured\n");return 2;
#endif
        if(!resources.max_body_pairs||!resources.max_contact_constraints||!resources.scratch_bytes||
           track||single_batch||ccd_stride||
           ((mesh_shapes||compound_mesh)&&mesh_margin_mm))return 2;
    }else if(resources.max_body_pairs||resources.max_contact_constraints||resources.scratch_bytes)return 2;

    if((single_batch&&!constrained)||(sensor_stride&&(constrained||mesh_shapes||compound_children||triangle_grid))||
        ((ccd_stride||ccd_threshold_mm||ccd_radius_mm)&&(!ccd_stride||!ccd_threshold_mm||!ccd_radius_mm||constrained||mesh_shapes||compound_children))||
        (sweep_probes&&(sweep_probes>bodies||constrained||mesh_shapes||compound_children))||
        ((volume_probes||volume_broad_repeats)&&(volume_probes>bodies||constrained||mesh_shapes||compound_children||sensor_stride)))return 2;
    const uint32_t sensors=sensor_stride?(bodies+sensor_stride-1)/sensor_stride:0;
    const uint32_t ccd_bodies=ccd_stride?(bodies+ccd_stride-1)/ccd_stride:linear_stride?(bodies+linear_stride-1)/linear_stride:0;
    const p::LinearCastConfig3D authored_linear{float(linear_threshold)*.001f,float(linear_penetration)*.001f};
    const p::Ccd3D authored_ccd{float(ccd_threshold_mm)*.001f,float(ccd_radius_mm)*.001f};
    const uint32_t entity_capacity=bodies+1+sensors+(constrained?bodies:0)+bodies*compound_children;
    constexpr float ball_radius=.4f;
    const float spawn_height=linear_burst?burst_height:4.f,floor_half=linear_burst?burst_floor_half:.5f;
    const float floor_height=triangle_grid?0.f:-floor_half;
    const float expected_y=constrained?spawn_height:ball_radius;
    Demo d{};d.track_contacts=track;d.step_ns=16666667;d.sample_capacity=ticks;
    d.samples=static_cast<uint64_t *>(calloc(ticks,sizeof(uint64_t)));
    if(profile){d.solver_samples=static_cast<uint64_t *>(calloc(ticks,sizeof(uint64_t)));d.adapter_samples=static_cast<uint64_t *>(calloc(ticks,sizeof(uint64_t)));}
    d.sensor_count=sensors;d.sensor_capacity=entity_capacity;d.sweep_count=sweep_probes;
    const uint32_t local_probes=sweep_probes>volume_probes?sweep_probes:volume_probes;
    const uint32_t target_count=volume_broad_repeats?bodies:local_probes;
    const uint32_t sample_count=local_probes>volume_broad_repeats?local_probes:volume_broad_repeats;
    if(target_count){
        d.probe_targets=static_cast<e::EcsEntity *>(calloc(target_count,sizeof(e::EcsEntity)));
        d.probe_samples=static_cast<uint64_t *>(calloc(sample_count,sizeof(uint64_t)));
    }
    if(sensors)d.sensor_expected=static_cast<SensorExpected *>(calloc(entity_capacity,sizeof(SensorExpected)));
    d.ecs=e::ecs_create({entity_capacity,s::scene_component_count+p::physics_component_count,32});d.hierarchy=s::hierarchy_create(entity_capacity);
    if(triangle_grid){d.grid_origin_count=entity_capacity;d.grid_origins=static_cast<s::Vec3 *>(calloc(entity_capacity,sizeof(s::Vec3)));}
    s::SceneComponents scene{};p::PhysicsComponents ids{};e::EcsEntity first{},floor{};bool ok=false;
    const char *failure="allocate demo resources and register components";
    do{
        if(!d.samples||(target_count&&(!d.probe_targets||!d.probe_samples))||(sensors&&!d.sensor_expected)||(triangle_grid&&!d.grid_origins)||(profile&&(!d.solver_samples||!d.adapter_samples))||!d.ecs||!d.hierarchy||s::scene_register(d.ecs,&scene)!=e::ECS_OK||
           p::physics_register(d.ecs,scene,&ids)!=e::ECS_OK||
           e::ecs_reserve(d.ecs,{&ids.body,1},bodies+1+sensors)!=e::ECS_OK)break;
        const uint32_t side=uint32_t(ceil(sqrt(double(grid_reference_bodies?grid_reference_bodies:bodies))));const float child_spacing=compound_mesh?1.5f:.9f;const float compound_gap=compound_gap_mm?float(compound_gap_mm)*.001f:compound_mesh?3.5f:1.5f;const float spacing=compound_children?float(compound_children)*child_spacing+compound_gap:mesh_shapes?3.f:1.5f;const float extent=(mesh_shapes||compound_children)?float(side)*spacing*.5f+2:float(side)+2;
        failure="load actual CPU mesh assets";
        if(mesh_shapes&&!ex::diamond_meshes(&d.meshes,mesh_shapes))break;
        if(compound_mesh&&!ex::diamond_meshes(&d.meshes,1))break;
        if(triangle_grid&&!ex::grid_mesh(&d.meshes,triangle_grid,extent))break;
        failure="create bounded physics world";
        p::PhysicsConfig cfg{bodies+1+sensors,d.step_ns,{0,-9.81f,0},10,{4*extent+10,.01f,extent+1,.01f,100,100,100,20,4,0,0,20,0},track?bodies:0,float(release_mm)*.001f,constrained?bodies:0,constrained?2*extent+spawn_height-floor_height:0,
            single_batch?p::SolverPartition3D::single_batch_with_constraints:p::SolverPartition3D::backend_default};
        cfg.max_overlap_pairs=sensors;cfg.max_query_hits=volume_broad_repeats?bodies:volume_probes?1:0;
        if(mesh_shapes)cfg.mesh_colliders={d.meshes.server,d.meshes.type,mesh_shapes,8};
        if(compound_mesh)cfg.mesh_colliders={d.meshes.server,d.meshes.type,1,8};
        if(compound_children)cfg.compounds={bodies,bodies*compound_children,compound_children};
        if(triangle_grid){
            cfg.mesh_colliders={d.meshes.server,d.meshes.type,1,(triangle_grid+1)*(triangle_grid+1),triangle_grid*triangle_grid*2};
            if(triangle_front_faces)cfg.mesh_colliders.triangle_surface=p::TriangleSurface3D::front_faces;
            else {cfg.mesh_colliders.triangle_edge_distance=.05f;cfg.mesh_colliders.triangle_weld_distance=.0001f;}
        }
        auto backend=p::bullet_backend();
#if defined(VEINGINE_PHYSICS_HAS_JOLT)
        if(use_jolt)backend=p::jolt_backend();
#endif
        if(profile){
            profiled_step=backend.step;backend.step=measured_step;
            if(backend.prepare_mesh){profiled_prepare_mesh=backend.prepare_mesh;backend.prepare_mesh=measured_prepare_mesh;}
            if(backend.prepare_compound){profiled_prepare_compound=backend.prepare_compound;backend.prepare_compound=measured_prepare_compound;}
        }
        cfg.solver_resources=resources;cfg.linear_cast=authored_linear;
        if(job_workers){
            failure="open shared job pool";
            if(j::job_pool_open(&d.jobs,{job_workers,job_capacity,1,1,0,job_capacity}).status!=j::job_ok)break;
            cfg.job_pool=&d.jobs;failure="create bounded physics world";
        }
        d.physics=p::physics_create(d.ecs,scene,ids,cfg,backend);if(!d.physics)break;
        failure="spawn static floor";
        const p::RigidBody3D ground{p::Motion3D::static_body,0,.7f,0,0,0,1,1};
        const p::Collider3D floor_shape=triangle_grid?p::Collider3D{p::Shape3D::triangle_mesh,{},0}:p::Collider3D{p::Shape3D::box,{extent,floor_half,extent},.01f};
        if(!spawn(d,scene,ids,ground,floor_shape,{0,floor_height,0},&floor))break;
        if(triangle_grid){
            p::MeshColliderSource3D source{};memcpy(source.path,ex::grid_key,sizeof(ex::grid_key));source.handle=d.meshes.handles[0];
            if(e::ecs_add(d.ecs,floor,ids.mesh_source,&source)!=e::ECS_OK)break;
        }
        d.floor=floor;
        const p::RigidBody3D ball{p::Motion3D::dynamic_body,2,.7f,0,.02f,.02f,1,1};
        failure="spawn dynamic bodies";
        uint32_t spawned=0;
        for(;spawned<bodies;++spawned){
            e::EcsEntity entity{};const uint32_t index=spawned+grid_first_body;
            const float x=float(index%side)*spacing-float(side)*spacing*.5f,z=float(index/side)*spacing-float(side)*spacing*.5f;
            const p::Collider3D shape=compound_children?p::Collider3D{p::Shape3D::compound,{},0}:mesh_shapes?p::Collider3D{p::Shape3D::convex_mesh,{},float(mesh_margin_mm)*.001f}:p::Collider3D{p::Shape3D::sphere,{ball_radius,0,0},0};
            if(!spawn(d,scene,ids,ball,shape,{x,spawn_height,z},&entity))break;
            if(ccd_stride&&spawned%ccd_stride==0&&e::ecs_add(d.ecs,entity,ids.ccd,&authored_ccd)!=e::ECS_OK)break;
            if(linear_stride&&spawned%linear_stride==0&&e::ecs_add(d.ecs,entity,ids.ccd_linear_cast,nullptr)!=e::ECS_OK)break;
            if(spawned<target_count)d.probe_targets[spawned]=entity;
            if(d.grid_origins){if(entity.index>=d.grid_origin_count)break;d.grid_origins[entity.index]={x,spawn_height,z};}
            if(mesh_shapes){
                p::MeshColliderSource3D source{};memcpy(source.path,ex::diamond_key,sizeof(ex::diamond_key));source.variant=spawned%mesh_shapes;source.handle=d.meshes.handles[source.variant];
                if(e::ecs_add(d.ecs,entity,ids.mesh_source,&source)!=e::ECS_OK)break;
            }
            if(compound_children){
                bool ok_children=true;
                for(uint32_t j=0;j<compound_children;++j){
                    e::EcsEntity child{};const p::Collider3D collider=compound_mesh?p::Collider3D{p::Shape3D::convex_mesh,{},float(mesh_margin_mm)*.001f}:
                        p::Collider3D{p::Shape3D::box,{ball_radius,ball_radius,ball_radius},.01f};
                    s::Transform local{};local.translation.x=(float(j)-float(compound_children-1)*.5f)*child_spacing;
                    const s::Parent parent{entity};
                    if(e::ecs_spawn(d.ecs,{&ids.compound_child,1},&child)!=e::ECS_OK||
                       e::ecs_set(d.ecs,child,ids.collider,&collider)!=e::ECS_OK||e::ecs_set(d.ecs,child,scene.local,&local)!=e::ECS_OK||
                       e::ecs_set(d.ecs,child,scene.parent,&parent)!=e::ECS_OK){ok_children=false;break;}
                    if(compound_mesh){
                        p::MeshColliderSource3D source{};memcpy(source.path,ex::diamond_key,sizeof(ex::diamond_key));source.handle=d.meshes.handles[0];
                        if(e::ecs_add(d.ecs,child,ids.mesh_source,&source)!=e::ECS_OK){ok_children=false;break;}
                    }
                }
                if(!ok_children)break;
            }
            if(sensor_stride&&spawned%sensor_stride==0){
                e::EcsEntity zone{};const p::Collider3D volume{p::Shape3D::sphere,{ball_radius*.5f,0,0},0};
                if(!spawn(d,scene,ids,ground,volume,{x,ball_radius,z},&zone)||zone.index>=d.sensor_capacity||
                    e::ecs_add(d.ecs,zone,ids.sensor,nullptr)!=e::ECS_OK)break;
                d.sensor_expected[zone.index].mover=entity;
            }
            if(!spawned)first=entity;
            if(constrained){
                // Explicit frame on the single static support, no extra body
                // or transform for a joint. Every ball starts at its anchor.
                e::EcsEntity joint{};const p::ConstraintBodies3D endpoints{floor,entity};
                p::Constraint3D parameters{};parameters.kind=joints;parameters.collide_connected=true;
                parameters.anchor_a={x,spawn_height-floor_height,z};
                if(e::ecs_spawn(d.ecs,{&ids.constraint,1},&joint)!=e::ECS_OK||
                   e::ecs_set(d.ecs,joint,ids.constraint,&parameters)!=e::ECS_OK||
                   e::ecs_set(d.ecs,joint,ids.constraint_bodies,&endpoints)!=e::ECS_OK)break;
            }
        }
        if(spawned!=bodies)break;
        failure="queue one-shot real impulse";
        const p::Load3D impulse{{},{},{0,-2,0},{}};
        if(e::ecs_add(d.ecs,first,ids.load,&impulse)!=e::ECS_OK)break;
        failure="create fixed scheduler";
        sch::Access access[]{{ids.body,sch::AccessMode::Read},{ids.collider,sch::AccessMode::Read},
            {ids.velocity,sch::AccessMode::Write},{scene.local,sch::AccessMode::Write},{scene.parent,sch::AccessMode::Read},{ids.load,sch::AccessMode::Write},
            {ids.constraint,sch::AccessMode::Read},{ids.constraint_bodies,sch::AccessMode::Read},{ids.mesh_source,sch::AccessMode::Read},{ids.compound_child,sch::AccessMode::Read},{ids.compound_child2d,sch::AccessMode::Read},{ids.body2d,sch::AccessMode::Read},{ids.sensor,sch::AccessMode::Read},{ids.ccd,sch::AccessMode::Read},{ids.ccd_linear_cast,sch::AccessMode::Read},{ids.constraint2d,sch::AccessMode::Read}};
        constexpr uint32_t access_count=sizeof(access)/sizeof(*access);
        d.schedule=sch::schedule_create(d.ecs,nullptr,{1,access_count,0});if(!d.schedule)break;
        for(uint32_t i=1;i<access_count;++i){const auto a=access[i];uint32_t j=i;while(j&&access[j-1].component>a.component){access[j]=access[j-1];--j;}access[j]=a;}
        sch::SystemId system{};
        // A shared backend is exclusive owner-thread work, never a parallel entity callback.
        if(sch::schedule_add(d.schedule,{sch::Phase::Fixed,fixed,&d,access,access_count,false,bodies},&system)!=sch::SCHEDULE_OK||
           sch::schedule_compile(d.schedule)!=sch::SCHEDULE_OK)break;
        failure="execute fixed loop and publish scene hierarchy";
        loop::LoopState state{};const auto callbacks=sch::schedule_callbacks(d.schedule);
        if(loop::loop_init(&state,{d.step_ns,d.step_ns,1,0},0)!=loop::LOOP_OK)break;
        uint32_t verified=0;
        for(uint32_t i=1;i<=ticks;++i){
            if(linear_burst&&!reset_cast_burst(d,scene,ids,bodies))break;
            if(loop::loop_frame(&state,uint64_t(i)*d.step_ns,callbacks)!=loop::LOOP_OK)break;
            if(linear_burst){if(!verify_cast_burst(d,scene,ids,bodies,ccd_bodies,ball_radius))break;++verified;}
        }
        if(linear_burst&&verified!=ticks){failure="actual active CCD burst geometry";break;}
        if(state.stats.ticks!=ticks||state.stats.dropped_ns||d.samples_count!=ticks||
           s::hierarchy_update(d.hierarchy,d.ecs,scene)!=s::HIERARCHY_OK)break;
        failure="one-shot load not consumed by schedule";
        const auto *load=static_cast<const p::Load3D *>(e::ecs_get_const(d.ecs,first,ids.load));
        if(!load||load->impulse.y!=0)break;
        failure="first body did not reach expected committed height";
        const auto *actual=static_cast<const s::GlobalTransform *>(e::ecs_get_const(d.ecs,first,scene.global));
        if(!actual||(!linear_burst&&((!mesh_shapes&&!compound_mesh)||constrained)&&fabsf(actual->matrix.values[13]-expected_y)>.05f)){if(actual)fprintf(stderr,"first_y=%.6f expected=%.6f\n",double(actual->matrix.values[13]),double(expected_y));break;}
        failure="not every actual dynamic body settled";
        if(!linear_burst&&!all_settled(d,scene,ids,bodies,expected_y,mesh_shapes&&!constrained,compound_mesh&&!constrained))break;
        failure="actual compound child support";
        if(compound_mesh&&!constrained&&!compound_supports(d,scene,ids,bodies,compound_children))break;
        float max_anchor_error=0;
        failure="actual joint anchor error";
        if(constrained&&!all_joints_held(d,scene,ids,bodies,&max_anchor_error))break;
        failure="missing actual floor contacts";
        Contacts contacts{floor};
        // Exact penetrating/touching contacts exclude positive-separation
        // manifold points. Every body's real position/velocity is independently verified.
        const bool contacts_supported=bool(backend.capabilities&p::physics_contacts);
        if(contacts_supported&&(p::physics_visit_contacts(d.physics,count_contact,&contacts).status!=p::PhysicsStatus::ok||(constrained?contacts.count!=0:contacts.count==0))){
            fprintf(stderr,"Contacts: %u / %u; first y %.6f\n",contacts.count,bodies,double(actual->matrix.values[13]));break;
        }
        // Steady readout excludes initial creation/cold startup, not solver work.
        const uint32_t warmup=linear_burst?(ticks>5?5:ticks-1):20;
        const uint32_t count=ticks-warmup;auto *samples=d.samples+warmup;qsort(samples,count,sizeof(uint64_t),veingine::examples::compare_samples<uint64_t>);
        const auto stats=p::physics_stats(d.physics);
        failure="real contact lifecycle does not match fixed scheduler";
        if(track&&(stats.contact_step!=ticks||d.begins-d.ends!=stats.contact_pairs||
            (constrained?(d.begins||d.persists||d.ends):(d.begins<bodies||!d.persists))))break;
        failure="native sensor pair geometry and history";
        if(sensors){
            ActualOverlaps actual_overlaps{&d};
            if(p::physics_visit_overlaps(d.physics,verify_overlap,&actual_overlaps).status!=p::PhysicsStatus::ok||
                !actual_overlaps.valid||actual_overlaps.count!=sensors||stats.sensors!=sensors||stats.overlap_pairs!=sensors||
                stats.overlap_step!=ticks||d.overlap_begins!=d.overlap_ends+sensors||!d.overlap_persists||
                (track&&release_mm&&stats.contact_pairs!=bodies)){fprintf(stderr,"Sensor validation: true=%u expected=%u valid=%d history=%u contact_pairs=%u begin=%llu persist=%llu end=%llu\n",actual_overlaps.count,sensors,int(actual_overlaps.valid),stats.overlap_pairs,stats.contact_pairs,static_cast<unsigned long long>(d.overlap_begins),static_cast<unsigned long long>(d.overlap_persists),static_cast<unsigned long long>(d.overlap_ends));break;}
            for(uint32_t i=0;i<d.sensor_capacity;++i)if(d.sensor_expected[i].mover.generation&&!d.sensor_expected[i].seen){actual_overlaps.valid=false;break;}
            if(!actual_overlaps.valid)break;
            printf("Sensor events: zones=%u verified_overlaps=%u begin=%llu persist=%llu end=%llu ECS_allocated_bytes=%zu\n",
                sensors,actual_overlaps.count,static_cast<unsigned long long>(d.overlap_begins),static_cast<unsigned long long>(d.overlap_persists),
                static_cast<unsigned long long>(d.overlap_ends),e::ecs_stats(d.ecs).allocated_bytes);
        }
        failure="native CCD configuration count";
        if(stats.ccd_bodies!=ccd_bodies)break;
        if(ccd_stride)printf("CCD: bodies=%u threshold_m=%.3f swept_radius_m=%.3f ECS_allocated_bytes=%zu\n",
            stats.ccd_bodies,double(authored_ccd.motion_threshold),double(authored_ccd.swept_radius),e::ecs_stats(d.ecs).allocated_bytes);
        if(linear_stride||linear_burst)printf("Linear cast: bodies=%u threshold_fraction=%.3f penetration_fraction=%.3f ECS_allocated_bytes=%zu\n",
            stats.ccd_bodies,double(authored_linear.threshold_fraction),double(authored_linear.max_penetration_fraction),e::ecs_stats(d.ecs).allocated_bytes);
        if(linear_burst)printf("Active cast burst: actual stopped=%llu actual discrete crossings=%llu warmup_ticks=%u cold_tick_us=%.2f\n",
            (unsigned long long)ccd_bodies*ticks,(unsigned long long)(bodies-ccd_bodies)*ticks,warmup,double(d.samples[0])/1000);
        failure="real native final-pose sweep probes";
        if(!verify_sweeps(d,scene,ball_radius))break;
        failure="real native final-pose volume probes";
        if(!ex::verify_volume_probes(d.physics,d.ecs,scene,d.probe_targets,volume_probes,volume_broad_repeats,bodies,ball_radius,extent,d.probe_samples))break;
        failure="actual joint count mismatch";
        if(constrained&&(stats.constraints!=bodies||stats.orphaned_constraints))break;
        if(mesh_shapes){
            failure="actual shared mesh cache count mismatch";
            if(stats.convex_shapes!=mesh_shapes||(profiled_prepare_mesh&&measured_mesh_prepares!=mesh_shapes))break;
            if(profiled_prepare_mesh)printf("Profile: native_mesh_prepares=%u total_prepare_us=%.2f\n",measured_mesh_prepares,double(measured_mesh_prepare_ns)/1000);
            printf("Mesh cold first fixed tick: %.2fus\n",double(d.samples[0])/1000);
            const auto assets=a::asset_stats(d.meshes.server);printf("Convex mesh: distinct_shapes=%u resident_source_bytes=%zu ECS_allocated_bytes=%zu\n",
                stats.convex_shapes,assets.payload_bytes,e::ecs_stats(d.ecs).allocated_bytes);
        }
        if(triangle_grid){
            failure="actual triangle grid geometry and cache count";
            if(d.max_grid_drift>.001f){fprintf(stderr,"unphysical lateral drift %.6f m on planar grid: entity=%u origin=(%.6f,%.6f) final=(%.6f,%.6f)\n",double(d.max_grid_drift),d.worst_grid_body.index,double(d.worst_grid_origin.x),double(d.worst_grid_origin.z),double(d.worst_grid_position.x),double(d.worst_grid_position.z));break;}
            p::PhysicsHit3D hit{},miss{};
            if(stats.mesh_shapes!=1||stats.triangle_shapes!=1||stats.convex_shapes||(profiled_prepare_mesh&&measured_mesh_prepares!=1)||
               p::physics_raycast(d.physics,{{extent-.25f,3,extent-.25f},{extent-.25f,-1,extent-.25f},1,1},&hit).status!=p::PhysicsStatus::ok||
               !hit.hit||hit.entity!=floor||fabsf(hit.position.y)>.001f||
               p::physics_raycast(d.physics,{{extent+1,3,extent+1},{extent+1,-1,extent+1},1,1},&miss).status!=p::PhysicsStatus::ok||miss.hit)break;
            if(profiled_prepare_mesh)printf("Profile: native_mesh_prepares=%u total_prepare_us=%.2f\n",measured_mesh_prepares,double(measured_mesh_prepare_ns)/1000);
            printf("Triangle cold first fixed tick: %.2fus\n",double(d.samples[0])/1000);
            const auto assets=a::asset_stats(d.meshes.server);
            if(grid_reference_bodies)printf("Grid subset: reference_bodies=%u first=%u count=%u extent=%.3f m\n",grid_reference_bodies,grid_first_body,bodies,double(extent));
            printf("Triangle mesh: triangles=%u source_vertices=%u shapes=%u resident_source_bytes=%zu ECS_allocated_bytes=%zu max_horizontal_drift_m=%.6f\n",
                triangle_grid*triangle_grid*2,(triangle_grid+1)*(triangle_grid+1),stats.triangle_shapes,assets.payload_bytes,e::ecs_stats(d.ecs).allocated_bytes,double(d.max_grid_drift));
        }
        if(compound_children){
            failure="actual compound root/child and shared asset counts";
            if(stats.compounds!=bodies||stats.compound_children!=bodies*compound_children||stats.orphaned_compound_children||
               stats.mesh_shapes!=(compound_mesh?1u:(triangle_grid?1u:0u))||
               (profiled_prepare_compound&&measured_compound_prepares!=bodies)||
               (compound_mesh&&profiled_prepare_mesh&&measured_mesh_prepares!=1))break;
            if(profiled_prepare_compound)printf("Profile: native_compound_prepares=%u total_prepare_us=%.2f\n",measured_compound_prepares,double(measured_compound_prepare_ns)/1000);
            if(compound_mesh&&profiled_prepare_mesh)printf("Profile: native_mesh_prepares=%u total_prepare_us=%.2f\n",measured_mesh_prepares,double(measured_mesh_prepare_ns)/1000);
            printf("Compound cold first fixed tick: %.2fus\n",double(d.samples[0])/1000);
            printf("Compound shapes: roots=%u children=%u mesh_shapes=%u ECS_allocated_bytes=%zu\n",
                stats.compounds,stats.compound_children,stats.mesh_shapes,e::ecs_stats(d.ecs).allocated_bytes);
        }
        if(constrained)printf("Joint cold first fixed tick: %.2fus\n",double(d.samples[0])/1000);
        if(constrained)printf("Joints: kind=%s count=%u max_anchor_error=%.6fm partition=%s\n",
            joints==p::ConstraintKind3D::point?"point":"fixed",stats.constraints,double(max_anchor_error),single_batch?"single-batch":"backend-default");
        if(track)printf("Contact events: begin=%llu persist=%llu end=%llu active=%u step=%llu\n",
            static_cast<unsigned long long>(d.begins),static_cast<unsigned long long>(d.persists),static_cast<unsigned long long>(d.ends),
            stats.contact_pairs,static_cast<unsigned long long>(stats.contact_step));
        printf("Physics demo: backend=%s bodies=%u ticks=%u ",
            use_jolt?"Jolt":"Bullet",stats.bodies,ticks);
        if(contacts_supported)printf("floor_contacts=%u ",contacts.count);
        else printf("floor_contacts=unavailable ");
        printf("first_y=%.5f core_bytes=%zu fixed_step_p50_us=%.2f p95_us=%.2f\n",
            double(actual->matrix.values[13]),stats.core_allocated_bytes,
            double(samples[veingine::examples::percentile_index(count,50)])/1000,
            double(samples[veingine::examples::percentile_index(count,95)])/1000);
        if(job_workers)printf("Shared jobs: additional_workers=%u participants=%u task_and_range_capacity=%u\n",job_workers,job_workers+1,job_capacity);
        if(profile){
            auto *solver=d.solver_samples+warmup,*adapter=d.adapter_samples+warmup;
            qsort(solver,count,sizeof(uint64_t),veingine::examples::compare_samples<uint64_t>);
            qsort(adapter,count,sizeof(uint64_t),veingine::examples::compare_samples<uint64_t>);
            printf("Profile: actual_backend_step_p50_us=%.2f adapter_and_consumer_p50_us=%.2f\n",
                double(solver[veingine::examples::percentile_index(count,50)])/1000,
                double(adapter[veingine::examples::percentile_index(count,50)])/1000);
        }
        ok=true;
    }while(false);
    if(!ok)fprintf(stderr,"Physics demo failed: %s\n",failure);
    cleanup(d);return ok?0:1;
}
