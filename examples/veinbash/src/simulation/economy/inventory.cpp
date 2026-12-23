#include "simulation/economy/inventory.hpp"
#include "content/content.hpp"
#include "simulation/world/world.hpp"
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
};
struct Equipment {ecs::EcsEntity container;uint32_t slot,resource,next;};
struct Deposit {
    uint64_t remaining;
    uint32_t resource, required_tool;
};
struct EquippedTool {
    uint32_t resource;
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
    uint32_t stacks;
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
    ecs::EcsComponent stock, deposit, equipped,owner,capacity;
    uint32_t max_stacks, max_terms, free_head, free_count;
    Stack *stacks;
    Change *changes;
    Equipment *equipment;
    uint32_t max_equipment,equipment_free_head,equipment_free_count;
    size_t allocated_bytes;
    bool sealed;
};

namespace {
bool resource_valid(const InventoryLedger *l, uint32_t resource) {
    return l && resource < l->content->resource_count;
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
const EquippedTool *equipped(const InventoryLedger *l, ecs::EcsEntity entity) {
    return static_cast<const EquippedTool *>(ecs::ecs_get_const(l->world, entity, l->equipped));
}
bool slot_allows(const InventoryLedger *l,const Container &c,uint32_t slot,uint32_t resource){
    if(slot>=c.slot_count||!resource_valid(l,resource))return false;
    const auto &s=c.slots[slot];
    uint32_t lo=0,hi=s.allowed_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(s.allowed[mid]<resource)lo=mid+1;else hi=mid;}
    return lo<s.allowed_count&&s.allowed[lo]==resource;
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
    const auto *tool=equipped(l,actor);
    n+=tool&&tool->resource==resource;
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
    if (!quantity || !resource_valid(l, resource))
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
    if(!within(cap,final))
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
    if (result == INVENTORY_OK)
        add(l, dst, *c, search, amount);
    return result;
}
bool valid_terms(const InventoryLedger *l, const ResourceAmount *terms, uint32_t count) {
    if (count && !terms)
        return false;
    for (uint32_t i = 0; i < count; ++i)
        if (!resource_valid(l, terms[i].resource) || !terms[i].quantity ||
            (i && terms[i - 1].resource >= terms[i].resource))
            return false;
    return true;
}
} // namespace

InventoryLedger *inventory_create(ecs::EcsWorld *world, const Content *content, InventoryConfig config,ecs::EcsComponent owner,ecs::EcsComponent capacity_id) {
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
    l->world = world;
    l->content = content;
    l->max_stacks = l->free_count = config.max_stacks;
    l->max_terms = config.max_recipe_terms;
    l->allocated_bytes = bytes;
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
        {sizeof(Deposit),alignof(Deposit),ecs::ECS_SPARSE},{sizeof(EquippedTool),alignof(EquippedTool),ecs::ECS_SPARSE}};
    uint32_t count=3;const bool standalone_owner=owner==none,standalone_capacity=capacity_id==none;
    const uint32_t owner_index=count;if(standalone_owner)defs[count++]=ownership;
    const uint32_t capacity_index=count;if(standalone_capacity)defs[count++]=inventory_capacity_schema.storage;
    ecs::EcsComponent ids[5]{};
    if((!standalone_owner&&!ecs::ecs_component_matches(world,owner,ownership))||
       (!standalone_capacity&&!ecs::ecs_component_matches(world,capacity_id,inventory_capacity_schema.storage))||
       ecs::ecs_register_bundle(world,defs,count,nullptr,0,ids)!=ecs::ECS_OK){free(l);return nullptr;}
    l->stock=ids[0];l->deposit=ids[1];l->equipped=ids[2];
    l->owner=standalone_owner?ids[owner_index]:owner;l->capacity=standalone_capacity?ids[capacity_index]:capacity_id;
    return l;
}
void inventory_destroy(InventoryLedger *l) { free(l); }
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
    }
    return status(result);
}
InventoryStatus inventory_detach(InventoryLedger *l, ecs::EcsEntity entity, ecs::EcsEntity owner) {
    Container *c{};
    auto result = authorized(l, entity, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    if (c->head != none)
        return INVENTORY_NOT_EMPTY;
    if (equipped(l, entity)||c->equipment_count||c->equipment_head!=none)
        return INVENTORY_TOOL;
    const bool own_capacity=c->owns_capacity;
    const auto removed=ecs::ecs_remove(l->world,entity,l->stock);
    if(removed!=ecs::ECS_OK)return status(removed);
    return own_capacity?status(ecs::ecs_remove(l->world,entity,l->capacity)):INVENTORY_OK;
}
InventoryStatus inventory_seed(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity entity,
                               ResourceAmount amount) {
    if (!l)
        return INVENTORY_INVALID;
    if (l->sealed)
        return INVENTORY_SEALED;
    return supply(l, owner, entity, amount);
}
void inventory_finish_bootstrap(InventoryLedger *l) {
    if (l)
        l->sealed = true;
}
bool inventory_quantity(const InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource, uint64_t *out) {
    const auto *c = container(l, entity);
    Search search{};
    if (!out || !resource_valid(l, resource) || !c || !ecs::ecs_alive(l->world,ledger_owner(l,entity)) ||
        !scan(l, entity, *c, resource, nullptr, &search))
        return false;
    *out = search.found == none ? 0 : l->stacks[search.found].quantity;
    return true;
}
bool inventory_available(const InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource, uint64_t *out) {
    const auto *c=container(l,entity);
    Totals total{};
    Search search{};
    if(!out||!resource_valid(l,resource)||!c||!ecs::ecs_alive(l->world,ledger_owner(l,entity))||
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
    const auto *tool=equipped(l,entity);
    return {t.units,double(t.mass),t.stacks,tool?tool->resource:inventory_no_tool,*capacity(l,entity),c.equipment_count+uint32_t(tool!=nullptr)};
}
bool inventory_totals(const InventoryLedger *l, ecs::EcsEntity entity, InventoryTotals *out) {
    const auto *c = container(l, entity);
    Totals t{};
    if (!out || !c || !ecs::ecs_alive(l->world,ledger_owner(l,entity)) || !scan(l, entity, *c, none, &t, nullptr))
        return false;
    *out=stock_totals(l,entity,*c,t);
    return true;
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
                                l->max_equipment-l->equipment_free_count,l->max_equipment}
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
    uint64_t reachable = 0,equipped_reachable=0;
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
            reachable += total.stacks;
            if (reachable > l->max_stacks)
                return false;
            const auto actor=b.entities[j];
            if(!valid_slots(l,c[j].slots,c[j].slot_count)||!scan_equipment(l,actor,c[j],none,none,nullptr,nullptr))
                return false;
            equipped_reachable+=c[j].equipment_count;
            if(equipped_reachable>l->max_equipment)return false;
            const auto *tool=equipped(l,actor);
            uint64_t amount=0,reserved=0;
            if(tool&&(!inventory_quantity(l,actor,tool->resource,&amount)||
                !scan_equipment(l,actor,c[j],none,tool->resource,nullptr,&reserved)||reserved>amount))return false;
            for(uint32_t at=c[j].equipment_head;at!=none;at=l->equipment[at].next){
                const auto resource=l->equipment[at].resource;
                if(!inventory_quantity(l,actor,resource,&amount)||
                   !scan_equipment(l,actor,c[j],none,resource,nullptr,&reserved)||reserved>amount)return false;
            }
        }
    }
    return rc==ecs::ECS_END&&reachable==l->max_stacks-l->free_count&&
        equipped_reachable==l->max_equipment-l->equipment_free_count;
}
namespace {
InventoryStatus transfer(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity src,
                         ecs::EcsEntity dst, ResourceAmount amount, bool equip_target,uint32_t equip_slot=none) {
    if ((src == dst) || !amount.quantity || !resource_valid(l, amount.resource))
        return INVENTORY_INVALID;
    Container *a{}, *b{};
    auto result = authorized(l, src, owner, &a);
    if (result != INVENTORY_OK)
        return result;
    result = authorized(l, dst, owner, &b);
    if (result != INVENTORY_OK)
        return result;
    Totals bt{};
    Search as{}, bs{};
    if (!scan(l, src, *a, amount.resource, nullptr, &as) || !scan(l, dst, *b, amount.resource, &bt, &bs))
        return INVENTORY_INVALID;
    if (as.found == none || l->stacks[as.found].quantity < amount.quantity)
        return INVENTORY_INSUFFICIENT;
    const bool freed = l->stacks[as.found].quantity == amount.quantity;
    uint64_t reserved{};
    if(!scan_equipment(l,src,*a,none,amount.resource,nullptr,&reserved))return INVENTORY_INVALID;
    if(l->stacks[as.found].quantity-amount.quantity<reserved)return INVENTORY_TOOL;
    result = incoming(l,*b,*capacity(l,dst),bt,amount.resource,amount.quantity,bs,freed);
    if (result != INVENTORY_OK)
        return result;
    Search target_slot{};
    const bool slot_target=equip_target&&equip_slot!=none;
    if(slot_target){
        uint64_t target_reserved{};
        if(!slot_allows(l,*b,equip_slot,amount.resource))return INVENTORY_TOOL;
        if(!scan_equipment(l,dst,*b,equip_slot,amount.resource,&target_slot,&target_reserved))return INVENTORY_INVALID;
        if(target_slot.found==none&&!l->equipment_free_count)return INVENTORY_LIMIT;
        const uint64_t available=(bs.found==none?0:l->stacks[bs.found].quantity)+amount.quantity;
        const bool same=target_slot.found!=none&&l->equipment[target_slot.found].resource==amount.resource;
        if(target_reserved>available||(!same&&target_reserved==available))return INVENTORY_INSUFFICIENT;
    }else if(equip_target){
        // Both containers and pool capacity have been checked. The only
        // remaining fallible step is inserting/updating another sparse set;
        // does not mutate or relocate the container sparse set. Once it
        // succeeds the stock transition cannot fail.
        const EquippedTool next{amount.resource};
        result=status(equipped(l,dst)?ecs::ecs_set(l->world,dst,l->equipped,&next):
                      ecs::ecs_add(l->world,dst,l->equipped,&next));
        if(result!=INVENTORY_OK)return result;
    }
    // All checks complete: removal can provide the exact pool slot required
    // by the destination even if the bounded stack pool was full.
    subtract(l, *a, as, amount.quantity);
    add(l,dst,*b,bs,amount);
    if(slot_target)occupy_slot(l,dst,*b,target_slot,equip_slot,amount.resource);
    return INVENTORY_OK;
}
} // namespace
InventoryStatus inventory_transfer(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity src,
                                   ecs::EcsEntity dst, ResourceAmount amount) {
    return transfer(l,owner,src,dst,amount,false);
}
InventoryStatus inventory_transfer_and_equip(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity src,
                                              ecs::EcsEntity actor,uint32_t resource){
    return transfer(l,owner,src,actor,{resource,1},true);
}
InventoryStatus inventory_transfer_and_equip_slot(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity src,
                                              ecs::EcsEntity actor,uint32_t slot,uint32_t resource){
    if(slot==none)return INVENTORY_INVALID;
    return transfer(l,owner,src,actor,{resource,1},true,slot);
}
InventoryStatus inventory_equip(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity actor,
                                uint32_t resource) {
    if (!resource_valid(l, resource))
        return INVENTORY_INVALID;
    Container *c{};
    auto result = authorized(l, actor, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    Search search{};
    if (!scan(l, actor, *c, resource, nullptr, &search))
        return INVENTORY_INVALID;
    if (search.found == none)
        return INVENTORY_INSUFFICIENT;
    uint64_t reserved{};
    if(!scan_equipment(l,actor,*c,none,resource,nullptr,&reserved))return INVENTORY_INVALID;
    const auto *previous=equipped(l,actor);
    if(previous&&previous->resource==resource)return INVENTORY_OK;
    if(l->stacks[search.found].quantity<=reserved)return INVENTORY_TOOL;
    const EquippedTool tool{resource};
    return status(equipped(l, actor) ? ecs::ecs_set(l->world, actor, l->equipped, &tool)
                                     : ecs::ecs_add(l->world, actor, l->equipped, &tool));
}
InventoryStatus inventory_unequip(InventoryLedger *l, ecs::EcsEntity owner, ecs::EcsEntity actor) {
    Container *c{};
    auto result = authorized(l, actor, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    return equipped(l, actor) ? status(ecs::ecs_remove(l->world, actor, l->equipped)) : INVENTORY_OK;
}
InventoryStatus inventory_equip_slot(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t slot,uint32_t resource){
    Container *c{};auto result=authorized(l,actor,owner,&c);
    if(result!=INVENTORY_OK)return result;
    if(!slot_allows(l,*c,slot,resource))return INVENTORY_TOOL;
    Search existing{},stock{};uint64_t reserved{};
    if(!scan_equipment(l,actor,*c,slot,resource,&existing,&reserved)||
       !scan(l,actor,*c,resource,nullptr,&stock))return INVENTORY_INVALID;
    if(existing.found!=none&&l->equipment[existing.found].resource==resource)return INVENTORY_OK;
    if(stock.found==none||l->stacks[stock.found].quantity<=reserved)return INVENTORY_INSUFFICIENT;
    if(existing.found==none&&!l->equipment_free_count)return INVENTORY_LIMIT;
    occupy_slot(l,actor,*c,existing,slot,resource);return INVENTORY_OK;
}
InventoryStatus inventory_unequip_slot(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t slot){
    Container *c{};const auto result=authorized(l,actor,owner,&c);
    if(result!=INVENTORY_OK)return result;
    if(slot>=c->slot_count)return INVENTORY_INVALID;
    Search existing{};
    if(!scan_equipment(l,actor,*c,slot,none,&existing,nullptr))return INVENTORY_INVALID;
    if(existing.found==none)return INVENTORY_OK;
    const uint32_t at=existing.found;
    equipment_link(*l,*c,existing.previous)=l->equipment[at].next;
    l->equipment[at]={{},none,none,l->equipment_free_head};l->equipment_free_head=at;
    ++l->equipment_free_count;--c->equipment_count;return INVENTORY_OK;
}
bool inventory_slot_resource(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t slot,uint32_t *out){
    const auto *c=container(l,actor);Search search{};
    if(!out||!c||slot>=c->slot_count||!scan_equipment(l,actor,*c,slot,none,&search,nullptr))return false;
    *out=search.found==none?inventory_no_item:l->equipment[search.found].resource;return true;
}
bool inventory_equipped_quantity(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t resource,uint64_t *out){
    const auto *c=container(l,actor);
    return out&&c&&resource_valid(l,resource)&&scan_equipment(l,actor,*c,none,resource,nullptr,out);
}
bool inventory_equipment_layout(const InventoryLedger *l,ecs::EcsEntity actor,const InventoryEquipmentSlot **slots,uint32_t *count){
    const auto *c=container(l,actor);
    if(!c||!slots||!count)return false;
    *slots=c->slots;*count=c->slot_count;return true;
}
bool inventory_slot_accepts(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t slot,uint32_t resource){
    const auto *c=container(l,actor);
    return c&&slot_allows(l,*c,slot,resource);
}
bool inventory_choose_slot(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t resource,uint32_t *slot){
    const auto *c=container(l,actor);
    if(!c||!slot||!resource_valid(l,resource))return false;
    uint32_t first=none,matching=none;
    for(uint32_t i=0;i<c->slot_count;++i){
        if(!slot_allows(l,*c,i,resource))continue;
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
InventoryStatus inventory_seed_slots(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor){
    if(!l)return INVENTORY_INVALID;
    if(l->sealed)return INVENTORY_SEALED;
    Container *c{};auto result=authorized(l,actor,owner,&c);
    if(result!=INVENTORY_OK)return result;
    if(c->equipment_count||c->equipment_head!=none||!scan(l,actor,*c,none,nullptr,nullptr))return INVENTORY_INVALID;
    // Merge the actual requested starter units by resource into bounded
    // startup scratch. Capacity, mass and slot storage are all preflighted
    // before either stock or equipment changes.
    uint32_t terms=0,slots=0,added=0;
    for(uint32_t i=0;i<c->slot_count;++i){
        const auto item=c->slots[i].initial;if(item==none)continue;
        if(slots==l->equipment_free_count)return INVENTORY_LIMIT;
        ++slots;uint32_t k=0;
        while(k<terms&&l->changes[k].resource<item)++k;
        if(k<terms&&l->changes[k].resource==item){++l->changes[k].after;continue;}
        if(terms==l->max_terms)return INVENTORY_LIMIT;
        memmove(l->changes+k+1,l->changes+k,size_t(terms-k)*sizeof(Change));
        l->changes[k]={0,1,item};++terms;
    }
    Totals final{};uint32_t at=c->head;
    for(uint32_t i=0;i<terms;++i){
        auto &change=l->changes[i];
        while(at!=none&&l->stacks[at].resource<change.resource){
            const auto &s=l->stacks[at];if(!add_totals(l,final,s.resource,s.quantity))return INVENTORY_CAPACITY;
            at=s.next;
        }
        if(at!=none&&l->stacks[at].resource==change.resource){
            change.before=l->stacks[at].quantity;at=l->stacks[at].next;
            if(change.after>UINT64_MAX-change.before)return INVENTORY_CAPACITY;
        }else ++added;
        change.after+=change.before;
        if(!add_totals(l,final,change.resource,change.after))return INVENTORY_CAPACITY;
    }
    while(at!=none){const auto &s=l->stacks[at];if(!add_totals(l,final,s.resource,s.quantity))return INVENTORY_CAPACITY;at=s.next;}
    if(!within(*capacity(l,actor),final))return INVENTORY_CAPACITY;
    if(added>l->free_count)return INVENTORY_LIMIT;
    uint32_t *link=&c->head;
    for(uint32_t i=0;i<terms;++i){
        const auto &change=l->changes[i];
        while(*link!=none&&l->stacks[*link].resource<change.resource)link=&l->stacks[*link].next;
        if(change.before)l->stacks[*link].quantity=change.after;
        else *link=take_stack(l,actor,change.resource,change.after,*link);
        link=&l->stacks[*link].next;
    }
    uint32_t prior=none;
    for(uint32_t i=0;i<c->slot_count;++i){
        const auto item=c->slots[i].initial;if(item==none)continue;
        const auto next=l->equipment_free_head;
        occupy_slot(l,actor,*c,{none,prior},i,item);prior=next;
    }
    return INVENTORY_OK;
}
InventoryStatus inventory_add_deposit(InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource,
                                      uint64_t remaining, uint32_t required_tool) {
    if (!resource_valid(l, resource) ||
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
        uint64_t tools = 0;
        const auto *tool = equipped(l, actor);
        if (!tool || tool->resource != deposit->required_tool ||
            !inventory_quantity(l, actor, tool->resource, &tools) || !tools)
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
    uint32_t i = 0, j = 0, n = 0, at = c->head, removed = 0, added = 0;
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
        if(after<reserved)return INVENTORY_TOOL;
        removed += before && !after;
        added += !before && after;
        if (after && !add_totals(l, final, resource, after))
            return INVENTORY_CAPACITY;
        l->changes[n++] = {before, after, resource};
    }
    while (at != none) {
        const auto &s = l->stacks[at];
        if (!add_totals(l, final, s.resource, s.quantity))
            return INVENTORY_CAPACITY;
        at = s.next;
    }
    if(!within(*capacity(l,entity),final))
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
    return INVENTORY_OK;
}
} // namespace veingine::examples::veinbash
