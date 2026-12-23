#include "simulation/economy/logistics.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>

namespace veingine::examples::veinbash {
struct Logistics {
    World *world;
    Actors *actors;
    const EconomyDefinitions *defs;
    InventoryLedger *stock;
    ecs::EcsEntity *deposits;
    ecs::EcsComponent deposit_index, task, recipe;
    bool sealed,failed;
    uint64_t tick_id;
};
namespace {
template <typename T> const T *get(const Logistics *l, ecs::EcsEntity e, ecs::EcsComponent c) {
    return static_cast<const T *>(ecs::ecs_get_const(l->world->ecs, e, c));
}
template <typename T> T *mut(Logistics *l, ecs::EcsEntity e, ecs::EcsComponent c) {
    return static_cast<T *>(ecs::ecs_get(l->world->ecs, e, c));
}
bool live_owner(const Logistics *l, ecs::EcsEntity owner) {
    return ecs::ecs_has(l->world->ecs, owner, l->world->player);
}
bool actor_owned(const Logistics *l,ecs::EcsEntity actor,ecs::EcsEntity owner){
    return world_motion(*l->world,actor)&&world_alive(*l->world,actor)&&world_owner(*l->world,actor)==owner&&live_owner(l,owner);
}
const BuildingView *building_owned(const Logistics *l,ecs::EcsEntity b,ecs::EcsEntity owner,BuildingView *out){
    const auto *v=world_building_view(*l->world,b,out);
    return v&&world_alive(*l->world,b)&&v->owner==owner&&live_owner(l,owner)&&v->definition<l->defs->building_count?v:nullptr;
}
bool building_owned(const Logistics *l,ecs::EcsEntity b,ecs::EcsEntity owner){BuildingView view{};return building_owned(l,b,owner,&view)!=nullptr;}
LogisticsStatus status(InventoryStatus s) {
    switch (s) {
    case INVENTORY_OK:
        return LOGISTICS_OK;
    case INVENTORY_STALE:
        return LOGISTICS_STALE;
    case INVENTORY_OWNER:
        return LOGISTICS_OWNER;
    case INVENTORY_TOOL:
        return LOGISTICS_TOOL;
    case INVENTORY_INSUFFICIENT:
        return LOGISTICS_INSUFFICIENT;
    case INVENTORY_CAPACITY:
        return LOGISTICS_CAPACITY;
    case INVENTORY_LIMIT:
        return LOGISTICS_LIMIT;
    default:
        return LOGISTICS_INVALID;
    }
}
LogisticsStatus route_status(ActorStatus s) {
    switch (s) {
    case ACTORS_OK:
        return LOGISTICS_OK;
    case ACTORS_NO_PATH:
        return LOGISTICS_NO_PATH;
    case ACTORS_LIMIT:
        return LOGISTICS_LIMIT;
    case ACTORS_OCCUPIED:
        return LOGISTICS_BLOCKED;
    default:
        return LOGISTICS_INVALID;
    }
}
bool has_tool(const Logistics *l, ecs::EcsEntity actor, uint32_t tool) {
    if (tool == inventory_no_tool)
        return true;
    InventoryTotals totals{};
    uint64_t quantity{};
    return inventory_totals(l->stock, actor, &totals) && totals.equipped == tool &&
           inventory_quantity(l->stock, actor, tool, &quantity) && quantity > 0;
}
bool deposit_point(const Logistics *l, const LogisticsTask &t, LogisticsAccess *p) {
    const auto *index = get<uint32_t>(l, t.deposit, l->deposit_index);
    return index&&*index==t.deposit_index&&*index<l->defs->deposit_count&&
           logistics_deposit_entity(l,*index)==t.deposit&&logistics_deposit_access(l,*index,p);
}
bool building_access(const InteractionAccess &def,const scene::Transform &tr,LogisticsAccess *p){
    // Building placement is currently unrotated. Use actual local transform
    // for author-defined access offset even when a client later rotates it.
    scene::Matrix4 m{};
    if (!scene::transform_matrix(tr, &m))
        return false;
    const auto target = scene::transform_point(m, {def.offset_x, 0, def.offset_z});
    if (!isfinite(target.x) || !isfinite(target.z) || !isfinite(def.range) || def.range <= 0)
        return false;
    *p = {target.x, target.z, def.range};
    return true;
}
bool building_point(const Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity entity, LogisticsAccess *p) {
    const auto *tr=get<scene::Transform>(l,entity,l->world->scene.local);
    const auto *access=world_interaction_access(*l->world,entity);
    return live_owner(l,owner)&&world_owner(*l->world,entity)==owner&&world_alive(*l->world,entity)&&tr&&access&&building_access(*access,*tr,p);
}
bool storage_point(const Logistics *l, const LogisticsTask &t, LogisticsAccess *p) {
    return building_point(l, t.owner, t.storage, p);
}
bool source_point(const Logistics *l, const LogisticsTask &t, LogisticsAccess *p) {
    return t.kind == LOGISTICS_HAUL ? building_point(l, t.owner, t.deposit, p) : deposit_point(l, t, p);
}
LogisticsPhase source_travel(const LogisticsTask &t) {
    return t.kind == LOGISTICS_HAUL ? LOGISTICS_TO_SOURCE : LOGISTICS_TO_DEPOSIT;
}
LogisticsPhase source_work(const LogisticsTask &t) {
    return t.kind == LOGISTICS_HAUL ? LOGISTICS_LOADING : LOGISTICS_EXTRACTING;
}
bool near(const Logistics *l, ecs::EcsEntity actor, LogisticsAccess p) {
    const auto *tr = get<scene::Transform>(l, actor, l->world->scene.local);
    if (!tr)
        return false;
    const double x = double(tr->translation.x) - p.x, z = double(tr->translation.z) - p.z;
    return x * x + z * z <= double(p.range) * p.range;
}
void pause(LogisticsTask &t, LogisticsStatus s) {
    t.phase = LOGISTICS_PAUSED;
    t.status = s;
    t.elapsed_ns = 0;
    t.queued_access=false;t.release_pending=false;
}
bool stop_owned_route(Logistics *l, ecs::EcsEntity actor, const LogisticsTask &t) {
    const auto *m = get<MoveOrder>(l, actor, l->world->movement);
    if (!m || (m->route != t.route))
        return false;
    return actors_stop(l->actors, t.owner, &actor, 1) == ACTORS_OK;
}
LogisticsStatus start_route(Logistics *l, ecs::EcsEntity actor, LogisticsTask &t, bool storage) {
    LogisticsAccess p{};
    if (!(storage ? storage_point(l, t, &p) : source_point(l, t, &p))) {
        stop_owned_route(l,actor,t);pause(t, LOGISTICS_STALE);return t.status;
    }
    t.elapsed_ns=0;t.status=LOGISTICS_OK;t.queued_access=false;t.progress={};t.failed_access={};
    if (near(l, actor, p)) {
        if (actors_stop(l->actors, t.owner, &actor, 1) != ACTORS_OK) {
            pause(t, LOGISTICS_STALE);return t.status;
        }
        t.route = {};
        t.phase = storage ? LOGISTICS_DELIVERING : source_work(t);
        return LOGISTICS_OK;
    }
    const auto result=actors_move_access(l->actors,t.owner,actor,p.x,p.z,p.range);
    t.phase=storage?LOGISTICS_TO_STORAGE:source_travel(t);
    if(result==ACTORS_OK){
        t.route=get<MoveOrder>(l,actor,l->world->movement)->route;
        return LOGISTICS_OK;
    }
    if((result==ACTORS_OCCUPIED||result==ACTORS_LIMIT)&&l->defs->blocked_retry_ns){
        // Do not hold the previous warehouse/deposit's interaction slot
        // while waiting for the next one. Physically approach a distinct
        // staging cell outside the target circle, then retry reservation.
        t.queued_access=true;t.status=route_status(result);
        LogisticsAccess previous{};
        const bool at_previous=(storage?source_point(l,t,&previous):storage_point(l,t,&previous))&&near(l,actor,previous);
        if(actors_leave_access(l->actors,t.owner,actor,p.x,p.z,p.range,
             previous.x,previous.z,at_previous?previous.range:0)==ACTORS_OK){
            t.route=get<MoveOrder>(l,actor,l->world->movement)->route;
        }else{
            if(actors_stop(l->actors,t.owner,&actor,1)!=ACTORS_OK){pause(t,LOGISTICS_STALE);return t.status;}
            t.route={};
        }
        return LOGISTICS_OK; // accepted order, explicit waiting state; no remote work
    }
    stop_owned_route(l,actor,t);pause(t,route_status(result));return t.status;
}
uint64_t elapsed(uint64_t a, uint64_t b) { return b > UINT64_MAX - a ? UINT64_MAX : a + b; }
uint64_t min(uint64_t a, uint64_t b) { return a < b ? a : b; }
void release_access(Logistics *l,ecs::EcsEntity actor,LogisticsTask &t,LogisticsAccess p){
    const auto result=actors_leave_access(l->actors,t.owner,actor,p.x,p.z,p.range);
    t.elapsed_ns=0;t.progress={};
    if(result==ACTORS_OK){
        t.route=get<MoveOrder>(l,actor,l->world->movement)->route;
        t.release_pending=true;t.status=LOGISTICS_OK;
    }else{
        t.route={};t.release_pending=l->defs->blocked_retry_ns!=0;
        t.status=result==ACTORS_LIMIT?LOGISTICS_LIMIT:LOGISTICS_BLOCKED;
    }
}
void finish_work(Logistics *l,ecs::EcsEntity actor,LogisticsTask &t,bool storage,bool release){
    t.phase=LOGISTICS_COMPLETE;t.status=LOGISTICS_OK;t.route={};t.queued_access=false;
    t.release_pending=false;t.release_storage=storage;t.elapsed_ns=0;
    LogisticsAccess p{};
    if(release&&(storage?storage_point(l,t,&p):source_point(l,t,&p))&&near(l,actor,p))
        release_access(l,actor,t,p);
}
void tick_release(Logistics *l,ecs::EcsEntity actor,LogisticsTask &t,uint64_t dt){
    if(!t.release_pending)return;
    LogisticsAccess p{};
    const auto *m=get<MoveOrder>(l,actor,l->world->movement);
    auto done=[&](){t.release_pending=false;t.route={};t.elapsed_ns=0;t.status=LOGISTICS_OK;};
    if(!actor_owned(l,actor,t.owner)||!m||!(t.release_storage?storage_point(l,t,&p):source_point(l,t,&p))){
        stop_owned_route(l,actor,t);t.release_pending=false;t.status=LOGISTICS_STALE;return;
    }
    if(t.route.generation){
        if((m->route != t.route)){
            // Arrival or an explicit player/caller stop/new order both end
            // our responsibility; never override a newly accepted move.
            done();return;
        }
        const bool stalled=l->defs->blocked_retry_ns?
            actors_route_stalled(l->actors,actor,dt,l->defs->blocked_retry_ns,&t.progress):
            (m->state==MOVE_BLOCKED||m->state==MOVE_NO_PATH||m->state==MOVE_STALE);
        if(!stalled)return;
        if(!stop_owned_route(l,actor,t)){done();return;}
        t.route={};t.elapsed_ns=0;
        if(!near(l,actor,p)){done();return;}
        if(!l->defs->blocked_retry_ns){t.release_pending=false;t.status=LOGISTICS_BLOCKED;return;}
        release_access(l,actor,t,p);return;
    }
    if(m->route.generation||m->state!=MOVE_IDLE||!near(l,actor,p)){done();return;}
    t.elapsed_ns=elapsed(t.elapsed_ns,dt);
    if(t.elapsed_ns>=l->defs->blocked_retry_ns)release_access(l,actor,t,p);
}

uint64_t available(const Logistics *l, ecs::EcsEntity e, uint32_t resource) {
    uint64_t room{};
    return inventory_available(l->stock,e,resource,&room)?room:0;
}
uint64_t cargo(const Logistics *l, ecs::EcsEntity actor, uint32_t res) {
    uint64_t q{};
    if (!inventory_quantity(l->stock, actor, res, &q))
        return 0;
    InventoryTotals totals{};
    // Never deliver the single equipped item if its resource also happens
    // to be the deposited resource.
    if (q && inventory_totals(l->stock, actor, &totals) && totals.equipped == res)
        --q;
    return q;
}
bool haul_amount_valid(const Logistics *l, const LogisticsTask &t) {
    return t.requested && t.resource < l->world->content->resource_count &&
           t.delivered <= t.requested && t.loaded <= t.requested - t.delivered;
}
LogisticsStatus resume_haul(Logistics *l, ecs::EcsEntity actor, LogisticsTask &t) {
    if (!haul_amount_valid(l, t)) {
        pause(t, LOGISTICS_INVALID);
        return t.status;
    }
    InventoryTotals totals{};
    if (!actor_owned(l, actor, t.owner) || !building_owned(l, t.storage, t.owner) ||
        !inventory_totals(l->stock, actor, &totals) || !inventory_totals(l->stock, t.storage, &totals)) {
        pause(t, LOGISTICS_STALE);
        return t.status;
    }
    if (t.loaded) {
        // Only units actually picked up by this order count toward delivery.
        // External inventory mutations can interrupt it, never create cargo.
        if (cargo(l, actor, t.resource) < t.loaded) {
            pause(t, LOGISTICS_INTERRUPTED);
            return t.status;
        }
        // A vanished source need not prevent safe delivery of an existing
        // physical load. Revalidate it before attempting another trip.
        return start_route(l, actor, t, true);
    }
    if (t.delivered == t.requested) {
        finish_work(l,actor,t,true,true);
        return LOGISTICS_OK;
    }
    if (!building_owned(l, t.deposit, t.owner) || !inventory_totals(l->stock, t.deposit, &totals)) {
        pause(t, LOGISTICS_STALE);
        return t.status;
    }
    if (!cargo(l, t.deposit, t.resource)) {
        pause(t, LOGISTICS_INSUFFICIENT);
        return t.status;
    }
    if (!available(l, actor, t.resource)) {
        pause(t, LOGISTICS_CAPACITY);
        return t.status;
    }
    return start_route(l, actor, t, false);
}
void tick_haul_work(Logistics *l, ecs::EcsEntity actor, LogisticsTask &t, bool storage) {
    if (!haul_amount_valid(l, t)) {
        pause(t, LOGISTICS_INVALID);
        return;
    }
    if (storage) {
        if (!t.loaded || cargo(l, actor, t.resource) < t.loaded) {
            pause(t, LOGISTICS_INTERRUPTED);
            return;
        }
        const uint64_t amount = min(t.loaded, available(l, t.storage, t.resource));
        if (!amount) {
            pause(t, LOGISTICS_CAPACITY);
            return;
        }
        const auto result = status(inventory_transfer(l->stock, t.owner, actor, t.storage, {t.resource, amount}));
        if (result != LOGISTICS_OK) {
            pause(t, result);
            return;
        }
        t.commit={l->tick_id,amount,LOGISTICS_COMMIT_DROP,false};
        t.loaded -= amount;
        t.delivered += amount;
        if (t.loaded) {
            pause(t, LOGISTICS_CAPACITY);
            return;
        }
        resume_haul(l, actor, t);
        return;
    }
    if (t.loaded || t.delivered == t.requested) {
        pause(t, LOGISTICS_INVALID);
        return;
    }
    uint64_t source_stock{};
    if (!inventory_quantity(l->stock, t.deposit, t.resource, &source_stock)) {
        pause(t, LOGISTICS_STALE);
        return;
    }
    const uint64_t eligible = cargo(l, t.deposit, t.resource);
    if (!eligible) {
        pause(t, source_stock ? LOGISTICS_TOOL : LOGISTICS_INSUFFICIENT);
        return;
    }
    const uint64_t room = available(l, actor, t.resource);
    if (!room) {
        pause(t, LOGISTICS_CAPACITY);
        return;
    }
    const uint64_t amount = min(t.requested - t.delivered, min(eligible, room));
    // Stock is checked at the access point, not reserved at assignment. Other
    // actors/recipes may have consumed it while the carrier was travelling.
    const auto result = status(inventory_transfer(l->stock, t.owner, t.deposit, actor, {t.resource, amount}));
    if (result != LOGISTICS_OK) {
        pause(t, result);
        return;
    }
    t.commit={l->tick_id,amount,LOGISTICS_COMMIT_PICKUP,false};
    t.loaded = amount;
    start_route(l, actor, t, true);
}
LogisticsStatus resume(Logistics *l, ecs::EcsEntity actor, LogisticsTask &t) {
    if (t.kind == LOGISTICS_HAUL)
        return resume_haul(l, actor, t);
    if (!actor_owned(l, actor, t.owner) || !building_owned(l, t.storage, t.owner)) {
        pause(t, LOGISTICS_STALE);
        return t.status;
    }
    LogisticsAccess p{};
    if (!deposit_point(l, t, &p)) {
        pause(t, LOGISTICS_STALE);
        return t.status;
    }
    uint64_t left{};
    if (!inventory_deposit_remaining(l->stock, t.deposit, &left)) {
        pause(t, LOGISTICS_STALE);
        return t.status;
    }
    const auto &d = l->defs->deposits[t.deposit_index];
    const uint64_t carried = cargo(l, actor, d.resource);
    if (carried && (!left || !available(l, actor, d.resource) || !has_tool(l, actor, d.required_tool)))
        return start_route(l, actor, t, true);
    if (!left) {
        const bool released_from_storage=t.phase==LOGISTICS_DELIVERING;
        const bool actual_work=released_from_storage||t.phase==LOGISTICS_EXTRACTING;
        finish_work(l,actor,t,released_from_storage,actual_work);
        return LOGISTICS_OK;
    }
    if (!has_tool(l, actor, d.required_tool)) {
        pause(t, LOGISTICS_TOOL);
        return t.status;
    }
    if (!available(l, actor, d.resource)) {
        pause(t, LOGISTICS_CAPACITY);
        return t.status;
    }
    return start_route(l, actor, t, false);
}
void tick_task(Logistics *l, ecs::EcsEntity actor, LogisticsTask &t, uint64_t dt) {
    if(t.phase==LOGISTICS_COMPLETE){tick_release(l,actor,t,dt);return;}
    if(t.phase==LOGISTICS_PAUSED)return;
    if (!actor_owned(l, actor, t.owner) || !building_owned(l, t.storage, t.owner)) {
        stop_owned_route(l, actor, t);
        pause(t, LOGISTICS_STALE);
        return;
    }
    LogisticsAccess p{};
    const bool storage = t.phase == LOGISTICS_TO_STORAGE || t.phase == LOGISTICS_DELIVERING;
    if (!(storage ? storage_point(l, t, &p) : source_point(l, t, &p))) {
        stop_owned_route(l, actor, t);
        pause(t, LOGISTICS_STALE);
        return;
    }
    const auto *m = get<MoveOrder>(l, actor, l->world->movement);
    const bool travelling=t.phase==LOGISTICS_TO_STORAGE||t.phase==source_travel(t);
    if(!m){pause(t,LOGISTICS_INTERRUPTED);return;}
    if(travelling&&t.queued_access){
        if(!t.route.generation){
            if(m->route.generation||m->state!=MOVE_IDLE){pause(t,LOGISTICS_INTERRUPTED);return;}
            t.elapsed_ns=elapsed(t.elapsed_ns,dt);
            if(t.elapsed_ns>=l->defs->blocked_retry_ns)resume(l,actor,t);
            return;
        }
        if(m->state==MOVE_ARRIVED&&!m->route.generation){
            if(actors_stop(l->actors,t.owner,&actor,1)!=ACTORS_OK){pause(t,LOGISTICS_INTERRUPTED);return;}
            t.route={};t.elapsed_ns=0;return;
        }
        if((m->route != t.route)){pause(t,LOGISTICS_INTERRUPTED);return;}
        if(actors_route_stalled(l->actors,actor,dt,l->defs->blocked_retry_ns,&t.progress)){
            if(!stop_owned_route(l,actor,t)){pause(t,LOGISTICS_INTERRUPTED);return;}
            t.route={};t.elapsed_ns=0;t.progress={};
        }
        return; // queue movement/wait never counts as extraction/delivery
    }
    const bool arrived_here=travelling&&m->state==MOVE_ARRIVED&&!m->route.generation&&near(l,actor,p);
    if((m->route != t.route)&&!arrived_here){pause(t,LOGISTICS_INTERRUPTED);return;}
    if(arrived_here)t.route={};
    if(travelling){
        if(arrived_here){
            // Use the actually reserved slot, not the first point barely
            // inside the circle: prevents one worker stopping on the route
            // to another worker's distinct reserved slot.
            if(!stop_owned_route(l,actor,t)){pause(t,LOGISTICS_INTERRUPTED);return;}
            t.route={};t.phase=storage?LOGISTICS_DELIVERING:source_work(t);t.elapsed_ns=0;t.status=LOGISTICS_OK;
        }else if(m->state==MOVE_ARRIVED){stop_owned_route(l,actor,t);pause(t,LOGISTICS_BLOCKED);}
        else {
            const bool unavailable=m->state==MOVE_NO_PATH||m->state==MOVE_STALE;
            const bool stalled=l->defs->blocked_retry_ns?
                actors_route_stalled(l->actors,actor,dt,l->defs->blocked_retry_ns,&t.progress):
                m->state==MOVE_BLOCKED;
            if(unavailable||stalled){
                if(l->defs->blocked_retry_ns&&!actors_access_target_available(l->actors,actor,p.x,p.z,p.range)){
                    const auto result=actors_retry_access(l->actors,t.owner,actor,p.x,p.z,p.range,&t.failed_access);
                    if(result==ACTORS_OK){
                        t.route=get<MoveOrder>(l,actor,l->world->movement)->route;t.progress={};t.elapsed_ns=0;t.status=LOGISTICS_OK;
                        return;
                    }
                    // If the whole access circle is occupied, the ordinary
                    // physical staging order releases the previous slot.
                    if(result==ACTORS_OCCUPIED&&!actors_access_target_available(l->actors,actor,p.x,p.z,p.range)){
                        start_route(l,actor,t,storage);return;
                    }
                }
                stop_owned_route(l,actor,t);pause(t,unavailable?LOGISTICS_NO_PATH:LOGISTICS_BLOCKED);
            }
        }
        return;
    }
    if (!near(l, actor, p) || m->state != MOVE_IDLE) {
        pause(t, LOGISTICS_INTERRUPTED);
        return;
    }
    // Loading and unloading are actual timed work while stationary at
    // the access point. No inventory changes before the authored dwell;
    // a move, cancel or interrupted access resets elapsed in normal logic.
    if(storage||t.kind==LOGISTICS_HAUL){
        t.elapsed_ns=elapsed(t.elapsed_ns,dt);
        if(t.elapsed_ns<l->defs->handling_ns)return;
    }
    if (t.kind == LOGISTICS_HAUL) {
        tick_haul_work(l, actor, t, storage);
        return;
    }
    const auto &d = l->defs->deposits[t.deposit_index];
    if (storage) {
        const uint64_t carried = cargo(l, actor, d.resource);
        const uint64_t transfer = min(carried, available(l, t.storage, d.resource));
        if (carried && !transfer) {
            pause(t, LOGISTICS_CAPACITY);
            return;
        }
        if (transfer) {
            const auto s =
                status(inventory_transfer(l->stock, t.owner, actor, t.storage, {d.resource, transfer}));
            if (s != LOGISTICS_OK) {
                pause(t, s);
                return;
            }
            t.commit={l->tick_id,transfer,LOGISTICS_COMMIT_DROP,false};
        }
        if (cargo(l, actor, d.resource)) {
            pause(t, LOGISTICS_CAPACITY);
            return;
        }
        resume(l, actor, t);
        return;
    }
    uint64_t left{};
    if (!inventory_deposit_remaining(l->stock, t.deposit, &left)) {
        pause(t, LOGISTICS_STALE);
        return;
    }
    if (!has_tool(l, actor, d.required_tool)) {
        pause(t, LOGISTICS_TOOL);
        return;
    }
    uint64_t room = available(l, actor, d.resource);
    if (!left || !room) {
        resume(l, actor, t);
        return;
    }
    t.elapsed_ns = elapsed(t.elapsed_ns, dt);
    const uint64_t amount = min(t.elapsed_ns / d.work_ns, min(left, room));
    if (!amount)
        return;
    // Use the source entity's exact installed rectangle rather than the
    // authored coordinates. Prepare before changing stock, publish after
    // successful inventory transfer (which never touches terrain).
    const auto *stamp=world_placed_footprint(*l->world,t.deposit);
    const bool release=amount==left&&stamp&&stamp->active;MapOccupancyChange tx{};
    if(release&&!world_prepare_occupancy_release(*l->world,t.deposit,&tx)){
        pause(t,LOGISTICS_INVALID);return;
    }
    const auto s = status(inventory_extract(l->stock, t.owner, actor, t.deposit, amount));
    if(s!=LOGISTICS_OK){pause(t,s);return;}
    if(release&&!world_commit_occupancy_release(*l->world,t.deposit,tx)){
        // Owner-thread contract: no terrain mutation during inventory_extract.
        // Fail-stop the match if a broken invariant invalidates the prepared stamp.
        l->failed=true;pause(t,LOGISTICS_INVALID);return;
    }
    t.commit={l->tick_id,amount,LOGISTICS_COMMIT_EXTRACT,amount==left};
    t.elapsed_ns -= amount * d.work_ns;
    if (amount == left || !available(l, actor, d.resource))
        resume(l, actor, t);
}
bool recipe_inputs(const Logistics *l, ecs::EcsEntity building, const EconomyRecipe &r) {
    for (uint32_t i = 0; i < r.input_count; ++i) {
        uint64_t q{};
        if (!inventory_quantity(l->stock, building, r.inputs[i].resource, &q) || q < r.inputs[i].quantity)
            return false;
    }
    return true;
}
void tick_recipe(Logistics *l, ecs::EcsEntity e, RecipeTask &t, uint64_t dt) {
    if (t.phase != RECIPE_RUNNING)
        return;
    BuildingView b_data{};const auto *b=building_owned(l, e, t.owner,&b_data);
    if (!b || t.recipe >= l->defs->recipe_count || l->defs->recipes[t.recipe].building != b->definition) {
        t.phase = RECIPE_PAUSED;
        t.status = LOGISTICS_STALE;
        t.elapsed_ns = 0;
        return;
    }
    if (!b->finished) {
        t.phase = RECIPE_PAUSED;
        t.status = LOGISTICS_BLOCKED;
        t.elapsed_ns = 0;
        return;
    }
    const auto &r = l->defs->recipes[t.recipe];
    if (!recipe_inputs(l, e, r)) {
        t.phase = RECIPE_PAUSED;
        t.status = LOGISTICS_INSUFFICIENT;
        t.elapsed_ns = 0;
        return;
    }
    t.elapsed_ns = min(elapsed(t.elapsed_ns, dt), r.duration_ns);
    if (t.elapsed_ns == r.duration_ns) {
        t.status = status(
            inventory_convert(l->stock, t.owner, e, r.inputs, r.input_count, r.outputs, r.output_count));
        t.phase = t.status == LOGISTICS_OK ? RECIPE_COMPLETE : RECIPE_PAUSED;
    }
}
LogisticsStatus assign_task(Logistics *l, ecs::EcsEntity actor, LogisticsTask t,bool *accepted) {
    auto *existing = mut<LogisticsTask>(l, actor, l->task);
    const bool inserted = !existing;
    if (inserted) {
        if (ecs::ecs_add(l->world->ecs, actor, l->task, &t) != ecs::ECS_OK)
            return LOGISTICS_LIMIT;
        existing = mut<LogisticsTask>(l, actor, l->task);
    }
    if (!existing || actors_stop(l->actors, t.owner, &actor, 1) != ACTORS_OK) {
        if (inserted)
            ecs::ecs_remove(l->world->ecs, actor, l->task);
        return LOGISTICS_INVALID;
    }
    // Existing load is ordinary physical inventory. Replacing/cancelling
    // a task cannot delete it; only the old order's accounting is replaced.
    *existing = t;
    if(accepted)*accepted=true;
    return resume(l, actor, *existing);
}
} // namespace
Logistics *logistics_create(World *w, Actors *actors, const EconomyDefinitions *d, InventoryConfig cfg) {
    if (!w || !w->ecs || !actors || !d || d->content != w->content ||
        d->actor_count != w->content->actor_count || d->building_count != w->content->building_count ||
        (d->actor_count && !d->actors) || (d->building_count && !d->buildings) ||
        (d->deposit_count && !d->deposits) || (d->recipe_count && !d->recipes) ||
        d->deposit_count > w->max_entities ||
        (d->deposit_count && sizeof(ecs::EcsEntity) > (SIZE_MAX - sizeof(Logistics)) / d->deposit_count))
        return nullptr;
    auto *l = static_cast<Logistics *>(
        calloc(1, sizeof(Logistics) + size_t(d->deposit_count) * sizeof(ecs::EcsEntity)));
    if (!l)
        return nullptr;
    l->world = w;
    l->actors = actors;
    l->defs = d;
    l->deposits = reinterpret_cast<ecs::EcsEntity *>(l + 1);
    l->stock = inventory_create(w->ecs,w->content,cfg,w->owner,w->inventory_capacity);
    if (!l->stock ||
        ecs::ecs_register(w->ecs, {sizeof(uint32_t), alignof(uint32_t), ecs::ECS_SPARSE},
                          &l->deposit_index) != ecs::ECS_OK ||
        ecs::ecs_register(w->ecs, {sizeof(LogisticsTask), alignof(LogisticsTask), ecs::ECS_SPARSE},
                          &l->task) != ecs::ECS_OK ||
        ecs::ecs_register(w->ecs, {sizeof(RecipeTask), alignof(RecipeTask), ecs::ECS_SPARSE}, &l->recipe) !=
            ecs::ECS_OK) {
        logistics_destroy(l);
        return nullptr;
    }
    for (uint32_t i = 0; i < d->deposit_count; ++i) {
        const auto &def = d->deposits[i];
        auto &e = l->deposits[i];
        if(def.object_index!=UINT32_MAX){
            if(def.object_index>=w->content->object_count||!w->content->objects||
               !w->content->objects[def.object_index].resource||
               !(e=world_map_object(*w,def.object_index)).generation){logistics_destroy(l);return nullptr;}
        }else{
            // Compatibility for explicitly authored free-standing source
            // placements; one native entity even without a map prop.
            scene::Transform tr{};float elevation{};uint32_t cell{};
            if(!map_sample(w->map,def.x,def.z,&elevation)||!map_world_to_cell(w->map,def.x,def.z,&cell)){
                logistics_destroy(l);return nullptr;
            }
            tr.translation={def.x,elevation,def.z};
            if(ecs::ecs_spawn(w->ecs,{&w->scene.local,1},&e)!=ecs::ECS_OK||
               ecs::ecs_set(w->ecs,e,w->scene.local,&tr)!=ecs::ECS_OK){logistics_destroy(l);return nullptr;}
        }
        if (!def.work_ns || !def.quantity || !isfinite(def.interact_range) || def.interact_range <= 0 ||
            ecs::ecs_add(w->ecs, e, l->deposit_index, &i) != ecs::ECS_OK ||
            inventory_add_deposit(l->stock, e, def.resource, def.quantity, def.required_tool) !=
                INVENTORY_OK) {
            logistics_destroy(l);
            return nullptr;
        }
    }
    return l;
}
void logistics_destroy(Logistics *l) {
    if (l) {
        inventory_destroy(l->stock);
        free(l);
    }
}
InventoryLedger *logistics_inventory(Logistics *l) { return l ? l->stock : nullptr; }
// Cold composition attachment: category is not inventory authority.
static InventoryStatus attach_inventory(Logistics *l,ecs::EcsEntity e,bool seed){
    const auto owner=world_owner(*l->world,e);
    if(!live_owner(l,owner)||!world_alive(*l->world,e))return INVENTORY_OWNER;
    const auto *definition=economy_prefab(*l->defs,world_prefab(*l->world,e));
    if(!definition)return INVENTORY_INVALID;
    const bool legacy=l->defs->source&&l->defs->source->version==1;
    const auto *cap=world_inventory_capacity(*l->world,e);
    if(!cap&&legacy)cap=definition->capacity;
    const bool has_cap=cap!=nullptr;const InventoryCapacity value=has_cap?*cap:InventoryCapacity{};
    const auto *access=world_interaction_access(*l->world,e);
    const bool add_access=!access&&legacy&&definition->access;
    if(add_access&&ecs::ecs_add(l->world->ecs,e,l->world->interaction_access,definition->access)!=ecs::ECS_OK)return INVENTORY_LIMIT;
    if(!has_cap){
        if(!definition->slot_count&&definition->equipped_tool==inventory_no_tool)return INVENTORY_OK;
        if(add_access)ecs::ecs_remove(l->world->ecs,e,l->world->interaction_access);
        return INVENTORY_INVALID;
    }
    auto result=inventory_attach(l->stock,e,owner,value,definition->slots,definition->slot_count);
    if(result!=INVENTORY_OK){if(add_access)ecs::ecs_remove(l->world->ecs,e,l->world->interaction_access);return result;}
    if(!seed)return INVENTORY_OK;
    result=inventory_seed_slots(l->stock,owner,e);
    if(result!=INVENTORY_OK||definition->equipped_tool==inventory_no_tool)return result;
    result=inventory_seed(l->stock,owner,e,{definition->equipped_tool,1});
    return result==INVENTORY_OK?inventory_equip(l->stock,owner,e,definition->equipped_tool):result;
}
InventoryStatus logistics_register_actor(Logistics *l,ecs::EcsEntity e){
    if(!l||l->sealed)return l?INVENTORY_SEALED:INVENTORY_INVALID;
    return actor_owned(l,e,world_owner(*l->world,e))?attach_inventory(l,e,true):INVENTORY_OWNER;
}
InventoryStatus logistics_register_recruited_actor(Logistics *l,ecs::EcsEntity e){
    if(!l||!l->sealed)return INVENTORY_INVALID;
    return actor_owned(l,e,world_owner(*l->world,e))?attach_inventory(l,e,false):INVENTORY_OWNER;
}
InventoryStatus logistics_register_building(Logistics *l,ecs::EcsEntity e){
    if(!l)return INVENTORY_INVALID;
    return building_owned(l,e,world_owner(*l->world,e))?attach_inventory(l,e,false):INVENTORY_OWNER;
}
bool logistics_storage_placement_clear(const Logistics *l, uint32_t definition, float x, float z) {
    if (!l || definition >= l->defs->building_count || !isfinite(x) || !isfinite(z))
        return false;
    const auto *map = l->world->map;
    const auto &content = *l->world->content;
    const auto &candidate = *content.buildings[definition];
    // Keep each physical deposit's occupied cell clear. This is common
    // authoritative placement preflight for HQ and construction, not a UI
    // check driven by stale authored coordinates.
    const float cell_size = map_cell_size(map);
    for (uint32_t i = 0; i < l->defs->deposit_count; ++i) {
        const auto &d=l->defs->deposits[i];
        // Harvestable object footprints are already checked by the actual
        // map overlay. Passable vegetation must not become an invisible wall.
        if(d.object_index!=UINT32_MAX)continue;
        uint64_t remaining{};
        if(!inventory_deposit_remaining(l->stock,l->deposits[i],&remaining))return false;
        if(!remaining)continue;
        const auto *tr = get<scene::Transform>(l, l->deposits[i], l->world->scene.local);
        uint32_t cell{};
        float dx{}, dz{};
        if (!tr || !map_world_to_cell(map, tr->translation.x, tr->translation.z, &cell) ||
            !map_cell_center(map, cell, &dx, &dz) ||
            map_footprints_share_cells(map, x, z, prefab_width(candidate), prefab_depth(candidate),
                                      dx, dz, cell_size, cell_size))
            return false;
    }
    // Storage paths are shared by all actors with cargo capacity. Match the
    // conservative square clearance used by the movement/flow field.
    float diameter = 0;
    for (uint32_t i = 0; i < l->defs->actor_count; ++i)
        if (l->defs->actors[i]->capacity)
            diameter = fmaxf(diameter, actor_max_collision_radius(*content.actors[i])*2);
    if (!diameter)
        diameter = map_cell_size(map); // no configured cargo actors; preserve goal cell
    // A foundation may not seal the last physically usable harvesting
    // position of a neighbouring solid source. A radius-clear cell must
    // remain reachable in the local access circle after hypothetical raster
    // overlay; no new blockers are installed during UI preflight.
    const double size=map_cell_size(map);
    const uint32_t cols=map_columns(map),rows=map_rows(map);
    for(uint32_t i=0;i<l->defs->deposit_count;++i){
        const auto &deposit=l->defs->deposits[i];
        if(deposit.object_index==UINT32_MAX)continue;
        const auto entity=l->deposits[i];const auto *stamp=world_placed_footprint(*l->world,entity);
        if(!stamp||!stamp->active)continue;
        LogisticsAccess point{};if(!logistics_deposit_access(l,i,&point))return false;
        const double reach=double(point.range)+diameter*.5+size;
        if(fabs(double(x)-point.x)>double(prefab_width(candidate))*.5+reach||
           fabs(double(z)-point.z)>double(prefab_depth(candidate))*.5+reach)continue;
        uint64_t remaining{};
        if(!inventory_deposit_remaining(l->stock,l->deposits[i],&remaining))return false;
        if(!remaining)continue;
        const double cx=double(point.x)/size+cols*.5,cz=double(point.z)/size+rows*.5;
        const double extent=point.range/size;
        const uint32_t x0=uint32_t(fmax(0.,floor(cx-extent))),x1=uint32_t(fmin(cols-1.,floor(cx+extent)));
        const uint32_t z0=uint32_t(fmax(0.,floor(cz-extent))),z1=uint32_t(fmin(rows-1.,floor(cz+extent)));
        for(uint32_t actor=0;actor<l->defs->actor_count;++actor){
            if(!l->defs->actors[actor]->capacity)continue;
            const float width=actor_max_collision_radius(*content.actors[actor])*2;
            bool legal=false,preserved=false;
            for(uint32_t iz=z0;iz<=z1&&!preserved;++iz)for(uint32_t ix=x0;ix<=x1&&!preserved;++ix){
                float px{},pz{};
                if(!map_cell_center(map,ix+iz*cols,&px,&pz)||hypot(double(px)-point.x,double(pz)-point.z)>point.range||
                   !map_footprint_clear(map,px,pz,width,width))continue;
                legal=true;
                preserved=!map_footprints_share_cells(map,x,z,prefab_width(candidate),prefab_depth(candidate),px,pz,width,width);
            }
            if(legal&&!preserved)return false;
        }
    }
    auto access_clear = [&](const InteractionAccess *def,const scene::Transform &tr,bool own){
        if(!def)
            return true;
        LogisticsAccess p{};
        uint32_t goal{};
        float gx{}, gz{};
        if (!building_access(*def,tr,&p) || !map_world_to_cell(map, p.x, p.z, &goal) ||
            !map_cell_center(map, goal, &gx, &gz))
            return false;
        // Actors navigate to cell centers, not the exact authored offset.
        // Assure that arrival is within the real interaction range.
        if (own && (hypot(double(gx) - p.x, double(gz) - p.z) > p.range ||
                    !map_footprint_clear(map, gx, gz, diameter, diameter)))
            return false;
        return !map_footprints_share_cells(map, x, z, prefab_width(candidate), prefab_depth(candidate),
                                           gx, gz, diameter, diameter);
    };
    scene::Transform transform{};
    transform.translation = {x, 0, z};
    if (!access_clear(l->defs->buildings[definition]->access,transform,true))
        return false;
    const ecs::EcsComponent types[]{l->world->scene.local,l->world->interaction_access};
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(l->world->ecs,{types,2},{},&query)!=ecs::ECS_OK)return false;
    ecs::EcsStatus result{};
    while((result=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t ts{},as{};
        const auto *transforms=static_cast<const scene::Transform *>(ecs::ecs_batch_column_const(&batch,types[0],&ts));
        const auto *access=static_cast<const InteractionAccess *>(ecs::ecs_batch_column_const(&batch,types[1],&as));
        if(!transforms||!access||ts!=sizeof(scene::Transform)||as!=sizeof(InteractionAccess))return false;
        for(uint32_t i=0;i<batch.count;++i)
            if(!access_clear(access+i,transforms[i],false))return false;
    }
    return result == ecs::ECS_END;
}
bool logistics_building_access(const Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity building,
                               LogisticsAccess *out) {
    return l && out && building_point(l, owner, building, out);
}
LogisticsStatus logistics_equip_from_storage(Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                             ecs::EcsEntity storage,uint32_t resource){
    if(!l||!l->sealed)return LOGISTICS_INVALID;
    BuildingView b_data{};const auto *b=building_owned(l,storage,owner,&b_data);
    if(!b||!actor_owned(l,actor,owner))return LOGISTICS_OWNER;
    if(!b->finished)return LOGISTICS_BLOCKED;
    bool authored_tool=false;
    for(uint32_t i=0;i<l->defs->tool_count;++i)
        if(l->defs->tools[i].resource==resource){authored_tool=true;break;}
    if(!authored_tool)return LOGISTICS_TOOL;
    LogisticsAccess p{};
    const auto *m=get<MoveOrder>(l,actor,l->world->movement);
    if(!m||m->route.generation||(m->state!=MOVE_IDLE&&m->state!=MOVE_ARRIVED)||
       !building_point(l,owner,storage,&p)||!near(l,actor,p))return LOGISTICS_BLOCKED;
    const auto *t=get<LogisticsTask>(l,actor,l->task);
    if(t&&t->phase!=LOGISTICS_COMPLETE)return LOGISTICS_INTERRUPTED;
    uint64_t held{};InventoryTotals store{};
    if(!inventory_totals(l->stock,storage,&store)||!inventory_quantity(l->stock,actor,resource,&held))
        return LOGISTICS_INVALID;
    return status(held?inventory_equip(l->stock,owner,actor,resource):
                  inventory_transfer_and_equip(l->stock,owner,storage,actor,resource));
}
InventoryStatus logistics_equip_slot_from_storage(Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                                 ecs::EcsEntity storage,uint32_t slot,uint32_t resource){
    if(!l||!l->sealed)return INVENTORY_INVALID;
    if(!actor_owned(l,actor,owner))return INVENTORY_OWNER;
    if(!inventory_slot_accepts(l->stock,actor,slot,resource))return INVENTORY_TOOL;
    uint32_t current{};uint64_t held{},reserved{};
    if(!inventory_slot_resource(l->stock,actor,slot,&current)||
       !inventory_quantity(l->stock,actor,resource,&held)||
       !inventory_equipped_quantity(l->stock,actor,resource,&reserved)||reserved>held)return INVENTORY_INVALID;
    if(current==resource||held>reserved)return inventory_equip_slot(l->stock,owner,actor,slot,resource);
    BuildingView b_data{};const auto *b=building_owned(l,storage,owner,&b_data);
    if(!b)return INVENTORY_OWNER;
    const auto *m=get<MoveOrder>(l,actor,l->world->movement);
    const auto *t=get<LogisticsTask>(l,actor,l->task);
    LogisticsAccess p{};
    if(!b->finished||!m||m->route.generation||(m->state!=MOVE_IDLE&&m->state!=MOVE_ARRIVED)||
       (t&&t->phase!=LOGISTICS_COMPLETE)||!building_point(l,owner,storage,&p)||!near(l,actor,p))
        return INVENTORY_INVALID;
    return inventory_transfer_and_equip_slot(l->stock,owner,storage,actor,slot,resource);
}
void logistics_finish_bootstrap(Logistics *l) {
    if (l) {
        l->sealed = true;
        inventory_finish_bootstrap(l->stock);
    }
}
bool logistics_bootstrap_finished(const Logistics *l){return l&&l->sealed;}
ecs::EcsEntity logistics_deposit_entity(const Logistics *l, uint32_t i) {
    return l && i < l->defs->deposit_count ? l->deposits[i] : ecs::EcsEntity{};
}
bool logistics_deposit_access(const Logistics *l,uint32_t index,LogisticsAccess *out){
    if(!l||!out||index>=l->defs->deposit_count)return false;
    const auto entity=l->deposits[index];
    const auto *tr=get<scene::Transform>(l,entity,l->world->scene.local);
    const auto *actual=get<uint32_t>(l,entity,l->deposit_index);
    const float range=l->defs->deposits[index].interact_range;
    if(!tr||!actual||*actual!=index||!isfinite(tr->translation.x)||!isfinite(tr->translation.z)||!isfinite(range)||range<=0)return false;
    *out={tr->translation.x,tr->translation.z,range};return true;
}
LogisticsStatus logistics_assign(Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity actor,
                                 ecs::EcsEntity deposit, ecs::EcsEntity storage,bool *accepted) {
    if(accepted)*accepted=false;
    if (!l || !l->sealed)
        return LOGISTICS_INVALID;
    if (!actor_owned(l, actor, owner) || !building_owned(l, storage, owner))
        return LOGISTICS_OWNER;
    const auto *index = get<uint32_t>(l, deposit, l->deposit_index);
    if (!index || *index >= l->defs->deposit_count)
        return LOGISTICS_INVALID;
    const auto &d = l->defs->deposits[*index];
    InventoryTotals totals{};
    if (!inventory_totals(l->stock, actor, &totals) || !inventory_totals(l->stock, storage, &totals))
        return LOGISTICS_INVALID;
    if (!has_tool(l, actor, d.required_tool))
        return LOGISTICS_TOOL;
    LogisticsTask t{owner, deposit, storage, *index, {}, 0, LOGISTICS_PAUSED, LOGISTICS_OK};
    t.resource = d.resource;
    LogisticsAccess p{};
    if (!deposit_point(l, t, &p) || !storage_point(l, t, &p))
        return LOGISTICS_STALE;
    return assign_task(l, actor, t,accepted);
}
LogisticsStatus logistics_haul(Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity actor,
                               ecs::EcsEntity source, ecs::EcsEntity destination, ResourceAmount amount,bool *accepted) {
    if(accepted)*accepted=false;
    if (!l || !l->sealed || !amount.quantity || amount.resource >= l->world->content->resource_count ||
        (source == destination))
        return LOGISTICS_INVALID;
    if (!actor_owned(l, actor, owner) || !building_owned(l, source, owner) ||
        !building_owned(l, destination, owner))
        return LOGISTICS_OWNER;
    InventoryTotals totals{};
    if (!inventory_totals(l->stock, actor, &totals) || !inventory_totals(l->stock, source, &totals) ||
        !inventory_totals(l->stock, destination, &totals))
        return LOGISTICS_INVALID;
    LogisticsTask t{owner, source, destination, UINT32_MAX, {}, 0, LOGISTICS_PAUSED, LOGISTICS_OK};
    t.kind = LOGISTICS_HAUL;
    t.resource = amount.resource;
    t.requested = amount.quantity;
    LogisticsAccess p{};
    if (!source_point(l, t, &p) || !storage_point(l, t, &p))
        return LOGISTICS_STALE;
    return assign_task(l, actor, t,accepted);
}
LogisticsStatus logistics_cancel(Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity actor,bool stop_route) {
    if (!l)
        return LOGISTICS_INVALID;
    if (!actor_owned(l, actor, owner))
        return LOGISTICS_OWNER;
    const auto *t = get<LogisticsTask>(l, actor, l->task);
    if (!t)
        return LOGISTICS_OK;
    if(stop_route)stop_owned_route(l, actor, *t);
    return ecs::ecs_remove(l->world->ecs, actor, l->task) == ecs::ECS_OK ? LOGISTICS_OK : LOGISTICS_INVALID;
}
LogisticsStatus logistics_retry(Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity actor) {
    if (!l || !actor_owned(l, actor, owner))
        return LOGISTICS_OWNER;
    auto *t = mut<LogisticsTask>(l, actor, l->task);
    if (!t || t->phase != LOGISTICS_PAUSED || (owner != t->owner))
        return LOGISTICS_INVALID;
    if (actors_stop(l->actors, owner, &actor, 1) != ACTORS_OK)
        return LOGISTICS_INVALID;
    if (t->kind == LOGISTICS_GATHER && t->status == LOGISTICS_CAPACITY &&
        cargo(l, actor, t->resource))
        return start_route(l, actor, *t, true);
    return resume(l, actor, *t);
}
bool logistics_task(const Logistics *l, ecs::EcsEntity actor, LogisticsTask *out) {
    if (!l || !out)
        return false;
    const auto *t = get<LogisticsTask>(l, actor, l->task);
    if (!t)
        return false;
    *out = *t;
    return true;
}
LogisticsStatus logistics_recipe_start(Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity e,
                                       uint32_t recipe) {
    if (!l || !l->sealed || recipe >= l->defs->recipe_count)
        return LOGISTICS_INVALID;
    BuildingView b_data{};const auto *b=building_owned(l, e, owner,&b_data);
    if (!b)
        return LOGISTICS_OWNER;
    if (!b->finished)
        return LOGISTICS_BLOCKED;
    const auto &r = l->defs->recipes[recipe];
    if (r.building != b->definition || !r.duration_ns)
        return LOGISTICS_INVALID;
    if (!recipe_inputs(l, e, r))
        return LOGISTICS_INSUFFICIENT;
    auto *old = mut<RecipeTask>(l, e, l->recipe);
    if (old && old->phase == RECIPE_RUNNING)
        return LOGISTICS_INVALID;
    RecipeTask next{owner, recipe, 0, RECIPE_RUNNING, LOGISTICS_OK};
    if (old)
        *old = next;
    else if (ecs::ecs_add(l->world->ecs, e, l->recipe, &next) != ecs::ECS_OK)
        return LOGISTICS_LIMIT;
    return LOGISTICS_OK;
}
LogisticsStatus logistics_recipe_cancel(Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity e) {
    if (!l)
        return LOGISTICS_INVALID;
    if (!building_owned(l, e, owner))
        return LOGISTICS_OWNER;
    if (!ecs::ecs_has(l->world->ecs, e, l->recipe))
        return LOGISTICS_OK;
    return ecs::ecs_remove(l->world->ecs, e, l->recipe) == ecs::ECS_OK ? LOGISTICS_OK : LOGISTICS_INVALID;
}
bool logistics_recipe_task(const Logistics *l, ecs::EcsEntity e, RecipeTask *out) {
    if (!l || !out)
        return false;
    const auto *t = get<RecipeTask>(l, e, l->recipe);
    if (!t)
        return false;
    *out = *t;
    return true;
}
static bool tick_all(Logistics *l,uint64_t dt){
    // Extraction/transfer operate on existing stock components and pool
    // storage. They do not structurally change the task query.
    ecs::EcsQuery q{};
    ecs::EcsBatch batch{};
    if (ecs::ecs_query_begin(l->world->ecs, {&l->task, 1}, {}, &q) != ecs::ECS_OK)
        return false;
    ecs::EcsStatus s;
    while ((s = ecs::ecs_query_next(&q, &batch)) == ecs::ECS_OK) {
        size_t stride{};
        auto *rows = static_cast<LogisticsTask *>(ecs::ecs_batch_column(&batch, l->task, &stride));
        if (!rows || stride != sizeof(LogisticsTask))
            return false;
        for (uint32_t i = 0; i < batch.count; ++i){
            tick_task(l, batch.entities[i], rows[i], dt);
            if(l->failed)return false;
        }
    }
    if (s != ecs::ECS_END || ecs::ecs_query_begin(l->world->ecs, {&l->recipe, 1}, {}, &q) != ecs::ECS_OK)
        return false;
    while ((s = ecs::ecs_query_next(&q, &batch)) == ecs::ECS_OK) {
        size_t stride{};
        auto *rows = static_cast<RecipeTask *>(ecs::ecs_batch_column(&batch, l->recipe, &stride));
        if (!rows || stride != sizeof(RecipeTask))
            return false;
        for (uint32_t i = 0; i < batch.count; ++i)
            tick_recipe(l, batch.entities[i], rows[i], dt);
    }
    return s == ecs::ECS_END;
}
bool logistics_tick(Logistics *l,uint64_t dt){
    if(!l||!l->sealed||l->failed||!dt||l->tick_id==UINT64_MAX||!actors_access_begin(l->actors))return false;
    ++l->tick_id;
    const bool ok=tick_all(l,dt);actors_access_end(l->actors);return ok;
}
uint64_t logistics_tick_id(const Logistics *l){return l?l->tick_id:0;}
} // namespace veingine::examples::veinbash
