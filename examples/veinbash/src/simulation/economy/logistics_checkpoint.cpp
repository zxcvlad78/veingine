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
#define FIELD(n,t) {#n,#n,PropertyType::t,offsetof(LogisticsCheckpointRow,n),0}
#define KEY(n) {#n,#n,PropertyType::text,offsetof(LogisticsCheckpointRow,n),sizeof(LogisticsCheckpointRow::n)}
constexpr Property physical_extra[]{FIELD(tool_id,u64),FIELD(ground_id,u64),KEY(primary_slot),KEY(grip_slot),
    FIELD(retired_x,f32),FIELD(retired_z,f32),FIELD(ground_stale,boolean)};
#undef FIELD
#undef KEY
template<size_t A,size_t B> struct PropertyList {Property entries[A+B];};
template<size_t A,size_t B> constexpr PropertyList<A,B> combine(const Property (&a)[A],const Property (&b)[B]){
    PropertyList<A,B> r{};for(size_t i=0;i<A;++i)r.entries[i]=a[i];for(size_t i=0;i<B;++i)r.entries[A+i]=b[i];return r;
}
constexpr auto physical_fields=combine(fields,physical_extra);
#define FIELD(n,t) {#n,#n,PropertyType::t,offsetof(RecipeCheckpointRow,n),0}
constexpr Property recipe_fields[]{FIELD(building,u64),FIELD(owner,u64),FIELD(elapsed_ns,u64),FIELD(sequence,u32),FIELD(phase,u32),FIELD(status,u32),
    {"recipe","Recipe",PropertyType::text,offsetof(RecipeCheckpointRow,recipe),sizeof(RecipeCheckpointRow::recipe)}};
#undef FIELD
bool travelling(LogisticsPhase p){return p==LOGISTICS_TO_DEPOSIT||p==LOGISTICS_TO_STORAGE||p==LOGISTICS_TO_SOURCE;}
bool task_fields_valid(const void *p,bool physical){
    const auto &r=*static_cast<const LogisticsCheckpointRow *>(p);
    if(!r.actor||!r.owner||!r.resource[0]||r.source==r.storage||r.kind>LOGISTICS_HAUL||r.phase>(physical?LOGISTICS_PICKUP_RECOVERING:LOGISTICS_LOADING)||
       r.status>LOGISTICS_INTERRUPTED||r.commit_kind>LOGISTICS_COMMIT_DROP||r.route_link>route_detached||
       (r.queued_access&&!travelling(LogisticsPhase(r.phase)))||(r.release_pending&&r.phase!=LOGISTICS_COMPLETE)||
       !route_monitor_checkpoint_valid(r))return false;
    if(r.commit_kind==LOGISTICS_COMMIT_NONE){if(r.commit_tick||r.commit_amount||r.commit_depleted)return false;}
    else if(!r.commit_tick||!r.commit_amount||(r.commit_depleted&&r.commit_kind!=LOGISTICS_COMMIT_EXTRACT))return false;
    if(r.kind==LOGISTICS_GATHER)
        return r.source&&!r.requested&&!r.loaded&&!r.delivered&&r.phase!=LOGISTICS_LOADING&&r.phase!=LOGISTICS_TO_SOURCE&&(physical||r.commit_kind!=LOGISTICS_COMMIT_PICKUP);
    return r.requested&&r.delivered<=r.requested&&r.loaded<=r.requested-r.delivered&&
        r.phase!=LOGISTICS_EXTRACTING&&r.phase!=LOGISTICS_TO_DEPOSIT&&r.commit_kind!=LOGISTICS_COMMIT_EXTRACT&&
        (r.phase!=LOGISTICS_COMPLETE||(!r.loaded&&r.delivered==r.requested));
}
bool task_valid(const void *p){return task_fields_valid(p,false);}
bool physical_task_valid(const void *p){
    const auto &r=*static_cast<const LogisticsCheckpointRow *>(p);
    if(!r.tool_id)return !r.ground_id&&!r.primary_slot[0]&&!r.retired_x&&!r.retired_z&&!r.ground_stale&&task_valid(p)&&
        (!r.grip_slot[0]||(r.kind==LOGISTICS_HAUL&&r.commit_kind==LOGISTICS_COMMIT_NONE));
    if(!task_fields_valid(p,true)||r.kind!=LOGISTICS_GATHER||!r.primary_slot[0]||!r.grip_slot[0]||
       r.commit_kind!=LOGISTICS_COMMIT_NONE||r.tool_id==r.ground_id||r.tool_id==r.actor||
       (r.phase!=LOGISTICS_COMPLETE&&r.phase!=LOGISTICS_PAUSED&&!r.queued_access&&r.status!=LOGISTICS_OK)||
       r.ground_id==r.actor||(r.ground_stale&&(!r.ground_id||r.phase!=LOGISTICS_PAUSED)))return false;
    if(r.phase==LOGISTICS_PICKUP_RECOVERING)
        return !r.ground_id&&isfinite(r.retired_x)&&isfinite(r.retired_z);
    return !r.retired_x&&!r.retired_z&&(r.phase==LOGISTICS_PICKING_GROUND?r.ground_id!=0:
        r.phase==LOGISTICS_PAUSED||!r.ground_id);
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
bool slot_index(const InventoryEquipmentSlot *slots,uint32_t count,const char *name,uint32_t *out){
    for(uint32_t i=0;i<count;++i)if(!strcmp(slots[i].id,name)){*out=i;return true;}
    return false;
}
const InventoryWorkSupport *staged_policy(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,uint32_t primary,uint32_t grip){
    const InventoryEquipmentSlot *slots{};uint32_t count{};
    if(t.deposit_index>=l->defs->deposit_count||!inventory_equipment_layout(l->stock,actor,&slots,&count)||
       primary>=count||grip>=count||!slots[grip].grip)return nullptr;
    for(uint32_t i=0;i<slots[primary].work_count;++i){
        const auto &work=slots[primary].work[i];
        if(work.resource==l->defs->deposits[t.deposit_index].required_tool&&work.output_slot==grip&&inventory_work_contact_valid(work))return &work;
    }
    return nullptr;
}
bool staged_stationary_valid(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,const PhysicalGroundWork &work,const InventoryWorkSupport &policy){
    const auto *move=get<MoveOrder>(l,actor,l->world->movement);
    if(!move||move->route.generation||move->state!=MOVE_IDLE||t.route.generation)return false;
    uint64_t held{};
    if(!inventory_endpoint_quantity(l->stock,t.carrier.endpoint,t.resource,&held))return false;
    if(t.phase==LOGISTICS_PICKUP_RECOVERING){
        uint32_t cell{};const auto *from=get<scene::Transform>(l,actor,l->world->scene.local);
        if(!from||!map_world_to_cell(l->world->map,work.pickup_x,work.pickup_z,&cell))return false;
        // The contacted entity is retired, so only horizontal observation
        // remains; a later terrain edit cannot recreate or move the item.
        const double x=double(from->translation.x)-work.pickup_x,z=double(from->translation.z)-work.pickup_z;
        return held&&policy.pickup_recovery_ns&&work.pickup_duration==policy.pickup_ns&&
            work.pickup_recovery==policy.pickup_recovery_ns&&t.elapsed_ns<policy.pickup_recovery_ns&&
            isfinite(x*x+z*z)&&x*x+z*z<=double(l->ground_reach)*l->ground_reach;
    }
    if(t.phase!=LOGISTICS_PICKING_GROUND||held||t.elapsed_ns>=policy.pickup_ns)return false;
    GroundStackView actual{};
    return pending_ground(l,work,&actual)&&actual.amount.resource==t.resource&&ground_near(l,actor,actual);
}
bool staged_custody_valid(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,const PhysicalGroundWork &work,const InventoryWorkSupport &policy){
    const auto exact=world_resolve_identity(*l->world,work.tool_id);
    if(exact.generation){
        ItemInstanceView item{};GroundItemView ground{};
        if(!inventory_instance_view(l->stock,exact,&item)){
            if(!inventory_ground_view(l->stock,exact,&ground))return false;
            item=ground.item;
        }
        if(item.resource!=l->defs->deposits[t.deposit_index].required_tool)return false;
    }
    if(t.phase==LOGISTICS_EXTRACTING||t.phase==LOGISTICS_PICKING_GROUND){
        InventoryGroundWork binding{};
        if(!exact.generation||!inventory_ground_work_bound(l->stock,actor,exact,work.primary_slot,l->defs->deposits[t.deposit_index].required_tool,t.resource,false,&binding)||
           binding.policy!=&policy)return false;
    }
    if(t.phase==LOGISTICS_PICKING_GROUND||t.phase==LOGISTICS_PICKUP_RECOVERING)
        return staged_stationary_valid(l,actor,t,work,policy);
    if(t.phase==LOGISTICS_TO_STORAGE||t.phase==LOGISTICS_DELIVERING){
        uint64_t held{};
        return inventory_endpoint_quantity(l->stock,t.carrier.endpoint,t.resource,&held)&&held;
    }
    return true;
}
bool capture_staged(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,LogisticsCheckpointRow &r){
    const auto *work=get<PhysicalGroundWork>(l,actor,l->ground_work);
    if(!work||!work->tool_id||t.kind!=LOGISTICS_GATHER||t.carrier.endpoint.container!=actor||
       t.carrier.mount_slot!=inventory_no_item)return false;
    const InventoryEquipmentSlot *slots{};uint32_t count{};
    const auto grip=t.carrier.endpoint.slot;
    if(!inventory_equipment_layout(l->stock,actor,&slots,&count)||work->primary_slot>=count||grip>=count||
       !key(r.primary_slot,slots[work->primary_slot].id)||!key(r.grip_slot,slots[grip].id))return false;
    const auto *policy=staged_policy(l,actor,t,work->primary_slot,grip);
    if(!policy||!inventory_carrier_valid(l->stock,t.owner,actor,t.carrier))return false;
    r.tool_id=work->tool_id;r.ground_id=work->ground_id;
    GroundStackView actual{};
    r.ground_stale=work->ground_id&&!pending_ground(l,*work,&actual);
    if(r.ground_stale&&t.phase!=LOGISTICS_PAUSED)return false;
    if(t.phase==LOGISTICS_PICKUP_RECOVERING){r.retired_x=work->pickup_x;r.retired_z=work->pickup_z;}
    if(!staged_custody_valid(l,actor,t,*work,*policy))return false;
    // Contact commits are presentation-only; inventory is already committed
    // by the save boundary. Reload cannot replay the previous contact sound.
    r.commit_tick=0;r.commit_amount=0;r.commit_kind=LOGISTICS_COMMIT_NONE;r.commit_depleted=false;
    return true;
}
bool capture_physical_task(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,LogisticsCheckpointRow &r){
    if(t.kind!=LOGISTICS_HAUL)return capture_staged(l,actor,t,r);
    // V3/V4 already carry the real authored grip key. A direct Haul
    // has no extraction tool or pending ground contact; no extra fields.
    const auto *work=get<PhysicalGroundWork>(l,actor,l->ground_work);
    if((work&&(work->tool_id||work->ground_id||work->ground_revision))||t.carrier.endpoint.container!=actor||
       t.carrier.mount_slot!=inventory_no_item||!inventory_carrier_valid(l->stock,t.owner,actor,t.carrier))return false;
    const InventoryEquipmentSlot *slots{};uint32_t count{};const auto grip=t.carrier.endpoint.slot;
    if(!inventory_equipment_layout(l->stock,actor,&slots,&count)||grip>=count||!inventory_slot_accepts(l->stock,actor,grip,t.resource)||
       !key(r.grip_slot,slots[grip].id))return false;
    uint64_t held{};
    const bool active=t.phase!=LOGISTICS_PAUSED&&(t.phase!=LOGISTICS_COMPLETE||t.release_pending);
    if(active&&(!inventory_endpoint_quantity(l->stock,t.carrier.endpoint,t.resource,&held)||held<t.loaded))return false;
    // The authoritative load has already changed; do not replay a contact.
    r.commit_tick=0;r.commit_amount=0;r.commit_kind=LOGISTICS_COMMIT_NONE;r.commit_depleted=false;
    return true;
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
    const bool physical=world_physical_inventory(w,actor);
    if(physical&&!capture_physical_task(l,actor,t,r))return false;
    return route_monitor_checkpoint_capture(r,*m,map_revision(w.map),t.progress,t.failed_access)&&
        schema::schema_value_valid(physical?physical_logistics_checkpoint_schema:logistics_checkpoint_schema,&r)&&r.commit_tick<=l->tick_id;
}
struct NativeTask {ecs::EcsEntity actor;LogisticsTask task;PhysicalGroundWork work{};};
struct NativeRecipe {ecs::EcsEntity building;RecipeTask task;};
bool mark(uint64_t *bits,uint32_t index,uint32_t count){
    if(index>=count)return false;
    const auto bit=UINT64_C(1)<<(index%64);
    if(bits[index/64]&bit)return false;
    bits[index/64]|=bit;return true;
}
bool decode_task(const Logistics *l,const LogisticsCheckpointRow &r,uint64_t tick,NativeTask *out,uint64_t *reserved){
    const auto &w=*l->world;NativeTask n{};auto &t=n.task;
    if(!schema::schema_value_valid(l->world->content->physical_inventory_profile?physical_logistics_checkpoint_schema:logistics_checkpoint_schema,&r)||r.commit_tick>tick||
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
    const bool physical=world_physical_inventory(w,n.actor);
    if(physical!=bool(r.grip_slot[0]))return false;
    const InventoryWorkSupport *policy=nullptr;
    if(physical){
        const InventoryEquipmentSlot *slots{};uint32_t count{},grip{};
        if(!inventory_equipment_layout(l->stock,n.actor,&slots,&count)||!slot_index(slots,count,r.grip_slot,&grip))return false;
        t.carrier={{n.actor,grip},inventory_no_item};
        if(!inventory_carrier_valid(l->stock,t.owner,n.actor,t.carrier)||!inventory_slot_accepts(l->stock,n.actor,grip,t.resource))return false;
        if(!r.tool_id){if(t.kind!=LOGISTICS_HAUL)return false;}
        else{
            uint32_t primary{};
            if(!get<PhysicalGroundWork>(l,n.actor,l->ground_work)||!slot_index(slots,count,r.primary_slot,&primary)||
               !(policy=staged_policy(l,n.actor,t,primary,grip)))return false;
            n.work.tool_id=r.tool_id;n.work.primary_slot=primary;n.work.ground_id=r.ground_id;
            if(r.ground_id){
                GroundStackView actual{};const auto ground=world_resolve_identity(w,r.ground_id);
                if(ground.generation&&(!inventory_ground_stack_view(l->stock,ground,&actual)||actual.amount.resource!=t.resource))return false;
                if(!r.ground_stale){
                    if(!ground.generation)return false;
                    n.work.ground_revision=actual.revision;
                }
            } // explicit stale stays revision zero even if same stable ID is live.
            if(t.phase==LOGISTICS_PICKUP_RECOVERING){
                n.work.pickup_x=r.retired_x;n.work.pickup_z=r.retired_z;
                n.work.pickup_duration=policy->pickup_ns;n.work.pickup_recovery=policy->pickup_recovery_ns;
            }
        }
    }
    if(r.route_link==route_current){if(!m->route.generation)return false;t.route=m->route;}
    else if(r.route_link==route_detached)t.route={UINT32_MAX,1}; // unequal native old route, never a reconstructed cache slot
    if(policy&&!staged_custody_valid(l,n.actor,t,n.work,*policy))return false;
    const bool active=t.phase!=LOGISTICS_PAUSED&&(t.phase!=LOGISTICS_COMPLETE||t.release_pending);
    if(active){
        if(!actor_owned(l,n.actor,t.owner)||!building_owned(l,t.storage,t.owner)||!inventory_has_container(l->stock,t.storage)||
           (r.route_link==route_detached&&m->route.generation))return false;
        const bool to_storage=t.phase==LOGISTICS_TO_STORAGE||t.phase==LOGISTICS_DELIVERING||(t.release_pending&&t.release_storage);
        LogisticsAccess access{};
        const bool ground_phase=physical&&(t.phase==LOGISTICS_PICKING_GROUND||t.phase==LOGISTICS_PICKUP_RECOVERING);
        if(!ground_phase&&!(to_storage?storage_point(l,t,&access):source_point(l,t,&access)))return false;
        if(t.kind==LOGISTICS_HAUL){
            if(!to_storage&&(!building_owned(l,t.deposit,t.owner)||!inventory_has_container(l->stock,t.deposit)))return false;
            uint64_t quantity{};
            const auto carrier=physical?t.carrier.endpoint:InventoryEndpoint{n.actor,inventory_no_item};
            if(!inventory_endpoint_quantity(l->stock,carrier,t.resource,&quantity)||t.loaded>quantity||
               ((t.phase==LOGISTICS_TO_STORAGE||t.phase==LOGISTICS_DELIVERING)&&!t.loaded)||
               ((t.phase==LOGISTICS_TO_SOURCE||t.phase==LOGISTICS_LOADING)&&t.loaded))return false;
        }
        if(!ground_phase&&(travelling(t.phase)||t.release_pending)){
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
        }else if(!ground_phase){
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
bool pool_size(const Logistics *l,ecs::EcsComponent component,uint32_t *out){
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus rc{};uint32_t n=0;
    if(ecs::ecs_query_begin(l->world->ecs,{&component,1},{},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){if(b.count>UINT32_MAX-n)return false;n+=b.count;}
    if(rc!=ecs::ECS_END)return false;
    *out=n;return true;
}
bool empty_pool(const Logistics *l,ecs::EcsComponent component){uint32_t n{};return pool_size(l,component,&n)&&!n;}
}
const schema::Schema logistics_checkpoint_schema{"veinbash.save.logistics","Logistics checkpoint",fields,nullptr,
    {sizeof(LogisticsCheckpointRow),alignof(LogisticsCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,task_valid,1};
const schema::Schema physical_logistics_checkpoint_schema{"veinbash.save.logistics.physical","Physical logistics checkpoint",physical_fields.entries,nullptr,
    {sizeof(LogisticsCheckpointRow),alignof(LogisticsCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(physical_fields.entries)/sizeof(*fields)),false,physical_task_valid,1};
const schema::Schema recipe_checkpoint_schema{"veinbash.save.recipe","Recipe checkpoint",recipe_fields,nullptr,
    {sizeof(RecipeCheckpointRow),alignof(RecipeCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(recipe_fields)/sizeof(*recipe_fields)),false,recipe_valid,1};
bool logistics_checkpoint_physical_boundary(const Logistics *l){
    if(!l||l->failed||l->contact_count)return false;
    if(l->ground_work==UINT32_MAX)return true;
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus rc{};
    if(ecs::ecs_query_begin(l->world->ecs,{&l->ground_work,1},{},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *work=static_cast<const PhysicalGroundWork *>(ecs::ecs_batch_column_const(&b,l->ground_work,&stride));
        if(!work||stride!=sizeof(PhysicalGroundWork))return false;
        for(uint32_t i=0;i<b.count;++i)
            if((work[i].tool_id||work[i].ground_id||work[i].ground_revision)&&!get<LogisticsTask>(l,b.entities[i],l->task))return false;
    }
    return rc==ecs::ECS_END;
}
bool logistics_checkpoint_size(const Logistics *l,uint32_t *tasks,uint32_t *recipes){
    return l&&tasks&&recipes&&pool_size(l,l->task,tasks)&&pool_size(l,l->recipe,recipes);
}
bool logistics_checkpoint_collect(const Logistics *l,LogisticsCheckpointRow *tasks,uint32_t tc,uint32_t *tn,
                                  RecipeCheckpointRow *recipes,uint32_t rc,uint32_t *rn,uint64_t *tick){
    if(tn)*tn=0;
    if(rn)*rn=0;
    if(!l||!tn||!rn||!tick||(l->world->content->physical_inventory_profile&&!logistics_checkpoint_physical_boundary(l))||!l->sealed||l->failed||!world_identity_enabled(*l->world)||(tc&&!tasks)||(rc&&!recipes))return false;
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
    if(!l||(l->world->content->physical_inventory_profile&&(!logistics_checkpoint_physical_boundary(l)))||l->sealed||l->failed||l->tick_id||tick==UINT64_MAX||(tn&&!tasks)||(rn&&!recipes)||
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
    for(uint32_t i=0;i<tn&&ok;++i){
        ok=ecs::ecs_add(w.ecs,nt[i].actor,l->task,&nt[i].task)==ecs::ECS_OK;
        if(ok&&nt[i].work.tool_id){
            auto *work=mut<PhysicalGroundWork>(l,nt[i].actor,l->ground_work);
            if(!work)ok=false;else *work=nt[i].work;
        }
    }
    for(uint32_t i=0;i<rn&&ok;++i)ok=ecs::ecs_add(w.ecs,nr[i].building,l->recipe,&nr[i].task)==ecs::ECS_OK;
    if(ok){l->tick_id=tick;l->sealed=true;}
    free(nr);free(nt);free(seen);return ok;
}
bool logistics_checkpoint_claim(const Logistics *l,CheckpointComponents m){return l&&inventory_checkpoint_claim(l->stock,m)&&checkpoint_claim(m,l->task)&&checkpoint_claim(m,l->recipe)&&checkpoint_claim(m,l->deposit_index)&&
    (l->ground_work==UINT32_MAX||checkpoint_claim(m,l->ground_work));}
}
