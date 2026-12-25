#include "simulation/actors/mobility.hpp"
#include "simulation/economy/logistics_detail.hpp"
#include "simulation/world/map.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <math.h>
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"

namespace veingine::examples::veinbash {
using namespace logistics_detail;
namespace {
bool has_tool(const Logistics *l, ecs::EcsEntity actor, uint32_t tool) {
    if (tool == inventory_no_tool)
        return true;
    return inventory_tool_usable(l->stock,actor,tool,true);
}
PhysicalGroundWork *ground_work(Logistics *l,ecs::EcsEntity actor){
    return l->ground_work==UINT32_MAX?nullptr:mut<PhysicalGroundWork>(l,actor,l->ground_work);
}
const PhysicalGroundWork *ground_work(const Logistics *l,ecs::EcsEntity actor){
    return l->ground_work==UINT32_MAX?nullptr:get<PhysicalGroundWork>(l,actor,l->ground_work);
}
void reset_ground_work(PhysicalGroundWork &w){
    w.tool_id=0;w.ground_id=0;w.ground_revision=0;w.primary_slot=inventory_no_item;
}
bool bound_ground_work(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,const PhysicalGroundWork &w,
                       bool allow_loaded,InventoryGroundWork *out){
    if(!w.tool_id||t.deposit_index>=l->defs->deposit_count)return false;
    const auto exact=world_resolve_identity(*l->world,w.tool_id);
    return exact.generation&&inventory_ground_work_bound(l->stock,actor,exact,w.primary_slot,
        l->defs->deposits[t.deposit_index].required_tool,t.resource,allow_loaded,out)&&
        t.carrier.endpoint.container==actor&&t.carrier.endpoint.slot==out->policy->output_slot;
}
bool enqueue_contact(Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,const PhysicalGroundWork &w,
                     uint64_t amount,uint64_t expected_remaining,bool pickup){
    if(!l->contacts||l->contact_count>=l->contact_capacity){l->failed=true;return false;}
    const auto key=world_identity(*l->world,actor);uint64_t rev{};
    if(!key||!inventory_read_revision(l->stock,t.owner,actor,&rev))return false;
    l->contacts[l->contact_count++]={actor,key,w.tool_id,w.ground_id,w.ground_revision,rev,expected_remaining,amount,pickup};
    return true;
}
bool select_gather_work(const Logistics *l,ecs::EcsEntity actor,const EconomyDeposit &deposit,InventoryGroundWork *out){
    InventoryGroundWork staged{};uint64_t held{};
    const bool found=ground_work(l,actor)&&inventory_ground_work_find(l->stock,actor,deposit.required_tool,deposit.resource,true,&staged);
    if(found&&inventory_endpoint_quantity(l->stock,{actor,staged.policy->output_slot},deposit.resource,&held)&&held){*out=staged;return true;}
    if(has_tool(l,actor,deposit.required_tool)){*out={};return true;}
    if(found){*out=staged;return true;}
    return false;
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
InventoryEndpoint endpoint(const LogisticsTask &t,ecs::EcsEntity actor){
    return t.carrier.endpoint.container.generation?t.carrier.endpoint:InventoryEndpoint{actor,inventory_no_item};
}
bool carrier_valid(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t){
    return !world_physical_inventory(*l->world,actor)||
           inventory_carrier_valid(l->stock,t.owner,actor,t.carrier);
}
uint64_t carried(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,uint32_t resource){
    if(!t.carrier.endpoint.container.generation)return cargo(l,actor,resource);
    uint64_t q{};return inventory_endpoint_quantity(l->stock,endpoint(t,actor),resource,&q)?q:0;
}
uint64_t carrier_room(const Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,uint32_t resource){
    if(!t.carrier.endpoint.container.generation)return available(l,actor,resource);
    uint64_t q{};return inventory_endpoint_available(l->stock,endpoint(t,actor),resource,&q)?q:0;
}
InventoryStatus carry_transfer(Logistics *l,ecs::EcsEntity actor,const LogisticsTask &t,ecs::EcsEntity building,ResourceAmount amount,bool unload){
    const InventoryEndpoint storage{building,inventory_no_item},carrier=endpoint(t,actor);
    return inventory_transfer_endpoint(l->stock,t.owner,unload?carrier:storage,unload?storage:carrier,amount);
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
        if (carried(l,actor,t,t.resource) < t.loaded) {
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
    if (!carrier_room(l,actor,t,t.resource)) {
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
        if (!t.loaded || carried(l,actor,t,t.resource) < t.loaded) {
            pause(t, LOGISTICS_INTERRUPTED);
            return;
        }
        const uint64_t amount = min(t.loaded, available(l, t.storage, t.resource));
        if (!amount) {
            pause(t, LOGISTICS_CAPACITY);
            return;
        }
        const auto result = status(carry_transfer(l,actor,t,t.storage,{t.resource,amount},true));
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
    const uint64_t room = carrier_room(l,actor,t,t.resource);
    if (!room) {
        pause(t, LOGISTICS_CAPACITY);
        return;
    }
    const uint64_t amount = min(t.requested - t.delivered, min(eligible, room));
    // Stock is checked at the access point, not reserved at assignment. Other
    // actors/recipes may have consumed it while the carrier was travelling.
    const auto result = status(carry_transfer(l,actor,t,t.deposit,{t.resource,amount},false));
    if (result != LOGISTICS_OK) {
        pause(t, result);
        return;
    }
    t.commit={l->tick_id,amount,LOGISTICS_COMMIT_PICKUP,false};
    t.loaded = amount;
    start_route(l, actor, t, true);
}
LogisticsStatus resume(Logistics *l, ecs::EcsEntity actor, LogisticsTask &t) {
    if(!carrier_valid(l,actor,t)){pause(t,LOGISTICS_INTERRUPTED);return t.status;}
    if (t.kind == LOGISTICS_HAUL)
        return resume_haul(l, actor, t);
    if(auto *work=ground_work(l,actor);work&&work->tool_id){
        if(!actor_owned(l,actor,t.owner)||!building_owned(l,t.storage,t.owner)){pause(t,LOGISTICS_STALE);return t.status;}
        if(carried(l,actor,t,t.resource))return start_route(l,actor,t,true);
        if(work->ground_id){
            GroundStackView g{};InventoryGroundWork binding{};
            if(!pending_ground(l,*work,&g)||g.amount.resource!=t.resource){pause(t,LOGISTICS_STALE);return t.status;}
            if(!bound_ground_work(l,actor,t,*work,false,&binding)){pause(t,LOGISTICS_TOOL);return t.status;}
            if(!ground_near(l,actor,g)){pause(t,LOGISTICS_INTERRUPTED);return t.status;}
            t.phase=LOGISTICS_PICKING_GROUND;t.elapsed_ns=0;t.status=LOGISTICS_OK;t.route={};return t.status;
        }
        uint64_t left{};InventoryGroundWork binding{};
        if(!inventory_deposit_remaining(l->stock,t.deposit,&left)){pause(t,LOGISTICS_STALE);return t.status;}
        if(!left){finish_work(l,actor,t,t.phase==LOGISTICS_DELIVERING,t.phase==LOGISTICS_DELIVERING);return LOGISTICS_OK;}
        if(!bound_ground_work(l,actor,t,*work,false,&binding)){pause(t,LOGISTICS_TOOL);return t.status;}
        if(!carrier_room(l,actor,t,t.resource)){pause(t,LOGISTICS_CAPACITY);return t.status;}
        return start_route(l,actor,t,false);
    }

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
    const uint64_t load = carried(l,actor,t,d.resource);
    if (load && (!left || !carrier_room(l,actor,t,d.resource) || !has_tool(l, actor, d.required_tool)))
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
    if (!carrier_room(l,actor,t,d.resource)) {
        pause(t, LOGISTICS_CAPACITY);
        return t.status;
    }
    return start_route(l, actor, t, false);
}
void tick_task(Logistics *l, ecs::EcsEntity actor, LogisticsTask &t, uint64_t dt) {
    if(t.phase==LOGISTICS_COMPLETE){tick_release(l,actor,t,dt);return;}
    if(t.phase==LOGISTICS_PAUSED)return;
    if(!carrier_valid(l,actor,t)){stop_owned_route(l,actor,t);pause(t,LOGISTICS_INTERRUPTED);return;}
    if (!actor_owned(l, actor, t.owner) || !building_owned(l, t.storage, t.owner)) {
        stop_owned_route(l, actor, t);
        pause(t, LOGISTICS_STALE);
        return;
    }
    auto *work=ground_work(l,actor);
    if(t.phase==LOGISTICS_PICKUP_RECOVERING){
        const auto *movement=get<MoveOrder>(l,actor,l->world->movement);
        if(!work||!movement||movement->route.generation||movement->state!=MOVE_IDLE||!carried(l,actor,t,t.resource)){
            pause(t,LOGISTICS_INTERRUPTED);return;
        }
        t.elapsed_ns=elapsed(t.elapsed_ns,dt);
        if(t.elapsed_ns>=work->pickup_recovery)start_route(l,actor,t,true);
        return;
    }
    if(t.phase==LOGISTICS_PICKING_GROUND){
        GroundStackView g{};InventoryGroundWork binding{};
        if(!work||!pending_ground(l,*work,&g)||g.amount.resource!=t.resource){pause(t,LOGISTICS_STALE);return;}
        if(!bound_ground_work(l,actor,t,*work,false,&binding)){pause(t,LOGISTICS_TOOL);return;}
        const auto *movement=get<MoveOrder>(l,actor,l->world->movement);
        if(!movement||movement->route.generation||movement->state!=MOVE_IDLE||!ground_near(l,actor,g)){pause(t,LOGISTICS_INTERRUPTED);return;}
        if(mobility_immobile(*l->world,actor))return;
        t.elapsed_ns=elapsed(t.elapsed_ns,dt);
        if(t.elapsed_ns>=binding.policy->pickup_ns&&!enqueue_contact(l,actor,t,*work,g.amount.quantity,0,true))pause(t,LOGISTICS_LIMIT);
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
        const uint64_t load = carried(l,actor,t,d.resource);
        const uint64_t transfer = min(load, available(l, t.storage, d.resource));
        if (load && !transfer) {
            pause(t, LOGISTICS_CAPACITY);
            return;
        }
        if (transfer) {
            const auto s =
                status(carry_transfer(l,actor,t,t.storage,{d.resource,transfer},true));
            if (s != LOGISTICS_OK) {
                pause(t, s);
                return;
            }
            t.commit={l->tick_id,transfer,LOGISTICS_COMMIT_DROP,false};
        }
        if (carried(l,actor,t,d.resource)) {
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
    InventoryGroundWork binding{};const bool staged=work&&work->tool_id;
    if (staged?!bound_ground_work(l,actor,t,*work,false,&binding):!has_tool(l, actor, d.required_tool)) {
        pause(t, LOGISTICS_TOOL);
        return;
    }
    uint64_t room = carrier_room(l,actor,t,d.resource);
    if (!left || !room) {
        resume(l, actor, t);
        return;
    }
    t.elapsed_ns = elapsed(t.elapsed_ns, dt);
    const uint64_t amount = min(t.elapsed_ns / d.work_ns, min(left, room));
    if (!amount)
        return;
    if(staged){if(!enqueue_contact(l,actor,t,*work,amount,left,false))pause(t,LOGISTICS_LIMIT);return;}
    // Use the source entity's exact installed rectangle rather than the
    // authored coordinates. Prepare before changing stock, publish after
    // successful inventory transfer (which never touches terrain).
    const auto *stamp=world_placed_footprint(*l->world,t.deposit);
    const bool release=amount==left&&stamp&&stamp->active;MapOccupancyChange tx{};
    if(release&&!world_prepare_occupancy_release(*l->world,t.deposit,&tx)){
        pause(t,LOGISTICS_INVALID);return;
    }
    const auto s = status(t.carrier.endpoint.container.generation?inventory_extract_to_endpoint(l->stock,t.owner,actor,t.deposit,endpoint(t,actor),amount):inventory_extract(l->stock,t.owner,actor,t.deposit,amount));
    if(s!=LOGISTICS_OK){pause(t,s);return;}
    if(release&&!world_commit_occupancy_release(*l->world,t.deposit,tx)){
        // Owner-thread contract: no terrain mutation during inventory_extract.
        // Fail-stop the match if a broken invariant invalidates the prepared stamp.
        l->failed=true;pause(t,LOGISTICS_INVALID);return;
    }
    t.commit={l->tick_id,amount,LOGISTICS_COMMIT_EXTRACT,amount==left};
    t.elapsed_ns -= amount * d.work_ns;
    if (amount == left || !carrier_room(l,actor,t,d.resource))
        resume(l, actor, t);
}
LogisticsStatus assign_task(Logistics *l, ecs::EcsEntity actor, LogisticsTask t,bool *accepted,const InventoryGroundWork *binding=nullptr) {
    auto *physical=ground_work(l,actor);const auto tool_id=binding?world_identity(*l->world,binding->tool):0;
    if(binding&&(!physical||!tool_id))return LOGISTICS_INVALID;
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
    if(auto *current=ground_work(l,actor)){reset_ground_work(*current);if(binding){current->tool_id=tool_id;current->primary_slot=binding->primary_slot;}}
    if(accepted)*accepted=true;
    return resume(l, actor, *existing);
}
} // namespace
bool logistics_retire_dead_actor(Logistics *l,ecs::EcsEntity e){
    if(!l||!ecs::ecs_alive(l->world->ecs,e)||world_alive(*l->world,e))return false;
    return !ecs::ecs_has(l->world->ecs,e,l->task)||ecs::ecs_remove(l->world->ecs,e,l->task)==ecs::ECS_OK;
}
bool logistics_gather_tool_available(const Logistics *l,ecs::EcsEntity actor,ecs::EcsEntity deposit){
    uint32_t index{};if(!l||!logistics_deposit_index(l,deposit,&index))return false;
    const auto &d=l->defs->deposits[index];
    uint64_t left{};if(!inventory_deposit_remaining(l->stock,deposit,&left))return false;
    InventoryGroundWork binding{};uint64_t load{};
    return select_gather_work(l,actor,d,&binding)&&
        (left>0||(binding.tool.generation&&inventory_endpoint_quantity(l->stock,{actor,binding.policy->output_slot},d.resource,&load)&&load));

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
    InventoryGroundWork binding{};
    if(!select_gather_work(l,actor,d,&binding))return LOGISTICS_TOOL;
    const bool direct=!binding.tool.generation;
    LogisticsTask t{owner, deposit, storage, *index, {}, 0, LOGISTICS_PAUSED, LOGISTICS_OK};
    t.resource = d.resource;
    if(!direct)t.carrier={{actor,binding.policy->output_slot},inventory_no_item};
    else if(world_physical_inventory(*l->world,actor)&&!inventory_choose_carrier(l->stock,owner,actor,t.resource,true,&t.carrier))return LOGISTICS_CAPACITY;
    LogisticsAccess p{};
    if (!deposit_point(l, t, &p) || !storage_point(l, t, &p))
        return LOGISTICS_STALE;
    return assign_task(l, actor, t,accepted,direct?nullptr:&binding);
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
    if(world_physical_inventory(*l->world,actor)&&!inventory_choose_carrier(l->stock,owner,actor,t.resource,false,&t.carrier))return LOGISTICS_CAPACITY;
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
    if(ecs::ecs_remove(l->world->ecs,actor,l->task)!=ecs::ECS_OK)return LOGISTICS_INVALID;
    if(auto *work=ground_work(l,actor))reset_ground_work(*work);
    return LOGISTICS_OK;
}
LogisticsStatus logistics_retry(Logistics *l, ecs::EcsEntity owner, ecs::EcsEntity actor) {
    if (!l || !actor_owned(l, actor, owner))
        return LOGISTICS_OWNER;
    auto *t = mut<LogisticsTask>(l, actor, l->task);
    if (!t || t->phase != LOGISTICS_PAUSED || (owner != t->owner))
        return LOGISTICS_INVALID;
    if(!carrier_valid(l,actor,*t))return LOGISTICS_INTERRUPTED;
    if (actors_stop(l->actors, owner, &actor, 1) != ACTORS_OK)
        return LOGISTICS_INVALID;
    if(auto *work=ground_work(l,actor);work&&work->ground_id){
        GroundStackView g{};
        if(!pending_ground(l,*work,&g)){work->ground_id=0;work->ground_revision=0;} // explicit retry abandons stale/lost output
    }
    if (t->kind == LOGISTICS_GATHER && t->status == LOGISTICS_CAPACITY &&
        carried(l,actor,*t,t->resource))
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
bool pending_ground(const Logistics *l,const PhysicalGroundWork &w,GroundStackView *out){
    const auto ground=world_resolve_identity(*l->world,w.ground_id);
    return ground.generation&&inventory_ground_stack_view(l->stock,ground,out)&&out->revision==w.ground_revision;
}
bool ground_near(const Logistics *l,ecs::EcsEntity actor,const GroundStackView &g){
    const auto *from=get<scene::Transform>(l,actor,l->world->scene.local);if(!from)return false;
    const double x=double(from->translation.x)-g.x,y=double(from->translation.y)-g.y,z=double(from->translation.z)-g.z;
    return isfinite(x*x+y*y+z*z)&&x*x+y*y+z*z<=double(l->ground_reach)*l->ground_reach;
}
LogisticsStatus ground_extract_contact(Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
        ecs::EcsEntity deposit,ecs::EcsEntity exact_tool,InventoryEndpoint ep,uint64_t quantity,uint64_t expected_remaining,
        uint64_t actor_revision,float reach,GroundContactVisible visible,void *context,GroundStackView *out){
    if(!l||!l->sealed||l->failed||!visible||!out||!quantity)return LOGISTICS_INVALID;
    if(!actor_owned(l,actor,owner))return LOGISTICS_OWNER;
    uint32_t index{};LogisticsAccess point{};
    if(!logistics_deposit_index(l,deposit,&index)||!logistics_deposit_access(l,index,&point))return LOGISTICS_STALE;
    const auto *move=get<MoveOrder>(l,actor,l->world->movement);
    if(!move||move->route.generation||move->state!=MOVE_IDLE||!near(l,actor,point)||mobility_immobile(*l->world,actor)||
       !visible(context,owner,point.x,point.z))return LOGISTICS_INTERRUPTED;
    uint64_t remaining{};
    if(!inventory_deposit_remaining(l->stock,deposit,&remaining)||remaining!=expected_remaining)return LOGISTICS_STALE;
    if(quantity>remaining)return LOGISTICS_INSUFFICIENT;
    const auto *stamp=world_placed_footprint(*l->world,deposit);
    const bool release=quantity==remaining&&stamp&&stamp->active;MapOccupancyChange tx{};
    if(release&&!world_prepare_occupancy_release(*l->world,deposit,&tx))return LOGISTICS_INVALID;
    const auto rc=status(inventory_extract_ground_contact(l->stock,owner,actor,deposit,exact_tool,ep,quantity,expected_remaining,
                                                           actor_revision,reach,visible,context,out));
    if(rc!=LOGISTICS_OK)return rc;
    // Same owner-thread map contract as direct extraction. Passive ground
    // prefab spawn never changes terrain; release was prepared before mutation.
    if(release&&!world_commit_occupancy_release(*l->world,deposit,tx)){l->failed=true;return LOGISTICS_INVALID;}
    return LOGISTICS_OK;
}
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
bool logistics_commit_ground_contacts(Logistics *l,GroundContactVisible visible,void *context){
    if(!l)return false;
    const uint32_t count=l->contact_count;l->contact_count=0;if(l->failed)return false;
    if(!count)return true;
    if(!visible||count>l->contact_capacity)return false;
    algorithm::heap_sort(l->contacts,count,[](const auto &a,const auto &b){return a.stable_key<b.stable_key;});
    for(uint32_t i=1;i<count;++i)if(l->contacts[i-1].stable_key==l->contacts[i].stable_key){l->failed=true;return false;}
    for(uint32_t i=0;i<count;++i){
        const auto request=l->contacts[i];
        if(world_identity(*l->world,request.actor)!=request.stable_key)continue;
        auto *t=mut<LogisticsTask>(l,request.actor,l->task);auto *work=ground_work(l,request.actor);
        if(!t||!work||work->tool_id!=request.tool_id||work->ground_id!=request.ground_id||work->ground_revision!=request.ground_revision)continue;
        if(t->kind!=LOGISTICS_GATHER||t->phase!=(request.pickup?LOGISTICS_PICKING_GROUND:LOGISTICS_EXTRACTING))continue;
        if(!actor_owned(l,request.actor,t->owner)||!building_owned(l,t->storage,t->owner)||!carrier_valid(l,request.actor,*t)){
            pause(*t,LOGISTICS_STALE);continue;
        }
        uint64_t revision{};InventoryGroundWork binding{};
        if(!inventory_read_revision(l->stock,t->owner,request.actor,&revision)||revision!=request.actor_revision||
           !bound_ground_work(l,request.actor,*t,*work,false,&binding)){pause(*t,LOGISTICS_TOOL);continue;}
        if(!request.pickup){
            if(t->deposit_index>=l->defs->deposit_count||request.amount>t->elapsed_ns/l->defs->deposits[t->deposit_index].work_ns){
                pause(*t,LOGISTICS_INVALID);continue;
            }
            GroundStackView output{};const auto rc=ground_extract_contact(l,t->owner,request.actor,t->deposit,binding.tool,t->carrier.endpoint,
                request.amount,request.expected_remaining,revision,l->ground_reach,visible,context,&output);
            t=mut<LogisticsTask>(l,request.actor,l->task);work=ground_work(l,request.actor);
            if(!t||!work||l->failed)return false;
            if(rc!=LOGISTICS_OK){pause(*t,rc);continue;}
            work->ground_id=world_identity(*l->world,output.entity);work->ground_revision=output.revision;
            if(!work->ground_id||!work->ground_revision){l->failed=true;return false;}
            t->phase=LOGISTICS_PICKING_GROUND;t->elapsed_ns=0;t->route={};
            t->commit={l->tick_id,request.amount,LOGISTICS_COMMIT_EXTRACT,request.amount==request.expected_remaining};
            continue;
        }
        GroundStackView actual{};const auto *move=get<MoveOrder>(l,request.actor,l->world->movement);
        if(!pending_ground(l,*work,&actual)||actual.amount.quantity!=request.amount||actual.amount.resource!=t->resource){pause(*t,LOGISTICS_STALE);continue;}
        if(t->elapsed_ns<binding.policy->pickup_ns||!move||move->route.generation||move->state!=MOVE_IDLE||
           !ground_near(l,request.actor,actual)||!visible(context,t->owner,actual.x,actual.z)||mobility_immobile(*l->world,request.actor)){
            pause(*t,LOGISTICS_INTERRUPTED);continue;
        }
        const uint64_t contact=binding.policy->pickup_ns,recovery=binding.policy->pickup_recovery_ns;
        const auto rc=status(inventory_pickup_stack(l->stock,t->owner,request.actor,actual.entity,t->carrier.endpoint,request.amount,actual.revision,revision));
        t=mut<LogisticsTask>(l,request.actor,l->task);work=ground_work(l,request.actor);
        if(!t||!work)return false;
        if(rc!=LOGISTICS_OK){pause(*t,rc);continue;}
        work->ground_id=0;work->ground_revision=0;
        work->pickup_tick=l->tick_id;work->pickup_x=actual.x;work->pickup_z=actual.z;
        work->pickup_duration=contact;work->pickup_recovery=recovery;
        t->commit={l->tick_id,request.amount,LOGISTICS_COMMIT_PICKUP,false};t->elapsed_ns=0;
        if(recovery)t->phase=LOGISTICS_PICKUP_RECOVERING;else start_route(l,request.actor,*t,true);
    }
    return !l->failed;
}
bool logistics_ground_action(const Logistics *l,ecs::EcsEntity actor,LogisticsGroundAction *out){
    if(!l||!out)return false;
    const auto *work=ground_work(l,actor);if(!work)return false;
    const auto *t=get<LogisticsTask>(l,actor,l->task);
    if(work->pickup_tick==l->tick_id&&work->pickup_duration){
        *out={{},work->pickup_x,work->pickup_z,work->pickup_duration,work->pickup_duration+work->pickup_recovery,true,work->pickup_duration,work->primary_slot};return true;
    }
    if(!t)return false;
    if(t->phase==LOGISTICS_PICKUP_RECOVERING&&work->pickup_duration){
        *out={{},work->pickup_x,work->pickup_z,work->pickup_duration+min(t->elapsed_ns,work->pickup_recovery),
              work->pickup_duration+work->pickup_recovery,false,work->pickup_duration,work->primary_slot};return true;
    }
    if(t->phase!=LOGISTICS_PICKING_GROUND)return false;
    GroundStackView g{};InventoryGroundWork binding{};
    if(!pending_ground(l,*work,&g)||!bound_ground_work(l,actor,*t,*work,false,&binding))return false;
    *out={g.entity,g.x,g.z,min(t->elapsed_ns,binding.policy->pickup_ns),
          binding.policy->pickup_ns+binding.policy->pickup_recovery_ns,false,binding.policy->pickup_ns,binding.primary_slot};return true;
}
} // namespace veingine::examples::veinbash
