#include "simulation/economy/construction_checkpoint.hpp"
#include "simulation/economy/construction_detail.hpp"
#include "simulation/actors/route_checkpoint_monitor.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/query.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using namespace construction_detail;
using schema::Property;using schema::PropertyType;
enum RouteLink : uint32_t { route_none,route_current,route_detached };
#define FIELD(n,t) {#n,#n,PropertyType::t,offsetof(ConstructionCheckpointRow,n),0}
#define SLOT(n) {"failed_slot_" #n,"Failed slot",PropertyType::u32,offsetof(ConstructionCheckpointRow,failed_slots)+sizeof(uint32_t)*n,0}
constexpr Property fields[]{FIELD(site,u64),FIELD(owner,u64),FIELD(worker,u64),FIELD(elapsed_ns,u64),FIELD(stalled_ns,u64),FIELD(best_rank,u64),
    FIELD(sequence,u32),FIELD(phase,u32),FIELD(status,u32),FIELD(route_link,u32),FIELD(best_detour_goal,u32),FIELD(best_detour_steps,u32),FIELD(best_waypoint_goal,u32),FIELD(failed_count,u32),
    SLOT(0),SLOT(1),SLOT(2),SLOT(3),SLOT(4),SLOT(5),SLOT(6),SLOT(7),SLOT(8),SLOT(9),SLOT(10),SLOT(11),SLOT(12),SLOT(13),SLOT(14),SLOT(15),
    FIELD(best_distance,f64),FIELD(best_detour_distance,f64),FIELD(best_waypoint_distance,f64),FIELD(best_target_distance,f64),
    FIELD(progress_current,boolean),FIELD(failed_current,boolean),FIELD(target_observed,boolean)};
#undef FIELD
#undef SLOT
static_assert(access_failed_slot_limit==16);
bool active(uint32_t phase){return phase==CONSTRUCTION_TO_SITE||phase==CONSTRUCTION_WORKING;}
bool valid(const void *p){
    const auto &r=*static_cast<const ConstructionCheckpointRow *>(p);
    return r.site&&r.owner&&r.worker!=r.site&&r.phase<CONSTRUCTION_COMPLETE&&r.status<=CONSTRUCTION_CAPACITY&&r.route_link<=route_detached&&
        active(r.phase)==bool(r.worker)&&(r.phase!=CONSTRUCTION_WAITING||!r.elapsed_ns)&&
        (r.phase!=CONSTRUCTION_TO_SITE||r.route_link!=route_none)&&(r.phase==CONSTRUCTION_TO_SITE||r.route_link==route_none)&&
        (r.worker||(!r.progress_current&&!r.failed_current))&&route_monitor_checkpoint_valid(r);
}
struct Native {ecs::EcsEntity site;ConstructionTask task;};
bool mark(uint64_t *bits,uint32_t index,uint32_t count){
    if(index>=count)return false;
    const uint64_t bit=UINT64_C(1)<<(index%64);
    if(bits[index/64]&bit)return false;
    bits[index/64]|=bit;return true;
}
bool has(uint64_t *bits,uint32_t idx){return bits[idx/64]&(UINT64_C(1)<<(idx%64));}
bool decode(const Construction *c,const ConstructionCheckpointRow &r,Native *out){
    const auto &w=*c->world;Native n{};auto &t=n.task;
    if(!schema::schema_value_valid(construction_checkpoint_schema,&r)||!route_monitor_checkpoint_cells(r,map_cell_count(w.map)))return false;
    n.site=world_resolve_identity(w,r.site);t.owner=world_resolve_identity(w,r.owner);
    if(r.worker)t.worker=world_resolve_identity(w,r.worker);
    BuildingView b{};if(!owned_site(c,t.owner,n.site,&b)||!inventory_has_container(logistics_inventory(c->logistics),n.site)||
       r.elapsed_ns>=c->defs->buildings[b.definition]->construction_ns)return false;
    t.elapsed_ns=r.elapsed_ns;t.phase=ConstructionPhase(r.phase);t.status=ConstructionStatus(r.status);
    if(r.worker){
        if(!owns_actor(c,t.owner,t.worker)||logistics_busy(c,t.worker))return false;
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(w.ecs,t.worker,w.movement));LogisticsAccess p{};
        if(!m||!logistics_construction_access(c->logistics,t.owner,n.site,&p))return false;
        if(t.phase==CONSTRUCTION_WORKING){if(m->route.generation||m->state!=MOVE_IDLE||!near(c,t.worker,p))return false;}
        else if(r.route_link==route_current){
            if(!m->route.generation)return false;
            float x{},z{};if(m->destination==UINT32_MAX||!map_cell_center(w.map,m->destination,&x,&z))return false;
            const double dx=double(x)-p.x,dz=double(z)-p.z;if(dx*dx+dz*dz>double(p.range)*p.range)return false;
            t.route=m->route;
        }else{
            if(m->route.generation||m->state!=MOVE_ARRIVED||!near(c,t.worker,p))return false;
            t.route={UINT32_MAX,1}; // detached native old handle, only equality semantics
        }
        route_monitor_checkpoint_restore(r,*m,map_revision(w.map),&t.progress,&t.failed_access);
    }
    *out=n;return true;
}
// Every live unfinished owned buildable site must have its actual native
// task. Finished buildings are deliberately absent; no duplicate finished flag.
bool coverage(const Construction *c,uint64_t *seen,uint32_t count){
    const auto &w=*c->world;ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus s{};
    if(ecs::ecs_query_begin(w.ecs,{&w.construction_state,1},{},&q)!=ecs::ECS_OK)return false;
    uint32_t total=0;
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *state=static_cast<const ConstructionState *>(ecs::ecs_batch_column_const(&b,w.construction_state,&stride));
        if(!state||stride!=sizeof(*state))return false;
        for(uint32_t i=0;i<b.count;++i)if(!state[i].finished&&world_alive(w,b.entities[i])){
            BuildingView view{};const auto e=b.entities[i],owner=world_owner(w,e);
            if(!owned_site(c,owner,e,&view)||!has(seen,e.index)||total==count)return false;
            ++total;
        }
    }
    return s==ecs::ECS_END&&total==count;
}
}
const schema::Schema construction_checkpoint_schema{"veinbash.save.construction","Construction checkpoint",fields,nullptr,
    {sizeof(ConstructionCheckpointRow),alignof(ConstructionCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid,1};
bool construction_checkpoint_collect(const Construction *c,ConstructionCheckpointRow *rows,uint32_t capacity,uint32_t *count,uint32_t *remaining){
    if(count)*count=0;
    if(!c||!count||!remaining||(capacity&&!rows)||!world_identity_enabled(*c->world)||c->remaining>c->site_limit)return false;
    const auto &w=*c->world;ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus s{};uint32_t n=0;
    if(ecs::ecs_query_begin(w.ecs,{&c->task,1},{},&q)!=ecs::ECS_OK)return false;
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *tasks=static_cast<const ConstructionTask *>(ecs::ecs_batch_column_const(&b,c->task,&stride));
        if(!tasks||stride!=sizeof(*tasks)||b.count>capacity-n)return false;
        for(uint32_t i=0;i<b.count;++i,++n){
            const auto &t=tasks[i];auto &r=rows[n];r={};r.sequence=n;
            r.site=world_identity(w,b.entities[i]);r.owner=world_identity(w,t.owner);r.worker=t.worker.generation?world_identity(w,t.worker):0;
            r.phase=t.phase;r.status=t.status;r.elapsed_ns=t.elapsed_ns;
            if(t.worker.generation){
                const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(w.ecs,t.worker,w.movement));
                if(!r.worker||!m)return false;
                r.route_link=!t.route.generation?route_none:t.route==m->route?route_current:route_detached;
                if(!route_monitor_checkpoint_capture(r,*m,map_revision(w.map),t.progress,t.failed_access))return false;
            }
            if(!schema::schema_value_valid(construction_checkpoint_schema,&r))return false;
        }
    }
    if(s!=ecs::ECS_END||n>c->site_limit-c->remaining)return false;
    *count=n;*remaining=c->remaining;return true;
}
bool construction_checkpoint_restore(Construction *c,const ConstructionCheckpointRow *rows,uint32_t count,uint32_t remaining,size_t budget){
    if(!c||(count&&!rows)||c->remaining!=c->site_limit||remaining>c->site_limit||count>c->site_limit-remaining||
       !world_identity_enabled(*c->world)||!logistics_bootstrap_finished(c->logistics)||count>c->world->max_entities)return false;
    auto &w=*c->world;ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&c->task,1},{},&q)!=ecs::ECS_OK||ecs::ecs_query_next(&q,&b)!=ecs::ECS_END)return false;
    const size_t words=size_t(w.max_entities)/64+(w.max_entities%64!=0);
    if(words>budget/sizeof(uint64_t)/2||count>(budget-words*2*sizeof(uint64_t))/sizeof(Native))return false;
    auto *bits=static_cast<uint64_t *>(calloc(words*2,sizeof(uint64_t)));
    auto *native=count?static_cast<Native *>(calloc(count,sizeof(Native))):nullptr;
    bool ok=bits&&(!count||native);
    for(uint32_t i=0;i<count&&ok;++i){
        ok=rows[i].sequence==i&&decode(c,rows[i],native+i)&&mark(bits,native[i].site.index,w.max_entities);
        if(ok&&native[i].task.worker.generation)ok=mark(bits+words,native[i].task.worker.index,w.max_entities);
    }
    if(ok)ok=coverage(c,bits,count)&&reserve_completion_capacity(c,count);
    for(uint32_t i=0;i<count&&ok;++i)ok=ecs::ecs_add(w.ecs,native[i].site,c->task,&native[i].task)==ecs::ECS_OK;
    if(ok)c->remaining=remaining;
    free(native);free(bits);return ok;
}
bool construction_checkpoint_claim(const Construction *c,CheckpointComponents m){return c&&checkpoint_claim(m,c->task);}
}
