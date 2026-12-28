#include "veingine/particles/system.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/algorithm/mix64.hpp"
#include <float.h>
#include <math.h>
#include <stdlib.h>

namespace veingine::particles {
namespace e=ecs;
namespace {
struct Plan {
    e::EcsEntity entity;
    uint64_t phase,due,sequence;
    uint32_t spawn;
};
constexpr double ns_per_second=1000000000.0;
bool finite(scene::Vec3 p){return isfinite(p.x)&&isfinite(p.y)&&isfinite(p.z);}
bool float_value(double value,float *out){
    if(!isfinite(value)||value>FLT_MAX||value<-FLT_MAX)return false;
    *out=float(value);return true;
}
bool advance_axis(float p,float v,float a,double dt,float *position,float *velocity){
    return float_value(double(p)+double(v)*dt+0.5*double(a)*dt*dt,position)&&
           float_value(double(v)+double(a)*dt,velocity);
}
bool advance(Motion *motion,Visual *visual,double dt){
    if(!finite(motion->position)||!finite(motion->velocity)||!finite(motion->acceleration)||!visual_valid(*visual))return false;
    Motion m=*motion;Visual v=*visual;
    if(!advance_axis(m.position.x,m.velocity.x,m.acceleration.x,dt,&m.position.x,&m.velocity.x)||
       !advance_axis(m.position.y,m.velocity.y,m.acceleration.y,dt,&m.position.y,&m.velocity.y)||
       !advance_axis(m.position.z,m.velocity.z,m.acceleration.z,dt,&m.position.z,&m.velocity.z)||
       !float_value(double(v.width)+double(v.growth)*dt,&v.width)||
       !float_value(double(v.height)+double(v.growth)*dt,&v.height)||
       !float_value(double(v.rotation)+double(v.spin)*dt,&v.rotation)||v.width<=0||v.height<=0)return false;
    *motion=m;*visual=v;return true;
}
void sorted(e::EcsComponent *ids,uint32_t count){
    algorithm::heap_sort(ids,count,[](auto x,auto y){return x<y;});
}
template<class T>const T *read(const e::EcsBatch &batch,e::EcsComponent id){
    size_t stride{};const auto *p=e::ecs_batch_column_const(&batch,id,&stride);
    return stride==sizeof(T)?static_cast<const T*>(p):nullptr;
}
template<class T>T *write(const e::EcsBatch &batch,e::EcsComponent id){
    size_t stride{};auto *p=e::ecs_batch_column(&batch,id,&stride);
    return stride==sizeof(T)?static_cast<T*>(p):nullptr;
}
void add_saturated(uint64_t &a,uint64_t b){a=b>UINT64_MAX-a?UINT64_MAX:a+b;}
void schedule(Plan &p,uint64_t step,uint64_t interval,const EmitterState &state){
    // Avoid overflowing phase+step even for an extreme authored interval.
    const uint64_t phase=state.phase_ns%interval,remain=step%interval;
    const bool carry=remain>=interval-phase;
    p.phase=carry?remain-(interval-phase):phase+remain;
    p.due=step/interval+uint64_t(carry);p.sequence=state.sequence;
}
float sample(float lo,float hi,uint64_t seed,uint64_t sequence,uint64_t axis){
    // Stateless unsigned stream; exact 24-bit unit interval.
    const auto bits=algorithm::splitmix64_finalize(seed+sequence*3+axis)>>40;
    const double t=double(bits)/16777216.0;
    return float(double(lo)+(double(hi)-lo)*t);
}
}
struct System {
    e::EcsWorld *world;
    scene::SceneComponents scene_ids;
    Components ids;
    Config config;
    Stats stats;
    Plan *plans;
    e::EcsEntity *handles;
    e::EcsComponent particle_types[3],emitter_types[3];
};
System *create(e::EcsWorld *world,const scene::SceneComponents &scene_ids,const Components &ids,Config cfg){
    if(!world||!scene::scene_components_valid(world,scene_ids)||!components_valid(world,ids)||
       !cfg.max_emitters||!cfg.max_particles||!cfg.fixed_step_ns||
       cfg.max_emitters>e::ecs_config(world).max_entities||cfg.max_particles>e::ecs_config(world).max_entities||
       size_t(cfg.max_emitters)>SIZE_MAX/sizeof(Plan)||size_t(cfg.max_particles)>SIZE_MAX/sizeof(e::EcsEntity))return nullptr;
    const size_t pb=size_t(cfg.max_emitters)*sizeof(Plan),hb=size_t(cfg.max_particles)*sizeof(e::EcsEntity);
    if(pb>SIZE_MAX-sizeof(System)||hb>SIZE_MAX-sizeof(System)-pb)return nullptr;
    auto *s=static_cast<System*>(calloc(1,sizeof(System)));if(!s)return nullptr;
    s->plans=static_cast<Plan*>(malloc(pb));s->handles=static_cast<e::EcsEntity*>(malloc(hb));
    if(!s->plans||!s->handles){destroy(s);return nullptr;}
    s->world=world;s->ids=ids;s->scene_ids=scene_ids;s->config=cfg;
    s->particle_types[0]=ids.motion;s->particle_types[1]=ids.lifetime;s->particle_types[2]=ids.visual;
    s->emitter_types[0]=ids.emitter;s->emitter_types[1]=ids.state;s->emitter_types[2]=scene_ids.global;
    sorted(s->particle_types,3);sorted(s->emitter_types,3);
    if(e::ecs_reserve(world,{s->particle_types,3},cfg.max_particles)!=e::ECS_OK){destroy(s);return nullptr;}
    s->stats.scratch_bytes=sizeof(System)+pb+hb;
    return s;
}
void destroy(System *s){if(!s)return;free(s->handles);free(s->plans);free(s);}
Stats stats(const System *s){return s?s->stats:Stats{};}
e::EcsStatus tick(System *s){
    if(!s)return e::ECS_INVALID;
    auto *w=s->world;const auto &ids=s->ids;const auto cfg=s->config;
    const e::EcsTypes particle_types{s->particle_types,3},emitter_types{s->emitter_types,3};
    // Existing exact table was reserved at create. This also admits the
    // owner structural phase before any writable particle column is used.
    auto status=e::ecs_reserve(w,particle_types,cfg.max_particles);if(status!=e::ECS_OK)return status;
    e::EcsQuery q{};e::EcsBatch batch{};
    status=e::ecs_query_begin(w,particle_types,{},&q);if(status!=e::ECS_OK)return status;
    uint32_t live=0;
    while((status=e::ecs_query_next(&q,&batch))==e::ECS_OK){
        if(batch.count>cfg.max_particles-live)return e::ECS_LIMIT;
        live+=batch.count;
    }
    if(status!=e::ECS_END)return status;
    status=e::ecs_query_begin(w,emitter_types,{},&q);if(status!=e::ECS_OK)return status;
    uint32_t plans=0,emitters=0;
    while((status=e::ecs_query_next(&q,&batch))==e::ECS_OK){
        if(batch.count>cfg.max_emitters-emitters)return e::ECS_LIMIT;
        emitters+=batch.count;
        const auto *emit=read<Emitter>(batch,ids.emitter);
        const auto *state=read<EmitterState>(batch,ids.state);
        const auto *global=read<scene::GlobalTransform>(batch,s->scene_ids.global);
        if(!emit||!state||!global)return e::ECS_INVALID;
        for(uint32_t i=0;i<batch.count;++i){
            if(!emit[i].enabled)continue;
            if(!emitter_valid(emit[i])||!scene::matrix_affine(global[i].matrix))return e::ECS_INVALID;
            auto &p=s->plans[plans++];p={batch.entities[i],0,0,0,0};
            schedule(p,cfg.fixed_step_ns,emit[i].interval_ns,state[i]);
        }
    }
    if(status!=e::ECS_END)return status;
    // Deterministic admission when several emitters compete for capacity.
    algorithm::heap_sort(s->plans,plans,[](const Plan &a,const Plan &b){return a.entity.index<b.entity.index;});
    Stats next{};next.scratch_bytes=s->stats.scratch_bytes;
    const double dt=double(cfg.fixed_step_ns)/ns_per_second;
    uint32_t retired=0;
    status=e::ecs_query_begin(w,particle_types,{},&q);if(status!=e::ECS_OK)return status;
    while((status=e::ecs_query_next(&q,&batch))==e::ECS_OK){
        auto *motion=write<Motion>(batch,ids.motion);
        auto *visual=write<Visual>(batch,ids.visual);
        auto *life=write<Lifetime>(batch,ids.lifetime);
        if(!motion||!visual||!life)return e::ECS_INVALID;
        for(uint32_t i=0;i<batch.count;++i){
            if(!life[i].total_ns||life[i].remaining_ns>life[i].total_ns){
                s->handles[retired++]=batch.entities[i];++next.invalid;continue;
            }
            if(life[i].remaining_ns<=cfg.fixed_step_ns){
                s->handles[retired++]=batch.entities[i];++next.expired;continue;
            }
            if(!advance(motion+i,visual+i,dt)){
                s->handles[retired++]=batch.entities[i];++next.invalid;continue;
            }
            life[i].remaining_ns-=cfg.fixed_step_ns;
        }
    }
    if(status!=e::ECS_END)return status;
    for(uint32_t i=0;i<retired;++i){status=e::ecs_despawn(w,s->handles[i]);if(status!=e::ECS_OK)return status;}
    live-=retired;
    uint32_t available=cfg.max_particles-live;
    const auto native=e::ecs_available_entities(w);if(available>native)available=native;
    for(uint32_t i=0;i<plans;++i){
        auto &p=s->plans[i];p.spawn=0;
        if(!e::ecs_alive(w,p.entity))continue;
        p.spawn=p.due<available?uint32_t(p.due):available;available-=p.spawn;
        next.spawned+=p.spawn;add_saturated(next.dropped,p.due-p.spawn);
    }
    if(next.spawned){
        status=e::ecs_spawn_many(w,particle_types,next.spawned,s->handles);
        if(status!=e::ECS_OK)return status;
    }
    uint32_t at=0;
    for(uint32_t i=0;i<plans;++i){
        const auto &p=s->plans[i];if(!e::ecs_alive(w,p.entity))continue;
        auto *state=static_cast<EmitterState*>(e::ecs_get(w,p.entity,ids.state));
        const auto *emit=static_cast<const Emitter*>(e::ecs_get_const(w,p.entity,ids.emitter));
        const auto *global=static_cast<const scene::GlobalTransform*>(e::ecs_get_const(w,p.entity,s->scene_ids.global));
        if(!state||!emit||!global)return e::ECS_INVALID;
        state->phase_ns=p.phase;state->sequence=p.sequence+p.due;
        const auto &m=global->matrix.values;
        for(uint32_t j=0;j<p.spawn;++j){
            const auto entity=s->handles[at++];
            auto *motion=static_cast<Motion*>(e::ecs_get(w,entity,ids.motion));
            auto *life=static_cast<Lifetime*>(e::ecs_get(w,entity,ids.lifetime));
            auto *visual=static_cast<Visual*>(e::ecs_get(w,entity,ids.visual));
            if(!motion||!life||!visual)return e::ECS_INVALID;
            const auto seq=p.sequence+j;
            *motion={{m[12],m[13],m[14]},
                {sample(emit->velocity_min.x,emit->velocity_max.x,emit->seed,seq,0),
                 sample(emit->velocity_min.y,emit->velocity_max.y,emit->seed,seq,1),
                 sample(emit->velocity_min.z,emit->velocity_max.z,emit->seed,seq,2)},emit->acceleration};
            *life={emit->lifetime_ns,emit->lifetime_ns};
            *visual=emit->visual;
        }
    }
    next.live=live+next.spawned;s->stats=next;return e::ECS_OK;
}
} // namespace veingine::particles
