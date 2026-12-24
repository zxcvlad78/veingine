#include "simulation/economy/logistics_checkpoint.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/economy/logistics_detail.hpp"
#include "simulation/actors/route_checkpoint_monitor.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using namespace logistics_detail;
using schema::Property;using schema::PropertyType;
enum RouteLink : uint32_t { route_none,route_current,route_detached };
#define FIELD(n,t) {#n,#n,PropertyType::t,offsetof(LogisticsCheckpointRow,n),0}
#define SLOT(n) {"failed_slot_" #n,"Failed slot",PropertyType::u32,offsetof(LogisticsCheckpointRow,failed_slots)+sizeof(uint32_t)*n,0}
constexpr Property fields[]{
    FIELD(actor,u64),FIELD(owner,u64),FIELD(source,u64),FIELD(storage,u64),FIELD(elapsed_ns,u64),
    FIELD(requested,u64),FIELD(loaded,u64),FIELD(delivered,u64),FIELD(commit_tick,u64),FIELD(commit_amount,u64),
    FIELD(stalled_ns,u64),FIELD(best_rank,u64),FIELD(sequence,u32),FIELD(kind,u32),FIELD(phase,u32),FIELD(status,u32),
    FIELD(commit_kind,u32),FIELD(route_link,u32),FIELD(best_detour_goal,u32),FIELD(best_detour_steps,u32),FIELD(best_waypoint_goal,u32),FIELD(failed_count,u32),
    SLOT(0),SLOT(1),SLOT(2),SLOT(3),SLOT(4),SLOT(5),SLOT(6),SLOT(7),SLOT(8),SLOT(9),SLOT(10),SLOT(11),SLOT(12),SLOT(13),SLOT(14),SLOT(15),
    FIELD(best_distance,f64),FIELD(best_detour_distance,f64),FIELD(best_waypoint_distance,f64),FIELD(best_target_distance,f64),
    {"resource","Resource",PropertyType::text,offsetof(LogisticsCheckpointRow,resource),sizeof(LogisticsCheckpointRow::resource)},
    FIELD(queued_access,boolean),FIELD(release_pending,boolean),FIELD(release_storage,boolean),FIELD(commit_depleted,boolean),
    FIELD(progress_current,boolean),FIELD(failed_current,boolean),FIELD(target_observed,boolean)};
#undef FIELD
#undef SLOT
static_assert(access_failed_slot_limit==16);
#define FIELD(n,t) {#n,#n,PropertyType::t,offsetof(RecipeCheckpointRow,n),0}
constexpr Property recipe_fields[]{FIELD(building,u64),FIELD(owner,u64),FIELD(elapsed_ns,u64),FIELD(sequence,u32),FIELD(phase,u32),FIELD(status,u32),
    {"recipe","Recipe",PropertyType::text,offsetof(RecipeCheckpointRow,recipe),sizeof(RecipeCheckpointRow::recipe)}};
#undef FIELD
bool travelling(LogisticsPhase p){return p==LOGISTICS_TO_DEPOSIT||p==LOGISTICS_TO_STORAGE||p==LOGISTICS_TO_SOURCE;}
bool task_valid(const void *p){
    const auto &r=*static_cast<const LogisticsCheckpointRow *>(p);
    if(!r.actor||!r.owner||!r.resource[0]||r.source==r.storage||r.kind>LOGISTICS_HAUL||r.phase>LOGISTICS_LOADING||
       r.status>LOGISTICS_INTERRUPTED||r.commit_kind>LOGISTICS_COMMIT_DROP||r.route_link>route_detached||
       (r.queued_access&&!travelling(LogisticsPhase(r.phase)))||(r.release_pending&&r.phase!=LOGISTICS_COMPLETE)||
       !route_monitor_checkpoint_valid(r))return false;
    if(r.commit_kind==LOGISTICS_COMMIT_NONE){if(r.commit_tick||r.commit_amount||r.commit_depleted)return false;}
    else if(!r.commit_tick||!r.commit_amount||(r.commit_depleted&&r.commit_kind!=LOGISTICS_COMMIT_EXTRACT))return false;
    if(r.kind==LOGISTICS_GATHER)
        return r.source&&!r.requested&&!r.loaded&&!r.delivered&&r.phase!=LOGISTICS_LOADING&&r.phase!=LOGISTICS_TO_SOURCE&&r.commit_kind!=LOGISTICS_COMMIT_PICKUP;
    return r.requested&&r.delivered<=r.requested&&r.loaded<=r.requested-r.delivered&&
        r.phase!=LOGISTICS_EXTRACTING&&r.phase!=LOGISTICS_TO_DEPOSIT&&r.commit_kind!=LOGISTICS_COMMIT_EXTRACT&&
        (r.phase!=LOGISTICS_COMPLETE||(!r.loaded&&r.delivered==r.requested));
}
bool recipe_valid(const void *p){
    const auto &r=*static_cast<const RecipeCheckpointRow *>(p);
    return r.building&&r.owner&&r.recipe[0]&&r.phase<=RECIPE_PAUSED&&r.status<=LOGISTICS_INTERRUPTED;
}
template<size_t N> bool key(char (&dst)[N],const char *v){
    if(!v||strlen(v)>=N)return false;
    strcpy(dst,v);return true;
}
bool reference(const World &w,ecs::EcsEntity e,uint64_t *id){
    *id=e.generation?world_identity(w,e):0;
    return *id||!e.generation||!ecs::ecs_alive(w.ecs,e);
}
bool decode_ref(const World &w,uint64_t id,ecs::EcsEntity *out){
    *out=id?world_resolve_identity(w,id):ecs::EcsEntity{};
    return !id||out->generation;
}
bool task_capture(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,uint32_t i,LogisticsCheckpointRow &r){
    const auto &w=*l->world;const auto *m=get<MoveOrder>(l,actor,w.movement);
    if(!m||t.resource>=w.content->resource_count)return false;
    if(t.kind==LOGISTICS_GATHER){
        const auto *index=get<uint32_t>(l,t.deposit,l->deposit_index);
        if(!index||*index!=t.deposit_index||*index>=l->defs->deposit_count||l->defs->deposits[*index].resource!=t.resource)return false;
    }
    r={};r.actor=world_identity(w,actor);r.owner=world_identity(w,t.owner);r.sequence=i;
    if(!reference(w,t.deposit,&r.source)||!reference(w,t.storage,&r.storage)||
       !key(r.resource,w.content->resources[t.resource]->id))return false;
    r.elapsed_ns=t.elapsed_ns;r.requested=t.requested;r.loaded=t.loaded;r.delivered=t.delivered;
    r.kind=t.kind;r.phase=t.phase;r.status=t.status;r.queued_access=t.queued_access;r.release_pending=t.release_pending;r.release_storage=t.release_storage;
    r.commit_tick=t.commit.tick;r.commit_amount=t.commit.amount;r.commit_kind=t.commit.kind;r.commit_depleted=t.commit.depleted;
    r.route_link=!t.route.generation?route_none:t.route==m->route?route_current:route_detached;
    return route_monitor_checkpoint_capture(r,*m,map_revision(w.map),t.progress,t.failed_access)&&
        schema::schema_value_valid(logistics_checkpoint_schema,&r)&&r.commit_tick<=l->tick_id;
}
struct NativeTask {ecs::EcsEntity actor;LogisticsTask task;};
struct NativeRecipe {ecs::EcsEntity building;RecipeTask task;};
bool mark(uint64_t *bits,uint32_t index,uint32_t count){
    if(index>=count)return false;
    const auto bit=UINT64_C(1)<<(index%64);
    if(bits[index/64]&bit)return false;
    bits[index/64]|=bit;return true;
}
bool decode_task(const Logistics *l,const LogisticsCheckpointRow &r,uint64_t tick,NativeTask *out,uint64_t *reserved){
    const auto &w=*l->world;NativeTask n{};auto &t=n.task;
    if(!schema::schema_value_valid(logistics_checkpoint_schema,&r)||r.commit_tick>tick||
       !decode_ref(w,r.actor,&n.actor)||!decode_ref(w,r.owner,&t.owner)||!decode_ref(w,r.source,&t.deposit)||
       !decode_ref(w,r.storage,&t.storage)||!content_find_resource(*w.content,r.resource,&t.resource)||
       !world_alive(w,n.actor)||!world_motion(w,n.actor)||!live_owner(l,t.owner)||!inventory_has_container(l->stock,n.actor)||
       !route_monitor_checkpoint_cells(r,map_cell_count(w.map)))return false;
    const auto *m=get<MoveOrder>(l,n.actor,w.movement);if(!m)return false;
    t.kind=LogisticsKind(r.kind);t.phase=LogisticsPhase(r.phase);t.status=LogisticsStatus(r.status);
    t.elapsed_ns=r.elapsed_ns;t.requested=r.requested;t.loaded=r.loaded;t.delivered=r.delivered; t.queued_access=r.queued_access;
    t.release_pending=r.release_pending;t.release_storage=r.release_storage;t.commit={r.commit_tick,r.commit_amount,LogisticsCommitKind(r.commit_kind),r.commit_depleted};
    t.deposit_index=UINT32_MAX;
    if(t.kind==LOGISTICS_GATHER){
        const auto *index=get<uint32_t>(l,t.deposit,l->deposit_index);uint64_t left{};
        if(!index||*index>=l->defs->deposit_count||l->defs->deposits[*index].resource!=t.resource||
           !inventory_deposit_remaining(l->stock,t.deposit,&left))return false;
        t.deposit_index=*index;
    }
    if(r.route_link==route_current){if(!m->route.generation)return false;t.route=m->route;}
    else if(r.route_link==route_detached)t.route={UINT32_MAX,1}; // unequal native old route, never a reconstructed cache slot
    const bool active=t.phase!=LOGISTICS_PAUSED&&(t.phase!=LOGISTICS_COMPLETE||t.release_pending);
    if(active){
        if(!actor_owned(l,n.actor,t.owner)||!building_owned(l,t.storage,t.owner)||!inventory_has_container(l->stock,t.storage)||
           (r.route_link==route_detached&&m->route.generation))return false;
        const bool to_storage=t.phase==LOGISTICS_TO_STORAGE||t.phase==LOGISTICS_DELIVERING||(t.release_pending&&t.release_storage);
        LogisticsAccess access{};
        if(!(to_storage?storage_point(l,t,&access):source_point(l,t,&access)))return false;
        if(t.kind==LOGISTICS_HAUL){
            if(!to_storage&&(!building_owned(l,t.deposit,t.owner)||!inventory_has_container(l->stock,t.deposit)))return false;
            uint64_t quantity{},equipped{};
            if(!inventory_quantity(l->stock,n.actor,t.resource,&quantity)||!inventory_equipped_quantity(l->stock,n.actor,t.resource,&equipped)||
               equipped>quantity||t.loaded>quantity-equipped||
               ((t.phase==LOGISTICS_TO_STORAGE||t.phase==LOGISTICS_DELIVERING)&&!t.loaded)||
               ((t.phase==LOGISTICS_TO_SOURCE||t.phase==LOGISTICS_LOADING)&&t.loaded))return false;
        }
        if(travelling(t.phase)||t.release_pending){
            if(r.route_link==route_current){
                float x{},z{};
                if(m->destination==UINT32_MAX||!map_cell_center(w.map,m->destination,&x,&z)||
                   !mark(reserved,m->destination,map_cell_count(w.map)))return false;
                const double dx=double(x)-access.x,dz=double(z)-access.z;
                const bool inside=dx*dx+dz*dz<=double(access.range)*access.range;
                if(inside==(t.queued_access||t.release_pending))return false;
            }else if(r.route_link==route_none&&(!t.queued_access&&!t.release_pending))return false;
            if(r.route_link==route_none&&m->route.generation)return false;
            if(t.elapsed_ns&&(!l->defs->blocked_retry_ns||t.elapsed_ns>=l->defs->blocked_retry_ns))return false;
        }else{
            if(t.route.generation||m->route.generation||m->state!=MOVE_IDLE||!near(l,n.actor,access))return false;
            const uint64_t dwell=t.phase==LOGISTICS_EXTRACTING?l->defs->deposits[t.deposit_index].work_ns:l->defs->handling_ns;
            if(t.elapsed_ns>=dwell&&t.elapsed_ns)return false;
        }
    }else if(t.phase==LOGISTICS_PAUSED&&t.elapsed_ns)return false;
    route_monitor_checkpoint_restore(r,*m,map_revision(w.map),&t.progress,&t.failed_access);
    *out=n;return true;
}
bool decode_recipe(const Logistics *l,const RecipeCheckpointRow &r,NativeRecipe *out){
    NativeRecipe n{};auto &t=n.task;const auto &w=*l->world;BuildingView b{};
    if(!schema::schema_value_valid(recipe_checkpoint_schema,&r)||!decode_ref(w,r.building,&n.building)||!decode_ref(w,r.owner,&t.owner)||
       !economy_recipe_index(*l->defs,r.recipe,&t.recipe)||!world_building_view(w,n.building,&b)||!live_owner(l,t.owner)||
       !inventory_has_container(l->stock,n.building))return false;
    const auto &def=l->defs->recipes[t.recipe];
    if(def.building!=b.definition||!def.duration_ns||r.elapsed_ns>def.duration_ns||
       (r.phase==RECIPE_RUNNING&&(r.elapsed_ns==def.duration_ns||!building_owned(l,n.building,t.owner)||!b.finished))||
       (r.phase==RECIPE_COMPLETE&&(r.elapsed_ns!=def.duration_ns||r.status!=LOGISTICS_OK)))return false;
    t.phase=RecipePhase(r.phase);t.status=LogisticsStatus(r.status);t.elapsed_ns=r.elapsed_ns;*out=n;return true;
}
bool empty_pool(const Logistics *l,ecs::EcsComponent component){
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    return ecs::ecs_query_begin(l->world->ecs,{&component,1},{},&q)==ecs::ECS_OK&&ecs::ecs_query_next(&q,&b)==ecs::ECS_END;
}
}
const schema::Schema logistics_checkpoint_schema{"veinbash.save.logistics","Logistics checkpoint",fields,nullptr,
    {sizeof(LogisticsCheckpointRow),alignof(LogisticsCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,task_valid,1};
const schema::Schema recipe_checkpoint_schema{"veinbash.save.recipe","Recipe checkpoint",recipe_fields,nullptr,
    {sizeof(RecipeCheckpointRow),alignof(RecipeCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(recipe_fields)/sizeof(*recipe_fields)),false,recipe_valid,1};
bool logistics_checkpoint_collect(const Logistics *l,LogisticsCheckpointRow *tasks,uint32_t tc,uint32_t *tn,
                                  RecipeCheckpointRow *recipes,uint32_t rc,uint32_t *rn,uint64_t *tick){
    if(tn)*tn=0;
    if(rn)*rn=0;
    if(!l||!tn||!rn||!tick||!l->sealed||l->failed||!world_identity_enabled(*l->world)||(tc&&!tasks)||(rc&&!recipes))return false;
    const auto &w=*l->world;ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus s{};uint32_t n=0,m=0;
    if(ecs::ecs_query_begin(w.ecs,{&l->task,1},{},&q)!=ecs::ECS_OK)return false;
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *rows=static_cast<const LogisticsTask *>(ecs::ecs_batch_column_const(&b,l->task,&stride));
        if(!rows||stride!=sizeof(*rows)||b.count>tc-n)return false;
        for(uint32_t i=0;i<b.count;++i,++n)if(!task_capture(l,b.entities[i],rows[i],n,tasks[n]))return false;
    }
    if(s!=ecs::ECS_END||ecs::ecs_query_begin(w.ecs,{&l->recipe,1},{},&q)!=ecs::ECS_OK)return false;
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *rows=static_cast<const RecipeTask *>(ecs::ecs_batch_column_const(&b,l->recipe,&stride));
        if(!rows||stride!=sizeof(*rows)||b.count>rc-m)return false;
        for(uint32_t i=0;i<b.count;++i,++m){
            const auto &t=rows[i];auto &r=recipes[m];r={};r.sequence=m;
            r.building=world_identity(w,b.entities[i]);r.owner=world_identity(w,t.owner);r.elapsed_ns=t.elapsed_ns;r.phase=t.phase;r.status=t.status;
            if(!key(r.recipe,economy_recipe_key(*l->defs,t.recipe))||!schema::schema_value_valid(recipe_checkpoint_schema,&r))return false;
        }
    }
    if(s!=ecs::ECS_END)return false;
    *tn=n;*rn=m;*tick=l->tick_id;return true;
}
bool logistics_checkpoint_restore(Logistics *l,const LogisticsCheckpointRow *tasks,uint32_t tn,
                                  const RecipeCheckpointRow *recipes,uint32_t rn,uint64_t tick,size_t budget){
    if(!l||l->sealed||l->failed||l->tick_id||tick==UINT64_MAX||(tn&&!tasks)||(rn&&!recipes)||
       !world_identity_enabled(*l->world)||!inventory_bootstrap_finished(l->stock)||!inventory_integrity(l->stock)||
       !empty_pool(l,l->task)||!empty_pool(l,l->recipe))return false;
    auto &w=*l->world;const uint32_t cells=map_cell_count(w.map);
    if(tn>w.max_entities||rn>w.max_entities)return false;
    const size_t seen_words=size_t(w.max_entities)/64+(w.max_entities%64!=0),reserved_words=size_t(cells)/64+(cells%64!=0);
    if(seen_words>budget/sizeof(uint64_t)||reserved_words>(budget-seen_words*sizeof(uint64_t))/sizeof(uint64_t))return false;
    budget-=(seen_words+reserved_words)*sizeof(uint64_t);
    if(tn>budget/sizeof(NativeTask))return false;
    budget-=size_t(tn)*sizeof(NativeTask);
    if(rn>budget/sizeof(NativeRecipe))return false;
    auto *seen=static_cast<uint64_t *>(calloc(seen_words+reserved_words,sizeof(uint64_t)));
    auto *nt=tn?static_cast<NativeTask *>(calloc(tn,sizeof(NativeTask))):nullptr;
    auto *nr=rn?static_cast<NativeRecipe *>(calloc(rn,sizeof(NativeRecipe))):nullptr;
    bool ok=seen&&(!tn||nt)&&(!rn||nr);
    for(uint32_t i=0;i<tn&&ok;++i)ok=tasks[i].sequence==i&&decode_task(l,tasks[i],tick,nt+i,seen+seen_words)&&mark(seen,nt[i].actor.index,w.max_entities);
    if(ok)memset(seen,0,seen_words*sizeof(uint64_t));
    for(uint32_t i=0;i<rn&&ok;++i)ok=recipes[i].sequence==i&&decode_recipe(l,recipes[i],nr+i)&&mark(seen,nr[i].building.index,w.max_entities);
    for(uint32_t i=0;i<tn&&ok;++i)ok=ecs::ecs_add(w.ecs,nt[i].actor,l->task,&nt[i].task)==ecs::ECS_OK;
    for(uint32_t i=0;i<rn&&ok;++i)ok=ecs::ecs_add(w.ecs,nr[i].building,l->recipe,&nr[i].task)==ecs::ECS_OK;
    if(ok){l->tick_id=tick;l->sealed=true;}
    free(nr);free(nt);free(seen);return ok;
}
bool logistics_checkpoint_claim(const Logistics *l,CheckpointComponents m){return l&&inventory_checkpoint_claim(l->stock,m)&&checkpoint_claim(m,l->task)&&checkpoint_claim(m,l->recipe)&&checkpoint_claim(m,l->deposit_index);}
}
