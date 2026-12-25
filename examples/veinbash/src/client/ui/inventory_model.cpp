#include "client/ui/inventory_model.hpp"
#include "simulation/match/match.hpp"
#include "simulation/world/world_identity.hpp"
#include <stdlib.h>
namespace veingine::examples::veinbash::client {
namespace {
template<typename T>bool reserve(T **p,uint32_t *capacity,uint32_t requested){
    if(requested<=*capacity)return true;
    if(uint64_t(requested)*sizeof(T)>SIZE_MAX)return false;
    auto *next=static_cast<T *>(realloc(*p,size_t(requested)*sizeof(T)));if(!next)return false;
    *p=next;*capacity=requested;return true;
}
bool current(const InventoryModel &m,const MatchRuntime &match){
    return inventory_model_access(match,m.owner,m.target)&&world_identity(match.world,m.target)==m.target_identity&&world_identity(match.world,m.owner)==m.owner_identity;
}
bool exact_slot(const InventoryModel &m,const MatchRuntime &match,const InventoryRow &row){
    auto *stock=logistics_inventory(match.logistics);uint32_t resource{};ecs::EcsEntity instance{};
    return row.slot<m.slot_count&&inventory_slot_resource(stock,m.target,row.slot,&resource)&&resource==row.resource&&
        inventory_slot_instance(stock,m.target,row.slot,&instance)&&
        (!instance.generation?row.identity==0:world_identity(match.world,instance)==row.identity);
}
}
bool inventory_model_access(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity target){
    return owner.generation&&target.generation&&ecs::ecs_alive(m.world.ecs,owner)&&ecs::ecs_alive(m.world.ecs,target)&&
        world_owner(m.world,target)==owner&&!world_corpse(m.world,target)&&world_inventory_capacity(m.world,target)&&
        inventory_has_container(logistics_inventory(m.logistics),target);
}
void inventory_model_destroy(InventoryModel &m){free(m.rows);free(m.stacks);free(m.instances);m={};}
bool inventory_model_refresh(InventoryModel &m,const MatchRuntime &match,ecs::EcsEntity owner,ecs::EcsEntity target){
    if(!inventory_model_access(match,owner,target))return false;
    auto *stock=logistics_inventory(match.logistics);InventoryTotals totals{};
    const InventoryEquipmentSlot *slots{};uint32_t slot_count{},instances{};
    const uint64_t id=world_identity(match.world,target),owner_id=world_identity(match.world,owner);uint64_t inventory_revision{};
    if(!id||!owner_id||!inventory_read_revision(stock,owner,target,&inventory_revision)||!reserve(&m.stacks,&m.stack_capacity,match.world.content->resource_count)||
       !inventory_read_stacks(stock,owner,target,m.stacks,m.stack_capacity,&totals)||
       !reserve(&m.instances,&m.instance_capacity,totals.instances)||
       !inventory_read_instances(stock,owner,target,m.instances,m.instance_capacity,&instances)||instances!=totals.instances||
       !inventory_equipment_layout(stock,target,&slots,&slot_count))return false;
    // Stock aggregates include worn items; each actual object must appear in
    // either the carried pane or its equipped slot, never both. Keep only the
    // unreserved commodity count and exact unequipped instances here.
    const uint64_t upper=uint64_t(totals.stacks)+instances+slot_count;
    if(upper>UINT32_MAX||!reserve(&m.rows,&m.capacity,uint32_t(upper)))return false;
    bool changed=m.target!=target||m.target_identity!=id||m.owner!=owner;uint32_t n=0;
    auto put=[&](InventoryRow row){if(n>=m.count||!(m.rows[n].key==row.key))changed=true;m.rows[n++]=row;};
    struct ReservationRead {InventoryModel &model;const Content &content;uint32_t count;};
    ReservationRead read{m,*match.world.content,totals.stacks};
    if(slot_count&&!inventory_visit_equipped(stock,target,[](void *opaque,uint32_t,uint32_t resource){
        auto &r=*static_cast<ReservationRead *>(opaque);
        if(resource>=r.content.resource_count)return false;
        if(prefab_instance_item(*r.content.resources[resource]))return true;
        uint32_t lo=0,hi=r.count;
        while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(r.model.stacks[mid].resource<resource)lo=mid+1;else hi=mid;}
        if(lo==r.count||r.model.stacks[lo].resource!=resource||!r.model.stacks[lo].quantity)return false;
        --r.model.stacks[lo].quantity;return true;
    },&read))return false;
    for(uint32_t i=0;i<totals.stacks;++i){
        const auto &s=m.stacks[i];if(s.resource>=match.world.content->resource_count)return false;
        if(prefab_instance_item(*match.world.content->resources[s.resource])||!s.quantity)continue;
        InventoryRow row{};row.key={InventoryRowKind::commodity,s.resource};row.resource=s.resource;row.quantity=s.quantity;put(row);
    }
    for(uint32_t i=0;i<instances;++i){
        const auto &v=m.instances[i];if(v.slot!=UINT32_MAX){if(v.slot>=slot_count)return false;continue;}
        const auto identity=world_identity(match.world,v.entity);if(!identity)return false;
        InventoryRow row{};row.key={InventoryRowKind::instance,identity};row.identity=identity;row.resource=v.resource;row.slot=UINT32_MAX;row.quantity=1;row.durability=v.durability;row.maximum=v.maximum;put(row);
    }
    const uint32_t carried=n;
    for(uint32_t i=0;i<slot_count;++i){
        InventoryRow row{};row.key={InventoryRowKind::slot,i};row.slot=i;
        if(!inventory_slot_resource(stock,target,i,&row.resource))return false;
        row.quantity=row.resource==inventory_no_item?0:1;put(row);
    }
    for(uint32_t i=0;i<instances;++i){
        const auto &v=m.instances[i];if(v.slot==UINT32_MAX)continue;
        if(v.slot>=slot_count)return false;
        auto &row=m.rows[carried+v.slot];if(row.identity||v.resource!=row.resource)return false;
        row.identity=world_identity(match.world,v.entity);if(!row.identity)return false;
        row.durability=v.durability;row.maximum=v.maximum;
    }
    changed|=m.count!=n||m.carried_count!=carried;
    if(changed){if(m.revision==UINT64_MAX)return false;++m.revision;}
    m.target=target;m.owner=owner;m.target_identity=id;m.owner_identity=owner_id;m.inventory_revision=inventory_revision;m.count=n;m.carried_count=carried;m.totals=totals;m.slots=slots;m.slot_count=slot_count;return true;
}
const InventoryRow *inventory_model_find(const InventoryModel &m,InventoryRowKey key){
    if(key.kind==InventoryRowKind::none)return nullptr;
    for(uint32_t i=0;i<m.count;++i)if(m.rows[i].key==key)return m.rows+i;
    return nullptr;
}
InventoryAction inventory_model_action(const InventoryModel &m,const MatchRuntime &match,InventoryRowKey item,InventoryRowKey slot){
    const auto *s=inventory_model_find(m,slot);
    if(!s||s->key.kind!=InventoryRowKind::slot||!current(m,match)||!exact_slot(m,match,*s)||
       !match_can_change_equipment(match,m.owner,m.target))return InventoryAction::none;
    if(s->resource!=inventory_no_item)return InventoryAction::unequip;
    const auto *i=inventory_model_find(m,item);auto *stock=logistics_inventory(match.logistics);
    if(!i||!inventory_slot_accepts(stock,m.target,s->slot,i->resource))return InventoryAction::none;
    if(i->key.kind==InventoryRowKind::commodity){uint64_t held{},reserved{};
        return inventory_quantity(stock,m.target,i->resource,&held)&&inventory_equipped_quantity(stock,m.target,i->resource,&reserved)&&held>reserved?InventoryAction::equip:InventoryAction::none;}
    if(i->key.kind==InventoryRowKind::instance){ItemInstanceView v{};const auto entity=world_resolve_identity(match.world,i->identity);
        if(inventory_instance_view(stock,entity,&v)&&v.container==m.target&&v.slot==UINT32_MAX&&v.resource==i->resource&&(!v.maximum||v.durability))return InventoryAction::equip;}
    return InventoryAction::none;
}
InventoryStatus inventory_model_execute(const InventoryModel &m,MatchRuntime &match,InventoryRowKey item,InventoryRowKey slot,InventoryAction expected){
    if(expected==InventoryAction::none||inventory_model_action(m,match,item,slot)!=expected)return INVENTORY_STALE;
    const auto *s=inventory_model_find(m,slot);
    if(expected==InventoryAction::unequip)return match_unequip_slot(&match,m.owner,m.target,s->slot);
    const auto *i=inventory_model_find(m,item);
    return i->key.kind==InventoryRowKind::instance?match_equip_item_instance(&match,m.owner,m.target,i->identity,s->slot):
        match_equip_slot(&match,m.owner,m.target,{},s->slot,i->resource);
}

bool inventory_model_live_revision(const InventoryModel &m,const MatchRuntime &match,uint64_t *out){
    return current(m,match)&&inventory_read_revision(logistics_inventory(match.logistics),m.owner,m.target,out);
}
InventoryDragScope inventory_model_drag_scope(const InventoryModel &m){
    return m.owner_identity&&m.target_identity&&m.inventory_revision&&m.inventory_revision!=UINT64_MAX?
        InventoryDragScope{m.owner_identity,m.target_identity,m.inventory_revision}:InventoryDragScope{};
}
InventoryAction inventory_model_drag_action(const InventoryModel &m,const MatchRuntime &match,InventoryDragScope scope,InventoryRowKey source,InventoryRowKey destination){
    const auto current_scope=inventory_model_drag_scope(m);uint64_t live{};
    if(!scope.revision||scope.owner!=current_scope.owner||scope.target!=current_scope.target||scope.revision!=current_scope.revision||
       !inventory_model_live_revision(m,match,&live)||live!=scope.revision)return InventoryAction::none;
    const auto *from=inventory_model_find(m,source);
    if(!from||!from->quantity)return InventoryAction::none;
    if(source.kind==InventoryRowKind::slot&&destination.kind==InventoryRowKind::none)
        return inventory_model_action(m,match,{},source)==InventoryAction::unequip?InventoryAction::unequip:InventoryAction::none;
    if(source.kind==InventoryRowKind::commodity||source.kind==InventoryRowKind::instance){
        const auto *to=inventory_model_find(m,destination);
        if(to&&to->key.kind==InventoryRowKind::slot&&to->resource==inventory_no_item&&
           inventory_model_action(m,match,source,destination)==InventoryAction::equip)return InventoryAction::equip;
    }
    return InventoryAction::none;
}
InventoryStatus inventory_model_drag_execute(const InventoryModel &m,MatchRuntime &match,InventoryDragScope scope,InventoryRowKey source,InventoryRowKey destination){
    const auto action=inventory_model_drag_action(m,match,scope,source,destination);
    if(action==InventoryAction::equip)return inventory_model_execute(m,match,source,destination,action);
    if(action==InventoryAction::unequip)return inventory_model_execute(m,match,{},source,action);
    return INVENTORY_STALE;
}
}
