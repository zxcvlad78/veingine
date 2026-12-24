#include "simulation/actors/mobility.hpp"
#include "simulation/economy/logistics_detail.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"

namespace veingine::examples::veinbash {
using namespace logistics_detail;
namespace {
bool has_tool(const Logistics *l, ecs::EcsEntity actor, uint32_t tool) {
    if (tool == inventory_no_tool)
        return true;
    return inventory_has_equipped(l->stock,actor,tool);
}
uint64_t available(const Logistics *l, ecs::EcsEntity e, uint32_t resource) {
    uint64_t room{};
    return inventory_available(l->stock,e,resource,&room)?room:0;
}
uint64_t cargo(const Logistics *l, ecs::EcsEntity actor, uint32_t res) {
    uint64_t q{};
    if (!inventory_quantity(l->stock, actor, res, &q))
        return 0;
    uint64_t reserved{};
    return inventory_equipped_quantity(l->stock,actor,res,&reserved)&&reserved<=q?q-reserved:0;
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
            if(mobility_immobile(*l->world,actor))return;
            t.elapsed_ns=elapsed(t.elapsed_ns,dt);
            if(t.elapsed_ns>=l->defs->blocked_retry_ns)resume(l,actor,t);
            return;
        }
        if(m->state==MOVE_ARRIVED&&!m->route.generation){
            if(actors_stop(l->actors,t.owner,&actor,1)!=ACTORS_OK){pause(t,LOGISTICS_INTERRUPTED);return;}
            t.route={};t.elapsed_ns=0;return;
        }
        if((m->route != t.route)){pause(t,LOGISTICS_INTERRUPTED);return;}
        if(mobility_immobile(*l->world,actor))return;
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
            if(mobility_immobile(*l->world,actor))return;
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
bool logistics_retire_dead_actor(Logistics *l,ecs::EcsEntity e){
    if(!l||!ecs::ecs_alive(l->world->ecs,e)||world_alive(*l->world,e))return false;
    return !ecs::ecs_has(l->world->ecs,e,l->task)||ecs::ecs_remove(l->world->ecs,e,l->task)==ecs::ECS_OK;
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
namespace logistics_detail {
bool tick_tasks(Logistics *l,uint64_t dt){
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
    return s==ecs::ECS_END;
}
} // namespace logistics_detail
} // namespace veingine::examples::veinbash
