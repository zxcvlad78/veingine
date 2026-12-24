#include "simulation/combat_checkpoint.hpp"
#include "simulation/combat_detail.hpp"
#include "simulation/actors/route_checkpoint_monitor.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/query.hpp"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using namespace combat_detail;
using schema::Property;using schema::PropertyType;
enum RouteLink : uint32_t { route_none,route_current,route_detached };
#define FIELD(n,t) {#n,#n,PropertyType::t,offsetof(CombatCheckpointRow,n),0}
#define SLOT(n) {"failed_slot_" #n,"Failed slot",PropertyType::u32,offsetof(CombatCheckpointRow,failed_slots)+sizeof(uint32_t)*n,0}
constexpr Property fields[]{FIELD(actor,u64),FIELD(owner,u64),FIELD(target,u64),FIELD(elapsed_ns,u64),FIELD(retry_ns,u64),FIELD(committed_hits,u64),FIELD(stalled_ns,u64),FIELD(best_rank,u64),
    FIELD(sequence,u32),FIELD(phase,u32),FIELD(status,u32),FIELD(route_link,u32),FIELD(reserved_slot,u32),FIELD(best_detour_goal,u32),FIELD(best_detour_steps,u32),FIELD(best_waypoint_goal,u32),FIELD(failed_count,u32),
    SLOT(0),SLOT(1),SLOT(2),SLOT(3),SLOT(4),SLOT(5),SLOT(6),SLOT(7),SLOT(8),SLOT(9),SLOT(10),SLOT(11),SLOT(12),SLOT(13),SLOT(14),SLOT(15),
    FIELD(best_distance,f64),FIELD(best_detour_distance,f64),FIELD(best_waypoint_distance,f64),FIELD(best_target_distance,f64),
    FIELD(failed_origin_x,f32),FIELD(failed_origin_y,f32),FIELD(failed_origin_z,f32),
    FIELD(progress_current,boolean),FIELD(failed_current,boolean),FIELD(target_observed,boolean)};
#undef FIELD
#undef SLOT
static_assert(combat_failed_slot_limit==access_failed_slot_limit&&combat_failed_slot_limit==16);
bool active(uint32_t phase){return phase!=COMBAT_COMPLETE&&phase!=COMBAT_PAUSED;}
bool valid(const void *p){
    const auto &r=*static_cast<const CombatCheckpointRow *>(p);
    if(!r.actor||!r.owner||r.target==r.actor||r.phase>COMBAT_PAUSED||r.status>COMBAT_INTERRUPTED||r.route_link>route_detached||
       !route_monitor_checkpoint_valid(r)||(!r.failed_current&&(r.failed_origin_x||r.failed_origin_y||r.failed_origin_z))||
       (r.phase!=COMBAT_STRIKING&&r.elapsed_ns)||(r.phase==COMBAT_STRIKING&&r.retry_ns))return false;
    if(active(r.phase)&&(!r.target||(r.committed_hits&&r.phase!=COMBAT_STRIKING)))return false;
    if(r.phase==COMBAT_PURSUING)return r.route_link!=route_none&&r.reserved_slot!=UINT32_MAX;
    return r.route_link==route_none&&r.reserved_slot==UINT32_MAX&&(active(r.phase)||!r.retry_ns);
}
struct Native {ecs::EcsEntity actor;CombatTask task;};
bool decode(const Combat *c,const CombatCheckpointRow &r,Native *out){
    const auto &w=*c->world;Native n{};auto &t=n.task;
    if(!schema::schema_value_valid(combat_checkpoint_schema,&r)||r.retry_ns>c->blocked_retry_ns||
       !route_monitor_checkpoint_cells(r,map_cell_count(w.map))||(r.reserved_slot!=UINT32_MAX&&r.reserved_slot>=map_cell_count(w.map)))return false;
    n.actor=world_resolve_identity(w,r.actor);t.owner=world_resolve_identity(w,r.owner);
    if(r.target){t.target=world_resolve_identity(w,r.target);if(!t.target.generation)return false;}
    const auto *self=actor(c,n.actor);
    const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(w.ecs,n.actor,w.movement));
    if(!self||!m||!ecs::ecs_has(w.ecs,t.owner,w.player)||!world_alive(w,n.actor)||world_corpse(w,n.actor))return false;
    t.elapsed_ns=r.elapsed_ns;t.retry_ns=r.retry_ns;t.committed_hits=r.committed_hits;t.phase=CombatPhase(r.phase);t.status=CombatStatus(r.status);
    t.reserved_slot=r.reserved_slot;
    if(active(r.phase)){
        const auto *enemy=actor(c,t.target);const auto *a=position(c,n.actor),*b=position(c,t.target);const auto *attack=world_attack(w,n.actor);
        if(self->owner!=t.owner||!enemy||enemy->owner==t.owner||!(world_health(w,t.target)>0)||!(world_health(w,n.actor)>0)||
           !a||!b||!valid_attack(attack)||r.elapsed_ns>=attack->period_ns)return false;
        const double range=reach(c,n.actor,t.target,*attack);if(!isfinite(range)||range>FLT_MAX)return false;
        if(r.route_link==route_current){
            if(!m->route.generation||m->destination!=r.reserved_slot||m->authorized_owner!=t.owner)return false;
            t.route=m->route;
        }else if(r.route_link==route_detached){
            if(m->route.generation||(m->state!=MOVE_ARRIVED&&m->state!=MOVE_STALE))return false;
            t.route={UINT32_MAX,1}; // detached old handle; no route cache is materialized
        }else if(m->route.generation)return false;
        // A target may have just moved/changed visibility. Native combat
        // revalidates reach, sight and terrain before applying any impact.
    }
    AccessRetryHistory history{};
    route_monitor_checkpoint_restore(r,*m,map_revision(w.map),&t.progress,&history);
    t.failed_revision=history.revision;t.failed_count=history.count;memcpy(t.failed_slots,history.slots,sizeof(t.failed_slots));
    t.failed_origin={r.failed_origin_x,r.failed_origin_y,r.failed_origin_z};*out=n;return true;
}
}
const schema::Schema combat_checkpoint_schema{"veinbash.save.combat","Combat checkpoint",fields,nullptr,
    {sizeof(CombatCheckpointRow),alignof(CombatCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid,1};
bool combat_checkpoint_collect(const Combat *c,CombatCheckpointRow *rows,uint32_t capacity,uint32_t *count){
    if(count)*count=0;
    if(!c||!count||(capacity&&!rows)||!world_identity_enabled(*c->world)||c->hit_count)return false;
    const auto &w=*c->world;
    for(uint32_t i=0;i<c->death_count;++i)if(ecs::ecs_alive(w.ecs,c->hits[i].target)&&!world_corpse(w,c->hits[i].target))return false;
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus s{};uint32_t n=0;
    if(ecs::ecs_query_begin(w.ecs,{&c->task,1},{},&q)!=ecs::ECS_OK)return false;
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *tasks=static_cast<const CombatTask *>(ecs::ecs_batch_column_const(&b,c->task,&stride));
        if(!tasks||stride!=sizeof(*tasks)||b.count>capacity-n)return false;
        for(uint32_t i=0;i<b.count;++i,++n){
            const auto &t=tasks[i];auto &r=rows[n];r={};r.sequence=n;
            const auto e=b.entities[i];const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(w.ecs,e,w.movement));
            if(!m||t.failed_count>combat_failed_slot_limit)return false;
            r.actor=world_identity(w,e);r.owner=world_identity(w,t.owner);r.target=t.target.generation?world_identity(w,t.target):0;
            if(t.target.generation&&!r.target&&ecs::ecs_alive(w.ecs,t.target))return false;
            r.elapsed_ns=t.elapsed_ns;r.retry_ns=t.retry_ns;r.committed_hits=t.committed_hits;r.phase=t.phase;r.status=t.status;r.reserved_slot=t.reserved_slot;
            r.route_link=!t.route.generation?route_none:t.route==m->route?route_current:route_detached;
            AccessRetryHistory history{};history.revision=t.failed_revision;history.count=t.failed_count;memcpy(history.slots,t.failed_slots,sizeof(history.slots));
            if(!route_monitor_checkpoint_capture(r,*m,map_revision(w.map),t.progress,history))return false;
            if(r.failed_current){r.failed_origin_x=t.failed_origin.x;r.failed_origin_y=t.failed_origin.y;r.failed_origin_z=t.failed_origin.z;}
            if(!schema::schema_value_valid(combat_checkpoint_schema,&r))return false;
        }
    }
    if(s!=ecs::ECS_END)return false;
    *count=n;return true;
}
bool combat_checkpoint_restore(Combat *c,const CombatCheckpointRow *rows,uint32_t count,size_t budget){
    if(!c||(count&&!rows)||count>c->world->max_entities||!world_identity_enabled(*c->world)||c->hit_count||c->death_count)return false;
    auto &w=*c->world;ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&c->task,1},{},&q)!=ecs::ECS_OK||ecs::ecs_query_next(&q,&b)!=ecs::ECS_END)return false;
    const uint32_t cells=map_cell_count(w.map);const size_t words=size_t(w.max_entities)/64+(w.max_entities%64!=0),
        reserved_words=size_t(cells)/64+(cells%64!=0);
    if(words>budget/sizeof(uint64_t)||reserved_words>(budget-words*sizeof(uint64_t))/sizeof(uint64_t)||
       count>(budget-(words+reserved_words)*sizeof(uint64_t))/sizeof(Native))return false;
    auto *seen=static_cast<uint64_t *>(calloc(words+reserved_words,sizeof(uint64_t)));
    auto *native=count?static_cast<Native *>(calloc(count,sizeof(Native))):nullptr;
    bool ok=seen&&(!count||native);
    for(uint32_t i=0;i<count&&ok;++i){
        ok=rows[i].sequence==i&&decode(c,rows[i],native+i);
        if(ok){const uint32_t idx=native[i].actor.index;const uint64_t bit=UINT64_C(1)<<(idx%64);
            if(idx>=w.max_entities||(seen[idx/64]&bit))ok=false;else seen[idx/64]|=bit;}
        if(ok&&rows[i].route_link==route_current){
            const auto cell=rows[i].reserved_slot;const uint64_t bit=UINT64_C(1)<<(cell%64);
            if(seen[words+cell/64]&bit)ok=false;else seen[words+cell/64]|=bit;
        }
    }
    for(uint32_t i=0;i<count&&ok;++i)ok=ecs::ecs_add(w.ecs,native[i].actor,c->task,&native[i].task)==ecs::ECS_OK;
    free(native);free(seen);return ok;
}
bool combat_checkpoint_claim(const Combat *c,CheckpointComponents m){return c&&checkpoint_claim(m,c->task);}
}
