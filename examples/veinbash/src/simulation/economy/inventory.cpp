#include "simulation/anatomy.hpp"
#include "simulation/actors/mobility.hpp"
#include "simulation/economy/inventory.hpp"
#include "simulation/economy/inventory_save_access.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "content/content.hpp"
#include "simulation/world/world.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
constexpr uint32_t none = UINT32_MAX;
struct Container {
    uint32_t head,equipment_head,equipment_count,slot_count;
    const InventoryEquipmentSlot *slots;
    bool owns_capacity;
    ecs::EcsEntity item_head{};uint32_t item_count{}; // derived location index
    uint64_t revision{}; // runtime-only semantic inventory revision
};
struct ItemLocation {ecs::EcsEntity container,next;uint32_t resource,slot{none};};
struct StagedInstance {ecs::EcsEntity entity;uint32_t resource,slot;};
struct Equipment {ecs::EcsEntity container;uint32_t slot,resource,next;};
struct Deposit {
    uint64_t remaining;
    uint32_t resource, required_tool;
};
struct Stack {
    uint64_t quantity; // zero = free
    ecs::EcsEntity container;
    uint32_t resource, next;
};
struct Change {
    uint64_t before, after;
    uint32_t resource;
};
struct Totals {
    uint64_t units;
    long double mass;
    uint32_t stacks,instance_groups{},instance_slots{};
};
struct Search {
    uint32_t found, previous;
};
InventoryStatus status(ecs::EcsStatus s) {
    switch (s) {
    case ecs::ECS_OK:
        return INVENTORY_OK;
    case ecs::ECS_LIMIT:
    case ecs::ECS_MEMORY:
        return INVENTORY_LIMIT;
    case ecs::ECS_STALE:
    case ecs::ECS_NOT_FOUND:
        return INVENTORY_STALE;
    default:
        return INVENTORY_INVALID;
    }
}
} // namespace
struct InventoryLedger {
    ecs::EcsWorld *world;
    const Content *content;
    ecs::EcsComponent stock, deposit,owner,capacity;
    uint32_t max_stacks, max_terms, free_head, free_count;
    Stack *stacks;
    Change *changes;
    Equipment *equipment;
    uint32_t max_equipment,equipment_free_head,equipment_free_count;
    size_t allocated_bytes,max_bytes;
    void *bootstrap_items{};uint32_t bootstrap_capacity{};size_t bootstrap_bytes{};
    World *authority;ecs::EcsComponent location{none};uint32_t max_instances,instance_count;
    bool sealed;
    uint64_t change_clock; // runtime-only; never serialized
};

namespace {
bool resource_valid(const InventoryLedger *l, uint32_t resource) {
    return l && resource < l->content->resource_count;
}
void inventory_changed(InventoryLedger *l,ecs::EcsEntity actor,Container *known=nullptr,bool mobility=true){
    if(!known)known=static_cast<Container *>(ecs::ecs_get(l->world,actor,l->stock));
    if(known){
        if(l->change_clock!=UINT64_MAX)++l->change_clock;
        known->revision=l->change_clock;
    }
    if(mobility&&l->authority&&l->authority->mobility)mobility_mark_dirty(*l->authority,actor);
}
bool unique_resource(const InventoryLedger *l,uint32_t resource){return resource_valid(l,resource)&&prefab_instance_item(*l->content->resources[resource]);}
bool instance_definition_valid(const InventoryLedger *l,uint32_t resource){
    if(!unique_resource(l,resource))return false;
    const auto &def=*l->content->resources[resource];
    return !prefab_motion(def)&&!prefab_footprint(def)&&!prefab_inventory_capacity(def);
}
const Container *container(const InventoryLedger *l, ecs::EcsEntity e) {
    if (!l)
        return nullptr;
    return static_cast<const Container *>(ecs::ecs_get_const(l->world, e, l->stock));
}
const InventoryCapacity *capacity(const InventoryLedger *l,ecs::EcsEntity entity){
    return l?static_cast<const InventoryCapacity *>(ecs::ecs_get_const(l->world,entity,l->capacity)):nullptr;
}
ecs::EcsEntity ledger_owner(const InventoryLedger *l,ecs::EcsEntity e){
    const auto *v=static_cast<const Owner *>(ecs::ecs_get_const(l->world,e,l->owner));return v?v->owner:ecs::EcsEntity{};
}
InventoryStatus authorized(InventoryLedger *l, ecs::EcsEntity entity, ecs::EcsEntity owner, Container **out) {
    if (!l || !owner.generation || !entity.generation)
        return INVENTORY_INVALID;
    if (!ecs::ecs_alive(l->world, owner) || !ecs::ecs_alive(l->world, entity))
        return INVENTORY_STALE;
    auto *c = static_cast<Container *>(ecs::ecs_get(l->world, entity, l->stock));
    if (!c)
        return INVENTORY_INVALID;
    if ((ledger_owner(l,entity)!=owner))
        return INVENTORY_OWNER;
    *out = c;
    return INVENTORY_OK;
}
bool slot_allows(const InventoryLedger *l,const Container &c,uint32_t slot,uint32_t resource){
    if(slot>=c.slot_count||!resource_valid(l,resource))return false;
    const auto &s=c.slots[slot];
    uint32_t lo=0,hi=s.allowed_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(s.allowed[mid]<resource)lo=mid+1;else hi=mid;}
    return lo<s.allowed_count&&s.allowed[lo]==resource;
}
bool slot_available(const InventoryLedger *l,const Container &c,ecs::EcsEntity actor,uint32_t slot,uint32_t resource){
    return slot_allows(l,c,slot,resource)&&(!l->authority||!l->authority->anatomy||anatomy_slot_accepts(*l->authority,actor,slot,resource));
}
bool valid_slots(const InventoryLedger *l,const InventoryEquipmentSlot *slots,uint32_t count){
    if(count&&!slots)return false;
    for(uint32_t i=0;i<count;++i){
        const auto &s=slots[i];
        if(!s.id||!*s.id||!s.allowed_count||!s.allowed||(i&&strcmp(slots[i-1].id,s.id)>=0))return false;
        bool initial=s.initial==inventory_no_item;
        for(uint32_t j=0;j<s.allowed_count;++j){
            if(!resource_valid(l,s.allowed[j])||(j&&s.allowed[j-1]>=s.allowed[j]))return false;
            initial|=s.allowed[j]==s.initial;
        }
        if(!initial)return false;
    }
    return true;
}
bool scan_equipment(const InventoryLedger *l,ecs::EcsEntity actor,const Container &c,uint32_t slot,
                    uint32_t resource,Search *search,uint64_t *reserved){
    Search found{none,none};uint32_t previous=none,count=0;
    uint64_t n=0;
    for(uint32_t at=c.equipment_head;at!=none;at=l->equipment[at].next){
        if(at>=l->max_equipment||count>=c.equipment_count)return false;
        const auto &e=l->equipment[at];
        if(e.container!=actor||!slot_allows(l,c,e.slot,e.resource)||
           (previous!=none&&l->equipment[previous].slot>=e.slot))return false;
        if(e.slot==slot)found={at,previous};else if(e.slot<slot)found.previous=at;
        n+=e.resource==resource;previous=at;++count;
    }
    if(count!=c.equipment_count)return false;
    if(search)*search=found;
    if(reserved)*reserved=n;
    return true;
}
uint32_t &equipment_link(InventoryLedger &l,Container &c,uint32_t previous){
    return previous==none?c.equipment_head:l.equipment[previous].next;
}
void occupy_slot(InventoryLedger *l,ecs::EcsEntity actor,Container &c,Search search,uint32_t slot,uint32_t item){
    if(search.found!=none){l->equipment[search.found].resource=item;return;}
    const uint32_t at=l->equipment_free_head;auto &head=equipment_link(*l,c,search.previous);
    l->equipment_free_head=l->equipment[at].next;
    l->equipment[at]={actor,slot,item,head};head=at;
    --l->equipment_free_count;++c.equipment_count;
}
void release_equipment(InventoryLedger *l,Container &c,Search search){
    const uint32_t at=search.found;
    equipment_link(*l,c,search.previous)=l->equipment[at].next;
    l->equipment[at]={{},none,none,l->equipment_free_head};l->equipment_free_head=at;
    ++l->equipment_free_count;--c.equipment_count;
}
const ItemLocation *item_location(const InventoryLedger *l,ecs::EcsEntity item){
    return l&&l->authority&&l->location!=none?static_cast<const ItemLocation *>(ecs::ecs_get_const(l->world,item,l->location)):nullptr;
}
ItemLocation *item_location_mut(InventoryLedger *l,ecs::EcsEntity item){
    return l&&l->authority&&l->location!=none?static_cast<ItemLocation *>(ecs::ecs_get(l->world,item,l->location)):nullptr;
}
bool item_less(uint32_t resource,ecs::EcsEntity item,uint32_t other_resource,ecs::EcsEntity other){
    return resource<other_resource||(resource==other_resource&&(item.index<other.index||(item.index==other.index&&item.generation<other.generation)));
}
bool instance_mass(const InventoryLedger *l,ecs::EcsEntity item,uint32_t resource,double *mass){
    if(!l->authority||!unique_resource(l,resource)||world_prefab(*l->authority,item)!=l->content->resources[resource]||
       !ecs::ecs_has(l->world,item,l->authority->instance_item))return false;
    const auto *v=static_cast<const ItemMass *>(ecs::ecs_get_const(l->world,item,l->authority->item_mass));
    if(!v||!isfinite(v->unit_mass)||!(v->unit_mass>0))return false;
    const auto *durability=static_cast<const Durability *>(ecs::ecs_get_const(l->world,item,l->authority->durability));
    if((prefab_durability(*l->content->resources[resource])&&!durability)||
       (durability&&(!durability->maximum||durability->current>durability->maximum)))return false;
    *mass=v->unit_mass;return true;
}
bool instance_slot(const InventoryLedger *l,const Container &c,uint32_t slot,ecs::EcsEntity *out){
    *out={};uint32_t count=0;
    for(auto at=c.item_head;at.generation;){
        if(count++>=c.item_count)return false;
        const auto *p=item_location(l,at);if(!p)return false;
        if(p->slot==slot){if(out->generation)return false;*out=at;}
        at=p->next;
    }
    return count==c.item_count;
}
// Canonical mass order is commodity stacks first, then individual item
// handles sorted by resource/generation. Every preflight uses this order.
bool scan_instances(const InventoryLedger *l,const Container &c,Totals &t,uint32_t sought=none,uint64_t *quantity=nullptr,
                    uint64_t *reserved=nullptr,ResourceAmount *rows=nullptr,uint32_t row_capacity=0,
                    const StagedInstance *extra=nullptr,uint32_t extra_count=0){
    if(extra_count&&!extra)return false;
    uint32_t count=0,previous_resource=none,added=0;ecs::EcsEntity previous{},owner{};
    uint64_t n=0,equipped=0,group=0;uint32_t row=0;
    auto append=[&](uint32_t resource,ecs::EcsEntity handle,uint32_t slot){
        double mass{};
        if((previous.generation&&!item_less(previous_resource,previous,resource,handle))||
           !instance_mass(l,handle,resource,&mass)||t.units==UINT64_MAX)return false;
        if(resource!=previous_resource){
            if(t.stacks==UINT32_MAX)return false;
            ++t.stacks;++t.instance_groups;group=0;
            if(rows){
                if(t.stacks>row_capacity)return false;
                row=0;while(row+1<t.stacks&&rows[row].resource<resource)++row;
                memmove(rows+row+1,rows+row,size_t(t.stacks-row-1)*sizeof(*rows));
                rows[row]={resource,0};
            }
        }
        ++t.units;t.mass+=mass;++group;
        if(rows)rows[row].quantity=group;
        n+=resource==sought;
        if(slot!=none){
            if(!slot_allows(l,c,slot,resource))return false;
            ++t.instance_slots;equipped+=resource==sought;
        }
        previous_resource=resource;previous=handle;return true;
    };
    for(auto at=c.item_head;at.generation;){
        if(count++>=c.item_count||count>l->max_instances)return false;
        const auto *p=item_location(l,at);
        if(!p||!p->container.generation||(owner.generation&&owner!=p->container)||
           (previous.generation&&!item_less(previous_resource,previous,p->resource,at)))return false;
        owner=p->container;
        while(added<extra_count&&item_less(extra[added].resource,extra[added].entity,p->resource,at)){
            const auto &entry=extra[added++];if(!append(entry.resource,entry.entity,entry.slot))return false;
        }
        if(!append(p->resource,at,p->slot))return false;
        at=p->next;
    }
    if(count!=c.item_count)return false;
    while(added<extra_count){const auto &entry=extra[added++];if(!append(entry.resource,entry.entity,entry.slot))return false;}
    if(quantity)*quantity=n;
    if(reserved)*reserved=equipped;
    return true;
}
bool add_totals(const InventoryLedger *l, Totals &t, uint32_t resource, uint64_t quantity) {
    if (!quantity || quantity > UINT64_MAX - t.units || !resource_valid(l, resource) ||
        t.stacks == UINT32_MAX)
        return false;
    t.units += quantity;
    // Quantity is exact and authoritative; mass is recomputed from actual
    // stack amounts and authored kg using wider arithmetic, not accumulated
    // into a mutable float balance that can drift over repeated transfers.
    t.mass += static_cast<long double>(quantity) * prefab_unit_mass(*l->content->resources[resource]);
    ++t.stacks;
    return true;
}
bool within(const InventoryCapacity &c,const Totals &t){
    return t.units<=c.units&&t.mass<=static_cast<long double>(c.mass_kg);
}
// Validates the actual linked contents and returns sorted insertion location.
// Stack ownership and bounded traversal prevent stale/corrupt indices being used.
bool scan(const InventoryLedger *l, ecs::EcsEntity entity, const Container &c, uint32_t sought, Totals *total,
          Search *search,ResourceAmount *rows=nullptr,uint32_t row_capacity=0) {
    Totals t{};
    Search result{none, none};
    uint32_t previous = none, at = c.head;
    while (at != none) {
        if (at >= l->max_stacks || t.stacks >= l->max_stacks)
            return false;
        const auto &s = l->stacks[at];
        if ((s.container != entity) || (previous != none && l->stacks[previous].resource >= s.resource) ||
            !add_totals(l, t, s.resource, s.quantity))
            return false;
        if(rows){
            if(t.stacks>row_capacity)return false;
            rows[t.stacks-1]={s.resource,s.quantity};
        }
        if (s.resource == sought) {
            result.found = at;
            result.previous = previous;
        } else if (s.resource < sought)
            result.previous = at;
        previous = at;
        at = s.next;
    }
    if(c.item_head.generation){const auto *first=item_location(l,c.item_head);if(!first||first->container!=entity)return false;}
    if(!scan_instances(l,c,t,sought,nullptr,nullptr,rows,row_capacity))return false;
    const auto *cap=capacity(l,entity);
    if(!cap||!inventory_capacity_valid(*cap)||!within(*cap,t))
        return false;
    if (total)
        *total = t;
    if (search)
        *search = result;
    return true;
}
uint32_t take_stack(InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource, uint64_t quantity,
                    uint32_t next) {
    const uint32_t at = l->free_head;
    l->free_head = l->stacks[at].next;
    --l->free_count;
    l->stacks[at] = {quantity, entity, resource, next};
    return at;
}
void release_stack(InventoryLedger *l, uint32_t at) {
    l->stacks[at] = {0, {}, 0, l->free_head};
    l->free_head = at;
    ++l->free_count;
}
uint32_t &link(InventoryLedger *l, Container &c, uint32_t previous) {
    return previous == none ? c.head : l->stacks[previous].next;
}
InventoryStatus incoming(const InventoryLedger *l,const Container &c,const InventoryCapacity &cap,const Totals &total,uint32_t resource,
                         uint64_t quantity, Search s, bool freed_slot) {
    if (!quantity || !resource_valid(l, resource)||unique_resource(l,resource))
        return INVENTORY_INVALID;
    if (quantity > cap.units-total.units)
        return INVENTORY_CAPACITY;
    if (s.found != none && quantity > UINT64_MAX - l->stacks[s.found].quantity)
        return INVENTORY_CAPACITY;
    // Evaluate the final mass in the same canonical resource order used by
    // inventory_totals/scan. Subtracting a rounded running balance could
    // otherwise accept a stock whose subsequent validation would fail.
    Totals final{};
    bool inserted = false;
    for (uint32_t at = c.head; at != none; at = l->stacks[at].next) {
        const auto &stack = l->stacks[at];
        if (!inserted && resource < stack.resource) {
            if (!add_totals(l, final, resource, quantity))
                return INVENTORY_CAPACITY;
            inserted = true;
        }
        const bool same_resource = stack.resource == resource;
        if (!add_totals(l, final, stack.resource, stack.quantity + (same_resource ? quantity : 0)))
            return INVENTORY_CAPACITY;
        inserted |= same_resource;
    }
    if (!inserted && !add_totals(l, final, resource, quantity))
        return INVENTORY_CAPACITY;
    if(!scan_instances(l,c,final)||!within(cap,final))
        return INVENTORY_CAPACITY;
    if (s.found == none && !l->free_count && !freed_slot)
        return INVENTORY_LIMIT;
    return INVENTORY_OK;
}
void add(InventoryLedger *l, ecs::EcsEntity entity, Container &c, Search search, ResourceAmount amount) {
    if (search.found != none) {
        l->stacks[search.found].quantity += amount.quantity;
        return;
    }
    auto &head = link(l, c, search.previous);
    head = take_stack(l, entity, amount.resource, amount.quantity, head);
}
void subtract(InventoryLedger *l, Container &c, Search search, uint64_t quantity) {
    auto &s = l->stacks[search.found];
    if (s.quantity == quantity) {
        link(l, c, search.previous) = s.next;
        release_stack(l, search.found);
    } else
        s.quantity -= quantity;
}
InventoryStatus supply(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity dst, ResourceAmount amount) {
    Container *c{};
    auto result = authorized(l, dst, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    Totals t{};
    Search search{};
    if (!scan(l, dst, *c, amount.resource, &t, &search))
        return INVENTORY_INVALID;
    result = incoming(l,*c,*capacity(l,dst),t,amount.resource, amount.quantity, search, false);
    if (result == INVENTORY_OK){add(l, dst, *c, search, amount);inventory_changed(l,dst,c);}
    return result;
}
bool valid_terms(const InventoryLedger *l, const ResourceAmount *terms, uint32_t count) {
    if (count && !terms)
        return false;
    for (uint32_t i = 0; i < count; ++i)
        if (!resource_valid(l, terms[i].resource) ||unique_resource(l,terms[i].resource)|| !terms[i].quantity ||
            (i && terms[i - 1].resource >= terms[i].resource))
            return false;
    return true;
}
} // namespace

InventoryLedger *inventory_create(ecs::EcsWorld *world, const Content *content, InventoryConfig config,ecs::EcsComponent owner,ecs::EcsComponent capacity_id,World *authority) {
    if(config.max_instances&&(!authority||authority->ecs!=world||authority->content!=content||
       !world_identity_enabled(*authority)||config.max_instances>authority->max_entities))return nullptr;
    if (!world || !content || (content->resource_count && !content->resources) || !config.max_stacks ||
        config.max_stacks == none || !config.max_recipe_terms || config.max_bytes < sizeof(InventoryLedger) ||
        size_t(config.max_stacks) > (config.max_bytes - sizeof(InventoryLedger)) / sizeof(Stack))
        return nullptr;
    const size_t pool_bytes = size_t(config.max_stacks) * sizeof(Stack);
    if (size_t(config.max_recipe_terms) >
        (config.max_bytes - sizeof(InventoryLedger) - pool_bytes) / sizeof(Change))
        return nullptr;
    for (uint32_t i = 0; i < content->resource_count; ++i)
        if (!isfinite(prefab_unit_mass(*content->resources[i])) || prefab_unit_mass(*content->resources[i]) <= 0)
            return nullptr;
    const size_t base_bytes=sizeof(InventoryLedger)+pool_bytes+size_t(config.max_recipe_terms)*sizeof(Change);
    const uint32_t equipment_count=config.max_equipment_slots?config.max_equipment_slots:config.max_stacks;
    if(equipment_count==none||size_t(equipment_count)>(config.max_bytes-base_bytes)/sizeof(Equipment))return nullptr;
    const size_t bytes=base_bytes+size_t(equipment_count)*sizeof(Equipment);
    auto *l = static_cast<InventoryLedger *>(malloc(bytes));
    if (!l)
        return nullptr;
    *l = {};
    l->world = world;l->authority=authority;l->max_instances=config.max_instances;l->location=none;
    l->content = content;
    l->max_stacks = l->free_count = config.max_stacks;
    l->max_terms = config.max_recipe_terms;
    l->allocated_bytes = bytes;l->max_bytes=config.max_bytes;
    l->stacks = reinterpret_cast<Stack *>(l + 1);
    l->changes = reinterpret_cast<Change *>(l->stacks + config.max_stacks);
    l->equipment=reinterpret_cast<Equipment *>(l->changes+config.max_recipe_terms);
    l->max_equipment=l->equipment_free_count=equipment_count;
    l->equipment_free_head=equipment_count?0:none;
    for(uint32_t i=0;i<equipment_count;++i)l->equipment[i]={{},none,none,i+1==equipment_count?none:i+1};
    for (uint32_t i = 0; i < config.max_stacks; ++i)
        l->stacks[i] = {0, {}, 0, i + 1 == config.max_stacks ? none : i + 1};
    const ecs::EcsComponentDesc ownership{sizeof(Owner),alignof(Owner),ecs::ECS_ARCHETYPE};
    ecs::EcsComponentDesc defs[5]{{sizeof(Container),alignof(Container),ecs::ECS_SPARSE},
        {sizeof(Deposit),alignof(Deposit),ecs::ECS_SPARSE}};
    uint32_t count=2;const bool standalone_owner=owner==none,standalone_capacity=capacity_id==none;
    const uint32_t owner_index=count;if(standalone_owner)defs[count++]=ownership;
    const uint32_t capacity_index=count;if(standalone_capacity)defs[count++]=inventory_capacity_schema.storage;
    const uint32_t loc_index=count;if(config.max_instances)defs[count++]={sizeof(ItemLocation),alignof(ItemLocation),ecs::ECS_SPARSE};
    ecs::EcsComponent ids[5]{};
    if((!standalone_owner&&!ecs::ecs_component_matches(world,owner,ownership))||
       (!standalone_capacity&&!ecs::ecs_component_matches(world,capacity_id,inventory_capacity_schema.storage))||
       ecs::ecs_register_bundle(world,defs,count,nullptr,0,ids)!=ecs::ECS_OK){free(l);return nullptr;}
    l->stock=ids[0];l->deposit=ids[1];if(config.max_instances)l->location=ids[loc_index];
    l->owner=standalone_owner?ids[owner_index]:owner;l->capacity=standalone_capacity?ids[capacity_index]:capacity_id;
    return l;
}
void inventory_destroy(InventoryLedger *l) { if(l){free(l->bootstrap_items);free(l);} }
InventoryStatus inventory_attach(InventoryLedger *l, ecs::EcsEntity entity, ecs::EcsEntity owner,
                                 InventoryCapacity cap,const InventoryEquipmentSlot *slots,uint32_t slot_count) {
    if (!l || !entity.generation || !owner.generation || !inventory_capacity_valid(cap)||!valid_slots(l,slots,slot_count))
        return INVENTORY_INVALID;
    if (!ecs::ecs_alive(l->world, entity) || !ecs::ecs_alive(l->world, owner))
        return INVENTORY_STALE;
    const bool present=ecs::ecs_has(l->world,entity,l->owner);
    if(present&&ledger_owner(l,entity)!=owner)return INVENTORY_OWNER;
    const auto *existing=capacity(l,entity);
    if(existing&&(existing->units!=cap.units||existing->mass_kg!=cap.mass_kg))return INVENTORY_INVALID;
    const bool own_capacity=!existing;
    const Owner ownership{owner};
    if(!present){const auto added=ecs::ecs_add(l->world,entity,l->owner,&ownership);if(added!=ecs::ECS_OK)return status(added);}
    if(own_capacity){
        const auto added=ecs::ecs_add(l->world,entity,l->capacity,&cap);
        if(added!=ecs::ECS_OK){if(!present)ecs::ecs_remove(l->world,entity,l->owner);return status(added);}
    }
    const Container c{none,none,0,slot_count,slots,own_capacity};
    const auto result=ecs::ecs_add(l->world,entity,l->stock,&c);
    if(result!=ecs::ECS_OK){
        if(own_capacity)ecs::ecs_remove(l->world,entity,l->capacity);
        if(!present)ecs::ecs_remove(l->world,entity,l->owner);
    }else inventory_changed(l,entity);
    return status(result);
}
InventoryStatus inventory_detach(InventoryLedger *l, ecs::EcsEntity entity, ecs::EcsEntity owner) {
    Container *c{};
    auto result = authorized(l, entity, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    if (c->head != none||c->item_count||c->item_head.generation)
        return INVENTORY_NOT_EMPTY;
    if (c->equipment_count||c->equipment_head!=none)
        return INVENTORY_TOOL;
    const bool own_capacity=c->owns_capacity;
    const auto removed=ecs::ecs_remove(l->world,entity,l->stock);
    if(removed!=ecs::ECS_OK)return status(removed);
    const auto detached=own_capacity?status(ecs::ecs_remove(l->world,entity,l->capacity)):INVENTORY_OK;
    if(detached==INVENTORY_OK)inventory_changed(l,entity);
    return detached;
}
InventoryStatus inventory_seed(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity entity,
                               ResourceAmount amount) {
    if (!l)
        return INVENTORY_INVALID;
    if (l->sealed)
        return INVENTORY_SEALED;
    return supply(l, owner, entity, amount);
}
namespace {
ecs::EcsEntity *instance_insertion_link(InventoryLedger *l,Container &c,ecs::EcsEntity item,uint32_t resource){
    ecs::EcsEntity *link=&c.item_head;
    while(link->generation){
        auto *p=item_location_mut(l,*link);if(!p)return nullptr;
        if(item_less(resource,item,p->resource,*link))break;
        link=&p->next;
    }
    return link;
}
void insert_instance(Container &c,ecs::EcsEntity &link,ItemLocation &location,ecs::EcsEntity item,ecs::EcsEntity container_id,uint32_t resource){
    location={container_id,link,resource,none};link=item;++c.item_count;
}
bool instance_incoming(InventoryLedger *l,ecs::EcsEntity entity,const Container &c,ecs::EcsEntity item,uint32_t resource){
    Totals old{},final{};
    if(!scan(l,entity,c,none,&old,nullptr))return false;
    for(uint32_t at=c.head;at!=none;at=l->stacks[at].next){
        const auto &s=l->stacks[at];if(!add_totals(l,final,s.resource,s.quantity))return false;
    }
    const StagedInstance extra{item,resource,none};
    return scan_instances(l,c,final,none,nullptr,nullptr,nullptr,0,&extra,1)&&within(*capacity(l,entity),final);
}
InventoryStatus move_instance(InventoryLedger *l,ecs::EcsEntity from_owner,ecs::EcsEntity to_owner,ecs::EcsEntity item,
                              ecs::EcsEntity destination,bool release_slot,uint32_t destination_slot=none){
    const auto *loc=item_location(l,item);if(!loc)return INVENTORY_STALE;
    const auto value=*loc;if(value.container==destination)return INVENTORY_INVALID;
    Container *from{},*to{};auto rc=authorized(l,value.container,from_owner,&from);if(rc!=INVENTORY_OK)return rc;
    rc=authorized(l,destination,to_owner,&to);if(rc!=INVENTORY_OK)return rc;
    if(value.slot!=none&&!release_slot)return INVENTORY_TOOL;
    if(destination_slot!=none){
        uint32_t current{};
        if(!slot_available(l,*to,destination,destination_slot,value.resource))return INVENTORY_TOOL;
        if(!inventory_slot_resource(l,destination,destination_slot,&current))return INVENTORY_INVALID;
        if(current!=none)return INVENTORY_TOOL;
    }
    if(!scan(l,value.container,*from,none,nullptr,nullptr))return INVENTORY_INVALID;
    if(!instance_incoming(l,destination,*to,item,value.resource))return INVENTORY_CAPACITY;
    auto *link=&from->item_head;
    while(link->generation&&*link!=item){
        auto *p=item_location_mut(l,*link);if(!p)return INVENTORY_INVALID;link=&p->next;
    }
    auto *destination_link=instance_insertion_link(l,*to,item,value.resource);
    auto *location=item_location_mut(l,item);
    if(*link!=item||!from->item_count||!destination_link||!location)return INVENTORY_INVALID;
    // Both links, lists and capacity are validated before the first write.
    *link=value.next;--from->item_count;
    insert_instance(*to,*destination_link,*location,item,destination,value.resource);
    location->slot=destination_slot;inventory_changed(l,value.container,from);inventory_changed(l,destination,to);return INVENTORY_OK;
}
}
InventoryStatus inventory_seed_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity entity,uint32_t resource,ecs::EcsEntity *out){
    if(!l||!out||!l->authority||!unique_resource(l,resource))return INVENTORY_INVALID;
    if(l->sealed)return INVENTORY_SEALED;
    if(l->location==none||l->instance_count>=l->max_instances)return INVENTORY_LIMIT;
    if(!instance_definition_valid(l,resource))return INVENTORY_INVALID; // nested/moving objects future
    const auto &def=*l->content->resources[resource];
    Container *c{};auto rc=authorized(l,entity,owner,&c);if(rc!=INVENTORY_OK)return rc;
    if(!scan(l,entity,*c,none,nullptr,nullptr))return INVENTORY_INVALID;
    if(!world_identity_prepare(*l->authority,1))return INVENTORY_LIMIT;
    ecs::EcsEntity item{};
    const auto spawned=world_spawn_prefab(*l->authority,def,{&l->location,1},1,&item);
    if(spawned!=ecs::ECS_OK)return status(spawned);
    // Private item exists but is not published to inventory or caller yet.
    c=static_cast<Container *>(ecs::ecs_get(l->world,entity,l->stock));
    if(!c||!instance_incoming(l,entity,*c,item,resource)){
        ecs::ecs_despawn(l->world,item);return INVENTORY_CAPACITY;
    }
    auto *link=instance_insertion_link(l,*c,item,resource);
    auto *location=item_location_mut(l,item);
    if(!link||!location||!world_identity_can_publish(*l->authority,&item,1)||
       !world_identity_publish(*l->authority,&item,1)){
        ecs::ecs_despawn(l->world,item);return INVENTORY_INVALID;
    }
    insert_instance(*c,*link,*location,item,entity,resource);
    ++l->instance_count;*out=item;inventory_changed(l,entity,c);return INVENTORY_OK;
}
InventoryStatus inventory_transfer_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,ecs::EcsEntity destination){
    return move_instance(l,owner,owner,item,destination,false);
}
InventoryStatus inventory_transfer_and_equip_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,ecs::EcsEntity actor,uint32_t slot){
    if(slot==none)return INVENTORY_INVALID;
    return move_instance(l,owner,owner,item,actor,false,slot);
}
InventoryStatus inventory_loot_instance(InventoryLedger *l,const World &w,ecs::EcsEntity looter,ecs::EcsEntity item,ecs::EcsEntity recipient){
    const auto *p=item_location(l,item);
    if(!p||l->authority!=&w||!l->sealed||!world_corpse(w,p->container)||!world_alive(w,recipient)||
       !world_motion(w,recipient)||world_owner(w,recipient)!=looter)return INVENTORY_INVALID;
    return move_instance(l,world_owner(w,p->container),looter,item,recipient,true);
}
InventoryStatus inventory_equip_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,uint32_t slot){
    auto *p=item_location_mut(l,item);if(!p)return INVENTORY_STALE;
    Container *c{};auto rc=authorized(l,p->container,owner,&c);if(rc!=INVENTORY_OK)return rc;
    if(!scan(l,p->container,*c,none,nullptr,nullptr))return INVENTORY_INVALID;
    if(!slot_available(l,*c,p->container,slot,p->resource))return INVENTORY_TOOL;
    uint32_t current{};if(!inventory_slot_resource(l,p->container,slot,&current))return INVENTORY_INVALID;
    if(p->slot==slot)return INVENTORY_OK;
    if(current!=none)return INVENTORY_TOOL;
    p->slot=slot;inventory_changed(l,p->container,c);return INVENTORY_OK;
}
InventoryStatus inventory_damage_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,uint32_t wear){
    auto *p=item_location_mut(l,item);if(!p)return INVENTORY_STALE;
    Container *c{};auto rc=authorized(l,p->container,owner,&c);if(rc!=INVENTORY_OK)return rc;
    auto *d=static_cast<Durability *>(ecs::ecs_get(l->world,item,l->authority->durability));
    if(!d||!d->maximum||d->current>d->maximum)return INVENTORY_INVALID;
    inventory_commit_wear({d,wear>=d->current?0:d->current-wear,l,p->container,p->slot!=none});return INVENTORY_OK;
}
bool inventory_preflight_wear(InventoryLedger *l,ecs::EcsEntity owner,const ItemInstanceView &before,uint32_t remaining,InventoryWearWrite *out){
    if(!out||!before.maximum||remaining>before.durability)return false;
    Container *container{};ItemInstanceView now{};ecs::EcsEntity equipped{};
    if(authorized(l,before.container,owner,&container)!=INVENTORY_OK||!inventory_instance_view(l,before.entity,&now)||
       now.container!=before.container||now.resource!=before.resource||now.slot!=before.slot||now.durability!=before.durability||now.maximum!=before.maximum||
       (before.slot!=none&&(!instance_slot(l,*container,before.slot,&equipped)||equipped!=before.entity)))return false;
    auto *d=static_cast<Durability *>(ecs::ecs_get(l->world,before.entity,l->authority->durability));
    if(!d)return false;
    *out={d,remaining,l,before.container,before.slot!=none};return true;
}
void inventory_commit_wear(InventoryWearWrite write){
    const uint32_t previous=write.destination->current;
    write.destination->current=write.remaining;
    if(previous!=write.remaining)inventory_changed(write.ledger,write.container,nullptr,write.worn);
}
bool inventory_instance_view(const InventoryLedger *l,ecs::EcsEntity item,ItemInstanceView *out){
    const auto *p=item_location(l,item);double mass{};
    if(!out||!p||!instance_mass(l,item,p->resource,&mass)||!container(l,p->container))return false;
    const auto *durability=static_cast<const Durability *>(ecs::ecs_get_const(l->world,item,l->authority->durability));
    if(durability&&(!durability->maximum||durability->current>durability->maximum))return false;
    *out={item,p->container,p->resource,p->slot,durability?durability->current:0,durability?durability->maximum:0};return true;
}
bool inventory_read_instances(const InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity entity,ItemInstanceView *rows,uint32_t capacity,uint32_t *count){
    const auto *c=container(l,entity);
    if(!c||!count||ledger_owner(l,entity)!=owner||!ecs::ecs_alive(l->world,owner)||c->item_count>capacity||(capacity&&!rows)||
       !scan(l,entity,*c,none,nullptr,nullptr))return false;
    uint32_t n=0;
    for(auto at=c->item_head;at.generation;){if(n==capacity||!inventory_instance_view(l,at,rows+n))return false;at=item_location(l,at)->next;++n;}
    *count=n;return true;
}
void inventory_finish_bootstrap(InventoryLedger *l) {
    if(l){
        l->sealed=true;free(l->bootstrap_items);l->bootstrap_items=nullptr;
        l->allocated_bytes-=l->bootstrap_bytes;l->bootstrap_bytes=0;l->bootstrap_capacity=0;
    }
}
bool inventory_bootstrap_finished(const InventoryLedger *l){return l&&l->sealed;}
bool inventory_quantity(const InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource, uint64_t *out) {
    const auto *c = container(l, entity);
    Search search{};
    if (!out || !resource_valid(l, resource) || !c || !ecs::ecs_alive(l->world,ledger_owner(l,entity)) ||
        !scan(l, entity, *c, resource, nullptr, &search))
        return false;
    if(unique_resource(l,resource)){Totals scratch{};return scan_instances(l,*c,scratch,resource,out);}
    *out = search.found == none ? 0 : l->stacks[search.found].quantity;
    return true;
}
bool inventory_available(const InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource, uint64_t *out) {
    const auto *c=container(l,entity);
    Totals total{};
    Search search{};
    if(!out||!resource_valid(l,resource)||unique_resource(l,resource)||!c||!ecs::ecs_alive(l->world,ledger_owner(l,entity))||
       !scan(l,entity,*c,resource,&total,&search))return false;
    const auto &cap=*capacity(l,entity);
    const uint64_t limit=cap.units-total.units;
    if(!limit){*out=0;return true;}
    // Capacity is authoritative here, not the rounded double displayed by
    // InventoryTotals. Verify the estimate using the same canonical ordered
    // mass sum as actual transfer/extract. Ignore pool-slot availability:
    // a transfer may free its source slot as part of the same transaction.
    auto fits=[&](uint64_t q){
        return !q||incoming(l,*c,cap,total,resource,q,search,true)==INVENTORY_OK;
    };
    const long double by_mass=(static_cast<long double>(cap.mass_kg)-total.mass)/
                               prefab_unit_mass(*l->content->resources[resource]);
    const uint64_t estimate=by_mass>=static_cast<long double>(limit)?limit:
                            by_mass>0?uint64_t(by_mass):0;
    const bool estimate_fits=fits(estimate);
    if(estimate_fits&&(estimate==limit||!fits(estimate+1))){*out=estimate;return true;}
    // Reordered positive sums can round differently near the capacity
    // boundary. Binary search only on that rare mismatch; monotonicity of
    // the canonical sum permits at most 64 checks without overflow.
    uint64_t lo=estimate_fits?estimate+1:0,hi=estimate_fits?limit:estimate-1;
    while(lo<hi){
        const uint64_t delta=hi-lo,mid=lo+delta/2+delta%2;
        if(fits(mid))lo=mid;
        else hi=mid-1;
    }
    *out=lo;return true;
}
static InventoryTotals stock_totals(const InventoryLedger *l,ecs::EcsEntity entity,const Container &c,const Totals &t){
    return {t.units,double(t.mass),t.stacks,*capacity(l,entity),c.equipment_count+t.instance_slots,c.item_count};
}
bool inventory_has_container(const InventoryLedger *l,ecs::EcsEntity e){return container(l,e)!=nullptr;}
bool inventory_read_revision(const InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity entity,uint64_t *out){
    if(!l||!out||!owner.generation||!entity.generation||!ecs::ecs_alive(l->world,owner)||!ecs::ecs_alive(l->world,entity)||
       ledger_owner(l,entity)!=owner)return false;
    const auto *c=container(l,entity);
    if(!c||!c->revision)return false;
    *out=c->revision;return true;
}
bool inventory_totals(const InventoryLedger *l, ecs::EcsEntity entity, InventoryTotals *out) {
    const auto *c = container(l, entity);
    Totals t{};
    if (!out || !c || !ecs::ecs_alive(l->world,ledger_owner(l,entity)) || !scan(l, entity, *c, none, &t, nullptr))
        return false;
    *out=stock_totals(l,entity,*c,t);
    return true;
}
bool inventory_visual_cargo(const InventoryLedger *l,ecs::EcsEntity entity,uint32_t *out){
    const auto *c=container(l,entity);Totals total{};
    if(!out||!c||!scan(l,entity,*c,none,&total,nullptr)||!scan_equipment(l,entity,*c,none,none,nullptr,nullptr))return false;
    uint32_t choice=none;long double best=0;
    if(total.units<=uint64_t(c->equipment_count)+total.instance_slots){*out=choice;return true;}
    auto eligible=[&](uint32_t resource){return prefab_cargo_visible(*l->content->resources[resource]);};
    auto consider=[&](uint32_t resource,long double mass){
        if(mass>best||(mass>0&&mass==best&&resource<choice)){best=mass;choice=resource;}
    };
    for(uint32_t at=c->head;at!=none;at=l->stacks[at].next){
        const auto &s=l->stacks[at];if(!eligible(s.resource))continue;
        uint64_t reserved{};
        if(!scan_equipment(l,entity,*c,none,s.resource,nullptr,&reserved)||reserved>s.quantity)return false;
        consider(s.resource,static_cast<long double>(s.quantity-reserved)*prefab_unit_mass(*l->content->resources[s.resource]));
    }
    uint32_t group=none;long double weight=0;
    for(auto at=c->item_head;at.generation;){
        const auto *item=item_location(l,at);if(!item||item->container!=entity)return false;
        if(group!=item->resource){if(group!=none)consider(group,weight);weight=0;group=item->resource;}
        if(item->slot==none&&eligible(group)){
            double mass{};if(!instance_mass(l,at,group,&mass))return false;weight+=mass;
        }
        at=item->next;
    }
    if(group!=none)consider(group,weight);
    *out=choice;return true;
}
bool inventory_read_stacks(const InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity entity,
                           ResourceAmount *rows,uint32_t capacity,InventoryTotals *out){
    const auto *c=container(l,entity);Totals total{};
    if(!out||!c||!owner.generation||!ecs::ecs_alive(l->world,owner)||ledger_owner(l,entity)!=owner||
       (capacity&&!rows)||!scan(l,entity,*c,none,&total,nullptr,rows,capacity)||total.stacks>capacity)return false;
    *out=stock_totals(l,entity,*c,total);
    return true;
}
InventoryStats inventory_stats(const InventoryLedger *l) {
    return l ? InventoryStats{l->max_stacks-l->free_count,l->max_stacks,l->allocated_bytes,
                                l->max_equipment-l->equipment_free_count,l->max_equipment,l->instance_count,l->max_instances}
             : InventoryStats{};
}
bool inventory_integrity(const InventoryLedger *l) {
    if (!l || l->free_count > l->max_stacks||l->equipment_free_count>l->max_equipment)
        return false;
    uint32_t free_count = 0;
    for (uint32_t i = l->free_head; i != none; i = l->stacks[i].next) {
        if (i >= l->max_stacks || l->stacks[i].quantity || free_count == l->max_stacks)
            return false;
        ++free_count;
    }
    if (free_count != l->free_count)
        return false;
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(l->world, {&l->stock, 1}, {}, &q) != ecs::ECS_OK)
        return false;
    uint32_t free_equipment=0;
    for(uint32_t i=l->equipment_free_head;i!=none;i=l->equipment[i].next){
        if(i>=l->max_equipment||l->equipment[i].container.generation||free_equipment==l->max_equipment)return false;
        ++free_equipment;
    }
    if(free_equipment!=l->equipment_free_count)return false;
    uint64_t reachable = 0,equipped_reachable=0,instances=0;
    ecs::EcsBatch b{};
    ecs::EcsStatus rc{};
    while ((rc = ecs::ecs_query_next(&q, &b)) == ecs::ECS_OK) {
        size_t stride = 0;
        const auto *c = static_cast<const Container *>(ecs::ecs_batch_column(&b, l->stock, &stride));
        if (!c || stride != sizeof(Container))
            return false;
        for (uint32_t j = 0; j < b.count; ++j) {
            Totals total{};
            if (!ecs::ecs_alive(l->world,ledger_owner(l,b.entities[j])) || !scan(l, b.entities[j], c[j], none, &total, nullptr))
                return false;
            reachable += total.stacks-total.instance_groups;
            instances+=c[j].item_count;
            if (reachable > l->max_stacks)
                return false;
            const auto actor=b.entities[j];
            if(!valid_slots(l,c[j].slots,c[j].slot_count)||!scan_equipment(l,actor,c[j],none,none,nullptr,nullptr))
                return false;
            equipped_reachable+=c[j].equipment_count;
            if(equipped_reachable>l->max_equipment)return false;
            uint64_t amount=0,reserved=0;
            for(auto at=c[j].item_head;at.generation;){
                const auto *item=item_location(l,at);if(!item)return false;
                if(item->slot!=none){
                    if(!slot_available(l,c[j],actor,item->slot,item->resource))return false;
                    Search conflict{};ecs::EcsEntity exact{};
                    if(!scan_equipment(l,actor,c[j],item->slot,none,&conflict,nullptr)||conflict.found!=none||
                       !instance_slot(l,c[j],item->slot,&exact)||exact!=at)return false;
                }
                at=item->next;
            }
            for(uint32_t at=c[j].equipment_head;at!=none;at=l->equipment[at].next){
                const auto resource=l->equipment[at].resource;
                if(!slot_available(l,c[j],actor,l->equipment[at].slot,resource)||!inventory_quantity(l,actor,resource,&amount)||
                   !scan_equipment(l,actor,c[j],none,resource,nullptr,&reserved)||reserved>amount)return false;
            }
        }
    }
    if(rc!=ecs::ECS_END||instances!=l->instance_count||reachable!=l->max_stacks-l->free_count||
       equipped_reachable!=l->max_equipment-l->equipment_free_count)return false;
    if(l->location==none)return !instances;
    if(ecs::ecs_query_begin(l->world,{&l->location,1},{},&q)!=ecs::ECS_OK)return false;
    uint64_t actual=0;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)actual+=b.count;
    return rc==ecs::ECS_END&&actual==instances;
}
namespace {
InventoryStatus transfer(InventoryLedger *l,ecs::EcsEntity source_owner,ecs::EcsEntity dest_owner,ecs::EcsEntity src,
                         ecs::EcsEntity dst, ResourceAmount amount,uint32_t equip_slot=none,uint32_t source_slot=none) {
    if ((src == dst) || !amount.quantity || !resource_valid(l, amount.resource)||unique_resource(l,amount.resource))
        return INVENTORY_INVALID;
    Container *a{}, *b{};
    auto result = authorized(l, src, source_owner, &a);
    if (result != INVENTORY_OK)
        return result;
    result = authorized(l, dst, dest_owner, &b);
    if (result != INVENTORY_OK)
        return result;
    Totals bt{};
    Search as{}, bs{};
    if (!scan(l, src, *a, amount.resource, nullptr, &as) || !scan(l, dst, *b, amount.resource, &bt, &bs))
        return INVENTORY_INVALID;
    if (as.found == none || l->stacks[as.found].quantity < amount.quantity)
        return INVENTORY_INSUFFICIENT;
    const bool freed = l->stacks[as.found].quantity == amount.quantity;
    uint64_t reserved{};Search released{};
    if(!scan_equipment(l,src,*a,source_slot,amount.resource,&released,&reserved))return INVENTORY_INVALID;
    if(source_slot!=none){
        if(amount.quantity!=1||source_slot>=a->slot_count||released.found==none||
           l->equipment[released.found].resource!=amount.resource||!reserved)return INVENTORY_TOOL;
        --reserved; // preflight with exactly the selected reservation released
    }
    if(l->stacks[as.found].quantity-amount.quantity<reserved)return INVENTORY_TOOL;
    result = incoming(l,*b,*capacity(l,dst),bt,amount.resource,amount.quantity,bs,freed);
    if (result != INVENTORY_OK)
        return result;
    Search target_slot{};
    const bool slot_target=equip_slot!=none;
    if(slot_target){
        uint64_t target_reserved{};
        ecs::EcsEntity occupied{};if(!instance_slot(l,*b,equip_slot,&occupied)||occupied.generation||!slot_available(l,*b,dst,equip_slot,amount.resource))return INVENTORY_TOOL;
        if(!scan_equipment(l,dst,*b,equip_slot,amount.resource,&target_slot,&target_reserved))return INVENTORY_INVALID;
        if(target_slot.found==none&&!l->equipment_free_count)return INVENTORY_LIMIT;
        const uint64_t available=(bs.found==none?0:l->stacks[bs.found].quantity)+amount.quantity;
        const bool same=target_slot.found!=none&&l->equipment[target_slot.found].resource==amount.resource;
        if(target_reserved>available||(!same&&target_reserved==available))return INVENTORY_INSUFFICIENT;
    }
    // All checks complete: removal can provide the exact pool slot required
    // by the destination even if the bounded stack pool was full.
    if(source_slot!=none)release_equipment(l,*a,released);
    subtract(l, *a, as, amount.quantity);
    add(l,dst,*b,bs,amount);
    if(slot_target)occupy_slot(l,dst,*b,target_slot,equip_slot,amount.resource);
    inventory_changed(l,src,a);inventory_changed(l,dst,b);return INVENTORY_OK;
}
} // namespace
InventoryStatus inventory_transfer(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity src,
                                   ecs::EcsEntity dst, ResourceAmount amount) {
    return transfer(l,owner,owner,src,dst,amount);
}
InventoryStatus inventory_loot_corpse(InventoryLedger *l,const World &w,ecs::EcsEntity looter,
                                      ecs::EcsEntity body,ecs::EcsEntity recipient,ResourceAmount amount,uint32_t source_slot){
    if(!l||l->world!=w.ecs||!l->sealed||!world_corpse(w,body)||world_alive(w,body)||!world_alive(w,recipient)||
       !world_motion(w,recipient)||world_owner(w,recipient)!=looter)return INVENTORY_INVALID;
    return transfer(l,world_owner(w,body),looter,body,recipient,amount,none,source_slot);
}
InventoryStatus inventory_transfer_and_equip_slot(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity src,
                                              ecs::EcsEntity actor,uint32_t slot,uint32_t resource){
    if(slot==none)return INVENTORY_INVALID;
    return transfer(l,owner,owner,src,actor,{resource,1},slot);
}
InventoryStatus inventory_equip_slot(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t slot,uint32_t resource){
    Container *c{};auto result=authorized(l,actor,owner,&c);
    if(result!=INVENTORY_OK)return result;
    ecs::EcsEntity occupied{};if(unique_resource(l,resource)||!instance_slot(l,*c,slot,&occupied)||occupied.generation||!slot_available(l,*c,actor,slot,resource))return INVENTORY_TOOL;
    Search existing{},stock{};uint64_t reserved{};
    if(!scan_equipment(l,actor,*c,slot,resource,&existing,&reserved)||
       !scan(l,actor,*c,resource,nullptr,&stock))return INVENTORY_INVALID;
    if(existing.found!=none&&l->equipment[existing.found].resource==resource)return INVENTORY_OK;
    if(stock.found==none||l->stacks[stock.found].quantity<=reserved)return INVENTORY_INSUFFICIENT;
    if(existing.found==none&&!l->equipment_free_count)return INVENTORY_LIMIT;
    occupy_slot(l,actor,*c,existing,slot,resource);inventory_changed(l,actor,c);return INVENTORY_OK;
}
InventoryStatus inventory_unequip_slot(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t slot){
    Container *c{};const auto result=authorized(l,actor,owner,&c);
    if(result!=INVENTORY_OK)return result;
    if(slot>=c->slot_count)return INVENTORY_INVALID;
    ecs::EcsEntity item{};if(!instance_slot(l,*c,slot,&item))return INVENTORY_INVALID;
    if(item.generation){auto *p=item_location_mut(l,item);if(!p)return INVENTORY_INVALID;p->slot=none;inventory_changed(l,actor,c);return INVENTORY_OK;}
    Search existing{};
    if(!scan_equipment(l,actor,*c,slot,none,&existing,nullptr))return INVENTORY_INVALID;
    if(existing.found==none)return INVENTORY_OK;
    release_equipment(l,*c,existing);inventory_changed(l,actor,c);return INVENTORY_OK;
}
static InventoryStatus release_matching_slots(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                             InventorySlotRelease select,void *context,bool commit){
    Container *c{};const auto result=authorized(l,actor,owner,&c);
    if(result!=INVENTORY_OK)return result;
    if(!select||l->equipment_free_count>l->max_equipment||!scan(l,actor,*c,none,nullptr,nullptr)||
       !scan_equipment(l,actor,*c,none,none,nullptr,nullptr))return INVENTORY_INVALID;
    // All reads and ownership/quantity/slot conflict checks precede mutation.
    // The static slot scan remains valid for a slot about to lose capability.
    uint32_t releasing=0;
    for(uint32_t at=c->equipment_head;at!=none;at=l->equipment[at].next){
        const auto &gear=l->equipment[at];if(!select(context,gear.slot))continue;
        ecs::EcsEntity instance{};uint64_t held{},reserved{};
        if(!instance_slot(l,*c,gear.slot,&instance)||instance.generation||
           !inventory_quantity(l,actor,gear.resource,&held)||!scan_equipment(l,actor,*c,none,gear.resource,nullptr,&reserved)||
           !reserved||reserved>held||releasing>=l->max_equipment-l->equipment_free_count)return INVENTORY_INVALID;
        ++releasing;
    }
    for(auto at=c->item_head;at.generation;){
        auto *item=item_location_mut(l,at);if(!item||item->container!=actor)return INVENTORY_INVALID;
        if(item->slot!=none&&select(context,item->slot)){
            ecs::EcsEntity exact{};Search conflict{};
            if(!instance_slot(l,*c,item->slot,&exact)||exact!=at||
               !scan_equipment(l,actor,*c,item->slot,none,&conflict,nullptr)||conflict.found!=none)return INVENTORY_INVALID;
        }
        at=item->next;
    }
    if(!commit)return INVENTORY_OK;
    // No fallible operation/structural mutation remains; release reservations
    // only, preserving exact commodity and unique item identities in stock.
    uint32_t prior=none;bool changed=false;
    for(uint32_t at=c->equipment_head;at!=none;){
        const uint32_t next=l->equipment[at].next;
        if(select(context,l->equipment[at].slot)){release_equipment(l,*c,{at,prior});changed=true;}
        else prior=at;
        at=next;
    }
    for(auto at=c->item_head;at.generation;){
        auto *item=item_location_mut(l,at);
        if(item->slot!=none&&select(context,item->slot)){item->slot=none;changed=true;}
        at=item->next;
    }
    if(changed)inventory_changed(l,actor,c);
    return INVENTORY_OK;
}
InventoryStatus inventory_preflight_release_matching_slots(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,InventorySlotRelease select,void *context){
    return release_matching_slots(l,owner,actor,select,context,false);
}
InventoryStatus inventory_release_matching_slots(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,InventorySlotRelease select,void *context){
    return release_matching_slots(l,owner,actor,select,context,true);
}
namespace {
bool slot_contents(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t slot,uint32_t *resource,ecs::EcsEntity *instance){
    const auto *c=container(l,actor);Search search{};
    if(!c||slot>=c->slot_count||!scan_equipment(l,actor,*c,slot,none,&search,nullptr))return false;
    ecs::EcsEntity item{};if(!instance_slot(l,*c,slot,&item)||(item.generation&&search.found!=none))return false;
    const auto *location=item.generation?item_location(l,item):nullptr;
    if(item.generation&&(!location||location->container!=actor||location->slot!=slot||!slot_allows(l,*c,slot,location->resource)))return false;
    if(resource)*resource=location?location->resource:search.found==none?inventory_no_item:l->equipment[search.found].resource;
    if(instance)*instance=item;
    return true;
}
}
bool inventory_slot_resource(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t slot,uint32_t *out){return out&&slot_contents(l,actor,slot,out,nullptr);}
bool inventory_slot_instance(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t slot,ecs::EcsEntity *out){return out&&slot_contents(l,actor,slot,nullptr,out);}
bool inventory_visit_equipped(const InventoryLedger *l,ecs::EcsEntity actor,InventoryEquippedVisitor visit,void *ctx){
    const auto *c=container(l,actor);
    if(!c||!visit||!scan_equipment(l,actor,*c,none,none,nullptr,nullptr))return false;
    for(uint32_t at=c->equipment_head;at!=none;at=l->equipment[at].next){
        const auto &gear=l->equipment[at];if(!visit(ctx,gear.slot,gear.resource))return false;
    }
    uint32_t count=0;
    for(auto at=c->item_head;at.generation;){
        if(count++>=c->item_count)return false;
        const auto *item=item_location(l,at);
        if(!item||item->container!=actor)return false;
        if(item->slot!=none&&(!slot_allows(l,*c,item->slot,item->resource)||!visit(ctx,item->slot,item->resource)))return false;
        at=item->next;
    }
    return count==c->item_count;
}
bool inventory_equipped_quantity(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t resource,uint64_t *out){
    const auto *c=container(l,actor);
    if(!out||!c||!resource_valid(l,resource))return false;
    if(unique_resource(l,resource)){Totals scratch{};return scan_instances(l,*c,scratch,resource,nullptr,out);}
    return scan_equipment(l,actor,*c,none,resource,nullptr,out);
}
bool inventory_has_equipped(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t resource){
    uint64_t held{},reserved{};
    if(!inventory_equipped_quantity(l,actor,resource,&reserved)||!reserved||
       !inventory_quantity(l,actor,resource,&held)||reserved>held)return false;
    if(!unique_resource(l,resource))return true;
    const auto *c=container(l,actor);if(!c)return false;
    for(auto at=c->item_head;at.generation;){
        const auto *p=item_location(l,at);if(!p)return false;
        if(p->resource==resource&&p->slot!=none){
            const auto *durability=static_cast<const Durability *>(ecs::ecs_get_const(l->world,at,l->authority->durability));
            if(!durability||(durability->maximum&&durability->current&&durability->current<=durability->maximum))return true;
        }
        at=p->next;
    }
    return false;
}
bool inventory_equipment_layout(const InventoryLedger *l,ecs::EcsEntity actor,const InventoryEquipmentSlot **slots,uint32_t *count){
    const auto *c=container(l,actor);
    if(!c||!slots||!count)return false;
    *slots=c->slots;*count=c->slot_count;return true;
}
bool inventory_slot_accepts(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t slot,uint32_t resource){
    const auto *c=container(l,actor);
    return c&&slot_available(l,*c,actor,slot,resource);
}
bool inventory_choose_slot(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t resource,uint32_t *slot){
    const auto *c=container(l,actor);
    if(!c||!slot||!resource_valid(l,resource))return false;
    uint32_t first=none,matching=none;
    for(uint32_t i=0;i<c->slot_count;++i){
        if(!slot_available(l,*c,actor,i,resource))continue;
        uint32_t current{};
        if(!inventory_slot_resource(l,actor,i,&current))return false;
        if(current==inventory_no_item){*slot=i;return true;}
        if(first==none)first=i;
        if(current==resource&&matching==none)matching=i;
    }
    const auto chosen=matching!=none?matching:first;
    if(chosen==none)return false;
    *slot=chosen;return true;
}
namespace {
// Reusable cold bootstrap scratch, charged to the ledger's explicit budget.
// IDs retain authored slot order for stable publication; records are sorted
// only for the existing canonical mass/list traversal. Freed permanently at seal.
bool bootstrap_scratch(InventoryLedger &l,uint32_t count,StagedInstance **items,ecs::EcsEntity **ids){
    constexpr size_t stride=sizeof(StagedInstance)+sizeof(ecs::EcsEntity);
    static_assert(alignof(StagedInstance)>=alignof(ecs::EcsEntity));
    if(count>l.bootstrap_capacity){
        const size_t permanent=l.allocated_bytes-l.bootstrap_bytes;
        if(permanent>l.max_bytes||count>l.max_instances||size_t(count)>(l.max_bytes-permanent)/stride)return false;
        const size_t bytes=size_t(count)*stride;
        auto *scratch=realloc(l.bootstrap_items,bytes);if(!scratch)return false;
        l.bootstrap_items=scratch;l.bootstrap_capacity=count;l.bootstrap_bytes=bytes;l.allocated_bytes=permanent+bytes;
    }
    *items=static_cast<StagedInstance *>(l.bootstrap_items);
    *ids=reinterpret_cast<ecs::EcsEntity *>(*items+l.bootstrap_capacity);return true;
}
}
InventoryStatus inventory_seed_slots(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor){
    if(!l)return INVENTORY_INVALID;
    if(l->sealed)return INVENTORY_SEALED;
    Container *c{};auto result=authorized(l,actor,owner,&c);
    if(result!=INVENTORY_OK)return result;
    if(l->instance_count>l->max_instances||c->equipment_count||c->equipment_head!=none||!scan(l,actor,*c,none,nullptr,nullptr))return INVENTORY_INVALID;
    const auto *layouts=c->slots;const uint32_t slot_count=c->slot_count;
    // Commodity changes and unique starter requests are preflighted together.
    // Unique reservations live only in ItemLocation, never in the stock pool.
    uint32_t terms=0,slots=0,added=0,unique=0;
    for(uint32_t i=0;i<slot_count;++i){
        const auto item=layouts[i].initial;if(item==none)continue;
        if(!slot_available(l,*c,actor,i,item))return INVENTORY_INVALID;
        ecs::EcsEntity existing{};if(!instance_slot(l,*c,i,&existing)||existing.generation)return INVENTORY_INVALID;
        if(unique_resource(l,item)){
            if(!instance_definition_valid(l,item))return INVENTORY_INVALID;
            if(l->location==none||!l->authority||unique>=l->max_instances-l->instance_count)return INVENTORY_LIMIT;
            ++unique;continue;
        }
        if(slots==l->equipment_free_count)return INVENTORY_LIMIT;
        ++slots;uint32_t k=0;
        while(k<terms&&l->changes[k].resource<item)++k;
        if(k<terms&&l->changes[k].resource==item){++l->changes[k].after;continue;}
        if(terms==l->max_terms)return INVENTORY_LIMIT;
        memmove(l->changes+k+1,l->changes+k,size_t(terms-k)*sizeof(Change));
        l->changes[k]={0,1,item};++terms;
    }
    Totals commodity{};uint32_t at=c->head;
    for(uint32_t i=0;i<terms;++i){
        auto &change=l->changes[i];
        while(at!=none&&l->stacks[at].resource<change.resource){
            const auto &s=l->stacks[at];if(!add_totals(l,commodity,s.resource,s.quantity))return INVENTORY_CAPACITY;
            at=s.next;
        }
        if(at!=none&&l->stacks[at].resource==change.resource){
            change.before=l->stacks[at].quantity;at=l->stacks[at].next;
            if(change.after>UINT64_MAX-change.before)return INVENTORY_CAPACITY;
        }else ++added;
        change.after+=change.before;
        if(!add_totals(l,commodity,change.resource,change.after))return INVENTORY_CAPACITY;
    }
    while(at!=none){const auto &s=l->stacks[at];if(!add_totals(l,commodity,s.resource,s.quantity))return INVENTORY_CAPACITY;at=s.next;}
    Totals final=commodity;const auto *cap=capacity(l,actor);
    if(!cap||!scan_instances(l,*c,final)||!within(*cap,final)||unique>cap->units-final.units)return INVENTORY_CAPACITY;
    if(added>l->free_count)return INVENTORY_LIMIT;
    StagedInstance *staged{};ecs::EcsEntity *ids{};uint32_t spawned=0;
    auto rollback=[&](InventoryStatus failure){while(spawned)ecs::ecs_despawn(l->world,ids[--spawned]);return failure;};
    if(unique){
        if(unique>l->authority->max_entities-ecs::ecs_entity_count(l->world)||!bootstrap_scratch(*l,unique,&staged,&ids)||
           !world_identity_prepare(*l->authority,unique))return INVENTORY_LIMIT;
        // Stage actual prefabs privately. No stable IDs, location links or
        // inventory quantities are published until the whole batch is valid.
        for(uint32_t i=0;i<slot_count;++i){const auto resource=layouts[i].initial;
            if(resource==none||!unique_resource(l,resource))continue;
            const auto r=world_spawn_prefab(*l->authority,*l->content->resources[resource],{&l->location,1},1,ids+spawned);
            if(r!=ecs::ECS_OK)return rollback(status(r));
            staged[spawned]={ids[spawned],resource,i};++spawned;
        }
        c=static_cast<Container *>(ecs::ecs_get(l->world,actor,l->stock));cap=capacity(l,actor);
        if(!c||!cap||spawned!=unique||!scan(l,actor,*c,none,nullptr,nullptr))return rollback(INVENTORY_INVALID);
        algorithm::heap_sort(staged,spawned,[](const auto &a,const auto &b){return item_less(a.resource,a.entity,b.resource,b.entity);});
        for(uint32_t i=0;i<spawned;++i)if(!item_location_mut(l,staged[i].entity))return rollback(INVENTORY_INVALID);
        final=commodity;
        if(!scan_instances(l,*c,final,none,nullptr,nullptr,nullptr,0,staged,spawned)||!within(*cap,final))return rollback(INVENTORY_CAPACITY);
        if(!world_identity_can_publish(*l->authority,ids,spawned))return rollback(INVENTORY_INVALID);
        // All ordinary failure paths precede ID publication; after this point
        // only already validated native pool/link writes remain.
        if(!world_identity_publish(*l->authority,ids,spawned))return rollback(INVENTORY_INVALID);
    }
    uint32_t *link=&c->head;
    for(uint32_t i=0;i<terms;++i){
        const auto &change=l->changes[i];
        while(*link!=none&&l->stacks[*link].resource<change.resource)link=&l->stacks[*link].next;
        if(change.before)l->stacks[*link].quantity=change.after;
        else *link=take_stack(l,actor,change.resource,change.after,*link);
        link=&l->stacks[*link].next;
    }
    uint32_t prior=none;
    for(uint32_t i=0;i<slot_count;++i){
        const auto item=layouts[i].initial;if(item==none||unique_resource(l,item))continue;
        const auto next=l->equipment_free_head;
        occupy_slot(l,actor,*c,{none,prior},i,item);prior=next;
    }
    // Merge the already sorted staged items with the existing sorted list
    // in one pass, no allocation or fallible structural operation.
    auto *item_link=&c->item_head;
    for(uint32_t i=0;i<spawned;++i){const auto &entry=staged[i];
        while(item_link->generation){auto *existing=item_location_mut(l,*item_link);
            if(item_less(entry.resource,entry.entity,existing->resource,*item_link))break;
            item_link=&existing->next;
        }
        auto *location=item_location_mut(l,entry.entity);
        insert_instance(*c,*item_link,*location,entry.entity,actor,entry.resource);location->slot=entry.slot;
        item_link=&location->next;
    }
    l->instance_count+=spawned;if(terms||spawned)inventory_changed(l,actor,c);return INVENTORY_OK;
}
InventoryStatus inventory_add_deposit(InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource,
                                      uint64_t remaining, uint32_t required_tool) {
    if (!resource_valid(l, resource)||unique_resource(l,resource) ||
        (required_tool != inventory_no_tool && !resource_valid(l, required_tool)))
        return INVENTORY_INVALID;
    if (!ecs::ecs_alive(l->world, entity))
        return INVENTORY_STALE;
    const Deposit deposit{remaining, resource, required_tool};
    return status(ecs::ecs_add(l->world, entity, l->deposit, &deposit));
}
bool inventory_deposit_remaining(const InventoryLedger *l, ecs::EcsEntity entity, uint64_t *out) {
    if (!l || !out)
        return false;
    const auto *deposit = static_cast<const Deposit *>(ecs::ecs_get_const(l->world, entity, l->deposit));
    if (!deposit)
        return false;
    *out = deposit->remaining;
    return true;
}
InventoryStatus inventory_extract(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity actor,
                                  ecs::EcsEntity source, uint64_t quantity) {
    if (!l || !quantity || (actor == source))
        return INVENTORY_INVALID;
    Container *c{};
    auto result = authorized(l, actor, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    if (!ecs::ecs_alive(l->world, source))
        return INVENTORY_STALE;
    auto *deposit = static_cast<Deposit *>(ecs::ecs_get(l->world, source, l->deposit));
    if (!deposit || !resource_valid(l, deposit->resource))
        return INVENTORY_INVALID;
    if (quantity > deposit->remaining)
        return INVENTORY_INSUFFICIENT;
    if (deposit->required_tool != inventory_no_tool) {
        if (!inventory_has_equipped(l,actor,deposit->required_tool))
            return INVENTORY_TOOL;
    }
    result = supply(l, owner, actor, {deposit->resource, quantity});
    if (result == INVENTORY_OK)
        deposit->remaining -= quantity;
    return result;
}
InventoryStatus inventory_convert(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity entity,
                                  const ResourceAmount *inputs, uint32_t ni, const ResourceAmount *outputs,
                                  uint32_t no) {
    if (!l || !ni || ni > l->max_terms || no > l->max_terms || !valid_terms(l, inputs, ni) ||
        !valid_terms(l, outputs, no))
        return INVENTORY_INVALID;
    Container *c{};
    auto result = authorized(l, entity, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    if (!scan(l, entity, *c, none, nullptr, nullptr))
        return INVENTORY_INVALID;
    uint32_t i = 0, j = 0, n = 0, at = c->head, removed = 0, added = 0;bool changed=false;
    Totals final{};
    // Merge sorted input/output lists with one walk of actual stock. Final
    // mass and quantities are summed without subtracting rounded float totals.
    while (i < ni || j < no) {
        const uint32_t resource = i == ni                                    ? outputs[j].resource
                                  : j == no                                  ? inputs[i].resource
                                  : inputs[i].resource < outputs[j].resource ? inputs[i].resource
                                                                             : outputs[j].resource;
        if (n == l->max_terms)
            return INVENTORY_LIMIT;
        const uint64_t consume = i < ni && inputs[i].resource == resource ? inputs[i++].quantity : 0;
        const uint64_t produce = j < no && outputs[j].resource == resource ? outputs[j++].quantity : 0;
        while (at != none && l->stacks[at].resource < resource) {
            const auto &s = l->stacks[at];
            if (!add_totals(l, final, s.resource, s.quantity))
                return INVENTORY_CAPACITY;
            at = s.next;
        }
        uint64_t before = 0;
        if (at != none && l->stacks[at].resource == resource) {
            before = l->stacks[at].quantity;
            at = l->stacks[at].next;
        }
        if (consume > before)
            return INVENTORY_INSUFFICIENT;
        if (produce > UINT64_MAX - (before - consume))
            return INVENTORY_CAPACITY;
        const uint64_t after = before - consume + produce;
        uint64_t reserved{};
        if(!scan_equipment(l,entity,*c,none,resource,nullptr,&reserved))return INVENTORY_INVALID;
        if(reserved>before||consume>before-reserved)return INVENTORY_TOOL;
        removed += before && !after;
        added += !before && after;
        if (after && !add_totals(l, final, resource, after))
            return INVENTORY_CAPACITY;
        l->changes[n++] = {before, after, resource};changed|=before!=after;
    }
    while (at != none) {
        const auto &s = l->stacks[at];
        if (!add_totals(l, final, s.resource, s.quantity))
            return INVENTORY_CAPACITY;
        at = s.next;
    }
    if(!scan_instances(l,*c,final)||!within(*capacity(l,entity),final))
        return INVENTORY_CAPACITY;
    if (added > l->free_count + removed)
        return INVENTORY_LIMIT;
    // First remove exhausted stacks and update surviving ones. Then merge new
    // output stacks; consumed slots are already reusable. No fallible work left.
    uint32_t *head = &c->head;
    for (uint32_t k = 0; k < n; ++k) {
        const auto &change = l->changes[k];
        if (!change.before)
            continue;
        while (l->stacks[*head].resource < change.resource)
            head = &l->stacks[*head].next;
        const uint32_t index = *head;
        if (!change.after) {
            *head = l->stacks[index].next;
            release_stack(l, index);
        } else {
            l->stacks[index].quantity = change.after;
            head = &l->stacks[index].next;
        }
    }
    head = &c->head;
    for (uint32_t k = 0; k < n; ++k) {
        const auto &change = l->changes[k];
        if (change.before || !change.after)
            continue;
        while (*head != none && l->stacks[*head].resource < change.resource)
            head = &l->stacks[*head].next;
        const uint32_t index = take_stack(l, entity, change.resource, change.after, *head);
        *head = index;
        head = &l->stacks[index].next;
    }
    if(changed)inventory_changed(l,entity,c);
    return INVENTORY_OK;
}
namespace {
bool save_count_component(const InventoryLedger *l,ecs::EcsComponent component,uint64_t *out){
    *out=0;if(component==none)return true;
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus rc{};
    if(ecs::ecs_query_begin(l->world,{&component,1},{},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)*out+=b.count;
    return rc==ecs::ECS_END;
}
bool save_binding(const InventoryLedger *l,const World &w){
    return l&&l->authority==&w&&l->world==w.ecs&&l->content==w.content&&world_identity_enabled(w);
}
bool save_instance_valid(const InventoryLedger *l,ecs::EcsEntity item,uint32_t resource,double *mass){
    if(!instance_mass(l,item,resource,mass))return false;
    const auto &def=*l->content->resources[resource];
    return !prefab_motion(def)&&!prefab_footprint(def)&&!prefab_inventory_capacity(def)&&
           !container(l,item)&&!ecs::ecs_has(l->world,item,l->deposit);
}
bool save_slot_row(const InventorySaveNative &r){
    return (r.kind==save_reservation||r.kind==save_instance)&&r.slot_or_tool!=none;
}
}
bool inventory_save_visit(const InventoryLedger *l,const World &w,InventorySaveVisit visitor,void *context){
    if(!save_binding(l,w)||!l->sealed||!visitor||!inventory_integrity(l))return false;
    uint64_t instances{};
    if(!save_count_component(l,w.instance_item,&instances)||instances!=l->instance_count)return false;
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus rc{};
    if(ecs::ecs_query_begin(l->world,{&l->stock,1},{},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];const auto *c=container(l,e);
            if(!c||!visitor(context,{e,{},save_container}))return false;
            for(uint32_t at=c->head;at!=none;at=l->stacks[at].next){
                const auto &s=l->stacks[at];
                if(unique_resource(l,s.resource)||!visitor(context,{e,{},save_stack,s.resource,none,s.quantity}))return false;
            }
            for(uint32_t at=c->equipment_head;at!=none;at=l->equipment[at].next){
                const auto &s=l->equipment[at];
                if(unique_resource(l,s.resource)||!visitor(context,{e,{},save_reservation,s.resource,s.slot,0}))return false;
            }
            for(auto at=c->item_head;at.generation;){
                const auto *p=item_location(l,at);double mass{};
                if(!p||!save_instance_valid(l,at,p->resource,&mass)||
                   !visitor(context,{e,at,save_instance,p->resource,p->slot,0}))return false;
                at=p->next;
            }
        }
    }
    if(rc!=ecs::ECS_END||ecs::ecs_query_begin(l->world,{&l->deposit,1},{},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];const auto *p=static_cast<const Deposit *>(ecs::ecs_get_const(l->world,e,l->deposit));
            if(!p||!resource_valid(l,p->resource)||unique_resource(l,p->resource)||
               (p->required_tool!=none&&!resource_valid(l,p->required_tool))||
               !visitor(context,{e,{},save_deposit,p->resource,p->required_tool,p->remaining}))return false;
        }
    }
    return rc==ecs::ECS_END;
}
bool inventory_save_restore(InventoryLedger *l,const World &w,InventorySaveNative *rows,uint32_t count){
    if(!save_binding(l,w)||l->sealed||(count&&!rows)||l->free_count!=l->max_stacks||
       l->equipment_free_count!=l->max_equipment||l->instance_count||!inventory_integrity(l))return false;
    uint64_t expected_containers{},expected_deposits{},expected_items{};
    if(!save_count_component(l,l->stock,&expected_containers)||!save_count_component(l,l->deposit,&expected_deposits)||
       !save_count_component(l,w.instance_item,&expected_items))return false;
    uint64_t containers=0,deposits=0,stacks=0,reservations=0,items=0;
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];const auto *c=container(l,r.subject);
        if(!ecs::ecs_alive(l->world,r.subject)||r.subject==r.item)return false;
        if(r.kind==save_deposit){
            const auto *p=static_cast<const Deposit *>(ecs::ecs_get_const(l->world,r.subject,l->deposit));
            if(!p||p->resource!=r.resource||p->required_tool!=r.slot_or_tool||r.quantity>p->remaining||
               r.item.generation||!resource_valid(l,r.resource)||unique_resource(l,r.resource)||
               (r.slot_or_tool!=none&&!resource_valid(l,r.slot_or_tool)))return false;
            ++deposits;continue;
        }
        if(!c)return false;
        switch(r.kind){
        case save_container:++containers;break;
        case save_stack:
            if(!r.quantity||!resource_valid(l,r.resource)||unique_resource(l,r.resource))return false;
            ++stacks;break;
        case save_reservation:
            if(unique_resource(l,r.resource)||!slot_available(l,*c,r.subject,r.slot_or_tool,r.resource))return false;
            ++reservations;break;
        case save_instance:{
            double mass{};
            if(l->location==none||!r.item.generation||item_location(l,r.item)||!save_instance_valid(l,r.item,r.resource,&mass)||
               (r.slot_or_tool!=none&&!slot_available(l,*c,r.subject,r.slot_or_tool,r.resource)))return false;
            ++items;break;
        }
        default:return false;
        }
    }
    if(containers!=expected_containers||deposits!=expected_deposits||items!=expected_items||
       stacks>l->max_stacks||reservations>l->max_equipment||items>l->max_instances)return false;
    // Global duplicate item identities. Every candidate unique entity must
    // have exactly one row (membership counts above plus real tag validation).
    if(count)algorithm::heap_sort(rows,count,[](const auto &a,const auto &b){
        return a.item.index<b.item.index||(a.item.index==b.item.index&&a.item.generation<b.item.generation);
    });
    for(uint32_t i=1;i<count;++i)if(rows[i].item.generation&&rows[i].item==rows[i-1].item)return false;
    // Same physical slot cannot reserve a commodity and a unique instance,
    // nor two unique instances. No slot array is duplicated in save scratch.
    if(count)algorithm::heap_sort(rows,count,[](const auto &a,const auto &b){
        if(a.subject.index!=b.subject.index)return a.subject.index<b.subject.index;
        const uint32_t x=save_slot_row(a)?a.slot_or_tool:none,y=save_slot_row(b)?b.slot_or_tool:none;
        return x<y;
    });
    for(uint32_t i=1;i<count;++i)if(rows[i].subject==rows[i-1].subject&&save_slot_row(rows[i])&&
       save_slot_row(rows[i-1])&&rows[i].slot_or_tool==rows[i-1].slot_or_tool)return false;
    // Validate reserved commodity count against its actual private stack.
    if(count)algorithm::heap_sort(rows,count,[](const auto &a,const auto &b){
        if(a.subject.index!=b.subject.index)return a.subject.index<b.subject.index;
        if(a.resource!=b.resource)return a.resource<b.resource;
        return a.kind<b.kind;
    });
    for(uint32_t begin=0;begin<count;){
        uint32_t end=begin;uint64_t stock=0,reserved=0;
        while(end<count&&rows[end].subject==rows[begin].subject&&rows[end].resource==rows[begin].resource){
            const auto &r=rows[end++];
            if(r.kind==save_stack){if(stock)return false;stock=r.quantity;}
            if(r.kind==save_reservation)++reserved;
        }
        if(reserved>stock)return false;
        begin=end;
    }
    // Same mass accumulation order as scan: commodity resource order,
    // then individual resource/handle order. No aggregate item double count.
    if(count)algorithm::heap_sort(rows,count,[](const auto &a,const auto &b){
        if(a.subject.index!=b.subject.index)return a.subject.index<b.subject.index;
        if(a.kind!=b.kind)return a.kind<b.kind;
        if(a.resource!=b.resource)return a.resource<b.resource;
        return a.item.index<b.item.index;
    });
    for(uint32_t begin=0;begin<count;){
        uint32_t end=begin,markers=0,dep=0;Totals total{};bool has_stock=false;
        while(end<count&&rows[end].subject==rows[begin].subject){
            const auto &r=rows[end++];
            switch(r.kind){
            case save_container:++markers;has_stock=true;break;
            case save_stack:has_stock=true;if(!add_totals(l,total,r.resource,r.quantity))return false;break;
            case save_instance:{
                has_stock=true;double mass{};
                if(total.units==UINT64_MAX||!save_instance_valid(l,r.item,r.resource,&mass))return false;
                ++total.units;total.mass+=mass;break;
            }
            case save_reservation:has_stock=true;break;
            case save_deposit:++dep;break;
            default:return false;
            }
        }
        if(dep>1||(!has_stock&&markers)||(has_stock&&(markers!=1||!within(*capacity(l,rows[begin].subject),total))))return false;
        begin=end;
    }
    // Candidate exclusively owned by caller. Only allocation during the ECS
    // ItemLocation insertion can fail after full read-only validation;
    // caller discards the candidate on failure, never publishes this ledger.
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];const auto owner=ledger_owner(l,r.subject);
        if(r.kind==save_stack&&inventory_seed(l,owner,r.subject,{r.resource,r.quantity})!=INVENTORY_OK)return false;
        if(r.kind==save_reservation&&inventory_equip_slot(l,owner,r.subject,r.slot_or_tool,r.resource)!=INVENTORY_OK)return false;
        if(r.kind==save_instance){
            const ItemLocation blank{};
            if(ecs::ecs_add(l->world,r.item,l->location,&blank)!=ecs::ECS_OK)return false;
            auto *c=static_cast<Container *>(ecs::ecs_get(l->world,r.subject,l->stock));
            if(!c||!instance_incoming(l,r.subject,*c,r.item,r.resource))return false;
            auto *link=instance_insertion_link(l,*c,r.item,r.resource);
            auto *location=item_location_mut(l,r.item);
            if(!link||!location)return false;
            insert_instance(*c,*link,*location,r.item,r.subject,r.resource);
            ++l->instance_count;
            if(r.slot_or_tool!=none&&inventory_equip_instance(l,owner,r.item,r.slot_or_tool)!=INVENTORY_OK)return false;
        }
        if(r.kind==save_deposit){
            auto *p=static_cast<Deposit *>(ecs::ecs_get(l->world,r.subject,l->deposit));
            if(!p)return false;
            p->remaining=r.quantity;
        }
    }
    if(!inventory_integrity(l))return false;
    inventory_finish_bootstrap(l);return true;
}
bool inventory_checkpoint_claim(const InventoryLedger *l,CheckpointComponents m){
    if(!l||!checkpoint_claim(m,l->stock)||!checkpoint_claim(m,l->deposit)||(l->location!=UINT32_MAX&&!checkpoint_claim(m,l->location)))return false;
    // The full composition loader currently restores native authored capacity
    // first. Legacy inventory-owned capacity would change detach semantics.
    // Standalone ledger adapters retain their existing contract.
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus s{};
    if(ecs::ecs_query_begin(l->world,{&l->stock,1},{},&q)!=ecs::ECS_OK)return false;
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *c=static_cast<const Container *>(ecs::ecs_batch_column_const(&b,l->stock,&stride));
        if(!c||stride!=sizeof(*c))return false;
        for(uint32_t i=0;i<b.count;++i)if(c[i].owns_capacity)return false;
    }
    if(s!=ecs::ECS_END||ecs::ecs_query_begin(l->world,{&l->capacity,1},{},&q)!=ecs::ECS_OK)return false;
    // The full save uses composition as inventory authority. Owned native
    // capacity must have an attached ledger even when every stack is empty.
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)
        for(uint32_t i=0;i<b.count;++i){
            const auto e=b.entities[i];
            if(ledger_owner(l,e).generation&&(!container(l,e)||!l->authority||
               (!world_alive(*l->authority,e)&&!world_corpse(*l->authority,e))))return false;
        }
    return s==ecs::ECS_END;
}
} // namespace veingine::examples::veinbash
