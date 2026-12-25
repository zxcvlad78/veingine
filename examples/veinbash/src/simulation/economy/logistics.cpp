#include "simulation/world/world_identity.hpp"
#include "simulation/economy/logistics_detail.hpp"
#include "simulation/economy/logistics_checkpoint.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/entity.hpp"
#include <math.h>
#include <stdlib.h>

namespace veingine::examples::veinbash {
namespace logistics_detail {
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
} // namespace logistics_detail
using namespace logistics_detail;
Logistics *logistics_create(World *w, Actors *actors, const EconomyDefinitions *d, InventoryConfig cfg,uint32_t max_physical_workers,float ground_reach) {
    if (!w || !w->ecs || !actors || !d || d->content != w->content ||
        d->actor_count != w->content->actor_count || d->building_count != w->content->building_count ||
        (d->actor_count && !d->actors) || (d->building_count && !d->buildings) ||
        (d->deposit_count && !d->deposits) || (d->recipe_count && !d->recipes) ||
        d->deposit_count > w->max_entities ||
        (d->deposit_count && sizeof(ecs::EcsEntity) > (SIZE_MAX - sizeof(Logistics)) / d->deposit_count))
        return nullptr;
    // Bound all optional deferred queues and the ledger from the same
    // authored inventory budget; private recipe staging cannot spend bytes
    // already committed to physical contact queues.
    bool staged=false;
    if(cfg.max_ground_stacks&&ground_reach>0){
        if(d->prefab_count&&!d->prefabs)return nullptr;
        for(uint32_t p=0;p<d->prefab_count;++p)
            for(uint32_t slot=0;slot<d->prefabs[p].slot_count;++slot)
                for(uint32_t j=0;j<d->prefabs[p].slots[slot].work_count;++j)
                    staged|=d->prefabs[p].slots[slot].work[j].output_slot!=inventory_no_item;
    }
    uint32_t largest_recipe=0;
    for(uint32_t i=0;i<d->recipe_count;++i){
        uint32_t count{};if(!economy_recipe_unique_outputs(*w->content,d->recipes[i],&count)||count>cfg.max_instances||count>w->max_entities)return nullptr;
        if(count>largest_recipe)largest_recipe=count;
    }
    if(staged){
        if(!max_physical_workers||max_physical_workers>w->max_entities||!isfinite(ground_reach)||
           size_t(max_physical_workers)>cfg.max_bytes/sizeof(GroundContactRequest))return nullptr;
        cfg.max_bytes-=size_t(max_physical_workers)*sizeof(GroundContactRequest);
    }
    if(largest_recipe){
        if(!world_identity_enabled(*w)||size_t(w->max_entities)>cfg.max_bytes/sizeof(RecipeCompletion))return nullptr;
        cfg.max_bytes-=size_t(w->max_entities)*sizeof(RecipeCompletion);
    }
    auto *l = static_cast<Logistics *>(
        calloc(1, sizeof(Logistics) + size_t(d->deposit_count) * sizeof(ecs::EcsEntity)));
    if (!l)
        return nullptr;
    l->ground_work=UINT32_MAX;
    l->world = w;
    l->actors = actors;
    l->defs = d;
    l->deposits = reinterpret_cast<ecs::EcsEntity *>(l + 1);
    l->stock = inventory_create(w->ecs,w->content,cfg,w->owner,w->inventory_capacity,w);
    if (!l->stock || !inventory_reserve_unique_outputs(l->stock,largest_recipe) ||
        ecs::ecs_register(w->ecs, {sizeof(uint32_t), alignof(uint32_t), ecs::ECS_SPARSE},
                          &l->deposit_index) != ecs::ECS_OK ||
        ecs::ecs_register(w->ecs, {sizeof(LogisticsTask), alignof(LogisticsTask), ecs::ECS_SPARSE},
                          &l->task) != ecs::ECS_OK ||
        ecs::ecs_register(w->ecs, {sizeof(RecipeTask), alignof(RecipeTask), ecs::ECS_SPARSE}, &l->recipe) !=
            ecs::ECS_OK) {
        logistics_destroy(l);
        return nullptr;
    }
    if(staged){
        if(ecs::ecs_register(w->ecs,{sizeof(PhysicalGroundWork),alignof(PhysicalGroundWork),ecs::ECS_SPARSE},&l->ground_work)!=ecs::ECS_OK){
            logistics_destroy(l);return nullptr;
        }
        l->contacts=static_cast<GroundContactRequest *>(calloc(max_physical_workers,sizeof(GroundContactRequest)));
        if(!l->contacts){logistics_destroy(l);return nullptr;}
        l->contact_capacity=max_physical_workers;l->ground_reach=ground_reach;
    }
    if(largest_recipe){
        l->recipe_completions=static_cast<RecipeCompletion *>(calloc(w->max_entities,sizeof(RecipeCompletion)));
        if(!l->recipe_completions){logistics_destroy(l);return nullptr;}
        l->recipe_capacity=w->max_entities;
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
            const ecs::EcsComponent ids[]{w->scene.local,w->network_identity};
            if(!world_identity_prepare(*w,1)||ecs::ecs_spawn(w->ecs,{ids,world_identity_enabled(*w)?2u:1u},&e)!=ecs::ECS_OK||
               ecs::ecs_set(w->ecs,e,w->scene.local,&tr)!=ecs::ECS_OK){logistics_destroy(l);return nullptr;}
        }
        if (!def.work_ns || !def.quantity || !isfinite(def.interact_range) || def.interact_range <= 0 ||
            ecs::ecs_add(w->ecs, e, l->deposit_index, &i) != ecs::ECS_OK ||
            inventory_add_deposit(l->stock, e, def.resource, def.quantity, def.required_tool) !=
                INVENTORY_OK) {
            logistics_destroy(l);
            return nullptr;
        }
        if(def.object_index==UINT32_MAX&&!world_identity_publish(*w,&e,1)){logistics_destroy(l);return nullptr;}
    }
    return l;
}
void logistics_destroy(Logistics *l) {
    if (l) {
        inventory_destroy(l->stock);
        free(l->recipe_completions);free(l->contacts);free(l);
    }
}
InventoryLedger *logistics_inventory(Logistics *l) { return l ? l->stock : nullptr; }
// Cold composition attachment: category is not inventory authority.
static InventoryStatus attach_inventory(Logistics *l,ecs::EcsEntity e,bool seed,bool retained_body=false){
    const auto owner=world_owner(*l->world,e);
    if(!live_owner(l,owner)||(!world_alive(*l->world,e)&&!(retained_body&&world_corpse(*l->world,e))))return INVENTORY_OWNER;
    const auto *definition=economy_prefab(*l->defs,world_prefab(*l->world,e));
    if(!definition)return INVENTORY_INVALID;
    const bool legacy=l->defs->source&&l->defs->source->version==1;
    const auto *cap=world_inventory_capacity(*l->world,e);
    if(!cap&&legacy)cap=definition->capacity;
    const bool has_cap=cap!=nullptr;const InventoryCapacity value=has_cap?*cap:InventoryCapacity{};
    const auto *access=world_interaction_access(*l->world,e);
    const bool add_access=!access&&legacy&&definition->access;
    if(add_access&&ecs::ecs_add(l->world->ecs,e,l->world->interaction_access,definition->access)!=ecs::ECS_OK)return INVENTORY_LIMIT;
    if(world_physical_inventory(*l->world,e)){
        const auto *lift=world_body_lift(*l->world,e);
        if(has_cap||!lift||!body_lift_valid(*lift)||!definition->slot_count){
            if(add_access)ecs::ecs_remove(l->world->ecs,e,l->world->interaction_access);
            return INVENTORY_INVALID;
        }
        bool staged=false;
        if(l->ground_work!=UINT32_MAX)for(uint32_t slot=0;slot<definition->slot_count;++slot)
            for(uint32_t j=0;j<definition->slots[slot].work_count;++j)
                staged|=definition->slots[slot].work[j].output_slot!=inventory_no_item;
        if(staged){const PhysicalGroundWork empty{};
            if(ecs::ecs_add(l->world->ecs,e,l->ground_work,&empty)!=ecs::ECS_OK)return INVENTORY_LIMIT;
        }
        const auto result=inventory_attach_slots(l->stock,e,owner,definition->slots,definition->slot_count);
        if(result!=INVENTORY_OK){if(staged)ecs::ecs_remove(l->world->ecs,e,l->ground_work);if(add_access)ecs::ecs_remove(l->world->ecs,e,l->world->interaction_access);}
        return result; // authored slots are explicitly empty in this profile
    }
    if(!has_cap){
        if(!definition->slot_count)return INVENTORY_OK;
        if(add_access)ecs::ecs_remove(l->world->ecs,e,l->world->interaction_access);
        return INVENTORY_INVALID;
    }
    auto result=inventory_attach(l->stock,e,owner,value,definition->slots,definition->slot_count);
    if(result!=INVENTORY_OK){if(add_access)ecs::ecs_remove(l->world->ecs,e,l->world->interaction_access);return result;}
    if(!seed)return INVENTORY_OK;
    return inventory_seed_slots(l->stock,owner,e);
}
InventoryStatus logistics_checkpoint_attach_inventory(Logistics *l,ecs::EcsEntity e){
    if(!l||l->sealed||l->failed||l->tick_id||inventory_bootstrap_finished(l->stock))return INVENTORY_INVALID;
    return attach_inventory(l,e,false,true);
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
namespace {
InventoryStatus equip_ready(Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity actor){
    if(!l||!l->sealed)return INVENTORY_INVALID;
    if(!actor_owned(l,actor,owner))return INVENTORY_OWNER;
    const auto *m=get<MoveOrder>(l,actor,l->world->movement);
    const auto *t=get<LogisticsTask>(l,actor,l->task);
    // Carried stock may be reserved by paused logistics. Releasing it from
    // order accounting requires cancel/complete, not a local equip bypass.
    return !m||m->route.generation||(m->state!=MOVE_IDLE&&m->state!=MOVE_ARRIVED)||
       (t&&t->phase!=LOGISTICS_COMPLETE)?INVENTORY_INVALID:INVENTORY_OK;
}
InventoryStatus equip_storage_ready(const Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity storage){
    BuildingView b_data{};const auto *b=building_owned(l,storage,owner,&b_data);
    if(!b)return INVENTORY_OWNER;
    LogisticsAccess p{};
    return b->finished&&building_point(l,owner,storage,&p)&&near(l,actor,p)?INVENTORY_OK:INVENTORY_INVALID;
}
}
bool logistics_storage_equipment_access(const Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity storage){
    return l&&actor_owned(l,actor,owner)&&equip_storage_ready(l,owner,actor,storage)==INVENTORY_OK;
}
InventoryStatus logistics_equip_slot_from_storage(Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                                 ecs::EcsEntity storage,uint32_t slot,uint32_t resource){
    const auto ready=equip_ready(l,owner,actor);
    if(ready!=INVENTORY_OK)return ready;
    if(!inventory_slot_accepts(l->stock,actor,slot,resource))return INVENTORY_TOOL;
    uint32_t current{};uint64_t held{},reserved{};
    if(!inventory_slot_resource(l->stock,actor,slot,&current)||
       !inventory_quantity(l->stock,actor,resource,&held)||
       !inventory_equipped_quantity(l->stock,actor,resource,&reserved)||reserved>held)return INVENTORY_INVALID;
    if(current==resource||held>reserved)return inventory_equip_slot(l->stock,owner,actor,slot,resource);
    const auto access=equip_storage_ready(l,owner,actor,storage);
    return access==INVENTORY_OK?inventory_transfer_and_equip_slot(l->stock,owner,storage,actor,slot,resource):access;
}
InventoryStatus logistics_equip_item_instance(Logistics *l,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity item,uint32_t slot){
    const auto ready=equip_ready(l,owner,actor);
    if(ready!=INVENTORY_OK)return ready;
    ItemInstanceView exact{};
    if(!inventory_instance_view(l->stock,item,&exact))return INVENTORY_STALE;
    if(!inventory_slot_accepts(l->stock,actor,slot,exact.resource))return INVENTORY_TOOL;
    if(exact.container==actor)return inventory_equip_instance(l->stock,owner,item,slot);
    const auto access=equip_storage_ready(l,owner,actor,exact.container);
    return access==INVENTORY_OK?inventory_transfer_and_equip_instance(l->stock,owner,item,actor,slot):access;
}
void logistics_finish_bootstrap(Logistics *l) {
    if (l) {
        l->sealed = true;
        inventory_finish_bootstrap(l->stock);
    }
}
bool logistics_bootstrap_finished(const Logistics *l){return l&&l->sealed;}
bool logistics_tick(Logistics *l,uint64_t dt){
    if(!l)return false;
    if(!l->sealed||l->failed||!dt||l->contact_count||l->tick_id==UINT64_MAX||!actors_access_begin(l->actors)){l->contact_count=0;return false;}
    ++l->tick_id;
    const bool tasks=tick_tasks(l,dt);actors_access_end(l->actors);
    const bool ok=tasks&&tick_recipes(l,dt);if(!ok)l->contact_count=0;return ok;
}
uint64_t logistics_tick_id(const Logistics *l){return l?l->tick_id:0;}
} // namespace veingine::examples::veinbash
