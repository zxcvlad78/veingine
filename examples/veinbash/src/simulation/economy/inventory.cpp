#include "simulation/anatomy.hpp"
#include "simulation/actors/mobility.hpp"
#include "simulation/economy/inventory.hpp"
#include "simulation/economy/inventory_save_access.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "content/content.hpp"
#include "simulation/world/world.hpp"
#include "simulation/world/map.hpp"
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
    bool slot_only{};
    ecs::EcsEntity item_head{};uint32_t item_count{}; // derived location index
    uint64_t revision{}; // runtime-only semantic inventory revision
};
struct ItemLocation {ecs::EcsEntity container,next;uint32_t resource,slot{none};};
struct GroundLocation {uint64_t revision;};
struct GroundStack {uint64_t quantity;};
struct ReleaseRecord {ecs::EcsEntity entity;uint32_t slot,resource;uint64_t quantity;bool instance,staged;};
struct PhysicalRelease {
    ecs::EcsEntity actor,owner;uint64_t revision;
    scene::Transform pose;scene::Matrix4 matrix;
    float source_height;
    uint32_t count,commodities,reserved;size_t bytes;
};
static_assert(alignof(PhysicalRelease)>=alignof(ReleaseRecord)&&alignof(ReleaseRecord)>=alignof(ecs::EcsEntity));
ReleaseRecord *release_records(PhysicalRelease *p){return reinterpret_cast<ReleaseRecord *>(p+1);}
ecs::EcsEntity *release_ids(PhysicalRelease *p){return reinterpret_cast<ecs::EcsEntity *>(release_records(p)+p->count);}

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
struct GridStackMeta {uint64_t identity;uint32_t cell;bool rotated;};
struct GridItemPlacement {uint32_t cell;bool rotated;};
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
    GridStackMeta *grid_stacks{};uint64_t *grid_words{};size_t grid_word_count{};uint64_t grid_identity{};
    uint64_t *grip_quantity{}; // only opted-in physical profile; no legacy per-record cost
    uint32_t max_equipment,equipment_free_head,equipment_free_count;
    size_t allocated_bytes,max_bytes;
    void *staged_items{};uint32_t staged_capacity{},recipe_capacity{};size_t staged_bytes{};
    World *authority;ecs::EcsComponent location{none},ground{none},ground_stack{none},grid_item{none};uint32_t max_instances,instance_count,max_ground_stacks,ground_stack_count;
    PhysicalRelease *release{}; // active owner-thread injury transaction
    PhysicalRelease *release_workspace{};size_t release_workspace_bytes{}; // configured cold bound
    bool sealed,physical_enabled;
    uint64_t change_clock; // runtime-only; never serialized
};

namespace {
bool resource_valid(const InventoryLedger *l, uint32_t resource) {
    return l && resource < l->content->resource_count;
}
const ItemLocation *item_location(const InventoryLedger *,ecs::EcsEntity);
void inventory_changed(InventoryLedger *l,ecs::EcsEntity actor,Container *known=nullptr,bool mobility=true){
    if(!known)known=static_cast<Container *>(ecs::ecs_get(l->world,actor,l->stock));
    if(known){
        if(l->change_clock!=UINT64_MAX)++l->change_clock;
        known->revision=l->change_clock;
    }
    if(mobility&&l->authority&&l->authority->mobility)mobility_mark_dirty(*l->authority,actor);
    // A one-level physical container inherits ownership and invalidation from its actual location.
    if(const auto *p=l->physical_enabled?item_location(l,actor):nullptr;p&&p->container.generation&&!item_location(l,p->container))
        inventory_changed(l,p->container,nullptr,mobility);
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
    if(const auto *p=l->physical_enabled?item_location(l,e):nullptr){
        if(!p->container.generation||item_location(l,p->container)||!container(l,p->container))return {};
        e=p->container;
    }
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
// Cold experimental physical profile: a bag can be edited only while
// attached to a slot-only body. A packed bag in warehouse storage is moved
// whole; editing its contents there requires ancestor-capacity transactions.
const StorageGrid *grid_authored(const InventoryLedger *l,ecs::EcsEntity e){
    const auto *p=world_prefab(*l->authority,e);return p?prefab_storage_grid(*p):nullptr;
}
const StorageGrid *grid_native(const InventoryLedger *l,ecs::EcsEntity e){
    return l->authority->storage_grid!=none?static_cast<const StorageGrid *>(ecs::ecs_get_const(l->world,e,l->authority->storage_grid)):nullptr;
}
const StorageGrid *grid_layout(const InventoryLedger *l,ecs::EcsEntity e){
    if(!l||!l->grid_stacks||!l->authority)return nullptr;
    // Recognize a grid even if its native component was removed, so no
    // invalid mod mutation can silently fall back to pooled stock.
    const auto *native=grid_native(l,e);return native?native:grid_authored(l,e);
}
bool grid_layout_valid(const InventoryLedger *l,ecs::EcsEntity e){
    const auto *native=grid_native(l,e),*authored=grid_authored(l,e);
    // Layout is immutable for this profile. A future resize transaction must
    // revalidate every placement and scratch capacity before publication.
    return native&&authored&&storage_grid_valid(*native)&&native->width==authored->width&&native->height==authored->height;
}
bool grid_stack_valid(const InventoryLedger *l,const StorageGrid &grid,uint32_t at,StoragePlacement *out){
    if(at>=l->max_stacks||!l->grid_stacks||!storage_grid_valid(grid))return false;
    const auto &s=l->stacks[at];const auto &meta=l->grid_stacks[at];
    if(!resource_valid(l,s.resource)||!meta.identity||meta.identity>l->grid_identity||!s.quantity||meta.cell>=uint64_t(grid.width)*grid.height)return false;
    const auto *shape=prefab_storage_footprint(*l->content->resources[s.resource]);
    if(!shape||!storage_footprint_valid(*shape)||s.quantity>shape->max_stack)return false;
    if(out)*out={meta.cell%grid.width,meta.cell/grid.width,meta.rotated};
    return true;
}
bool grid_before(const InventoryLedger *l,uint32_t previous,uint32_t at,bool grid){
    const auto &a=l->stacks[previous],&b=l->stacks[at];
    return a.resource<b.resource||(grid&&a.resource==b.resource&&l->grid_stacks[previous].identity<l->grid_stacks[at].identity);
}
bool stock_accessible(const InventoryLedger *l,ecs::EcsEntity e){
    if(grid_layout(l,e))return false; // grid mutations require an exact placement/stack

    const auto *p=l->physical_enabled?item_location(l,e):nullptr;if(!p)return true;
    const auto *root=container(l,p->container);
    return p->slot!=none&&root&&root->slot_only&&!item_location(l,p->container);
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
        if(!s.id||!*s.id||!s.allowed_count||!s.allowed||(s.grip&&!grip_capacity_valid(*s.grip))||(i&&strcmp(slots[i-1].id,s.id)>=0))return false;
        bool initial=s.initial==inventory_no_item;
        for(uint32_t j=0;j<s.allowed_count;++j){
            if(!resource_valid(l,s.allowed[j])||(j&&s.allowed[j-1]>=s.allowed[j]))return false;
            initial|=s.allowed[j]==s.initial;
        }
        if(!initial)return false;
        if(bool(s.work)!=bool(s.work_count))return false;
        for(uint32_t j=0;j<s.work_count;++j){
            const auto &work=s.work[j];
            if(!unique_resource(l,work.resource)||(j&&s.work[j-1].resource>=work.resource)||
               work.slot_count>=count||bool(work.slots)!=bool(work.slot_count))return false;
            bool allowed=false;for(uint32_t k=0;k<s.allowed_count;++k)allowed|=s.allowed[k]==work.resource;
            if(!allowed||!inventory_work_contact_valid(work))return false;
            bool output=work.output_slot==none;
            for(uint32_t k=0;k<work.slot_count;++k){
                if(work.slots[k]>=count||work.slots[k]==i||(k&&work.slots[k-1]>=work.slots[k]))return false;
                if(work.slots[k]==work.output_slot)output=slots[work.output_slot].grip!=nullptr;
            }
            if(!output)return false;
        }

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
        uint64_t quantity=1;
        if(c.slot_only){
            const auto *grip=c.slots[e.slot].grip;
            if(!l->grip_quantity||!grip||unique_resource(l,e.resource))return false;
            quantity=l->grip_quantity[at];
            if(!quantity||quantity>grip->units||static_cast<long double>(quantity)*prefab_unit_mass(*l->content->resources[e.resource])>grip->mass_kg)return false;
        }else if(l->grip_quantity&&l->grip_quantity[at])return false;
        if(e.resource==resource){if(quantity>UINT64_MAX-n)return false;n+=quantity;}
        previous=at;++count;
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
bool reserve_grip_ground(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t slot){
    return l->authority&&anatomy_slot_detachable(*l->authority,actor,slot);
}
// Ground entities and occupied detachable commodity grips share the same
// finite custody budget. Credits refer only to a concrete source that is
// emptied/retired by this transaction; no speculative capacity or identity.
uint32_t reserved_grip_ground(const InventoryLedger *l){
    return l->authority?world_identity_reserved(*l->authority):0;
}
bool ground_room(const InventoryLedger *l,uint32_t required,uint32_t credit=0){
    const uint64_t used=uint64_t(l->ground_stack_count)+reserved_grip_ground(l);
    return used<=l->max_ground_stacks&&credit<=used&&required<=uint64_t(l->max_ground_stacks)-used+credit;
}
bool grip_reservation_room(const InventoryLedger *l,uint32_t credit=0,ecs::EcsEntity retiring={}){
    // Ground credit can come from an actual retiring stack or an emptied
    // promised grip, but only the latter frees an unissued future identity.
    return ground_room(l,1,credit+bool(retiring.generation))&&
           world_identity_reservation_room(*l->authority,1,credit,retiring);
}
bool grip_incoming_functional(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t slot){
    return !l->authority||anatomy_slot_functional(*l->authority,actor,slot);
}
void release_equipment(InventoryLedger *l,Container &c,Search search){
    const uint32_t at=search.found;
    equipment_link(*l,c,search.previous)=l->equipment[at].next;
    if(l->grip_quantity){
        if(l->grip_quantity[at]&&reserve_grip_ground(l,l->equipment[at].container,l->equipment[at].slot))world_identity_reservation_remove(*l->authority);
        l->grip_quantity[at]=0;
    }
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
const GridItemPlacement *grid_item_placement(const InventoryLedger *l,ecs::EcsEntity item){
    return l&&l->grid_item!=none?static_cast<const GridItemPlacement *>(ecs::ecs_get_const(l->world,item,l->grid_item)):nullptr;
}
bool grid_unique_valid(const InventoryLedger *l,ecs::EcsEntity bag,const StorageGrid &grid,ecs::EcsEntity item,StoragePlacement *out,double *mass=nullptr){
    const auto *where=item_location(l,item);const auto *placement=grid_item_placement(l,item);
    if(!where||where->container!=bag||where->slot!=none||!placement||container(l,item)||capacity(l,item)||
       !storage_grid_valid(grid)||placement->cell>=uint64_t(grid.width)*grid.height||!world_identity(*l->authority,item))return false;
    double m{};if(!instance_mass(l,item,where->resource,&m))return false;
    const auto *shape=prefab_storage_footprint(*l->content->resources[where->resource]);if(!shape||!storage_footprint_valid(*shape)||shape->max_stack!=1)return false;
    if(out)*out={placement->cell%grid.width,placement->cell/grid.width,placement->rotated};
    if(mass)*mass=m;
    return true;
}
// Canonical mass order is commodity stacks first, then individual item
// handles sorted by resource/generation. Every preflight uses this order.
bool add_totals(const InventoryLedger *,Totals &,uint32_t,uint64_t);
bool bag_mass(const InventoryLedger *l,ecs::EcsEntity item,long double *out){
    *out=0;
    const auto *c=container(l,item);
    if(!c)return !capacity(l,item);
    const auto *cap=capacity(l,item);
    // One level only: a grid may contain actual non-container items, never another bag.
    if(!cap||!inventory_capacity_valid(*cap)||c->slot_only||c->slot_count||
       c->equipment_count||c->equipment_head!=none)return false;
    Totals t{};uint32_t previous=none;const auto *grid=grid_layout(l,item);
    if(grid&&!grid_layout_valid(l,item))return false;
    if(!grid&&(c->item_count||c->item_head.generation))return false;
    for(uint32_t at=c->head;at!=none;at=l->stacks[at].next){
        if(at>=l->max_stacks||t.stacks>=l->max_stacks)return false;
        const auto &s=l->stacks[at];
        if(s.container!=item||unique_resource(l,s.resource)||
           (previous!=none&&!grid_before(l,previous,at,grid!=nullptr))||
           (grid&&!grid_stack_valid(l,*grid,at,nullptr))||
           !add_totals(l,t,s.resource,s.quantity))return false;
        previous=at;
    }
    uint32_t children=0,previous_resource=none;ecs::EcsEntity previous_item{};
    for(auto at=c->item_head;at.generation;){
        if(!grid||children++>=c->item_count||children>l->max_instances||t.units==UINT64_MAX)return false;
        const auto *where=item_location(l,at);double mass{};
        if(!where||(previous_item.generation&&!item_less(previous_resource,previous_item,where->resource,at))||
           !grid_unique_valid(l,item,*grid,at,nullptr,&mass))return false;
        ++t.units;t.mass+=mass;previous_resource=where->resource;previous_item=at;at=where->next;
    }
    if(children!=c->item_count)return false;
    if(t.units>cap->units||t.mass>static_cast<long double>(cap->mass_kg))return false;
    *out=t.mass;return true;
}
bool unique_grip_mass_fits(const Container &c,uint32_t slot,long double mass){
    if(!c.slot_only||slot==none)return true;
    if(slot>=c.slot_count)return false;
    const auto *limit=c.slots[slot].grip;
    return !limit||(limit->units>=1&&mass<=limit->mass_kg);
}
const GroundLocation *ground_location(const InventoryLedger *l,ecs::EcsEntity item){
    return l&&l->ground!=none?static_cast<const GroundLocation *>(ecs::ecs_get_const(l->world,item,l->ground)):nullptr;
}
const scene::Transform *ground_pose(const InventoryLedger *l,ecs::EcsEntity item,uint64_t *revision){
    const auto *ground=ground_location(l,item);
    if(!l->authority||!l->content->physical_inventory_profile||!ground||!ground->revision||ecs::ecs_has(l->world,item,l->owner))return nullptr;
    const auto &w=*l->authority;
    const auto *tr=static_cast<const scene::Transform *>(ecs::ecs_get_const(l->world,item,w.scene.local));
    const auto *parent=static_cast<const scene::Parent *>(ecs::ecs_get_const(l->world,item,w.scene.parent));
    uint32_t cell{};
    if(!tr||!parent||parent->entity.generation||!ecs::ecs_has(l->world,item,w.scene.global)||
       !isfinite(tr->translation.x)||!isfinite(tr->translation.y)||!isfinite(tr->translation.z)||
       !map_world_to_cell(w.map,tr->translation.x,tr->translation.z,&cell)||!world_identity(w,item))return nullptr;
    if(revision)*revision=ground->revision;
    return tr;
}
bool passive_commodity(const InventoryLedger *l,uint32_t resource){
    if(!resource_valid(l,resource)||unique_resource(l,resource))return false;
    const auto &def=*l->content->resources[resource];
    return !prefab_motion(def)&&!prefab_footprint(def)&&!prefab_inventory_capacity(def)&&
           !prefab_physical_inventory(def)&&!prefab_body_lift(def)&&!prefab_health(def)&&!prefab_attack(def)&&!prefab_vision(def)&&
           !prefab_durability(def)&&!prefab_locomotion_profile(def)&&!prefab_attack_damage_profile(def)&&!prefab_armor_profile(def)&&!prefab_interaction_access(def);
}
const GroundStack *ground_stack(const InventoryLedger *l,ecs::EcsEntity item){
    return l&&l->ground_stack!=none?static_cast<const GroundStack *>(ecs::ecs_get_const(l->world,item,l->ground_stack)):nullptr;
}
bool ground_stack_view(const InventoryLedger *l,ecs::EcsEntity item,GroundStackView *out){
    const auto *stack=ground_stack(l,item);uint64_t revision{};
    if(!stack||!stack->quantity||item_location(l,item)||container(l,item))return false;
    const auto *tr=ground_pose(l,item,&revision);if(!tr)return false;
    const auto *prefab=world_prefab(*l->authority,item);uint32_t resource{};
    if(!prefab||!content_find_resource(*l->content,prefab->id,&resource)||l->content->resources[resource]!=prefab||
       !passive_commodity(l,resource))return false;
    const auto *mass=static_cast<const ItemMass *>(ecs::ecs_get_const(l->world,item,l->authority->item_mass));
    if(!mass||mass->unit_mass!=prefab_unit_mass(*prefab))return false;
    const double kg=double(static_cast<long double>(stack->quantity)*mass->unit_mass);if(!isfinite(kg))return false;
    if(out)*out={item,{resource,stack->quantity},tr->translation.x,tr->translation.y,tr->translation.z,kg,revision};
    return true;
}
bool ground_transform(const InventoryLedger *l,ecs::EcsEntity item,const ItemLocation &p,GroundItemView *out){
    if(p.container.generation||p.next.generation||p.slot!=none||ground_stack(l,item))return false;
    uint64_t revision{};const auto *tr=ground_pose(l,item,&revision);double mass{};long double contents{};
    if(!tr||!instance_mass(l,item,p.resource,&mass)||!bag_mass(l,item,&contents)||!isfinite(double(mass+contents)))return false;
    if(out){
        const auto *d=static_cast<const Durability *>(ecs::ecs_get_const(l->world,item,l->authority->durability));
        *out={{item,{},p.resource,none,d?d->current:0,d?d->maximum:0},
              tr->translation.x,tr->translation.y,tr->translation.z,double(mass+contents),revision};
    }
    return true;
}
bool pending_release_item(const InventoryLedger *l,ecs::EcsEntity item,ecs::EcsEntity actor){
    if(!l->release||l->release->actor!=actor)return false;
    const auto *rows=release_records(l->release);
    for(uint32_t i=0;i<l->release->count;++i)if(rows[i].instance&&rows[i].staged&&rows[i].entity==item)return true;
    return false;
}
bool scan_instances(const InventoryLedger *l,const Container &c,Totals &t,uint32_t sought=none,uint64_t *quantity=nullptr,
                    uint64_t *reserved=nullptr,ResourceAmount *rows=nullptr,uint32_t row_capacity=0,
                    const StagedInstance *extra=nullptr,uint32_t extra_count=0,
                    ecs::EcsEntity edited_bag={},long double edited_mass=0,
                    ecs::EcsEntity second_bag={},long double second_mass=0,ecs::EcsEntity removed={}){
    if(extra_count&&!extra)return false;
    uint32_t count=0,previous_resource=none,added=0;ecs::EcsEntity previous{},owner{};
    uint64_t n=0,equipped=0,group=0;uint32_t row=0;bool found_removed=!removed.generation;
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
        long double contained{};if(l->physical_enabled&&!bag_mass(l,handle,&contained))return false;
        if(handle==edited_bag)contained=edited_mass;
        if(handle==second_bag)contained=second_mass;
        ++t.units;t.mass+=static_cast<long double>(mass)+contained;++group;
        if(rows)rows[row].quantity=group;
        n+=resource==sought;
        if(slot!=none){
            if(!slot_allows(l,c,slot,resource)||!unique_grip_mass_fits(c,slot,static_cast<long double>(mass)+contained))return false;
            ++t.instance_slots;equipped+=resource==sought;
        }
        previous_resource=resource;previous=handle;return true;
    };
    for(auto at=c.item_head;at.generation;){
        if(count++>=c.item_count||count>l->max_instances)return false;
        const auto *p=item_location(l,at);
        const auto *ground=ground_location(l,at);
        if(!p||(ground&&(ground->revision||!pending_release_item(l,at,p->container)))||!p->container.generation||(owner.generation&&owner!=p->container)||
           (previous.generation&&!item_less(previous_resource,previous,p->resource,at)))return false;
        owner=p->container;
        if(const auto *grid=grid_layout(l,p->container);grid){if(!grid_unique_valid(l,p->container,*grid,at,nullptr))return false;}
        else if(grid_item_placement(l,at))return false;
        if(at==removed){found_removed=true;at=p->next;continue;}
        while(added<extra_count&&item_less(extra[added].resource,extra[added].entity,p->resource,at)){
            const auto &entry=extra[added++];if(!append(entry.resource,entry.entity,entry.slot))return false;
        }
        if(!append(p->resource,at,p->slot))return false;
        at=p->next;
    }
    if(count!=c.item_count||!found_removed)return false;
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
struct GripEdit {uint32_t slot{none},resource{none};uint64_t quantity{};};
bool sum_grips(const InventoryLedger *l,ecs::EcsEntity actor,const Container &c,Totals &t,GripEdit a={},GripEdit b={}){
    if(!c.slot_only)return a.slot==none&&b.slot==none;
    if(!scan_equipment(l,actor,c,none,none,nullptr,nullptr))return false;
    if(b.slot<a.slot){const auto tmp=a;a=b;b=tmp;}
    if(a.slot!=none&&a.slot==b.slot)return false;
    uint32_t at=c.equipment_head;
    while(at!=none||a.slot!=none){
        const uint32_t present=at==none?none:l->equipment[at].slot;
        uint32_t resource{};uint64_t q{};
        if(a.slot<=present){
            const auto edit=a;a=b;b={};
            if(edit.slot==present)at=l->equipment[at].next;
            resource=edit.resource;q=edit.quantity;
        }else{
            resource=l->equipment[at].resource;q=l->grip_quantity[at];at=l->equipment[at].next;
        }
        if(q&&!add_totals(l,t,resource,q))return false;
    }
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
    uint32_t previous = none, at = c.head;const auto *grid=grid_layout(l,entity);
    if(grid&&(!grid_layout_valid(l,entity)||rows||c.slot_count||c.equipment_count))return false;
    while (at != none) {
        if (at >= l->max_stacks || t.stacks >= l->max_stacks)
            return false;
        const auto &s = l->stacks[at];
        if ((s.container != entity) || (previous != none && !grid_before(l,previous,at,grid!=nullptr)) ||
            (grid&&!grid_stack_valid(l,*grid,at,nullptr))||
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
    if(c.slot_only){
        if(c.head!=none||(rows&&c.equipment_count)||!sum_grips(l,entity,c,t))return false;
    }
    const uint64_t grip_units=t.units;
    if(!scan_instances(l,c,t,sought,nullptr,nullptr,rows,row_capacity))return false;
    const auto *cap=capacity(l,entity);
    if(c.slot_only){
        if(cap||c.head!=none||t.units-grip_units!=t.instance_slots||
           uint64_t(t.instance_slots)+c.equipment_count>c.slot_count||!isfinite(double(t.mass)))return false;
    }else if(!cap||!inventory_capacity_valid(*cap)||!within(*cap,t))return false;
    if (total)
        *total = t;
    if (search)
        *search = result;
    return true;
}
// Rebuild the transient occupancy from actual stack records. Optional skip
// permits an atomic reposition without treating its own rectangle as blocked.
bool grid_occupancy(const InventoryLedger *l,ecs::EcsEntity bag,const Container &c,const StorageGrid &grid,uint32_t skip=none,ecs::EcsEntity skip_item={}){
    StorageGridScratch scratch{grid,l->grid_words,l->grid_word_count};
    if(!storage_grid_reset(scratch)||!scan(l,bag,c,none,nullptr,nullptr))return false;
    for(uint32_t at=c.head;at!=none;at=l->stacks[at].next){
        if(at==skip)continue;
        StoragePlacement placement{};
        if(!grid_stack_valid(l,grid,at,&placement)||
           !storage_grid_claim(scratch,*prefab_storage_footprint(*l->content->resources[l->stacks[at].resource]),placement))return false;
    }
    for(auto at=c.item_head;at.generation;at=item_location(l,at)->next){
        if(at==skip_item)continue;
        StoragePlacement placement{};const auto *where=item_location(l,at);
        if(!where||!grid_unique_valid(l,bag,grid,at,&placement)||
           !storage_grid_claim(scratch,*prefab_storage_footprint(*l->content->resources[where->resource]),placement))return false;
    }
    return true;
}
bool grid_stack_find(const InventoryLedger *l,const Container &c,uint64_t identity,Search *out){
    if(!identity||!out)return false;
    uint32_t previous=none;
    for(uint32_t at=c.head;at!=none;at=l->stacks[at].next){
        if(l->grid_stacks[at].identity==identity){*out={at,previous};return true;}
        previous=at;
    }
    return false;
}
// A body lift constrains real carried mass, not storage slots. Existing
// overloaded contents remain readable; a mass-increasing transaction must
// fit. Recompute the parent in its canonical order with the one changed bag.
bool lift_accepts(const InventoryLedger *l,ecs::EcsEntity root,long double mass){
    if(!l->authority||!world_physical_inventory(*l->authority,root))return true;
    const auto *lift=world_body_lift(*l->authority,root);
    return lift&&body_lift_valid(*lift)&&mass<=static_cast<long double>(lift->max_kg);
}
bool lift_accepts_bag_edit(const InventoryLedger *l,ecs::EcsEntity entity,const Totals &final,ecs::EcsEntity source={},long double source_mass=0,GripEdit source_grip={}){
    if(!l->physical_enabled||!l->authority)return true;
    const auto *p=item_location(l,entity);
    if(!p||!world_physical_inventory(*l->authority,p->container))return true;
    const auto *root=container(l,p->container);
    ecs::EcsEntity exact{};Totals old{},updated{};
    if(!root||!root->slot_only||p->slot==none||!instance_slot(l,*root,p->slot,&exact)||exact!=entity||
       !scan(l,p->container,*root,none,&old,nullptr)||
       !sum_grips(l,p->container,*root,updated,source_grip)||
       !scan_instances(l,*root,updated,none,nullptr,nullptr,nullptr,0,nullptr,0,entity,final.mass,source,source_mass))return false;
    return updated.mass<=old.mass||lift_accepts(l,p->container,updated.mass);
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
    if(l->grid_stacks)l->grid_stacks[at]={};
    l->free_head = at;
    ++l->free_count;
}
uint32_t &link(InventoryLedger *l, Container &c, uint32_t previous) {
    return previous == none ? c.head : l->stacks[previous].next;
}
InventoryStatus incoming(const InventoryLedger *l,ecs::EcsEntity entity,const Container &c,const InventoryCapacity &cap,const Totals &total,uint32_t resource,
                         uint64_t quantity, Search s, bool freed_slot,ecs::EcsEntity source={},long double source_mass=0,GripEdit source_grip={}) {
    if (grid_layout(l,entity)||!quantity || !resource_valid(l, resource)||unique_resource(l,resource))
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
    if(!scan_instances(l,c,final)||!within(cap,final)||!lift_accepts_bag_edit(l,entity,final,source,source_mass,source_grip))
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
    if(c->slot_only||!stock_accessible(l,dst))return INVENTORY_CAPACITY;
    Totals t{};
    Search search{};
    if (!scan(l, dst, *c, amount.resource, &t, &search))
        return INVENTORY_INVALID;
    result = incoming(l,dst,*c,*capacity(l,dst),t,amount.resource, amount.quantity, search, false);
    if (result == INVENTORY_OK){add(l, dst, *c, search, amount);inventory_changed(l,dst,c);}
    return result;
}
bool grip_state(const InventoryLedger *l,ecs::EcsEntity actor,const Container &c,uint32_t slot,uint32_t resource,uint64_t *quantity,Search *search){
    if(!c.slot_only||!l->grip_quantity||slot>=c.slot_count||!c.slots[slot].grip||
       unique_resource(l,resource)||!slot_available(l,c,actor,slot,resource))return false;
    ecs::EcsEntity exact{};Search found{};
    if(!instance_slot(l,c,slot,&exact)||exact.generation||!scan_equipment(l,actor,c,slot,none,&found,nullptr))return false;
    if(found.found!=none&&l->equipment[found.found].resource!=resource)return false;
    *quantity=found.found==none?0:l->grip_quantity[found.found];if(search)*search=found;
    return true;
}
bool grip_fits(const InventoryLedger *l,const Container &c,GripEdit change){
    const auto *cap=c.slots[change.slot].grip;
    return change.quantity<=cap->units&&static_cast<long double>(change.quantity)*prefab_unit_mass(*l->content->resources[change.resource])<=cap->mass_kg;
}
bool lift_accepts_grip_edit(const InventoryLedger *l,ecs::EcsEntity actor,const Container &c,GripEdit change,GripEdit source={},ecs::EcsEntity bag={},long double bag_mass_after=0){
    Totals old{},updated{};
    if(!scan(l,actor,c,none,&old,nullptr)||!sum_grips(l,actor,c,updated,change,source)||
       !scan_instances(l,c,updated,none,nullptr,nullptr,nullptr,0,nullptr,0,bag,bag_mass_after))return false;
    return updated.mass<=old.mass||lift_accepts(l,actor,updated.mass);
}
void write_grip(InventoryLedger *l,ecs::EcsEntity actor,Container &c,GripEdit edit){
    Search where{none,none};
    for(uint32_t at=c.equipment_head;at!=none;at=l->equipment[at].next){
        const auto slot=l->equipment[at].slot;
        if(slot==edit.slot){where.found=at;break;}
        if(slot>edit.slot)break;
        where.previous=at;
    }
    if(!edit.quantity){release_equipment(l,c,where);return;}
    const uint32_t index=where.found==none?l->equipment_free_head:where.found;
    if(where.found==none&&reserve_grip_ground(l,actor,edit.slot))world_identity_reservation_add(*l->authority);
    occupy_slot(l,actor,c,where,edit.slot,edit.resource);l->grip_quantity[index]=edit.quantity;
}
bool stock_after_removal(const InventoryLedger *l,const Container &c,ResourceAmount amount,long double *mass){
    Totals t{};
    for(uint32_t at=c.head;at!=none;at=l->stacks[at].next){
        const auto &s=l->stacks[at];const uint64_t q=s.quantity-(s.resource==amount.resource?amount.quantity:0);
        if(q&&!add_totals(l,t,s.resource,q))return false;
    }
    *mass=t.mass;return true;
}
bool valid_terms(const InventoryLedger *l, const ResourceAmount *terms, uint32_t count,bool unique_outputs=false) {
    if (count && !terms)
        return false;
    for (uint32_t i = 0; i < count; ++i)
        if (!resource_valid(l, terms[i].resource) ||(!unique_outputs&&unique_resource(l,terms[i].resource))|| !terms[i].quantity ||
            (i && terms[i - 1].resource >= terms[i].resource))
            return false;
    return true;
}
} // namespace

InventoryLedger *inventory_create(ecs::EcsWorld *world, const Content *content, InventoryConfig config,ecs::EcsComponent owner,ecs::EcsComponent capacity_id,World *authority) {
    if(config.max_instances&&(!authority||authority->ecs!=world||authority->content!=content||
       !world_identity_enabled(*authority)||config.max_instances>authority->max_entities))return nullptr;
    if (!world || !content || (content->physical_inventory_profile&&(!authority||!config.max_instances))||
        (config.max_ground_stacks&&(!content->physical_inventory_profile||config.max_ground_stacks>authority->max_entities)) || (content->resource_count && !content->resources) || !config.max_stacks ||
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
    const bool grips=content->physical_inventory_profile;
    if(grips&&size_t(equipment_count)>(config.max_bytes-bytes)/sizeof(uint64_t))return nullptr;
    const size_t grip_bytes=grips?size_t(equipment_count)*sizeof(uint64_t):0;
    size_t grid_words=0,grid_bytes=0;
    if(content->storage_grid_profile){
        if(!grips)return nullptr;
        const size_t remaining=config.max_bytes-bytes-grip_bytes;
        if(size_t(config.max_stacks)>remaining/sizeof(GridStackMeta))return nullptr;
        grid_bytes=size_t(config.max_stacks)*sizeof(GridStackMeta);
        for(uint32_t i=0;i<content->resource_count;++i)if(const auto *grid=prefab_storage_grid(*content->resources[i])){
            size_t words{};if(!storage_grid_word_count(*grid,&words))return nullptr;
            if(words>grid_words)grid_words=words;
        }
        if(!grid_words||grid_words>(remaining-grid_bytes)/sizeof(uint64_t))return nullptr;
        grid_bytes+=grid_words*sizeof(uint64_t);
    }
    auto *l = static_cast<InventoryLedger *>(malloc(bytes));
    if (!l)
        return nullptr;
    *l = {};
    if(grips){l->grip_quantity=static_cast<uint64_t *>(calloc(equipment_count,sizeof(uint64_t)));if(!l->grip_quantity){free(l);return nullptr;}}
    if(grid_words){
        l->grid_stacks=static_cast<GridStackMeta *>(calloc(config.max_stacks,sizeof(GridStackMeta)));
        l->grid_words=static_cast<uint64_t *>(calloc(grid_words,sizeof(uint64_t)));l->grid_word_count=grid_words;
        if(!l->grid_stacks||!l->grid_words){inventory_destroy(l);return nullptr;}
    }
    l->world = world;l->authority=authority;l->max_instances=config.max_instances;l->max_ground_stacks=config.max_ground_stacks;l->location=none;
    l->content = content;
    l->max_stacks = l->free_count = config.max_stacks;
    l->max_terms = config.max_recipe_terms;
    l->allocated_bytes = bytes+grip_bytes+grid_bytes;l->max_bytes=config.max_bytes;
    l->stacks = reinterpret_cast<Stack *>(l + 1);
    l->changes = reinterpret_cast<Change *>(l->stacks + config.max_stacks);
    l->equipment=reinterpret_cast<Equipment *>(l->changes+config.max_recipe_terms);
    l->max_equipment=l->equipment_free_count=equipment_count;
    l->equipment_free_head=equipment_count?0:none;
    for(uint32_t i=0;i<equipment_count;++i)l->equipment[i]={{},none,none,i+1==equipment_count?none:i+1};
    for (uint32_t i = 0; i < config.max_stacks; ++i)
        l->stacks[i] = {0, {}, 0, i + 1 == config.max_stacks ? none : i + 1};
    const ecs::EcsComponentDesc ownership{sizeof(Owner),alignof(Owner),ecs::ECS_ARCHETYPE};
    ecs::EcsComponentDesc defs[8]{{sizeof(Container),alignof(Container),ecs::ECS_SPARSE},
        {sizeof(Deposit),alignof(Deposit),ecs::ECS_SPARSE}};
    uint32_t count=2;const bool standalone_owner=owner==none,standalone_capacity=capacity_id==none;
    const uint32_t owner_index=count;if(standalone_owner)defs[count++]=ownership;
    const uint32_t capacity_index=count;if(standalone_capacity)defs[count++]=inventory_capacity_schema.storage;
    const uint32_t loc_index=count;if(config.max_instances)defs[count++]={sizeof(ItemLocation),alignof(ItemLocation),ecs::ECS_SPARSE};
    const uint32_t ground_index=count;
    if(grips)defs[count++]={sizeof(GroundLocation),alignof(GroundLocation),ecs::ECS_SPARSE};
    const uint32_t ground_stack_index=count;
    if(config.max_ground_stacks)defs[count++]={sizeof(GroundStack),alignof(GroundStack),ecs::ECS_SPARSE};
    const uint32_t grid_item_index=count;
    if(grid_words)defs[count++]={sizeof(GridItemPlacement),alignof(GridItemPlacement),ecs::ECS_SPARSE};
    const scene::Transform default_transform{};
    const ecs::EcsBundleRequirement requirements[]{
        {ground_index,grips?authority->scene.local:0,false,&default_transform},
        {ground_stack_index,ground_index,true,nullptr}};
    const uint32_t requirement_count=config.max_ground_stacks?2u:grips?1u:0u;
    ecs::EcsComponent ids[8]{};
    if((!standalone_owner&&!ecs::ecs_component_matches(world,owner,ownership))||
       (!standalone_capacity&&!ecs::ecs_component_matches(world,capacity_id,inventory_capacity_schema.storage))||
       ecs::ecs_register_bundle(world,defs,count,requirement_count?requirements:nullptr,requirement_count,ids)!=ecs::ECS_OK){inventory_destroy(l);return nullptr;}
    l->stock=ids[0];l->deposit=ids[1];if(config.max_instances)l->location=ids[loc_index];if(grips)l->ground=ids[ground_index];if(config.max_ground_stacks)l->ground_stack=ids[ground_stack_index];if(grid_words)l->grid_item=ids[grid_item_index];
    l->owner=standalone_owner?ids[owner_index]:owner;l->capacity=standalone_capacity?ids[capacity_index]:capacity_id;
    return l;
}
void inventory_destroy(InventoryLedger *l) {
    if(!l)return;
    if(!inventory_abort_physical_release(l)&&l->release!=l->release_workspace)free(l->release);
    free(l->release_workspace);free(l->staged_items);free(l->grip_quantity);free(l->grid_stacks);free(l->grid_words);free(l);
}
static InventoryStatus attach(InventoryLedger *l, ecs::EcsEntity entity, ecs::EcsEntity owner,
                                 const InventoryCapacity *cap,const InventoryEquipmentSlot *slots,uint32_t slot_count) {
    if (!l || !entity.generation || !owner.generation || (cap&&!inventory_capacity_valid(*cap))||!valid_slots(l,slots,slot_count))
        return INVENTORY_INVALID;
    if (!ecs::ecs_alive(l->world, entity) || !ecs::ecs_alive(l->world, owner))
        return INVENTORY_STALE;
    if(container(l,entity)||item_location(l,entity)||ground_location(l,entity)||(cap&&l->authority&&world_physical_inventory(*l->authority,entity)))return INVENTORY_INVALID;
    if(!cap){
        if(!l->authority||l->location==none||!slot_count||capacity(l,entity)||
           ecs::ecs_has(l->world,entity,l->authority->instance_item))return INVENTORY_INVALID;
        if(l->content->physical_inventory_profile){
            const auto *lift=world_body_lift(*l->authority,entity);
            if(!world_physical_inventory(*l->authority,entity)||!lift||!body_lift_valid(*lift))return INVENTORY_INVALID;
        }
        for(uint32_t i=0;i<slot_count;++i){
            if(slots[i].initial!=none)return INVENTORY_INVALID; // no implicit grants in first slice
            if((slots[i].grip||slots[i].work_count)&&!l->grip_quantity)return INVENTORY_INVALID;
            for(uint32_t j=0;j<slots[i].allowed_count;++j)if(!slots[i].grip&&!unique_resource(l,slots[i].allowed[j]))return INVENTORY_INVALID;
        }
    }
    if(cap)for(uint32_t i=0;i<slot_count;++i)if(slots[i].grip||slots[i].work_count)return INVENTORY_INVALID;
    const bool present=ecs::ecs_has(l->world,entity,l->owner);
    if(present&&ledger_owner(l,entity)!=owner)return INVENTORY_OWNER;
    const auto *existing=capacity(l,entity);
    if(existing&&(!cap||existing->units!=cap->units||existing->mass_kg!=cap->mass_kg))return INVENTORY_INVALID;
    const bool own_capacity=cap&&!existing;
    const Owner ownership{owner};
    if(!present){const auto added=ecs::ecs_add(l->world,entity,l->owner,&ownership);if(added!=ecs::ECS_OK)return status(added);}
    if(own_capacity){
        const auto added=ecs::ecs_add(l->world,entity,l->capacity,cap);
        if(added!=ecs::ECS_OK){if(!present)ecs::ecs_remove(l->world,entity,l->owner);return status(added);}
    }
    const Container c{none,none,0,slot_count,slots,own_capacity,!cap};
    const auto result=ecs::ecs_add(l->world,entity,l->stock,&c);
    if(result!=ecs::ECS_OK){
        if(own_capacity)ecs::ecs_remove(l->world,entity,l->capacity);
        if(!present)ecs::ecs_remove(l->world,entity,l->owner);
    }else {if(!cap)l->physical_enabled=true;inventory_changed(l,entity);}
    return status(result);
}
InventoryStatus inventory_attach(InventoryLedger *l,ecs::EcsEntity entity,ecs::EcsEntity owner,
                                 InventoryCapacity cap,const InventoryEquipmentSlot *slots,uint32_t count){
    return attach(l,entity,owner,&cap,slots,count);
}
InventoryStatus inventory_attach_slots(InventoryLedger *l,ecs::EcsEntity entity,ecs::EcsEntity owner,
                                      const InventoryEquipmentSlot *slots,uint32_t count){
    return attach(l,entity,owner,nullptr,slots,count);
}
InventoryStatus inventory_detach(InventoryLedger *l, ecs::EcsEntity entity, ecs::EcsEntity owner) {
    Container *c{};
    auto result = authorized(l, entity, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    if(item_location(l,entity))return INVENTORY_INVALID; // bag lifetime is the item lifetime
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
bool instance_incoming(InventoryLedger *l,ecs::EcsEntity entity,const Container &c,ecs::EcsEntity item,uint32_t resource,uint32_t slot=none){
    if((l->physical_enabled&&item_location(l,entity))||entity==item)return false;
    Totals old{},final{};
    if(!scan(l,entity,c,none,&old,nullptr))return false;
    for(uint32_t at=c.head;at!=none;at=l->stacks[at].next){
        const auto &s=l->stacks[at];if(!add_totals(l,final,s.resource,s.quantity))return false;
    }
    if(!sum_grips(l,entity,c,final))return false;
    const uint64_t grip_units=final.units;
    const StagedInstance extra{item,resource,slot};
    if(!scan_instances(l,c,final,none,nullptr,nullptr,nullptr,0,&extra,1))return false;
    return c.slot_only?slot!=none&&final.units-grip_units==final.instance_slots&&uint64_t(final.instance_slots)+c.equipment_count<=c.slot_count&&isfinite(double(final.mass))&&lift_accepts(l,entity,final.mass):
        within(*capacity(l,entity),final);
}
InventoryStatus prepare_detachable_item(InventoryLedger *l,ecs::EcsEntity actor,uint32_t slot,ecs::EcsEntity item,ecs::EcsTypes removed={}){
    if(slot==none||!reserve_grip_ground(l,actor,slot)||!world_physical_inventory(*l->authority,actor))return INVENTORY_OK;
    return status(ecs::ecs_reserve_exchange(l->world,item,removed,l->ground));
}
InventoryStatus move_instance(InventoryLedger *l,ecs::EcsEntity from_owner,ecs::EcsEntity to_owner,ecs::EcsEntity item,
                              ecs::EcsEntity destination,bool release_slot,uint32_t destination_slot=none,bool commit=true){
    const auto *loc=item_location(l,item);if(!loc)return INVENTORY_STALE;
    const auto value=*loc;if(value.container==destination)return INVENTORY_INVALID;
    Container *from{},*to{};auto rc=authorized(l,value.container,from_owner,&from);if(rc!=INVENTORY_OK)return rc;
    rc=authorized(l,destination,to_owner,&to);if(rc!=INVENTORY_OK)return rc;
    if(grid_item_placement(l,item))return INVENTORY_TOOL;
    if(value.slot!=none&&!release_slot)return INVENTORY_TOOL;
    if(destination_slot!=none){
        if(l->physical_enabled&&container(l,item)&&!to->slot_only)return INVENTORY_TOOL;
        uint32_t current{};
        if(!slot_available(l,*to,destination,destination_slot,value.resource))return INVENTORY_TOOL;
        if(!inventory_slot_resource(l,destination,destination_slot,&current))return INVENTORY_INVALID;
        if(current!=none)return INVENTORY_TOOL;
    }
    if(!scan(l,value.container,*from,none,nullptr,nullptr))return INVENTORY_INVALID;
    if(!instance_incoming(l,destination,*to,item,value.resource,destination_slot))return INVENTORY_CAPACITY;
    auto *link=&from->item_head;
    while(link->generation&&*link!=item){
        auto *p=item_location_mut(l,*link);if(!p)return INVENTORY_INVALID;link=&p->next;
    }
    auto *destination_link=instance_insertion_link(l,*to,item,value.resource);
    auto *location=item_location_mut(l,item);
    if(*link!=item||!from->item_count||!destination_link||!location)return INVENTORY_INVALID;
    // Both links, lists and capacity are validated before the first write.
    if(!commit)return INVENTORY_OK;
    rc=prepare_detachable_item(l,destination,destination_slot,item);if(rc!=INVENTORY_OK)return rc;
    // Ground reservation may grow the dense scene table and GroundLocation
    // sparse store, not these independent Container/ItemLocation lists.
    *link=value.next;--from->item_count;
    insert_instance(*to,*destination_link,*location,item,destination,value.resource);
    location->slot=destination_slot;
    inventory_changed(l,value.container,from);inventory_changed(l,destination,to);
    if(auto *bag=l->physical_enabled?static_cast<Container *>(ecs::ecs_get(l->world,item,l->stock)):nullptr;bag){
        if(l->change_clock!=UINT64_MAX)++l->change_clock;
        bag->revision=l->change_clock;
    }
    return INVENTORY_OK;
}
}
namespace {
InventoryStatus stage_instance(InventoryLedger *l,uint32_t resource,bool bag,ecs::EcsEntity *out){
    const auto &def=*l->content->resources[resource];ecs::EcsEntity item{};
    const ecs::EcsComponent extras[]{l->stock,l->location};
    const auto spawned=world_spawn_prefab(*l->authority,def,{bag?extras:extras+1,bag?2u:1u},1,&item);
    if(spawned!=ecs::ECS_OK)return status(spawned);
    if(bag){
        const Container empty{none,none,0,0,nullptr,false};
        if(ecs::ecs_set(l->world,item,l->stock,&empty)!=ecs::ECS_OK){
            ecs::ecs_despawn(l->world,item);return INVENTORY_INVALID;
        }
    }
    *out=item;return INVENTORY_OK;
}
void insert_staged_instances(InventoryLedger *l,ecs::EcsEntity entity,Container &c,const StagedInstance *staged,uint32_t count){
    auto *item_link=&c.item_head;
    for(uint32_t i=0;i<count;++i){const auto &entry=staged[i];
        while(item_link->generation){auto *existing=item_location_mut(l,*item_link);
            if(item_less(entry.resource,entry.entity,existing->resource,*item_link))break;
            item_link=&existing->next;
        }
        auto *location=item_location_mut(l,entry.entity);
        insert_instance(c,*item_link,*location,entry.entity,entity,entry.resource);location->slot=entry.slot;
        item_link=&location->next;
    }
    l->instance_count+=count;
}
}
static InventoryStatus seed_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity entity,uint32_t resource,ecs::EcsEntity *out,bool physical_bag){
    if(!l||!out||!l->authority||!unique_resource(l,resource))return INVENTORY_INVALID;
    if(l->sealed)return INVENTORY_SEALED;
    if(l->location==none||l->instance_count>=l->max_instances)return INVENTORY_LIMIT;
    const auto &def=*l->content->resources[resource];
    if(physical_bag){
        const auto *cap=prefab_inventory_capacity(def);
        if(!cap||!inventory_capacity_valid(*cap)||prefab_motion(def)||prefab_footprint(def))return INVENTORY_INVALID;
    }else if(!instance_definition_valid(l,resource))return INVENTORY_INVALID;
    Container *c{};auto rc=authorized(l,entity,owner,&c);if(rc!=INVENTORY_OK)return rc;
    if(c->slot_only||item_location(l,entity)||!scan(l,entity,*c,none,nullptr,nullptr))return INVENTORY_INVALID;
    if(!world_identity_prepare(*l->authority,1))return INVENTORY_LIMIT;
    ecs::EcsEntity item{};rc=stage_instance(l,resource,physical_bag,&item);if(rc!=INVENTORY_OK)return rc;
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
    ++l->instance_count;*out=item;
    if(physical_bag){l->physical_enabled=true;inventory_changed(l,item);}
    else inventory_changed(l,entity,c);
    return INVENTORY_OK;
}
InventoryStatus inventory_seed_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity entity,uint32_t resource,ecs::EcsEntity *out){
    return seed_instance(l,owner,entity,resource,out,false);
}
InventoryStatus inventory_seed_container_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity entity,uint32_t resource,ecs::EcsEntity *out){
    return seed_instance(l,owner,entity,resource,out,true);
}
InventoryStatus inventory_transfer_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,ecs::EcsEntity destination){
    return move_instance(l,owner,owner,item,destination,false);
}
InventoryStatus inventory_transfer_and_equip_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,ecs::EcsEntity actor,uint32_t slot){
    if(slot==none)return INVENTORY_INVALID;
    return move_instance(l,owner,owner,item,actor,false,slot);
}
namespace {
InventoryStatus exact_revisions(const InventoryLedger *l,ecs::EcsEntity from_owner,InventoryEndpoint source,uint64_t source_revision,
        ecs::EcsEntity to_owner,InventoryEndpoint destination,uint64_t destination_revision){
    uint64_t sr{},dr{};
    if(!inventory_read_revision(l,from_owner,source.container,&sr)||!inventory_read_revision(l,to_owner,destination.container,&dr))return INVENTORY_OWNER;
    if(!source_revision||!destination_revision||sr==UINT64_MAX||dr==UINT64_MAX||sr!=source_revision||dr!=destination_revision)return INVENTORY_STALE;
    return l->change_clock<=UINT64_MAX-4?INVENTORY_OK:INVENTORY_LIMIT;
}
InventoryStatus move_instance_exact(InventoryLedger *l,ecs::EcsEntity from_owner,ecs::EcsEntity to_owner,ecs::EcsEntity item,
        InventoryEndpoint source,uint64_t source_revision,InventoryEndpoint destination,uint64_t destination_revision,bool commit){
    const auto rc=exact_revisions(l,from_owner,source,source_revision,to_owner,destination,destination_revision);
    if(rc!=INVENTORY_OK)return rc;
    const auto *p=item_location(l,item);
    if(!p||p->container!=source.container||p->slot!=source.slot)return INVENTORY_STALE;
    return move_instance(l,from_owner,to_owner,item,destination.container,true,destination.slot,commit);
}
bool physical_loot_pair(const InventoryLedger *l,const World &w,ecs::EcsEntity looter,InventoryEndpoint source,InventoryEndpoint destination){
    return l&&l->authority==&w&&l->sealed&&source.slot!=none&&destination.slot!=none&&
        world_corpse(w,source.container)&&!world_alive(w,source.container)&&world_physical_inventory(w,source.container)&&
        world_physical_inventory(w,destination.container)&&world_alive(w,destination.container)&&
        world_motion(w,destination.container)&&world_owner(w,destination.container)==looter;
}
}
InventoryStatus inventory_move_instance_exact(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,
        ecs::EcsEntity source,uint32_t slot,uint64_t source_revision,ecs::EcsEntity destination,uint32_t destination_slot,uint64_t destination_revision,bool commit){
    return move_instance_exact(l,owner,owner,item,{source,slot},source_revision,{destination,destination_slot},destination_revision,commit);
}
InventoryStatus inventory_loot_instance_exact(InventoryLedger *l,const World &w,ecs::EcsEntity looter,ecs::EcsEntity item,
        InventoryEndpoint source,uint64_t source_revision,InventoryEndpoint destination,uint64_t destination_revision,bool commit){
    if(!physical_loot_pair(l,w,looter,source,destination))return INVENTORY_INVALID;
    return move_instance_exact(l,world_owner(w,source.container),looter,item,source,source_revision,destination,destination_revision,commit);
}
InventoryStatus inventory_move_equipped_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,
        ecs::EcsEntity source,uint32_t slot,uint64_t source_revision,ecs::EcsEntity destination,uint32_t destination_slot,uint64_t destination_revision){
    if(slot==none)return INVENTORY_STALE;
    return inventory_move_instance_exact(l,owner,item,source,slot,source_revision,destination,destination_slot,destination_revision,true);
}
bool inventory_ground_view(const InventoryLedger *l,ecs::EcsEntity item,GroundItemView *out){
    const auto *p=item_location(l,item);
    return out&&p&&ground_transform(l,item,*p,out);
}
namespace {
bool unique_ground_available(const InventoryLedger *l,ecs::EcsEntity item){
    const auto &w=*l->authority;
    return !ground_location(l,item)&&!ecs::ecs_has(l->world,item,w.scene.local)&&
        !ecs::ecs_has(l->world,item,w.scene.global)&&!ecs::ecs_has(l->world,item,w.scene.parent)&&
        !ecs::ecs_has(l->world,item,w.owner);
}
bool prepare_unique_ground(const InventoryLedger *l,ecs::EcsEntity item,float x,float z,scene::Transform *tr,scene::Matrix4 *matrix){
    tr->translation.x=x;tr->translation.z=z;
    return unique_ground_available(l,item)&&map_sample_walkable(l->authority->map,x,z,&tr->translation.y)&&
        scene::transform_matrix(*tr,matrix);
}
// Losing physical support is not a voluntary interaction. A movement
// blocker does not remove the actual terrain/bridge surface underneath a
// body. Preserve custody at that in-map contact even if nobody can pick
// the item up until the blocker is gone. No alternate cell or teleport.
bool support_loss_surface(const TerrainMap *map,float x,float z,float *height){
    uint32_t cell{};float y{};
    if(!map_world_to_cell(map,x,z,&cell)||!map_sample(map,x,z,&y)||!isfinite(y))return false;
    *height=y;return true;
}
void publish_unique_ground(InventoryLedger *l,ecs::EcsEntity item,const scene::Transform &tr,const scene::Matrix4 &matrix,
        ItemLocation &location,ecs::EcsEntity &link,Container &source,const ItemLocation &value,GroundLocation ground){
    // All structural storage was published as one ECS transaction first.
    const auto &w=*l->authority;
    *static_cast<scene::Transform *>(ecs::ecs_get(l->world,item,w.scene.local))=tr;
    static_cast<scene::GlobalTransform *>(ecs::ecs_get(l->world,item,w.scene.global))->matrix=matrix;
    link=value.next;--source.item_count;location={{},{},value.resource,none};l->change_clock=ground.revision;
}
}
InventoryStatus inventory_drop_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
        ecs::EcsEntity item,uint32_t source_slot,uint64_t source_revision,float x,float z){
    if(!l||!l->authority||!l->content->physical_inventory_profile||!world_physical_inventory(*l->authority,actor)||
       source_slot==none||!source_revision||source_revision==UINT64_MAX||l->change_clock>UINT64_MAX-4)return INVENTORY_INVALID;
    Container *from{};const auto authorized_source=authorized(l,actor,owner,&from);if(authorized_source!=INVENTORY_OK)return authorized_source;
    if(!from->slot_only||from->revision!=source_revision)return INVENTORY_STALE;
    const auto *p=item_location(l,item);ecs::EcsEntity equipped{};
    if(!p||p->container!=actor||p->slot!=source_slot||ground_location(l,item)||
       !instance_slot(l,*from,source_slot,&equipped)||equipped!=item)return INVENTORY_STALE;
    const auto value=*p;auto &w=*l->authority;
    scene::Transform tr{};scene::Matrix4 matrix{};
    if(!prepare_unique_ground(l,item,x,z,&tr,&matrix)||!scan(l,actor,*from,none,nullptr,nullptr))return INVENTORY_INVALID;
    auto *link=&from->item_head;
    while(link->generation&&*link!=item){
        auto *entry=item_location_mut(l,*link);if(!entry)return INVENTORY_INVALID;
        link=&entry->next;
    }
    auto *location=item_location_mut(l,item);
    if(*link!=item||!location||!from->item_count||!world_identity(w,item))return INVENTORY_INVALID;
    // GroundLocation requires scene.local -> global/parent in the same
    // transactional, transitive ECS add. Only the ground sparse component
    // is inserted; ItemLocation and Container sparse pointers remain valid.
    const GroundLocation ground{l->change_clock+1};
    const auto added=ecs::ecs_add(l->world,item,l->ground,&ground);
    if(added!=ecs::ECS_OK)return status(added);
    publish_unique_ground(l,item,tr,matrix,*location,*link,*from,value,ground);
    inventory_changed(l,actor,from);
    if(container(l,item))inventory_changed(l,item);
    return INVENTORY_OK;
}
InventoryStatus inventory_pickup_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
        ecs::EcsEntity item,uint32_t destination_slot,uint64_t ground_revision,uint64_t destination_revision){
    if(!l||!l->authority||!l->content->physical_inventory_profile||!world_physical_inventory(*l->authority,actor)||
       destination_slot==none||!ground_revision||ground_revision==UINT64_MAX||!destination_revision||
       destination_revision==UINT64_MAX||l->change_clock>UINT64_MAX-4)return INVENTORY_INVALID;
    Container *to{};const auto authorized_destination=authorized(l,actor,owner,&to);if(authorized_destination!=INVENTORY_OK)return authorized_destination;
    if(!to->slot_only||to->revision!=destination_revision)return INVENTORY_STALE;
    GroundItemView ground{};if(!inventory_ground_view(l,item,&ground)||ground.revision!=ground_revision)return INVENTORY_STALE;
    auto &w=*l->authority;float y{};
    if(!map_sample_walkable(w.map,ground.x,ground.z,&y)||y!=ground.y)return INVENTORY_INVALID;
    uint32_t current{};
    if(!slot_available(l,*to,actor,destination_slot,ground.item.resource)||!inventory_slot_resource(l,actor,destination_slot,&current)||current!=none)return INVENTORY_TOOL;
    if(!instance_incoming(l,actor,*to,item,ground.item.resource,destination_slot))return INVENTORY_CAPACITY;
    auto *link=instance_insertion_link(l,*to,item,ground.item.resource);auto *location=item_location_mut(l,item);
    if(!link||!location)return INVENTORY_INVALID;
    // Remove all Transform requirements together: no orphan global/parent.
    // These IDs were registered sequentially by scene_register.
    const ecs::EcsComponent scene_ids[]{w.scene.local,w.scene.global,w.scene.parent,l->ground};
    const auto removed=ecs::ecs_remove_many(l->world,item,{scene_ids,4});
    if(removed!=ecs::ECS_OK)return status(removed);
    insert_instance(*to,*link,*location,item,actor,ground.item.resource);
    location->slot=destination_slot; // ground token component removed atomically
    if(container(l,item))inventory_changed(l,item);
    else inventory_changed(l,actor,to);
    return INVENTORY_OK;
}
namespace {
InventoryStatus ground_endpoint(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                InventoryEndpoint ep,uint64_t revision,Container **out){
    if(!l||!l->authority||l->ground_stack==none||!world_physical_inventory(*l->authority,actor)||
       !world_motion(*l->authority,actor)||!world_alive(*l->authority,actor)||!revision||
       revision==UINT64_MAX||l->change_clock>UINT64_MAX-4)return INVENTORY_INVALID;
    if(world_owner(*l->authority,actor)!=owner)return INVENTORY_OWNER;
    InventoryCarrier binding{ep,none};
    if(ep.container!=actor){
        if(!ecs::ecs_alive(l->world,ep.container))return INVENTORY_STALE;
        if(ledger_owner(l,ep.container)!=owner)return INVENTORY_OWNER;
        const auto *p=item_location(l,ep.container);if(!p)return INVENTORY_INVALID;
        binding.mount_slot=p->slot;
    }
    if(!inventory_carrier_valid(l,owner,actor,binding))return INVENTORY_OWNER;
    const auto rc=authorized(l,ep.container,owner,out);
    if(rc!=INVENTORY_OK)return rc;
    return (*out)->revision==revision?INVENTORY_OK:INVENTORY_STALE;
}
InventoryStatus stage_ground_stack(InventoryLedger *l,ResourceAmount amount,const scene::Transform &tr,const scene::Matrix4 &matrix,ecs::EcsEntity *out,uint32_t credit=0){
    auto &w=*l->authority;
    ecs::EcsEntity item{};const auto spawned=world_spawn_prefab(w,*l->content->resources[amount.resource],{&l->ground_stack,1},1,&item);
    if(spawned!=ecs::ECS_OK)return status(spawned);
    auto *stack=static_cast<GroundStack *>(ecs::ecs_get(l->world,item,l->ground_stack));
    auto *ground=static_cast<GroundLocation *>(ecs::ecs_get(l->world,item,l->ground));
    auto *local=static_cast<scene::Transform *>(ecs::ecs_get(l->world,item,w.scene.local));
    auto *global=static_cast<scene::GlobalTransform *>(ecs::ecs_get(l->world,item,w.scene.global));
    const auto *parent=static_cast<const scene::Parent *>(ecs::ecs_get_const(l->world,item,w.scene.parent));
    if(!stack||!ground||!local||!global||!parent||parent->entity.generation||
       ecs::ecs_has(l->world,item,w.owner)||item_location(l,item)||container(l,item)||
       !world_identity_can_publish(w,&item,1,credit)){
        ecs::ecs_despawn(l->world,item);return INVENTORY_INVALID;
    }
    *stack={amount.quantity};*ground={};*local=tr;global->matrix=matrix;
    *out=item;return INVENTORY_OK;
}
InventoryStatus spawn_ground_stack(InventoryLedger *l,ResourceAmount amount,float x,float z,ecs::EcsEntity *out,float yaw=0,uint32_t credit=0,bool commit=true){
    auto &w=*l->authority;scene::Transform tr{};tr.translation.x=x;tr.translation.z=z;
    if(!isfinite(yaw))return INVENTORY_INVALID;
    tr.rotation={0,sinf(yaw*.5f),0,cosf(yaw*.5f)};
    scene::Matrix4 matrix{};
    if(!map_sample_walkable(w.map,x,z,&tr.translation.y)||!scene::transform_matrix(tr,&matrix))return INVENTORY_INVALID;
    if(!ground_room(l,1,credit)||!(commit?world_identity_prepare(w,1,credit):world_identity_reservation_room(w,1,credit)))return INVENTORY_LIMIT;
    if(!commit)return INVENTORY_OK;
    ecs::EcsEntity item{};const auto rc=stage_ground_stack(l,amount,tr,matrix,&item,credit);if(rc!=INVENTORY_OK)return rc;
    if(!world_identity_publish(w,&item,1,credit)){ecs::ecs_despawn(l->world,item);return INVENTORY_INVALID;}
    *static_cast<GroundLocation *>(ecs::ecs_get(l->world,item,l->ground))={++l->change_clock};
    ++l->ground_stack_count;*out=item;return INVENTORY_OK;
}

}
ecs::EcsComponent inventory_ground_component(const InventoryLedger *l){return l?l->ground:UINT32_MAX;}
bool inventory_ground_revision(const InventoryLedger *l,ecs::EcsEntity item,uint64_t *out){
    if(!l||!out)return false;
    uint64_t revision{};if(!ground_pose(l,item,&revision))return false;
    *out=revision;return true;
}
bool inventory_ground_stack_view(const InventoryLedger *l,ecs::EcsEntity item,GroundStackView *out){
    return out&&ground_stack_view(l,item,out);
}
InventoryStatus inventory_drop_stack(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,InventoryEndpoint source,
        ResourceAmount amount,uint64_t source_revision,float x,float z,ecs::EcsEntity *out,bool commit){
    if((commit&&!out)||!l||!amount.quantity||!passive_commodity(l,amount.resource))return INVENTORY_INVALID;
    Container *from{};auto rc=ground_endpoint(l,owner,actor,source,source_revision,&from);if(rc!=INVENTORY_OK)return rc;
    const bool grip=source.slot!=none;uint64_t held{};Search search{};
    if(!scan(l,source.container,*from,amount.resource,nullptr,&search))return INVENTORY_INVALID;
    if(grip){if(!grip_state(l,source.container,*from,source.slot,amount.resource,&held,nullptr))return INVENTORY_TOOL;}
    else if(!inventory_endpoint_quantity(l,source,amount.resource,&held))return INVENTORY_INVALID;
    if(amount.quantity>held)return INVENTORY_INSUFFICIENT;
    if(!grip&&search.found==none)return INVENTORY_INVALID;
    const uint32_t credit=grip&&held==amount.quantity&&reserve_grip_ground(l,source.container,source.slot);
    ecs::EcsEntity item{};rc=spawn_ground_stack(l,amount,x,z,&item,0,credit,commit);if(rc!=INVENTORY_OK||!commit)return rc;
    // Container sparse storage and the fixed ledger pools were not touched
    // by this passive prefab spawn. No remaining operation can fail.
    if(grip)write_grip(l,source.container,*from,{source.slot,amount.resource,held-amount.quantity});
    else subtract(l,*from,search,amount.quantity);
    inventory_changed(l,source.container,from);*out=item;return INVENTORY_OK;
}
InventoryStatus inventory_pickup_stack(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,ecs::EcsEntity item,
        InventoryEndpoint destination,uint64_t quantity,uint64_t ground_revision,uint64_t destination_revision,bool commit){
    if(!quantity||!ground_revision||ground_revision==UINT64_MAX)return INVENTORY_INVALID;
    Container *to{};auto rc=ground_endpoint(l,owner,actor,destination,destination_revision,&to);if(rc!=INVENTORY_OK)return rc;
    GroundStackView ground{};
    if(!ground_stack_view(l,item,&ground)||ground.revision!=ground_revision)return INVENTORY_STALE;
    if(quantity>ground.amount.quantity)return INVENTORY_INSUFFICIENT;
    auto &w=*l->authority;float y{};
    if(!map_sample_walkable(w.map,ground.x,ground.z,&y)||y!=ground.y)return INVENTORY_INVALID;
    const uint32_t resource=ground.amount.resource;const bool grip=destination.slot!=none;
    Search search{},grip_search{};Totals old{};uint64_t held{};GripEdit edit{};
    if(!scan(l,destination.container,*to,resource,&old,&search))return INVENTORY_INVALID;
    if(grip){
        if(!grip_state(l,destination.container,*to,destination.slot,resource,&held,&grip_search)||
           !grip_incoming_functional(l,destination.container,destination.slot))return INVENTORY_TOOL;
        if(quantity>UINT64_MAX-held)return INVENTORY_CAPACITY;
        edit={destination.slot,resource,held+quantity};
        if(!grip_fits(l,*to,edit)||!lift_accepts_grip_edit(l,destination.container,*to,edit))return INVENTORY_CAPACITY;
        if(grip_search.found==none&&(!l->equipment_free_count||
           (reserve_grip_ground(l,destination.container,destination.slot)&&!grip_reservation_room(l,0,quantity==ground.amount.quantity?item:ecs::EcsEntity{}))))return INVENTORY_LIMIT;
    }else{
        const auto *cap=capacity(l,destination.container);
        if(!cap||to->slot_only||!stock_accessible(l,destination.container))return INVENTORY_INVALID;
        rc=incoming(l,destination.container,*to,*cap,old,resource,quantity,search,false);
        if(rc!=INVENTORY_OK)return rc;
    }
    if(!commit)return INVENTORY_OK;
    if(quantity==ground.amount.quantity){
        // Despawn is allocation-free and validates the structural lock before
        // erasing any components. The recipient uses unrelated sparse storage.
        const auto retired=ecs::ecs_despawn(l->world,item);
        if(retired!=ecs::ECS_OK)return status(retired);
        --l->ground_stack_count;
    }else{
        auto *stack=static_cast<GroundStack *>(ecs::ecs_get(l->world,item,l->ground_stack));
        auto *where=static_cast<GroundLocation *>(ecs::ecs_get(l->world,item,l->ground));
        if(!stack||!where)return INVENTORY_INVALID;
        stack->quantity-=quantity;where->revision=++l->change_clock;
    }
    if(grip)write_grip(l,destination.container,*to,edit);else add(l,destination.container,*to,search,{resource,quantity});
    inventory_changed(l,destination.container,to);return INVENTORY_OK;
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
    if((l->physical_enabled&&container(l,item)&&!c->slot_only)||!slot_available(l,*c,p->container,slot,p->resource))return INVENTORY_TOOL;
    uint32_t current{};if(!inventory_slot_resource(l,p->container,slot,&current))return INVENTORY_INVALID;
    if(p->slot==slot)return INVENTORY_OK;
    if(current!=none)return INVENTORY_TOOL;
    if(c->slot_only&&c->slots[slot].grip){
        double mass{};long double contents{};
        if(!instance_mass(l,item,p->resource,&mass)||!bag_mass(l,item,&contents))return INVENTORY_INVALID;
        if(!unique_grip_mass_fits(*c,slot,static_cast<long double>(mass)+contents))return INVENTORY_CAPACITY;
    }
    rc=prepare_detachable_item(l,p->container,slot,item);if(rc!=INVENTORY_OK)return rc;
    p->slot=slot;
    if(l->physical_enabled&&container(l,item))inventory_changed(l,item);
    else inventory_changed(l,p->container,c);
    return INVENTORY_OK;
}
InventoryStatus inventory_damage_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,uint32_t wear){
    auto *p=item_location_mut(l,item);if(!p)return INVENTORY_STALE;
    Container *c{};auto rc=authorized(l,p->container,owner,&c);if(rc!=INVENTORY_OK)return rc;
    auto *d=static_cast<Durability *>(ecs::ecs_get(l->world,item,l->authority->durability));
    if(!d||!d->maximum||d->current>d->maximum)return INVENTORY_INVALID;
    const auto dirty=l->physical_enabled&&container(l,item)?item:p->container;
    inventory_commit_wear({d,wear>=d->current?0:d->current-wear,l,dirty,p->slot!=none});return INVENTORY_OK;
}
bool inventory_preflight_wear(InventoryLedger *l,ecs::EcsEntity owner,const ItemInstanceView &before,uint32_t remaining,InventoryWearWrite *out){
    if(!out||!before.maximum||remaining>before.durability)return false;
    Container *c{};ItemInstanceView now{};ecs::EcsEntity equipped{};
    if(authorized(l,before.container,owner,&c)!=INVENTORY_OK||!inventory_instance_view(l,before.entity,&now)||
       now.container!=before.container||now.resource!=before.resource||now.slot!=before.slot||now.durability!=before.durability||now.maximum!=before.maximum||
       (before.slot!=none&&(!instance_slot(l,*c,before.slot,&equipped)||equipped!=before.entity)))return false;
    auto *d=static_cast<Durability *>(ecs::ecs_get(l->world,before.entity,l->authority->durability));
    if(!d)return false;
    const auto dirty=l->physical_enabled&&container(l,before.entity)?before.entity:before.container;
    *out={d,remaining,l,dirty,before.slot!=none};return true;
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
    if(!l||l->sealed)return;
    l->sealed=true;
    if(!l->recipe_capacity){
        free(l->staged_items);l->staged_items=nullptr;
        l->allocated_bytes-=l->staged_bytes;l->staged_bytes=0;l->staged_capacity=0;
    }else if(l->staged_capacity>l->recipe_capacity){
        const size_t bytes=size_t(l->recipe_capacity)*(sizeof(StagedInstance)+sizeof(ecs::EcsEntity));
        if(auto *scratch=realloc(l->staged_items,bytes)){
            l->staged_items=scratch;l->allocated_bytes-=l->staged_bytes-bytes;
            l->staged_bytes=bytes;l->staged_capacity=l->recipe_capacity;
        }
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
    if(c->slot_only)return scan_equipment(l,entity,*c,none,resource,nullptr,out);
    if(grid_layout(l,entity)){
        uint64_t quantity=0;
        for(uint32_t at=c->head;at!=none;at=l->stacks[at].next){
            const auto &s=l->stacks[at];if(s.resource>resource)break;
            if(s.resource==resource){if(s.quantity>UINT64_MAX-quantity)return false;quantity+=s.quantity;}
        }
        *out=quantity;return true;
    }
    *out = search.found == none ? 0 : l->stacks[search.found].quantity;
    return true;
}
bool inventory_available(const InventoryLedger *l, ecs::EcsEntity entity, uint32_t resource, uint64_t *out) {
    const auto *c=container(l,entity);
    Totals total{};
    Search search{};
    if(!out||!resource_valid(l,resource)||unique_resource(l,resource)||!c||!ecs::ecs_alive(l->world,ledger_owner(l,entity))||
       !scan(l,entity,*c,resource,&total,&search))return false;
    if(c->slot_only||!stock_accessible(l,entity)){*out=0;return true;}
    const auto &cap=*capacity(l,entity);
    const uint64_t limit=cap.units-total.units;
    if(!limit){*out=0;return true;}
    // Capacity is authoritative here, not the rounded double displayed by
    // InventoryTotals. Verify the estimate using the same canonical ordered
    // mass sum as actual transfer/extract. Ignore pool-slot availability:
    // a transfer may free its source slot as part of the same transaction.
    auto fits=[&](uint64_t q){
        return !q||incoming(l,entity,*c,cap,total,resource,q,search,true)==INVENTORY_OK;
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
    const auto *cap=capacity(l,entity);
    return {t.units,double(t.mass),t.stacks,cap?*cap:InventoryCapacity{},c.equipment_count+t.instance_slots,c.item_count};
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
    if(c->slot_only){
        for(uint32_t at=c->equipment_head;at!=none;at=l->equipment[at].next){
            const auto resource=l->equipment[at].resource;
            if(!prefab_cargo_visible(*l->content->resources[resource]))continue;
            const long double mass=static_cast<long double>(l->grip_quantity[at])*prefab_unit_mass(*l->content->resources[resource]);
            if(mass>best||(mass==best&&resource<choice)){best=mass;choice=resource;}
        }
        *out=choice;return true;
    }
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
                                l->max_equipment-l->equipment_free_count,l->max_equipment,l->instance_count,l->max_instances,l->ground_stack_count,l->max_ground_stacks,reserved_grip_ground(l)}
             : InventoryStats{};
}
bool inventory_integrity(const InventoryLedger *l) {
    if (!l || l->free_count > l->max_stacks||l->equipment_free_count>l->max_equipment)
        return false;
    uint32_t free_count = 0;
    for (uint32_t i = l->free_head; i != none; i = l->stacks[i].next) {
        if (i >= l->max_stacks || l->stacks[i].quantity || (l->grid_stacks&&l->grid_stacks[i].identity)||free_count == l->max_stacks)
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
        if(i>=l->max_equipment||l->equipment[i].container.generation||(l->grip_quantity&&l->grip_quantity[i])||free_equipment==l->max_equipment)return false;
        ++free_equipment;
    }
    if(free_equipment!=l->equipment_free_count)return false;
    uint64_t reachable = 0,equipped_reachable=0,instances=0,reserved_ground=0;
    ecs::EcsBatch b{};
    ecs::EcsStatus rc{};
    while ((rc = ecs::ecs_query_next(&q, &b)) == ecs::ECS_OK) {
        size_t stride = 0;
        const auto *c = static_cast<const Container *>(ecs::ecs_batch_column(&b, l->stock, &stride));
        if (!c || stride != sizeof(Container))
            return false;
        for (uint32_t j = 0; j < b.count; ++j) {
            Totals total{};
            const auto entity=b.entities[j];const auto *location=item_location(l,entity);
            const bool ground=location&&ground_location(l,entity)&&ground_transform(l,entity,*location,nullptr);
            if ((!ground&&!ecs::ecs_alive(l->world,ledger_owner(l,entity))) || !scan(l, entity, c[j], none, &total, nullptr))
                return false;
            if(const auto *grid=grid_layout(l,entity);grid){
                if(!grid_occupancy(l,entity,c[j],*grid))return false;
            }else if(l->grid_stacks)for(uint32_t at=c[j].head;at!=none;at=l->stacks[at].next)if(l->grid_stacks[at].identity)return false;
            reachable += total.stacks-total.instance_groups-(c[j].slot_only?c[j].equipment_count:0);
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
                if(l->grip_quantity&&l->grip_quantity[at]&&reserve_grip_ground(l,actor,l->equipment[at].slot))++reserved_ground;
                if(!slot_available(l,c[j],actor,l->equipment[at].slot,resource)||!inventory_quantity(l,actor,resource,&amount)||
                   !scan_equipment(l,actor,c[j],none,resource,nullptr,&reserved)||reserved>amount)return false;
            }
        }
    }
    if(rc!=ecs::ECS_END||instances>l->instance_count||reachable!=l->max_stacks-l->free_count||
       equipped_reachable!=l->max_equipment-l->equipment_free_count)return false;
    if(l->location==none)return !instances;
    if(ecs::ecs_query_begin(l->world,{&l->location,1},{},&q)!=ecs::ECS_OK)return false;
    uint64_t actual=0,ground=0,grid_items=0;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        actual+=b.count;
        for(uint32_t i=0;i<b.count;++i){
            const auto item=b.entities[i];const auto *p=item_location(l,item);
            if(!p)return false;
            if(grid_item_placement(l,item)){
                const auto *grid=grid_layout(l,p->container);
                if(!grid||ground_location(l,item)||!grid_unique_valid(l,p->container,*grid,item,nullptr))return false;
                ++grid_items;
            }
            if(ground_location(l,item)){
                if(!ground_transform(l,item,*p,nullptr))return false;
                ++ground;
            }
        }
    }
    if(rc!=ecs::ECS_END||actual!=l->instance_count||actual!=instances+ground)return false;
    if(l->grid_item!=none){
        if(ecs::ecs_query_begin(l->world,{&l->grid_item,1},{},&q)!=ecs::ECS_OK)return false;
        uint64_t markers=0;while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)markers+=b.count;
        if(rc!=ecs::ECS_END||markers!=grid_items)return false;
    }
    uint64_t stacks=0;
    if(l->ground_stack!=none){
        if(ecs::ecs_query_begin(l->world,{&l->ground_stack,1},{},&q)!=ecs::ECS_OK)return false;
        while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)
            for(uint32_t i=0;i<b.count;++i){if(!ground_stack_view(l,b.entities[i],nullptr))return false;++stacks;}
        if(rc!=ecs::ECS_END)return false;
    }
    if(stacks!=l->ground_stack_count||reserved_ground!=reserved_grip_ground(l)||!ground_room(l,0)||
       (l->authority&&!world_identity_reservation_room(*l->authority,0)))return false;
    if(l->ground==none)return !ground&&!stacks;
    if(ecs::ecs_query_begin(l->world,{&l->ground,1},{},&q)!=ecs::ECS_OK)return false;
    uint64_t markers=0;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)markers+=b.count;
    return rc==ecs::ECS_END&&markers==ground+stacks;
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
    if(a->slot_only||b->slot_only||!stock_accessible(l,src)||!stock_accessible(l,dst))return INVENTORY_CAPACITY;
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
    ecs::EcsEntity same_root_source{};long double source_mass{};
    if(l->physical_enabled){
        const auto *from=item_location(l,src),*to=item_location(l,dst);
        if(from&&to&&from->container==to->container&&world_physical_inventory(*l->authority,from->container)){
            Totals remaining{};
            for(uint32_t at=a->head;at!=none;at=l->stacks[at].next){
                const auto &s=l->stacks[at];
                const uint64_t q=s.quantity-(s.resource==amount.resource?amount.quantity:0);
                if(q&&!add_totals(l,remaining,s.resource,q))return INVENTORY_INVALID;
            }
            same_root_source=src;source_mass=remaining.mass;
        }
    }
    result = incoming(l,dst,*b,*capacity(l,dst),bt,amount.resource,amount.quantity,bs,freed,same_root_source,source_mass);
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
    if(c->slot_only)return INVENTORY_TOOL;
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
    if(item.generation&&c->slot_only)return INVENTORY_TOOL;
    if(item.generation){auto *p=item_location_mut(l,item);if(!p)return INVENTORY_INVALID;p->slot=none;inventory_changed(l,actor,c);return INVENTORY_OK;}
    Search existing{};
    if(!scan_equipment(l,actor,*c,slot,none,&existing,nullptr))return INVENTORY_INVALID;
    if(existing.found==none)return INVENTORY_OK;
    if(c->slot_only)return INVENTORY_TOOL;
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
        if(c->slot_only)return INVENTORY_TOOL;
        ecs::EcsEntity instance{};uint64_t held{},reserved{};
        if(!instance_slot(l,*c,gear.slot,&instance)||instance.generation||
           !inventory_quantity(l,actor,gear.resource,&held)||!scan_equipment(l,actor,*c,none,gear.resource,nullptr,&reserved)||
           !reserved||reserved>held||releasing>=l->max_equipment-l->equipment_free_count)return INVENTORY_INVALID;
        ++releasing;
    }
    for(auto at=c->item_head;at.generation;){
        auto *item=item_location_mut(l,at);if(!item||item->container!=actor)return INVENTORY_INVALID;
        if(item->slot!=none&&select(context,item->slot)){
            if(c->slot_only)return INVENTORY_TOOL; // requires physical drop or destination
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
bool release_storage_bytes(uint32_t count,size_t *out){
    constexpr size_t stride=sizeof(ReleaseRecord)+sizeof(ecs::EcsEntity);
    if(size_t(count)>(SIZE_MAX-sizeof(PhysicalRelease))/stride)return false;
    *out=sizeof(PhysicalRelease)+size_t(count)*stride;return true;
}
void finish_release(InventoryLedger *l){
    auto *plan=l->release;l->release=nullptr;
    if(plan!=l->release_workspace){l->allocated_bytes-=plan->bytes;free(plan);}
}
}
bool inventory_reserve_release_workspace(InventoryLedger *l,uint32_t slots){
    if(!l||l->release||!l->authority||l->ground==none)return false;
    if(!slots)return true;
    size_t bytes{};
    if(!release_storage_bytes(slots,&bytes))return false;
    if(bytes<=l->release_workspace_bytes)return true;
    if(l->release_workspace||l->allocated_bytes>l->max_bytes||bytes>l->max_bytes-l->allocated_bytes)return false;
    auto *workspace=static_cast<PhysicalRelease *>(malloc(bytes));if(!workspace)return false;
    l->release_workspace=workspace;l->release_workspace_bytes=bytes;l->allocated_bytes+=bytes;return true;
}
bool inventory_reserve_ground_resource(InventoryLedger *l,uint32_t resource){
    if(!l||!l->authority||l->ground==none||!resource_valid(l,resource))return false;
    const auto &def=*l->content->resources[resource];
    auto &w=*l->authority;
    if(!unique_resource(l,resource)){
        return l->ground_stack!=none&&passive_commodity(l,resource)&&
            world_reserve_prefab(w,def,{&l->ground_stack,1},1)==ecs::ECS_OK;
    }
    const bool bag=prefab_inventory_capacity(def)!=nullptr;
    if(prefab_motion(def)||prefab_footprint(def)||(bag&&!inventory_capacity_valid(*prefab_inventory_capacity(def))))return false;
    const ecs::EcsComponent extras[]{l->stock,l->location,l->ground};
    // The held composition also needs admission for a restored ground-only
    // item. Sparse stock/location are the actual native custody types.
    return world_reserve_prefab(w,def,{bag?extras:extras+1,bag?2u:1u},1)==ecs::ECS_OK&&
           world_reserve_prefab(w,def,{bag?extras:extras+1,bag?3u:2u},1)==ecs::ECS_OK;
}
bool inventory_abort_physical_release(InventoryLedger *l){
    if(!l||!l->release)return true;
    auto *plan=l->release;auto &w=*l->authority;auto *records=release_records(plan);
    bool ok=true;
    for(uint32_t i=plan->count;i>0;--i){
        auto &r=records[i-1];if(!r.staged)continue;
        if(r.instance){
            // The original archetype still owns its reserved capacity.
            const ecs::EcsComponent ids[]{w.scene.local,w.scene.global,w.scene.parent,l->ground};
            if(ecs::ecs_remove_many(l->world,r.entity,{ids,4})!=ecs::ECS_OK){ok=false;continue;}
        }else if(ecs::ecs_despawn(l->world,r.entity)!=ecs::ECS_OK){ok=false;continue;}
        r.staged=false;
    }
    // A structural lock can temporarily forbid rollback. Retain the exact
    // pending records until the owner retries; never lose custody handles.
    if(ok)finish_release(l);
    return ok;
}
InventoryStatus inventory_stage_physical_release(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
        InventorySlotRelease select,void *context,bool *staged){
    if(staged)*staged=false;
    if(!l||!l->authority||!l->sealed||l->release||!select||!world_physical_inventory(*l->authority,actor)||
       !world_alive(*l->authority,actor))return INVENTORY_INVALID;
    Container *c{};const auto rc=authorized(l,actor,owner,&c);if(rc!=INVENTORY_OK)return rc;
    if(!c->slot_only||!scan(l,actor,*c,none,nullptr,nullptr))return INVENTORY_INVALID;
    uint32_t count=0,commodities=0,reserved=0;
    for(uint32_t slot=0;slot<c->slot_count;++slot){
        if(!select(context,slot))continue;
        uint32_t resource{};ecs::EcsEntity exact{};
        if(!inventory_slot_resource(l,actor,slot,&resource)||!instance_slot(l,*c,slot,&exact))return INVENTORY_INVALID;
        if(resource==none)continue;
        ++count;if(!exact.generation){++commodities;reserved+=reserve_grip_ground(l,actor,slot);}
    }
    if(!count)return INVENTORY_OK; // empty support loss needs no ground capacity or allocation
    const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(l->world,actor,l->authority->scene.local));
    if(!pose||!isfinite(pose->translation.y))return INVENTORY_INVALID;
    const float source_height=pose->translation.y;
    scene::Transform tr{};tr.translation=pose->translation;scene::Matrix4 matrix{};
    if(!support_loss_surface(l->authority->map,tr.translation.x,tr.translation.z,&tr.translation.y)||!scene::transform_matrix(tr,&matrix))return INVENTORY_INVALID;
    size_t bytes{};
    if(!release_storage_bytes(count,&bytes)||
       (l->release_workspace?bytes>l->release_workspace_bytes:
        l->allocated_bytes>l->max_bytes||bytes>l->max_bytes-l->allocated_bytes)||
       !ground_room(l,commodities,reserved)||
       uint64_t(count)*2+1>UINT64_MAX-l->change_clock||
       (commodities&&!world_identity_prepare(*l->authority,commodities,reserved)))return INVENTORY_LIMIT;
    auto *plan=l->release_workspace;
    if(!plan){plan=static_cast<PhysicalRelease *>(malloc(bytes));if(!plan)return INVENTORY_LIMIT;l->allocated_bytes+=bytes;}
    *plan={actor,owner,c->revision,tr,matrix,source_height,count,commodities,reserved,bytes};l->release=plan;
    for(uint32_t i=0;i<count;++i)release_records(plan)[i]={};
    auto fail=[&](InventoryStatus why){
        if(inventory_abort_physical_release(l))return why;
        if(staged)*staged=true; // caller owns the still-pending rollback
        return INVENTORY_INVALID;
    };
    auto *records=release_records(plan);auto *ids=release_ids(plan);
    uint32_t i=0,created=0;
    // Resolve all exact source records before any structural staging.
    for(uint32_t slot=0;slot<c->slot_count;++slot){
        if(!select(context,slot))continue;
        uint32_t resource{};ecs::EcsEntity exact{};
        if(!inventory_slot_resource(l,actor,slot,&resource)||!instance_slot(l,*c,slot,&exact))return fail(INVENTORY_INVALID);
        if(resource==none)continue;
        if(i==count)return fail(INVENTORY_INVALID);
        auto &r=records[i++];r={exact,slot,resource,1,bool(exact.generation),false};
        if(exact.generation){
            if(!world_identity(*l->authority,exact)||!unique_ground_available(l,exact))return fail(INVENTORY_INVALID);
        }else if(!passive_commodity(l,resource)||!inventory_endpoint_quantity(l,{actor,slot},resource,&r.quantity)||!r.quantity)return fail(INVENTORY_INVALID);
    }
    if(i!=count)return fail(INVENTORY_INVALID);
    // Private ground requirements are staged with revision zero, and actual
    // ownership/quantities/portable identities remain untouched until commit.
    for(uint32_t j=0;j<count;++j){
        auto &r=records[j];
        const auto state=r.instance?status(ecs::ecs_add(l->world,r.entity,l->ground,nullptr)):
            stage_ground_stack(l,{r.resource,r.quantity},tr,matrix,&r.entity,reserved);
        if(state!=INVENTORY_OK)return fail(state);
        r.staged=true;
        if(!r.instance)ids[created++]=r.entity;
    }
    if(created!=commodities||!world_identity_can_publish(*l->authority,ids,created,reserved))return fail(INVENTORY_INVALID);
    if(staged)*staged=true;
    return INVENTORY_OK;
}
InventoryStatus inventory_commit_physical_release(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor){
    if(!l||!l->release)return INVENTORY_INVALID;
    auto *plan=l->release;auto *records=release_records(plan);auto *ids=release_ids(plan);
    if(plan->owner!=owner||plan->actor!=actor)return INVENTORY_OWNER;
    if(!world_alive(*l->authority,actor)||!world_physical_inventory(*l->authority,actor))return INVENTORY_INVALID;
    Container *c{};const auto rc=authorized(l,actor,owner,&c);if(rc!=INVENTORY_OK)return rc;
    const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(l->world,actor,l->authority->scene.local));
    float terrain_y{};
    if(c->revision!=plan->revision||!pose||pose->translation.x!=plan->pose.translation.x||pose->translation.z!=plan->pose.translation.z||
       pose->translation.y!=plan->source_height||
       !support_loss_surface(l->authority->map,plan->pose.translation.x,plan->pose.translation.z,&terrain_y)||terrain_y!=plan->pose.translation.y)return INVENTORY_STALE;
    if(!scan(l,actor,*c,none,nullptr,nullptr)||!ground_room(l,plan->commodities,plan->reserved)||
       uint64_t(plan->count)*2+1>UINT64_MAX-l->change_clock||
       !world_identity_can_publish(*l->authority,ids,plan->commodities,plan->reserved))return INVENTORY_INVALID;
    for(uint32_t i=0;i<plan->count;++i){
        const auto &r=records[i];uint32_t resource{};ecs::EcsEntity item{};
        const auto *ground=ground_location(l,r.entity);
        if(!r.staged||!ground||ground->revision||!inventory_slot_resource(l,actor,r.slot,&resource)||resource!=r.resource||
           !instance_slot(l,*c,r.slot,&item))return INVENTORY_STALE;
        if(r.instance){if(item!=r.entity)return INVENTORY_STALE;}
        else{uint64_t quantity{};const auto *stack=ground_stack(l,r.entity);
            if(item.generation||!stack||stack->quantity!=r.quantity||
               !inventory_endpoint_quantity(l,{actor,r.slot},r.resource,&quantity)||quantity!=r.quantity)return INVENTORY_STALE;}
    }
    // All structural allocation is complete. Remaining writes use actual
    // current handles, exact existing list links and reserved identity space.
    if(!world_identity_publish(*l->authority,ids,plan->commodities,plan->reserved))return INVENTORY_INVALID;
    // Resolve selected slots against the sorted staged records while walking
    // each already-validated native list once. Removal never follows a link
    // into an item that has just been released.
    const auto selected=[&](uint32_t slot)->const ReleaseRecord *{
        uint32_t lo=0,hi=plan->count;
        while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(records[mid].slot<slot)lo=mid+1;else hi=mid;}
        return lo<plan->count&&records[lo].slot==slot?records+lo:nullptr;
    };
    for(auto *link=&c->item_head;link->generation;){
        auto *where=item_location_mut(l,*link);const auto *r=selected(where->slot);
        if(!r||!r->instance){link=&where->next;continue;}
        const GroundLocation published{l->change_clock+1};
        *static_cast<GroundLocation *>(ecs::ecs_get(l->world,r->entity,l->ground))=published;
        const auto value=*where;
        publish_unique_ground(l,r->entity,plan->pose,plan->matrix,*where,*link,*c,value,published);
        if(container(l,r->entity))inventory_changed(l,r->entity);
    }
    uint32_t previous=none;
    for(uint32_t at=c->equipment_head;at!=none;){
        const uint32_t next=l->equipment[at].next;const auto *r=selected(l->equipment[at].slot);
        if(r&&!r->instance){
            *static_cast<GroundLocation *>(ecs::ecs_get(l->world,r->entity,l->ground))={++l->change_clock};
            release_equipment(l,*c,{at,previous});++l->ground_stack_count;
        }else previous=at;
        at=next;
    }
    if(plan->count)inventory_changed(l,actor,c);
    finish_release(l);return INVENTORY_OK;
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
    if(!unique_resource(l,resource)){const auto *c=container(l,actor);return c&&!c->slot_only;}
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
namespace {
const InventoryWorkSupport *usable_work_policy(const InventoryLedger *l,ecs::EcsEntity actor,ecs::EcsEntity item,uint32_t resource,uint32_t loaded_output=none){
    if(!l||!l->authority||!world_physical_inventory(*l->authority,actor)||!world_alive(*l->authority,actor)||
       !unique_resource(l,resource))return nullptr;
    const auto *c=container(l,actor);const auto *loc=item_location(l,item);
    if(!c||!c->slot_only||!loc||loc->container!=actor||loc->resource!=resource||
       loc->slot>=c->slot_count||!slot_available(l,*c,actor,loc->slot,resource)||
       !anatomy_slot_functional(*l->authority,actor,loc->slot))return nullptr;
    const auto &primary=c->slots[loc->slot];ecs::EcsEntity exact{};
    if(!instance_slot(l,*c,loc->slot,&exact)||exact!=item)return nullptr;
    uint32_t lo=0,hi=primary.work_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(primary.work[mid].resource<resource)lo=mid+1;else hi=mid;}
    if(lo>=primary.work_count||primary.work[lo].resource!=resource)return nullptr;
    const auto &policy=primary.work[lo];
    const auto *durability=static_cast<const Durability *>(ecs::ecs_get_const(l->world,item,l->authority->durability));
    if(durability&&(!durability->maximum||!durability->current||durability->current>durability->maximum))return nullptr;
    for(uint32_t i=0;i<policy.slot_count;++i){uint32_t occupant{};
        if(!anatomy_slot_functional(*l->authority,actor,policy.slots[i])||!inventory_slot_resource(l,actor,policy.slots[i],&occupant))return nullptr;
        if(occupant!=none){
            uint64_t held{};
            if(policy.slots[i]!=policy.output_slot||occupant!=loaded_output||!grip_state(l,actor,*c,policy.output_slot,loaded_output,&held,nullptr)||!held)return nullptr;
        }
    }
    return &policy;
}
}
bool inventory_tool_usable(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t resource,bool direct_transfer_only){
    if(resource==inventory_no_tool)return true;
    if(!l||!resource_valid(l,resource))return false;
    if(!l->authority||!world_physical_inventory(*l->authority,actor))return inventory_has_equipped(l,actor,resource);
    const auto *c=container(l,actor);if(!c)return false;
    uint32_t seen=0;
    for(auto at=c->item_head;at.generation;){
        if(seen++>=c->item_count)return false;
        const auto *loc=item_location(l,at);if(!loc||loc->container!=actor)return false;
        if(const auto *work=usable_work_policy(l,actor,at,resource);work&&(!direct_transfer_only||!work->slot_count))return true;
        at=loc->next;
    }
    return false;
}
bool inventory_ground_work_bound(const InventoryLedger *l,ecs::EcsEntity actor,ecs::EcsEntity exact_tool,uint32_t primary_slot,
        uint32_t tool_resource,uint32_t output_resource,bool allow_loaded,InventoryGroundWork *out){
    if(!out||!l||l->ground_stack==none||!passive_commodity(l,output_resource))return false;
    const auto *loc=item_location(l,exact_tool);
    const auto *work=usable_work_policy(l,actor,exact_tool,tool_resource,allow_loaded?output_resource:none);
    if(!loc||loc->slot!=primary_slot||!work||work->output_slot==none||!inventory_work_contact_valid(*work))return false;
    uint64_t held{};if(!inventory_endpoint_quantity(l,{actor,work->output_slot},output_resource,&held))return false;
    if(!held){uint64_t room{};if(!inventory_endpoint_available(l,{actor,work->output_slot},output_resource,&room)||!room)return false;}
    *out={exact_tool,primary_slot,work};return true;
}
bool inventory_ground_work_find(const InventoryLedger *l,ecs::EcsEntity actor,uint32_t tool_resource,uint32_t output_resource,bool allow_loaded,InventoryGroundWork *out){
    const auto *c=container(l,actor);if(!c||!out)return false;uint32_t seen=0;InventoryGroundWork first{};
    for(auto at=c->item_head;at.generation;){
        if(seen++>=c->item_count)return false;
        const auto *loc=item_location(l,at);if(!loc||loc->container!=actor)return false;
        InventoryGroundWork candidate{};uint64_t held{};
        if(inventory_ground_work_bound(l,actor,at,loc->slot,tool_resource,output_resource,allow_loaded,&candidate)&&
           inventory_endpoint_quantity(l,{actor,candidate.policy->output_slot},output_resource,&held)){
            if(allow_loaded&&held){*out=candidate;return true;}
            if(!first.tool.generation)first=candidate;
        }
        at=loc->next;
    }
    if(!first.tool.generation)return false;
    *out=first;return true;
}
bool inventory_deposit_tool_usable(const InventoryLedger *l,ecs::EcsEntity actor,ecs::EcsEntity deposit){
    if(!l)return false;
    const auto *d=static_cast<const Deposit *>(ecs::ecs_get_const(l->world,deposit,l->deposit));
    return d&&inventory_tool_usable(l,actor,d->required_tool,true);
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
// Reusable cold staging scratch, charged to the ledger budget. IDs retain
// authored order for stable publication; records are sorted only for the
// canonical mass/list traversal. The largest authored recipe reserves
// runtime scratch at setup; bootstrap-only excess is released at seal.
bool instance_scratch(InventoryLedger &l,uint32_t count,StagedInstance **items,ecs::EcsEntity **ids){
    constexpr size_t stride=sizeof(StagedInstance)+sizeof(ecs::EcsEntity);
    static_assert(alignof(StagedInstance)>=alignof(ecs::EcsEntity));
    if(count>l.staged_capacity){
        const size_t permanent=l.allocated_bytes-l.staged_bytes;
        if(permanent>l.max_bytes||count>l.max_instances||size_t(count)>(l.max_bytes-permanent)/stride)return false;
        const size_t bytes=size_t(count)*stride;
        auto *scratch=realloc(l.staged_items,bytes);if(!scratch)return false;
        l.staged_items=scratch;l.staged_capacity=count;l.staged_bytes=bytes;l.allocated_bytes=permanent+bytes;
    }
    *items=static_cast<StagedInstance *>(l.staged_items);
    *ids=reinterpret_cast<ecs::EcsEntity *>(*items+l.staged_capacity);return true;
}
}
bool inventory_reserve_unique_outputs(InventoryLedger *l,uint32_t count){
    if(!l||l->sealed)return false;
    if(!count)return true;
    if(!l->content->physical_inventory_profile||count>l->max_instances||l->location==none)return false;
    StagedInstance *items{};ecs::EcsEntity *ids{};
    if(!instance_scratch(*l,count,&items,&ids))return false;
    if(count>l->recipe_capacity)l->recipe_capacity=count;
    return true;
}
InventoryStatus inventory_seed_slots(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor){
    if(!l)return INVENTORY_INVALID;
    if(l->sealed)return INVENTORY_SEALED;
    Container *c{};auto result=authorized(l,actor,owner,&c);
    if(result!=INVENTORY_OK)return result;
    if(c->slot_only||item_location(l,actor))return INVENTORY_INVALID;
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
        if(unique>l->authority->max_entities-ecs::ecs_entity_count(l->world)||!instance_scratch(*l,unique,&staged,&ids)||
           !world_identity_prepare(*l->authority,unique))return INVENTORY_LIMIT;
        // Stage actual prefabs privately. No stable IDs, location links or
        // inventory quantities are published until the whole batch is valid.
        for(uint32_t i=0;i<slot_count;++i){const auto resource=layouts[i].initial;
            if(resource==none||!unique_resource(l,resource))continue;
            const auto r=stage_instance(l,resource,false,ids+spawned);
            if(r!=INVENTORY_OK)return rollback(r);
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
    insert_staged_instances(l,actor,*c,staged,spawned);if(terms||spawned)inventory_changed(l,actor,c);return INVENTORY_OK;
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
bool inventory_endpoint_quantity(const InventoryLedger *l,InventoryEndpoint endpoint,uint32_t resource,uint64_t *out){
    if(!out||!resource_valid(l,resource)||unique_resource(l,resource))return false;
    const auto *c=container(l,endpoint.container);if(!c)return false;
    if(endpoint.slot!=none)return grip_state(l,endpoint.container,*c,endpoint.slot,resource,out,nullptr);
    if(c->slot_only||!stock_accessible(l,endpoint.container))return false;
    uint64_t held{},reserved{};
    if(!inventory_quantity(l,endpoint.container,resource,&held)||!inventory_equipped_quantity(l,endpoint.container,resource,&reserved)||reserved>held)return false;
    *out=held-reserved;return true;
}
bool inventory_endpoint_available(const InventoryLedger *l,InventoryEndpoint endpoint,uint32_t resource,uint64_t *out){
    if(!out)return false;
    if(endpoint.slot==none)return inventory_available(l,endpoint.container,resource,out);
    const auto *c=container(l,endpoint.container);uint64_t held{};
    if(!c||!grip_state(l,endpoint.container,*c,endpoint.slot,resource,&held,nullptr))return false;
    const auto *cap=c->slots[endpoint.slot].grip;
    uint64_t lo=0,hi=cap->units-held;
    const auto fits=[&](uint64_t q){
        const GripEdit edit{endpoint.slot,resource,held+q};
        return grip_fits(l,*c,edit)&&lift_accepts_grip_edit(l,endpoint.container,*c,edit);
    };
    if(!hi||fits(hi)){*out=hi;return true;}
    while(lo<hi){
        const uint64_t span=hi-lo,q=lo+span/2+span%2;
        if(fits(q))lo=q;else hi=q-1;
    }
    *out=lo;return true;
}
bool inventory_carrier_valid(const InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,InventoryCarrier carrier){
    const auto *root=container(l,actor);if(!root||ledger_owner(l,actor)!=owner||!ecs::ecs_alive(l->world,owner))return false;
    const auto ep=carrier.endpoint;
    if(!root->slot_only)return ep.container==actor&&ep.slot==none&&carrier.mount_slot==none;
    if(ep.container==actor)return carrier.mount_slot==none&&ep.slot<root->slot_count&&root->slots[ep.slot].grip;
    const auto *p=item_location(l,ep.container);ecs::EcsEntity exact{};
    return ep.slot==none&&p&&p->container==actor&&p->slot!=none&&p->slot==carrier.mount_slot&&
           container(l,ep.container)&&instance_slot(l,*root,p->slot,&exact)&&exact==ep.container;
}
bool inventory_choose_carrier(const InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t resource,bool existing_first,InventoryCarrier *out){
    const auto *root=container(l,actor);if(!out||!root||ledger_owner(l,actor)!=owner||!resource_valid(l,resource)||unique_resource(l,resource))return false;
    if(!root->slot_only){*out={{actor,none},none};return true;}
    InventoryCarrier first{};
    for(uint32_t slot=0;slot<root->slot_count;++slot){
        ecs::EcsEntity exact{};if(!instance_slot(l,*root,slot,&exact))return false;
        InventoryCarrier candidate{};
        if(exact.generation){if(!container(l,exact))continue;candidate={{exact,none},slot};}
        else {if(!root->slots[slot].grip)continue;candidate={{actor,slot},none};}
        uint64_t held{},room{};
        if(!inventory_endpoint_quantity(l,candidate.endpoint,resource,&held)||!inventory_endpoint_available(l,candidate.endpoint,resource,&room))continue;
        if(existing_first&&held){*out=candidate;return true;}
        if(room&&!first.endpoint.container.generation)first=candidate;
    }
    if(!first.endpoint.container.generation)return false;
    *out=first;return true;
}
namespace {
InventoryStatus transfer_grip_endpoint(InventoryLedger *l,ecs::EcsEntity from_owner,ecs::EcsEntity to_owner,
        InventoryEndpoint src,InventoryEndpoint dst,ResourceAmount amount,bool commit){
    if(!l||!resource_valid(l,amount.resource)||unique_resource(l,amount.resource)||!amount.quantity||
       (src.container==dst.container&&src.slot==dst.slot))return INVENTORY_INVALID;
    Container *a{},*b{};auto rc=authorized(l,src.container,from_owner,&a);if(rc!=INVENTORY_OK)return rc;
    rc=authorized(l,dst.container,to_owner,&b);if(rc!=INVENTORY_OK)return rc;
    const bool sg=src.slot!=none,dg=dst.slot!=none;
    uint64_t held{},target{};Search as{},bs{},grip_source{},grip_dest{};Totals old_dst{};
    if(!scan(l,src.container,*a,amount.resource,nullptr,&as)||!scan(l,dst.container,*b,amount.resource,&old_dst,&bs))return INVENTORY_INVALID;
    if(sg){
        if(!grip_state(l,src.container,*a,src.slot,amount.resource,&held,&grip_source))return INVENTORY_TOOL;
    }else{
        if(a->slot_only||!stock_accessible(l,src.container)||!inventory_endpoint_quantity(l,src,amount.resource,&held))return INVENTORY_INVALID;
    }
    if(held<amount.quantity)return INVENTORY_INSUFFICIENT;
    GripEdit se{},de{};
    if(sg)se={src.slot,amount.resource,held-amount.quantity};
    if(dg){
        if(!grip_state(l,dst.container,*b,dst.slot,amount.resource,&target,&grip_dest)||
           !grip_incoming_functional(l,dst.container,dst.slot))return INVENTORY_TOOL;
        if(amount.quantity>UINT64_MAX-target)return INVENTORY_CAPACITY;
        de={dst.slot,amount.resource,target+amount.quantity};
        if(!grip_fits(l,*b,de))return INVENTORY_CAPACITY;
        if(grip_dest.found==none&&!l->equipment_free_count&&!(sg&&!se.quantity))return INVENTORY_LIMIT;
        if(!target&&reserve_grip_ground(l,dst.container,dst.slot)&&
           !grip_reservation_room(l,sg&&!se.quantity&&reserve_grip_ground(l,src.container,src.slot)))return INVENTORY_LIMIT;
        ecs::EcsEntity edited_bag{};long double edited_mass{};GripEdit second{};
        if(sg&&src.container==dst.container)second=se;
        if(!sg){const auto *where=item_location(l,src.container);
            if(where&&where->container==dst.container){
                edited_bag=src.container;if(!stock_after_removal(l,*a,amount,&edited_mass))return INVENTORY_INVALID;
            }
        }
        if(!lift_accepts_grip_edit(l,dst.container,*b,de,second,edited_bag,edited_mass))return INVENTORY_CAPACITY;
    }else{
        if(b->slot_only||!stock_accessible(l,dst.container))return INVENTORY_CAPACITY;
        GripEdit source{};
        const auto *where=item_location(l,dst.container);if(sg&&where&&where->container==src.container)source=se;
        rc=incoming(l,dst.container,*b,*capacity(l,dst.container),old_dst,amount.resource,amount.quantity,bs,false,{},0,source);
        if(rc!=INVENTORY_OK)return rc;
    }
    if(!commit)return INVENTORY_OK;
    if(sg)write_grip(l,src.container,*a,se);else subtract(l,*a,as,amount.quantity);
    if(dg)write_grip(l,dst.container,*b,de);else add(l,dst.container,*b,bs,amount);
    inventory_changed(l,src.container,a);if(src.container!=dst.container)inventory_changed(l,dst.container,b);
    return INVENTORY_OK;
}
}
InventoryStatus inventory_transfer_endpoint(InventoryLedger *l,ecs::EcsEntity owner,InventoryEndpoint src,InventoryEndpoint dst,ResourceAmount amount){
    if(src.slot==none&&dst.slot==none)return inventory_transfer(l,owner,src.container,dst.container,amount);
    return transfer_grip_endpoint(l,owner,owner,src,dst,amount,true);
}
InventoryStatus inventory_loot_grip_exact(InventoryLedger *l,const World &w,ecs::EcsEntity looter,InventoryEndpoint source,
        uint64_t source_revision,InventoryEndpoint destination,uint64_t destination_revision,ResourceAmount amount,bool commit){
    if(!physical_loot_pair(l,w,looter,source,destination))return INVENTORY_INVALID;
    const auto from=world_owner(w,source.container);
    const auto rc=exact_revisions(l,from,source,source_revision,looter,destination,destination_revision);
    if(rc!=INVENTORY_OK)return rc;
    return transfer_grip_endpoint(l,from,looter,source,destination,amount,commit);
}
namespace {
InventoryStatus grid_mount(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity bag,InventoryEndpoint grip,
                           InventoryGridGesture gesture,Container **body,Container **stock,const StorageGrid **grid){
    auto rc=authorized(l,grip.container,owner,body);if(rc!=INVENTORY_OK)return rc;
    rc=authorized(l,bag,owner,stock);if(rc!=INVENTORY_OK)return rc;
    *grid=grid_layout(l,bag);
    const auto *where=item_location(l,bag);
    if(!*grid||!where||where->container!=grip.container||grip.slot==none||
       !inventory_carrier_valid(l,owner,grip.container,{{bag,none},where->slot})||
       !world_alive(*l->authority,grip.container))return INVENTORY_INVALID;
    if(!gesture.body_revision||!gesture.bag_revision||(*body)->revision!=gesture.body_revision||(*stock)->revision!=gesture.bag_revision)return INVENTORY_STALE;
    return l->change_clock<=UINT64_MAX-2?INVENTORY_OK:INVENTORY_LIMIT;
}
bool grid_final_totals(const InventoryLedger *l,const Container &c,Totals *out,uint32_t edited,uint64_t quantity,
                       uint32_t new_resource=none,uint64_t new_quantity=0,const StagedInstance *extra=nullptr,ecs::EcsEntity removed={},uint64_t new_identity=UINT64_MAX){
    Totals final{};bool inserted=!new_quantity;
    for(uint32_t at=c.head;at!=none;at=l->stacks[at].next){
        const auto &s=l->stacks[at];
        if(!inserted&&(new_resource<s.resource||(new_resource==s.resource&&new_identity<l->grid_stacks[at].identity))){if(!add_totals(l,final,new_resource,new_quantity))return false;inserted=true;}
        const uint64_t q=at==edited?quantity:s.quantity;
        if(q&&!add_totals(l,final,s.resource,q))return false;
    }
    if(!inserted&&!add_totals(l,final,new_resource,new_quantity))return false;
    if(!scan_instances(l,c,final,none,nullptr,nullptr,nullptr,0,extra,extra?1u:0u,{},0,{},0,removed))return false;
    *out=final;return true;
}
}
namespace {
bool grid_parent_after(const InventoryLedger *l,ecs::EcsEntity actor,const Container &body,ecs::EcsEntity bag,
                       long double bag_mass_after,ecs::EcsEntity removed,const StagedInstance *extra){
    Totals old{},updated{};
    if(!scan(l,actor,body,none,&old,nullptr)||!sum_grips(l,actor,body,updated))return false;
    const auto grips=updated.units;
    if(!scan_instances(l,body,updated,none,nullptr,nullptr,nullptr,0,extra,extra?1u:0u,bag,bag_mass_after,{},0,removed)||
       updated.units-grips!=updated.instance_slots||uint64_t(updated.instance_slots)+body.equipment_count>body.slot_count||!isfinite(double(updated.mass)))return false;
    return updated.mass<=old.mass||lift_accepts(l,actor,updated.mass);
}
ecs::EcsEntity *grid_item_link(InventoryLedger *l,Container &c,ecs::EcsEntity item){
    auto *link=&c.item_head;
    while(link->generation&&*link!=item){
        auto *p=item_location_mut(l,*link);if(!p)return nullptr;link=&p->next;
    }
    return *link==item?link:nullptr;
}
bool grid_mode_valid(InventoryGridMode mode){return mode==InventoryGridMode::commit||mode==InventoryGridMode::preview;}
struct GridInsert {Search merge{none,none};uint64_t merged{};Totals total{};};
InventoryStatus grid_incoming(const InventoryLedger *l,ecs::EcsEntity bag,const Container &stock,const StorageGrid &grid,
        ResourceAmount amount,StoragePlacement placement,uint64_t merge_stack,GridInsert *out,uint64_t relocate_identity=0,uint32_t same_row=none){
    if(!resource_valid(l,amount.resource)||unique_resource(l,amount.resource)||!amount.quantity)return INVENTORY_INVALID;
    const auto *shape=prefab_storage_footprint(*l->content->resources[amount.resource]);
    if(!shape||amount.quantity>shape->max_stack)return INVENTORY_CAPACITY;
    if(!grid_occupancy(l,bag,stock,grid))return INVENTORY_INVALID;
    GridInsert insert{};
    if(merge_stack){
        if(!grid_stack_find(l,stock,merge_stack,&insert.merge))return INVENTORY_STALE;
        if(insert.merge.found==same_row)return INVENTORY_INVALID;
        const auto &s=l->stacks[insert.merge.found];StoragePlacement original{};
        if(s.resource!=amount.resource||!grid_stack_valid(l,grid,insert.merge.found,&original)||original.x!=placement.x||original.y!=placement.y||original.rotated!=placement.rotated)return INVENTORY_INVALID;
        if(amount.quantity>shape->max_stack-s.quantity)return INVENTORY_CAPACITY;
        insert.merged=s.quantity+amount.quantity;
    }else{
        if(!storage_grid_fits({grid,l->grid_words,l->grid_word_count},*shape,placement))return INVENTORY_CAPACITY;
        if(!relocate_identity&&(!l->free_count||l->grid_identity==UINT64_MAX))return INVENTORY_LIMIT;
    }
    // Rearranging one compartment conserves its exact units and mass.
    if(same_row!=none){*out=insert;return INVENTORY_OK;}
    const auto *cap=capacity(l,bag);
    if(!cap||!grid_final_totals(l,stock,&insert.total,insert.merge.found,insert.merged,amount.resource,merge_stack?0:amount.quantity,nullptr,{},relocate_identity?relocate_identity:UINT64_MAX)||
       !within(*cap,insert.total))return INVENTORY_CAPACITY;
    *out=insert;return INVENTORY_OK;
}
void grid_insert(InventoryLedger *l,ecs::EcsEntity bag,Container &stock,const StorageGrid &grid,ResourceAmount amount,StoragePlacement placement,const GridInsert &insert,uint32_t relocated=none,bool mobility=true){
    if(insert.merge.found!=none)l->stacks[insert.merge.found].quantity=insert.merged;
    else{
        const uint64_t identity=relocated!=none?l->grid_stacks[relocated].identity:++l->grid_identity;
        uint32_t previous=none;
        for(uint32_t at=stock.head;at!=none;at=l->stacks[at].next){
            const auto &s=l->stacks[at];
            if(s.resource>amount.resource||(s.resource==amount.resource&&l->grid_stacks[at].identity>identity))break;
            previous=at;
        }
        auto &next=link(l,stock,previous);
        if(relocated!=none){l->stacks[relocated]={amount.quantity,bag,amount.resource,next};next=relocated;}
        else next=take_stack(l,bag,amount.resource,amount.quantity,next);
        l->grid_stacks[next]={identity,uint32_t(uint64_t(placement.y)*grid.width+placement.x),placement.rotated};
    }
    inventory_changed(l,bag,&stock,mobility);
}
bool empty_grip_support(const InventoryLedger *l,ecs::EcsEntity actor,const Container &body,InventoryEndpoint grip,ResourceAmount amount){
    uint64_t held{};
    return grip_state(l,actor,body,grip.slot,amount.resource,&held,nullptr)&&!held&&grip_fits(l,body,{grip.slot,amount.resource,amount.quantity});
}

InventoryStatus grid_pair_mount(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity source,ecs::EcsEntity destination,
        InventoryEndpoint grip,InventoryGridTransferGesture gesture,Container **body,Container **from,Container **to,
        const StorageGrid **source_grid,const StorageGrid **destination_grid){
    if(source==destination)return INVENTORY_INVALID;
    auto rc=grid_mount(l,owner,source,grip,{gesture.body_revision,gesture.source_revision},body,from,source_grid);
    if(rc!=INVENTORY_OK)return rc;
    rc=grid_mount(l,owner,destination,grip,{gesture.body_revision,gesture.destination_revision},body,to,destination_grid);
    if(rc!=INVENTORY_OK)return rc;
    return l->change_clock<=UINT64_MAX-4?INVENTORY_OK:INVENTORY_LIMIT;
}

}
bool inventory_grid_layout(const InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity bag,StorageGrid *out){
    const auto *grid=grid_layout(l,bag);
    if(!out||!grid||!owner.generation||!ecs::ecs_alive(l->world,owner)||!container(l,bag)||
       ledger_owner(l,bag)!=owner||!grid_layout_valid(l,bag))return false;
    *out=*grid;return true;
}
bool inventory_grid_read(const InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity bag,InventoryGridEntryView *rows,uint32_t row_capacity,uint32_t *count){
    const auto *c=container(l,bag);const auto *grid=grid_layout(l,bag);
    if(!count||!c||!grid||!owner.generation||!ecs::ecs_alive(l->world,owner)||ledger_owner(l,bag)!=owner||
       (row_capacity&&!rows)||!grid_occupancy(l,bag,*c,*grid))return false;
    uint32_t n=0;for(uint32_t at=c->head;at!=none;at=l->stacks[at].next){if(n==row_capacity)return false;++n;}
    if(c->item_count>row_capacity-n)return false;
    n=0;for(uint32_t at=c->head;at!=none;at=l->stacks[at].next){
        const auto &s=l->stacks[at];StoragePlacement placement{};
        if(!grid_stack_valid(l,*grid,at,&placement))return false;
        rows[n++]={l->grid_stacks[at].identity,{s.resource,s.quantity},placement};
    }
    for(auto at=c->item_head;at.generation;at=item_location(l,at)->next){
        StoragePlacement placement{};ItemInstanceView item{};
        if(!grid_unique_valid(l,bag,*grid,at,&placement)||!inventory_instance_view(l,at,&item))return false;
        rows[n++]={world_identity(*l->authority,at),{item.resource,1},placement,true,item.durability,item.maximum};
    }
    *count=n;return true;
}
InventoryStatus inventory_grid_stow(InventoryLedger *l,ecs::EcsEntity owner,InventoryEndpoint grip,ecs::EcsEntity bag,
                                    InventoryGridGesture gesture,ResourceAmount amount,StoragePlacement placement,uint64_t merge_stack,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!resource_valid(l,amount.resource)||unique_resource(l,amount.resource)||!amount.quantity)return INVENTORY_INVALID;
    Container *body{},*stock{};const StorageGrid *grid{};auto rc=grid_mount(l,owner,bag,grip,gesture,&body,&stock,&grid);if(rc!=INVENTORY_OK)return rc;
    uint64_t held{};if(!grip_state(l,grip.container,*body,grip.slot,amount.resource,&held,nullptr))return INVENTORY_TOOL;
    if(held<amount.quantity)return INVENTORY_INSUFFICIENT;
    GridInsert insert{};rc=grid_incoming(l,bag,*stock,*grid,amount,placement,merge_stack,&insert);if(rc!=INVENTORY_OK)return rc;
    const GripEdit source{grip.slot,amount.resource,held-amount.quantity};
    if(!lift_accepts_bag_edit(l,bag,insert.total,{},0,source))return INVENTORY_CAPACITY;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    write_grip(l,grip.container,*body,source);grid_insert(l,bag,*stock,*grid,amount,placement,insert);return INVENTORY_OK;

}
InventoryStatus inventory_grid_take(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity bag,uint64_t stack,
                                    InventoryEndpoint grip,InventoryGridGesture gesture,uint64_t quantity,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!stack||!quantity)return INVENTORY_INVALID;
    Container *body{},*stock{};const StorageGrid *grid{};auto rc=grid_mount(l,owner,bag,grip,gesture,&body,&stock,&grid);if(rc!=INVENTORY_OK)return rc;
    if(!grid_occupancy(l,bag,*stock,*grid))return INVENTORY_INVALID;
    Search row{none,none};if(!grid_stack_find(l,*stock,stack,&row))return INVENTORY_STALE;
    const auto &s=l->stacks[row.found];if(quantity>s.quantity)return INVENTORY_INSUFFICIENT;
    uint64_t held{};Search existing{};if(!grip_state(l,grip.container,*body,grip.slot,s.resource,&held,&existing)||
       !grip_incoming_functional(l,grip.container,grip.slot))return INVENTORY_TOOL;
    if(quantity>UINT64_MAX-held)return INVENTORY_CAPACITY;
    const GripEdit edit{grip.slot,s.resource,held+quantity};Totals remaining{};
    if(!grip_fits(l,*body,edit)||!grid_final_totals(l,*stock,&remaining,row.found,s.quantity-quantity)||
       !lift_accepts_grip_edit(l,grip.container,*body,edit,{},bag,remaining.mass))return INVENTORY_CAPACITY;
    if(existing.found==none&&(!l->equipment_free_count||
       (reserve_grip_ground(l,grip.container,grip.slot)&&!grip_reservation_room(l))))return INVENTORY_LIMIT;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    subtract(l,*stock,row,quantity);write_grip(l,grip.container,*body,edit);inventory_changed(l,bag,stock);return INVENTORY_OK;
}
InventoryStatus inventory_grid_reposition(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity bag,uint64_t stack,
                                          uint64_t bag_revision,StoragePlacement placement,InventoryGridMode mode){
    if(!grid_mode_valid(mode))return INVENTORY_INVALID;
    Container *stock{};auto rc=authorized(l,bag,owner,&stock);if(rc!=INVENTORY_OK)return rc;
    const auto *grid=grid_layout(l,bag);const auto *where=item_location(l,bag);
    if(!grid||!where||!where->container.generation||!inventory_carrier_valid(l,owner,where->container,{{bag,none},where->slot})||
       !world_alive(*l->authority,where->container))return INVENTORY_INVALID;
    if(!bag_revision||stock->revision!=bag_revision)return INVENTORY_STALE;
    if(l->change_clock>UINT64_MAX-2)return INVENTORY_LIMIT;
    if(!grid_occupancy(l,bag,*stock,*grid))return INVENTORY_INVALID;
    Search row{none,none};if(!grid_stack_find(l,*stock,stack,&row))return INVENTORY_STALE;
    StoragePlacement old{};if(!grid_stack_valid(l,*grid,row.found,&old))return INVENTORY_INVALID;
    if(old.x==placement.x&&old.y==placement.y&&old.rotated==placement.rotated)return INVENTORY_OK;
    const auto &s=l->stacks[row.found];
    if(!grid_occupancy(l,bag,*stock,*grid,row.found)||
       !storage_grid_fits({*grid,l->grid_words,l->grid_word_count},*prefab_storage_footprint(*l->content->resources[s.resource]),placement))return INVENTORY_CAPACITY;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    auto &meta=l->grid_stacks[row.found];meta.cell=uint32_t(uint64_t(placement.y)*grid->width+placement.x);meta.rotated=placement.rotated;
    inventory_changed(l,bag,stock,false);return INVENTORY_OK;
}
InventoryStatus inventory_grid_transfer(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity source,ecs::EcsEntity destination,
        InventoryEndpoint grip,InventoryGridTransferGesture gesture,uint64_t stack,uint64_t quantity,StoragePlacement placement,uint64_t merge_stack,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!stack||!quantity)return INVENTORY_INVALID;
    Container *body{},*from{},*to{};const StorageGrid *source_grid{},*destination_grid{};
    const bool same=source==destination;
    auto rc=same?grid_mount(l,owner,source,grip,{gesture.body_revision,gesture.source_revision},&body,&from,&source_grid):
        grid_pair_mount(l,owner,source,destination,grip,gesture,&body,&from,&to,&source_grid,&destination_grid);
    if(rc!=INVENTORY_OK)return rc;
    if(same){
        if(gesture.destination_revision!=gesture.source_revision)return INVENTORY_STALE;
        to=from;destination_grid=source_grid;
    }
    if(!grid_occupancy(l,source,*from,*source_grid))return INVENTORY_INVALID;
    Search row{none,none};if(!grid_stack_find(l,*from,stack,&row))return INVENTORY_STALE;
    const auto &s=l->stacks[row.found];if(quantity>s.quantity)return INVENTORY_INSUFFICIENT;
    const ResourceAmount amount{s.resource,quantity};
    if(!empty_grip_support(l,grip.container,*body,grip,amount))return INVENTORY_TOOL;
    const bool relocate=!merge_stack&&quantity==s.quantity;
    if(same&&relocate)return inventory_grid_reposition(l,owner,source,stack,gesture.source_revision,placement,mode);
    GridInsert insert{};rc=grid_incoming(l,destination,*to,*destination_grid,amount,placement,merge_stack,&insert,relocate?stack:0,same?row.found:none);
    if(rc!=INVENTORY_OK)return rc;
    if(!same){
        Totals remaining{};
        if(!grid_final_totals(l,*from,&remaining,row.found,s.quantity-quantity)||
           !lift_accepts_bag_edit(l,destination,insert.total,source,remaining.mass))return INVENTORY_CAPACITY;
    }
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    if(relocate)link(l,*from,row.previous)=s.next;
    else subtract(l,*from,row,quantity);
    if(!same)inventory_changed(l,source,from,false);
    grid_insert(l,destination,*to,*destination_grid,amount,placement,insert,relocate?row.found:none,!same);
    return INVENTORY_OK;
}
InventoryStatus inventory_grid_drop_stack(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity bag,uint64_t stack,InventoryEndpoint grip,
        InventoryGridGesture gesture,uint64_t quantity,float x,float z,ecs::EcsEntity *out,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!stack||!quantity||(mode==InventoryGridMode::commit&&!out))return INVENTORY_INVALID;
    Container *body{},*stock{};const StorageGrid *grid{};auto rc=grid_mount(l,owner,bag,grip,gesture,&body,&stock,&grid);if(rc!=INVENTORY_OK)return rc;
    if(!grid_occupancy(l,bag,*stock,*grid))return INVENTORY_INVALID;
    Search row{none,none};if(!grid_stack_find(l,*stock,stack,&row))return INVENTORY_STALE;
    const auto &s=l->stacks[row.found];if(quantity>s.quantity)return INVENTORY_INSUFFICIENT;
    const ResourceAmount amount{s.resource,quantity};
    if(!empty_grip_support(l,grip.container,*body,grip,amount))return INVENTORY_TOOL;
    if(!passive_commodity(l,s.resource))return INVENTORY_INVALID;
    if(l->ground_stack==none||l->change_clock>UINT64_MAX-3)return INVENTORY_LIMIT;
    ecs::EcsEntity item{};rc=spawn_ground_stack(l,amount,x,z,&item,0,0,mode==InventoryGridMode::commit);
    if(rc!=INVENTORY_OK||mode==InventoryGridMode::preview)return rc;
    subtract(l,*stock,row,quantity);inventory_changed(l,bag,stock);*out=item;return INVENTORY_OK;
}
InventoryStatus inventory_grid_pickup_stack(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity ground,uint64_t ground_revision,ecs::EcsEntity bag,
        InventoryEndpoint grip,InventoryGridGesture gesture,uint64_t quantity,StoragePlacement placement,uint64_t merge_stack,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!ground_revision||!quantity)return INVENTORY_INVALID;
    Container *body{},*stock{};const StorageGrid *grid{};auto rc=grid_mount(l,owner,bag,grip,gesture,&body,&stock,&grid);if(rc!=INVENTORY_OK)return rc;
    GroundStackView view{};if(!ground_stack_view(l,ground,&view)||view.revision!=ground_revision)return INVENTORY_STALE;
    if(quantity>view.amount.quantity)return INVENTORY_INSUFFICIENT;
    const ResourceAmount amount{view.amount.resource,quantity};
    if(!empty_grip_support(l,grip.container,*body,grip,amount))return INVENTORY_TOOL;
    float y{};if(!map_sample_walkable(l->authority->map,view.x,view.z,&y)||y!=view.y)return INVENTORY_INVALID;
    if(l->change_clock>UINT64_MAX-3)return INVENTORY_LIMIT;
    GridInsert insert{};rc=grid_incoming(l,bag,*stock,*grid,amount,placement,merge_stack,&insert);if(rc!=INVENTORY_OK)return rc;
    if(!lift_accepts_bag_edit(l,bag,insert.total))return INVENTORY_CAPACITY;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    if(quantity==view.amount.quantity){
        const auto retired=ecs::ecs_despawn(l->world,ground);if(retired!=ecs::ECS_OK)return status(retired);
        --l->ground_stack_count;
    }else{
        auto *s=static_cast<GroundStack *>(ecs::ecs_get(l->world,ground,l->ground_stack));
        auto *where=static_cast<GroundLocation *>(ecs::ecs_get(l->world,ground,l->ground));
        if(!s||!where)return INVENTORY_INVALID;
        s->quantity-=quantity;where->revision=++l->change_clock;
    }
    grid_insert(l,bag,*stock,*grid,amount,placement,insert);return INVENTORY_OK;
}
namespace {
// Unique items can be handled directly only through a real empty grip which
// explicitly accepts their resource and actual native mass.
bool empty_unique_grip(const InventoryLedger *l,const Container &body,InventoryEndpoint grip,ecs::EcsEntity item,uint32_t resource){
    if(!body.slot_only||grip.slot>=body.slot_count||!body.slots[grip.slot].grip||
       !slot_available(l,body,grip.container,grip.slot,resource))return false;
    uint32_t occupied{};double mass{};
    return inventory_slot_resource(l,grip.container,grip.slot,&occupied)&&occupied==none&&
        instance_mass(l,item,resource,&mass)&&unique_grip_mass_fits(body,grip.slot,mass);
}
InventoryStatus unique_grid_incoming(InventoryLedger *l,ecs::EcsEntity bag,const Container &stock,const StorageGrid &grid,
        ecs::EcsEntity item,uint32_t resource,StoragePlacement placement,Totals *final,bool placed=false){
    if(item==bag||container(l,item)||capacity(l,item)||bool(grid_item_placement(l,item))!=placed)return INVENTORY_TOOL;
    double mass{};
    if(!instance_mass(l,item,resource,&mass)||!world_identity(*l->authority,item)||!grid_occupancy(l,bag,stock,grid))return INVENTORY_INVALID;
    const auto *shape=prefab_storage_footprint(*l->content->resources[resource]);
    if(!shape||shape->max_stack!=1||!storage_grid_fits({grid,l->grid_words,l->grid_word_count},*shape,placement))return INVENTORY_CAPACITY;
    const StagedInstance extra{item,resource,none};const auto *cap=capacity(l,bag);
    if(!cap||!grid_final_totals(l,stock,final,none,0,none,0,&extra)||!within(*cap,*final))return INVENTORY_CAPACITY;
    return INVENTORY_OK;
}
}
InventoryStatus inventory_grid_transfer_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity source,ecs::EcsEntity destination,
        InventoryEndpoint grip,InventoryGridTransferGesture gesture,ecs::EcsEntity item,StoragePlacement placement,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!item.generation)return INVENTORY_INVALID;
    Container *body{},*from{},*to{};const StorageGrid *source_grid{},*destination_grid{};
    auto rc=grid_pair_mount(l,owner,source,destination,grip,gesture,&body,&from,&to,&source_grid,&destination_grid);if(rc!=INVENTORY_OK)return rc;
    const auto *where=item_location(l,item);
    if(!where||where->container!=source||!grid_item_placement(l,item))return INVENTORY_STALE;
    if(!grid_occupancy(l,source,*from,*source_grid)||!grid_unique_valid(l,source,*source_grid,item,nullptr))return INVENTORY_INVALID;
    const auto value=*where;
    if(!empty_unique_grip(l,*body,grip,item,value.resource))return INVENTORY_TOOL;
    Totals final{},remaining{};rc=unique_grid_incoming(l,destination,*to,*destination_grid,item,value.resource,placement,&final,true);
    if(rc!=INVENTORY_OK)return rc;
    if(!grid_final_totals(l,*from,&remaining,none,0,none,0,nullptr,item)||
       !lift_accepts_bag_edit(l,destination,final,source,remaining.mass))return INVENTORY_CAPACITY;
    auto *source_link=grid_item_link(l,*from,item),*destination_link=instance_insertion_link(l,*to,item,value.resource);
    auto *location=item_location_mut(l,item);
    auto *native=static_cast<GridItemPlacement *>(ecs::ecs_get(l->world,item,l->grid_item));
    if(!source_link||!destination_link||!location||!native||!from->item_count||to->item_count==UINT32_MAX)return INVENTORY_INVALID;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    *source_link=value.next;--from->item_count;
    insert_instance(*to,*destination_link,*location,item,destination,value.resource);
    *native={uint32_t(uint64_t(placement.y)*destination_grid->width+placement.x),placement.rotated};
    inventory_changed(l,source,from,false);inventory_changed(l,destination,to);
    return INVENTORY_OK;
}
InventoryStatus inventory_grid_drop_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity bag,ecs::EcsEntity item,
        InventoryEndpoint grip,InventoryGridGesture gesture,float x,float z,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!item.generation)return INVENTORY_INVALID;
    Container *body{},*stock{};const StorageGrid *grid{};auto rc=grid_mount(l,owner,bag,grip,gesture,&body,&stock,&grid);if(rc!=INVENTORY_OK)return rc;
    const auto *where=item_location(l,item);
    if(!where||where->container!=bag||!grid_item_placement(l,item))return INVENTORY_STALE;
    if(!grid_occupancy(l,bag,*stock,*grid)||!grid_unique_valid(l,bag,*grid,item,nullptr))return INVENTORY_INVALID;
    const auto value=*where;auto &w=*l->authority;
    if(!empty_unique_grip(l,*body,grip,item,value.resource))return INVENTORY_TOOL;
    if(l->change_clock>UINT64_MAX-3)return INVENTORY_LIMIT;
    scene::Transform tr{};scene::Matrix4 matrix{};
    if(!prepare_unique_ground(l,item,x,z,&tr,&matrix))return INVENTORY_INVALID;
    Totals final{};
    if(!grid_final_totals(l,*stock,&final,none,0,none,0,nullptr,item)||!lift_accepts_bag_edit(l,bag,final))return INVENTORY_CAPACITY;
    auto *from=grid_item_link(l,*stock,item);auto *location=item_location_mut(l,item);
    if(!from||!location||!stock->item_count||!world_identity(w,item))return INVENTORY_INVALID;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    const GroundLocation ground{l->change_clock+1};
    const auto exchanged=ecs::ecs_exchange(l->world,item,{&l->grid_item,1},l->ground,&ground);
    if(exchanged!=ecs::ECS_OK)return status(exchanged);
    publish_unique_ground(l,item,tr,matrix,*location,*from,*stock,value,ground);
    inventory_changed(l,bag,stock);return INVENTORY_OK;
}
InventoryStatus inventory_grid_pickup_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity item,uint64_t ground_revision,
        ecs::EcsEntity bag,InventoryEndpoint grip,InventoryGridGesture gesture,StoragePlacement placement,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!item.generation||!ground_revision)return INVENTORY_INVALID;
    Container *body{},*stock{};const StorageGrid *grid{};auto rc=grid_mount(l,owner,bag,grip,gesture,&body,&stock,&grid);if(rc!=INVENTORY_OK)return rc;
    GroundItemView view{};if(!inventory_ground_view(l,item,&view)||view.revision!=ground_revision)return INVENTORY_STALE;
    const auto resource=view.item.resource;auto &w=*l->authority;
    if(!empty_unique_grip(l,*body,grip,item,resource))return INVENTORY_TOOL;
    float y{};if(!map_sample_walkable(w.map,view.x,view.z,&y)||y!=view.y)return INVENTORY_INVALID;
    Totals final{};rc=unique_grid_incoming(l,bag,*stock,*grid,item,resource,placement,&final);if(rc!=INVENTORY_OK)return rc;
    if(!lift_accepts_bag_edit(l,bag,final))return INVENTORY_CAPACITY;
    auto *to=instance_insertion_link(l,*stock,item,resource);auto *location=item_location_mut(l,item);
    if(!to||!location||stock->item_count==UINT32_MAX)return INVENTORY_INVALID;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    const GridItemPlacement native{uint32_t(uint64_t(placement.y)*grid->width+placement.x),placement.rotated};
    const ecs::EcsComponent scene_ids[]{w.scene.local,w.scene.global,w.scene.parent,l->ground};
    const auto exchanged=ecs::ecs_exchange(l->world,item,{scene_ids,4},l->grid_item,&native);
    if(exchanged!=ecs::ECS_OK)return status(exchanged);
    insert_instance(*stock,*to,*location,item,bag,resource);inventory_changed(l,bag,stock);return INVENTORY_OK;
}
InventoryStatus inventory_grid_stow_instance(InventoryLedger *l,ecs::EcsEntity owner,InventoryEndpoint source,ecs::EcsEntity bag,
        InventoryGridGesture gesture,ecs::EcsEntity item,StoragePlacement placement,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!item.generation)return INVENTORY_INVALID;
    Container *body{},*stock{};const StorageGrid *grid{};auto rc=grid_mount(l,owner,bag,source,gesture,&body,&stock,&grid);if(rc!=INVENTORY_OK)return rc;
    const auto *where=item_location(l,item);ecs::EcsEntity exact{};
    if(!where||where->container!=source.container||where->slot!=source.slot||!instance_slot(l,*body,source.slot,&exact)||exact!=item)return INVENTORY_STALE;
    if(ground_location(l,item))return INVENTORY_TOOL;
    const auto value=*where;Totals final{};
    rc=unique_grid_incoming(l,bag,*stock,*grid,item,value.resource,placement,&final);if(rc!=INVENTORY_OK)return rc;
    if(!grid_parent_after(l,source.container,*body,bag,final.mass,item,nullptr))return INVENTORY_CAPACITY;
    auto *from=grid_item_link(l,*body,item),*to=instance_insertion_link(l,*stock,item,value.resource);auto *location=item_location_mut(l,item);
    if(!from||!to||!location||!body->item_count||stock->item_count==UINT32_MAX)return INVENTORY_INVALID;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    const GridItemPlacement native{uint32_t(uint64_t(placement.y)*grid->width+placement.x),placement.rotated};
    // Sparse placement insertion can fail while a structural query is held.
    // All item list/location writes follow successful structural publication.
    const auto added=ecs::ecs_add(l->world,item,l->grid_item,&native);if(added!=ecs::ECS_OK)return status(added);
    *from=value.next;--body->item_count;insert_instance(*stock,*to,*location,item,bag,value.resource);
    inventory_changed(l,bag,stock);return INVENTORY_OK;
}
InventoryStatus inventory_grid_take_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity bag,ecs::EcsEntity item,
        InventoryEndpoint destination,InventoryGridGesture gesture,InventoryGridMode mode){
    if(!l||!grid_mode_valid(mode)||!item.generation)return INVENTORY_INVALID;
    Container *body{},*stock{};const StorageGrid *grid{};auto rc=grid_mount(l,owner,bag,destination,gesture,&body,&stock,&grid);if(rc!=INVENTORY_OK)return rc;
    const auto *where=item_location(l,item);
    if(!where||where->container!=bag||!grid_item_placement(l,item))return INVENTORY_STALE;
    if(!grid_occupancy(l,bag,*stock,*grid)||!grid_unique_valid(l,bag,*grid,item,nullptr))return INVENTORY_INVALID;
    const auto value=*where;uint32_t occupied{};
    if(!slot_available(l,*body,destination.container,destination.slot,value.resource)||
       !inventory_slot_resource(l,destination.container,destination.slot,&occupied)||occupied!=none)return INVENTORY_TOOL;
    Totals final{};const StagedInstance extra{item,value.resource,destination.slot};
    if(!grid_final_totals(l,*stock,&final,none,0,none,0,nullptr,item)||
       !grid_parent_after(l,destination.container,*body,bag,final.mass,{},&extra))return INVENTORY_CAPACITY;
    auto *from=grid_item_link(l,*stock,item),*to=instance_insertion_link(l,*body,item,value.resource);auto *location=item_location_mut(l,item);
    if(!from||!to||!location||!stock->item_count||body->item_count==UINT32_MAX)return INVENTORY_INVALID;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    rc=prepare_detachable_item(l,destination.container,destination.slot,item,{&l->grid_item,1});if(rc!=INVENTORY_OK)return rc;
    const auto retired=ecs::ecs_remove(l->world,item,l->grid_item);if(retired!=ecs::ECS_OK)return status(retired);
    *from=value.next;--stock->item_count;insert_instance(*body,*to,*location,item,destination.container,value.resource);location->slot=destination.slot;
    inventory_changed(l,bag,stock);return INVENTORY_OK;
}
InventoryStatus inventory_grid_reposition_instance(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity bag,ecs::EcsEntity item,
        uint64_t bag_revision,StoragePlacement placement,InventoryGridMode mode){
    if(!grid_mode_valid(mode))return INVENTORY_INVALID;
    Container *stock{};auto rc=authorized(l,bag,owner,&stock);if(rc!=INVENTORY_OK)return rc;
    const auto *grid=grid_layout(l,bag);const auto *mount=item_location(l,bag);
    if(!grid||!mount||!mount->container.generation||!inventory_carrier_valid(l,owner,mount->container,{{bag,none},mount->slot})||
       !world_alive(*l->authority,mount->container))return INVENTORY_INVALID;
    if(!bag_revision||stock->revision!=bag_revision)return INVENTORY_STALE;
    if(l->change_clock>UINT64_MAX-2)return INVENTORY_LIMIT;
    const auto *where=item_location(l,item);if(!where||where->container!=bag||!grid_item_placement(l,item))return INVENTORY_STALE;
    StoragePlacement old{};
    if(!grid_occupancy(l,bag,*stock,*grid)||!grid_unique_valid(l,bag,*grid,item,&old))return INVENTORY_INVALID;
    if(old.x==placement.x&&old.y==placement.y&&old.rotated==placement.rotated)return INVENTORY_OK;
    if(!grid_occupancy(l,bag,*stock,*grid,none,item)||
       !storage_grid_fits({*grid,l->grid_words,l->grid_word_count},*prefab_storage_footprint(*l->content->resources[where->resource]),placement))return INVENTORY_CAPACITY;
    if(mode==InventoryGridMode::preview)return INVENTORY_OK;
    auto *native=static_cast<GridItemPlacement *>(ecs::ecs_get(l->world,item,l->grid_item));if(!native)return INVENTORY_STALE;
    *native={uint32_t(uint64_t(placement.y)*grid->width+placement.x),placement.rotated};inventory_changed(l,bag,stock,false);return INVENTORY_OK;
}
InventoryStatus inventory_extract_ground_contact(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity actor,
        ecs::EcsEntity source,ecs::EcsEntity exact_tool,InventoryEndpoint ep,uint64_t quantity,uint64_t expected_remaining,uint64_t actor_revision,
        float reach,GroundContactVisible visible,void *context,GroundStackView *out){
    if(!l||!out||!quantity||!visible||!isfinite(reach)||reach<=0||ep.container!=actor||ep.slot==none)return INVENTORY_INVALID;
    Container *body{};auto rc=ground_endpoint(l,owner,actor,ep,actor_revision,&body);if(rc!=INVENTORY_OK)return rc;
    auto *deposit=static_cast<Deposit *>(ecs::ecs_get(l->world,source,l->deposit));
    if(!deposit||!passive_commodity(l,deposit->resource))return INVENTORY_INVALID;
    if(deposit->remaining!=expected_remaining)return INVENTORY_STALE;
    if(quantity>deposit->remaining)return INVENTORY_INSUFFICIENT;
    const auto *policy=usable_work_policy(l,actor,exact_tool,deposit->required_tool);
    if(!policy||policy->output_slot!=ep.slot||!policy->slot_count||!inventory_work_contact_valid(*policy))return INVENTORY_TOOL;
    const uint32_t resource=deposit->resource;uint64_t held{};Search grip{};
    if(!grip_state(l,actor,*body,ep.slot,resource,&held,&grip)||held)return INVENTORY_TOOL;
    const GripEdit loaded{ep.slot,resource,quantity};
    if(!grip_fits(l,*body,loaded)||!lift_accepts_grip_edit(l,actor,*body,loaded))return INVENTORY_CAPACITY;
    if(grip.found==none&&!l->equipment_free_count)return INVENTORY_LIMIT;
    auto &w=*l->authority;
    const auto *from=static_cast<const scene::Transform *>(ecs::ecs_get_const(l->world,actor,w.scene.local));
    const auto *target=static_cast<const scene::Transform *>(ecs::ecs_get_const(l->world,source,w.scene.local));
    if(!from||!target)return INVENTORY_INVALID;
    const double dx=double(target->translation.x)-from->translation.x,dz=double(target->translation.z)-from->translation.z;
    const double distance=hypot(dx,dz);
    if(!isfinite(distance)||distance<=0||distance<policy->release_forward_metres)return INVENTORY_INVALID;
    const double forward_x=dx/distance,forward_z=dz/distance;
    // Local +X is lateral right when +Z faces the actual source.
    const float x=float(from->translation.x+forward_x*policy->release_forward_metres+forward_z*policy->release_lateral_metres);
    const float z=float(from->translation.z+forward_z*policy->release_forward_metres-forward_x*policy->release_lateral_metres);
    float y{};if(!map_sample_walkable(w.map,x,z,&y))return INVENTORY_INVALID;
    const double px=double(x)-from->translation.x,py=double(y)-from->translation.y,pz=double(z)-from->translation.z;
    if(!isfinite(px*px+py*py+pz*pz)||px*px+py*py+pz*pz>double(reach)*reach||!visible(context,owner,x,z))return INVENTORY_INVALID;
    // Ground prefab spawn may allocate structurally; deposit uses independent
    // sparse storage unchanged by the passive prefab. No stock or grip write.
    const float yaw=float(atan2(dx,dz)+policy->release_yaw);
    ecs::EcsEntity item{};rc=spawn_ground_stack(l,{resource,quantity},x,z,&item,yaw);if(rc!=INVENTORY_OK)return rc;
    deposit->remaining-=quantity;
    // Construct the exact known committed observation without a fallible post-write query.
    *out={item,{resource,quantity},x,y,z,double(static_cast<long double>(quantity)*prefab_unit_mass(*l->content->resources[resource])),l->change_clock};
    return INVENTORY_OK;
}
InventoryStatus inventory_extract_to_endpoint(InventoryLedger *l,ecs::EcsEntity owner,ecs::EcsEntity worker,ecs::EcsEntity source,InventoryEndpoint ep,uint64_t quantity){
    if(!l||!quantity||source==ep.container||!l->authority||!world_motion(*l->authority,worker)||
       !world_alive(*l->authority,worker))return INVENTORY_INVALID;
    if(world_owner(*l->authority,worker)!=owner)return INVENTORY_OWNER;
    InventoryCarrier binding{ep,none};if(ep.container!=worker){const auto *where=item_location(l,ep.container);if(!where)return INVENTORY_INVALID;binding.mount_slot=where->slot;}
    if(!inventory_carrier_valid(l,owner,worker,binding))return INVENTORY_OWNER;
    if(!ecs::ecs_alive(l->world,source))return INVENTORY_STALE;
    auto *deposit=static_cast<Deposit *>(ecs::ecs_get(l->world,source,l->deposit));
    if(!deposit||!resource_valid(l,deposit->resource))return INVENTORY_INVALID;
    if(quantity>deposit->remaining)return INVENTORY_INSUFFICIENT;
    if(!inventory_tool_usable(l,worker,deposit->required_tool,true))return INVENTORY_TOOL;
    InventoryStatus rc=INVENTORY_OK;
    if(ep.slot==none)rc=supply(l,owner,ep.container,{deposit->resource,quantity});
    else{
        Container *c{};rc=authorized(l,ep.container,owner,&c);if(rc!=INVENTORY_OK)return rc;
        uint64_t held{};Search existing{};
        if(!grip_state(l,ep.container,*c,ep.slot,deposit->resource,&held,&existing)||
           !grip_incoming_functional(l,ep.container,ep.slot))return INVENTORY_TOOL;
        if(quantity>UINT64_MAX-held)return INVENTORY_CAPACITY;
        const GripEdit edit{ep.slot,deposit->resource,held+quantity};
        if(!grip_fits(l,*c,edit)||!lift_accepts_grip_edit(l,ep.container,*c,edit))return INVENTORY_CAPACITY;
        if(existing.found==none&&(!l->equipment_free_count||
           (reserve_grip_ground(l,ep.container,ep.slot)&&!grip_reservation_room(l))))return INVENTORY_LIMIT;
        write_grip(l,ep.container,*c,edit);inventory_changed(l,ep.container,c);
    }
    if(rc==INVENTORY_OK)deposit->remaining-=quantity;
    return rc;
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
        if (!inventory_tool_usable(l,actor,deposit->required_tool,true))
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
        !valid_terms(l, outputs, no,l&&l->content->physical_inventory_profile))
        return INVENTORY_INVALID;
    Container *c{};
    auto result = authorized(l, entity, owner, &c);
    if (result != INVENTORY_OK)
        return result;
    if(c->slot_only||!stock_accessible(l,entity))return INVENTORY_CAPACITY;
    if (!scan(l, entity, *c, none, nullptr, nullptr))
        return INVENTORY_INVALID;
    uint32_t unique=0,bags=0;
    for(uint32_t k=0;k<no;++k)if(unique_resource(l,outputs[k].resource)){
        const auto &def=*l->content->resources[outputs[k].resource];
        if(!prefab_passive_instance(def)||!l->authority||l->location==none||!l->sealed)return INVENTORY_INVALID;
        if(l->instance_count>l->max_instances||outputs[k].quantity>l->max_instances-l->instance_count-uint64_t(unique))return INVENTORY_LIMIT;
        unique+=uint32_t(outputs[k].quantity);
        if(prefab_inventory_capacity(def))bags+=uint32_t(outputs[k].quantity);
    }
    if(unique){
        if(l->recipe_capacity&&unique>l->recipe_capacity)return INVENTORY_LIMIT;
        BuildingView building{};
        if(item_location(l,entity)||!world_alive(*l->authority,entity)||!world_building_view(*l->authority,entity,&building)||!building.finished||building.owner!=owner)return INVENTORY_INVALID;
        if(l->change_clock>UINT64_MAX-(uint64_t(bags)*2+1))return INVENTORY_LIMIT;
    }
    uint32_t i = 0, j = 0, n = 0, terms=0, at = c->head, removed = 0, added = 0;bool changed=false;
    Totals final{};
    // Merge sorted input/output lists with one walk of actual stock. Final
    // mass and quantities are summed without subtracting rounded float totals.
    while (i < ni || j < no) {
        const uint32_t resource = i == ni                                    ? outputs[j].resource
                                  : j == no                                  ? inputs[i].resource
                                  : inputs[i].resource < outputs[j].resource ? inputs[i].resource
                                                                             : outputs[j].resource;
        if (terms++ == l->max_terms)
            return INVENTORY_LIMIT;
        const uint64_t consume = i < ni && inputs[i].resource == resource ? inputs[i++].quantity : 0;
        const uint64_t produce = j < no && outputs[j].resource == resource ? outputs[j++].quantity : 0;
        if(unique_resource(l,resource))continue; // actual private instance staging below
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
    const Totals commodity=final;const auto *cap=capacity(l,entity);
    if(!cap||!scan_instances(l,*c,final)||!within(*cap,final)||!lift_accepts_bag_edit(l,entity,final)||unique>cap->units-final.units)
        return INVENTORY_CAPACITY;
    if (added > l->free_count + removed)
        return INVENTORY_LIMIT;
    StagedInstance *staged{};ecs::EcsEntity *ids{};uint32_t spawned=0;
    auto rollback=[&](InventoryStatus failure){while(spawned)ecs::ecs_despawn(l->world,ids[--spawned]);return failure;};
    if(unique){
        if(unique>l->authority->max_entities-ecs::ecs_entity_count(l->world)||!instance_scratch(*l,unique,&staged,&ids)||
           !world_identity_prepare(*l->authority,unique))return INVENTORY_LIMIT;
        for(uint32_t k=0;k<no;++k){
            const auto resource=outputs[k].resource;if(!unique_resource(l,resource))continue;
            const bool bag=prefab_inventory_capacity(*l->content->resources[resource])!=nullptr;
            for(uint64_t j=0;j<outputs[k].quantity;++j){
                const auto rc=stage_instance(l,resource,bag,ids+spawned);if(rc!=INVENTORY_OK)return rollback(rc);
                staged[spawned]={ids[spawned],resource,none};++spawned;
                long double contained{};if(bag&&!bag_mass(l,ids[spawned-1],&contained))return rollback(INVENTORY_INVALID);
            }
        }
        c=static_cast<Container *>(ecs::ecs_get(l->world,entity,l->stock));cap=capacity(l,entity);
        if(!c||!cap||spawned!=unique||!scan(l,entity,*c,none,nullptr,nullptr))return rollback(INVENTORY_INVALID);
        algorithm::heap_sort(staged,spawned,[](const auto &a,const auto &b){return item_less(a.resource,a.entity,b.resource,b.entity);});
        for(uint32_t k=0;k<spawned;++k)if(!item_location_mut(l,staged[k].entity))return rollback(INVENTORY_INVALID);
        final=commodity;
        if(!scan_instances(l,*c,final,none,nullptr,nullptr,nullptr,0,staged,spawned)||!within(*cap,final))return rollback(INVENTORY_CAPACITY);
        if(!world_identity_can_publish(*l->authority,ids,spawned)||!world_identity_publish(*l->authority,ids,spawned))return rollback(INVENTORY_INVALID);
    }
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
    if(spawned){
        insert_staged_instances(l,entity,*c,staged,spawned);
        if(bags){l->physical_enabled=true;for(uint32_t k=0;k<spawned;++k)if(container(l,staged[k].entity))inventory_changed(l,staged[k].entity);}
    }
    if(changed||spawned)inventory_changed(l,entity,c);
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
bool physical_saved_item_valid(const InventoryLedger *l,ecs::EcsEntity item,uint32_t resource,bool bag_required=false){
    double mass{};if(!instance_mass(l,item,resource,&mass)||ecs::ecs_has(l->world,item,l->owner)||
       ecs::ecs_has(l->world,item,l->deposit))return false;
    const auto &def=*l->content->resources[resource];const auto *authored=prefab_inventory_capacity(def),*native=capacity(l,item);
    if(!prefab_passive_instance(def)||world_motion(*l->authority,item)||
       ecs::ecs_has(l->world,item,l->authority->footprint)||ecs::ecs_has(l->world,item,l->authority->health)||
       ecs::ecs_has(l->world,item,l->authority->vision)||ecs::ecs_has(l->world,item,l->authority->attack)||
       world_physical_inventory(*l->authority,item)||world_body_lift(*l->authority,item)||
       mass!=prefab_unit_mass(def)||bool(authored)!=bool(native)||
       (bag_required&&!authored))return false;
    if(authored&&(!inventory_capacity_valid(*native)||native->units!=authored->units||native->mass_kg!=authored->mass_kg))return false;
    const auto *condition=static_cast<const Durability *>(ecs::ecs_get_const(l->world,item,l->authority->durability));
    const auto *auth_condition=prefab_durability(def);
    return bool(condition)==bool(auth_condition)&&(!condition||condition->maximum==auth_condition->maximum);
}
bool saved_scene_pose(const InventoryLedger *l,ecs::EcsEntity item,scene::Matrix4 *out){
    const auto &w=*l->authority;
    const auto *tr=static_cast<const scene::Transform *>(ecs::ecs_get_const(l->world,item,w.scene.local));
    const auto *parent=static_cast<const scene::Parent *>(ecs::ecs_get_const(l->world,item,w.scene.parent));
    uint32_t cell{};
    return tr&&parent&&!parent->entity.generation&&ecs::ecs_has(l->world,item,w.scene.global)&&
        !ecs::ecs_has(l->world,item,l->owner)&&!ecs::ecs_has(l->world,item,w.map_object)&&!ecs::ecs_has(l->world,item,l->deposit)&&
        map_world_to_cell(w.map,tr->translation.x,tr->translation.z,&cell)&&scene::transform_matrix(*tr,out);
}
bool saved_no_scene(const InventoryLedger *l,ecs::EcsEntity item){
    const auto &w=*l->authority;
    return !ecs::ecs_has(l->world,item,w.scene.local)&&!ecs::ecs_has(l->world,item,w.scene.global)&&!ecs::ecs_has(l->world,item,w.scene.parent)&&
        !ecs::ecs_has(l->world,item,w.map_object)&&!ecs::ecs_has(l->world,item,l->deposit);
}
bool expected_physical_ground(const InventoryLedger *,uint64_t *);
bool save_slot_row(const InventorySaveNative &r){
    return (r.kind==save_reservation||r.kind==save_instance||r.kind==save_grip)&&r.slot_or_tool!=none;
}
}
bool inventory_checkpoint_attach_bag(InventoryLedger *l,const World &w,ecs::EcsEntity item){
    if(!save_binding(l,w)||l->sealed||!w.content->physical_inventory_profile||container(l,item)||item_location(l,item))return false;
    const auto *prefab=world_prefab(w,item);uint32_t resource{};
    if(!prefab||!content_find_resource(*w.content,prefab->id,&resource)||!physical_saved_item_valid(l,item,resource,true))return false;
    const Container empty{none,none,0,0,nullptr,false};
    if(ecs::ecs_add(l->world,item,l->stock,&empty)!=ecs::ECS_OK)return false;
    l->physical_enabled=true;inventory_changed(l,item);return true;
}
uint64_t inventory_checkpoint_revision_floor(const InventoryLedger *l){return l?l->change_clock:0;}
bool inventory_checkpoint_set_revision_floor(InventoryLedger *l,uint64_t floor){
    if(!l||l->sealed||l->change_clock||!l->content->physical_inventory_profile||!l->authority)return false;
    // At most a small bounded number of revision bumps per existing entity
    // and ledger row. Reserve headroom before any candidate attachment.
    const uint64_t room=uint64_t(l->authority->max_entities)*8+uint64_t(l->max_stacks)*4+
        uint64_t(l->max_equipment)*4+uint64_t(l->max_instances)*4+uint64_t(l->max_ground_stacks)*2+1;
    if(floor>UINT64_MAX-room)return false;
    l->change_clock=floor;return true;
}
static bool legacy_save_profile(const InventoryLedger *l){
    if(l->content->physical_inventory_profile)return false;
    if(!l->physical_enabled)return true;
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus rc{};
    if(ecs::ecs_query_begin(l->world,{&l->stock,1},{},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)
        for(uint32_t i=0;i<b.count;++i)
            if(!capacity(l,b.entities[i])||item_location(l,b.entities[i]))return false;
    return rc==ecs::ECS_END;
}
bool inventory_save_visit(const InventoryLedger *l,const World &w,InventorySaveVisit visitor,void *context){
    if(!save_binding(l,w)||!l->sealed||!visitor||!inventory_integrity(l))return false;
    const bool physical=w.content->physical_inventory_profile;
    if(w.content->storage_grid_profile&&!visitor(context,{{},{},save_grid_clock,none,none,l->grid_identity}))return false;
    if(!physical&&!legacy_save_profile(l))return false;
    if(physical){uint64_t grounds{};if(!expected_physical_ground(l,&grounds)||grounds!=l->ground_stack_count)return false;}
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
                if(unique_resource(l,s.resource))return false;
                if(const auto *grid=grid_layout(l,e);grid){
                    StoragePlacement placement{};if(!grid_stack_valid(l,*grid,at,&placement)||
                       !visitor(context,{e,{},save_grid_stack,s.resource,none,s.quantity,l->grid_stacks[at].identity,placement}))return false;
                }else if(!visitor(context,{e,{},save_stack,s.resource,none,s.quantity}))return false;
            }
            for(uint32_t at=c->equipment_head;at!=none;at=l->equipment[at].next){
                const auto &s=l->equipment[at];
                const bool grip=physical&&c->slot_only;
                if(unique_resource(l,s.resource)||!visitor(context,{e,{},grip?save_grip:save_reservation,s.resource,s.slot,
                   grip?l->grip_quantity[at]:0}))return false;
            }
            for(auto at=c->item_head;at.generation;){
                const auto *p=item_location(l,at);double mass{};
                if(!p||(physical?(!physical_saved_item_valid(l,at,p->resource)||!saved_no_scene(l,at)):!save_instance_valid(l,at,p->resource,&mass)))return false;
                if(const auto *grid=grid_layout(l,e);grid){
                    StoragePlacement placement{};if(!grid_unique_valid(l,e,*grid,at,&placement)||
                       !visitor(context,{e,at,save_grid_instance,p->resource,none,0,0,placement}))return false;
                }else if(!visitor(context,{e,at,save_instance,p->resource,p->slot,0}))return false;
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
    if(rc!=ecs::ECS_END)return false;
    if(!physical||l->ground==none)return true;
    if(ecs::ecs_query_begin(l->world,{&l->ground,1},{},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)for(uint32_t i=0;i<b.count;++i){
        const auto item=b.entities[i];
        if(const auto *p=item_location(l,item)){
            if(!physical_saved_item_valid(l,item,p->resource)||!ground_transform(l,item,*p,nullptr)||
               !visitor(context,{item,{},save_ground_instance,p->resource}))return false;
        }else{
            GroundStackView ground{};
            if(!ground_stack_view(l,item,&ground)||!visitor(context,{item,{},save_ground_stack,ground.amount.resource,none,ground.amount.quantity}))return false;
        }
    }
    return rc==ecs::ECS_END;
}
namespace {
bool expected_physical_ground(const InventoryLedger *l,uint64_t *out){
    const auto &w=*l->authority;*out=0;
    ecs::EcsQuery query{};ecs::EcsBatch batch{};ecs::EcsStatus rc{};
    if(ecs::ecs_query_begin(l->world,{&w.prefab,1},{},&query)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK)for(uint32_t i=0;i<batch.count;++i){
        const auto e=batch.entities[i];const auto *prefab=world_prefab(w,e);uint32_t resource{};
        if(!prefab||!content_find_resource(*w.content,prefab->id,&resource)||w.content->resources[resource]!=prefab||
           prefab_instance_item(*prefab)||ecs::ecs_has(l->world,e,w.map_object)||ecs::ecs_has(l->world,e,l->deposit)||
           (world_owner(w,e).generation&&(world_motion(w,e)||ecs::ecs_has(l->world,e,w.footprint)||world_corpse(w,e))))continue;
        // A passive material prefab outside a map prop/deposit has exactly
        // one durable ground-stack origin, never an unlinked phantom entity.
        scene::Matrix4 matrix{};
        if(!passive_commodity(l,resource)||!saved_scene_pose(l,e,&matrix)||container(l,e))return false;
        ++*out;
    }
    return rc==ecs::ECS_END;
}
bool physical_save_restore(InventoryLedger *l,const World &w,InventorySaveNative *rows,uint32_t count){
    if(!save_binding(l,w)||l->sealed||(count&&!rows)||l->free_count!=l->max_stacks||
       l->equipment_free_count!=l->max_equipment||l->instance_count||l->ground_stack_count||reserved_grip_ground(l))return false;
    uint64_t expected_containers{},expected_deposits{},expected_items{},expected_ground{};
    if(!save_count_component(l,l->stock,&expected_containers)||!save_count_component(l,l->deposit,&expected_deposits)||
       !save_count_component(l,w.instance_item,&expected_items)||!expected_physical_ground(l,&expected_ground))return false;
    uint64_t containers=0,deposits=0,stacks=0,equipment=0,items=0,grounds=0,reserved_ground=0,grid_clock=0;uint32_t clocks=0;
    const bool grid_profile=w.content->storage_grid_profile;
    // Validate all row memberships and the graph before installing any
    // authoritative links; bag capacity is authored, never a row grant.
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];
        if(r.kind==save_grid_clock){
            if(!grid_profile||clocks++||r.subject.generation||r.item.generation||r.resource!=none||r.slot_or_tool!=none||r.stack_identity||r.placement.x||r.placement.y||r.placement.rotated)return false;
            grid_clock=r.quantity;continue;
        }
        const auto *c=container(l,r.subject);
        if(!ecs::ecs_alive(l->world,r.subject))return false;
        if(r.kind==save_ground_instance||r.kind==save_ground_stack){
            scene::Matrix4 matrix{};
            if(l->ground==none||!saved_scene_pose(l,r.subject,&matrix))return false;
            if(r.kind==save_ground_instance){
                if(r.item!=r.subject||l->location==none||!physical_saved_item_valid(l,r.subject,r.resource)||
                   bool(c)!=bool(capacity(l,r.subject))||item_location(l,r.subject))return false;
                ++items;
            }else{
                const auto *mass=static_cast<const ItemMass *>(ecs::ecs_get_const(l->world,r.subject,w.item_mass));
                if(l->ground_stack==none||!r.quantity||!passive_commodity(l,r.resource)||c||!mass||
                   world_prefab(w,r.subject)!=l->content->resources[r.resource]||mass->unit_mass!=prefab_unit_mass(*l->content->resources[r.resource]))return false;
                ++grounds;
            }
            continue;
        }
        if(r.subject==r.item)return false;
        if(r.kind==save_deposit){
            const auto *p=static_cast<const Deposit *>(ecs::ecs_get_const(l->world,r.subject,l->deposit));
            if(!p||p->resource!=r.resource||p->required_tool!=r.slot_or_tool||r.quantity>p->remaining||
               r.item.generation||!resource_valid(l,r.resource)||unique_resource(l,r.resource))return false;
            ++deposits;continue;
        }
        if(!c)return false;
        switch(r.kind){
        case save_container:++containers;break;
        case save_stack:
            if(c->slot_only||grid_layout(l,r.subject)||!capacity(l,r.subject)||!r.quantity||!resource_valid(l,r.resource)||unique_resource(l,r.resource))return false;
            ++stacks;break;
        case save_grid_stack:{
            const auto *grid=grid_layout(l,r.subject);
            if(!grid_profile||!grid||!grid_layout_valid(l,r.subject)||!capacity(l,r.subject)||!r.quantity||
               !resource_valid(l,r.resource)||unique_resource(l,r.resource)||!r.stack_identity||r.item.generation)return false;
            const auto *shape=prefab_storage_footprint(*l->content->resources[r.resource]);
            if(!shape||r.quantity>shape->max_stack)return false;
            ++stacks;break;
        }
        case save_grid_instance:{
            const auto *grid=grid_layout(l,r.subject);
            if(!grid_profile||!grid||!grid_layout_valid(l,r.subject)||!r.item.generation||r.slot_or_tool!=none||
               item_location(l,r.item)||grid_item_placement(l,r.item)||!physical_saved_item_valid(l,r.item,r.resource)||
               !saved_no_scene(l,r.item)||container(l,r.item)||capacity(l,r.item))return false;
            const auto *shape=prefab_storage_footprint(*l->content->resources[r.resource]);
            if(!shape||shape->max_stack!=1)return false;
            ++items;break;
        }
        case save_grip:{
            if(!c->slot_only||!r.quantity||!resource_valid(l,r.resource)||unique_resource(l,r.resource)||
               r.slot_or_tool>=c->slot_count||!c->slots[r.slot_or_tool].grip||
               !slot_available(l,*c,r.subject,r.slot_or_tool,r.resource))return false;
            reserved_ground+=reserve_grip_ground(l,r.subject,r.slot_or_tool);
            ++equipment;break;
        }
        case save_reservation:
            if(c->slot_only||grid_layout(l,r.subject)||!resource_valid(l,r.resource)||unique_resource(l,r.resource)||!slot_available(l,*c,r.subject,r.slot_or_tool,r.resource))return false;
            ++equipment;break;
        case save_instance:
            if(l->location==none||!r.item.generation||item_location(l,r.item)||!physical_saved_item_valid(l,r.item,r.resource)||
               !saved_no_scene(l,r.item)||bool(container(l,r.item))!=bool(capacity(l,r.item))||
               ecs::ecs_has(l->world,r.subject,w.instance_item)||!ledger_owner(l,r.subject).generation||
               (c->slot_only&&r.slot_or_tool==none)||(!c->slot_only&&container(l,r.item)&&r.slot_or_tool!=none)||
               (r.slot_or_tool!=none&&!slot_available(l,*c,r.subject,r.slot_or_tool,r.resource)))return false;
            ++items;break;
        default:return false;
        }
    }
    if(containers!=expected_containers||deposits!=expected_deposits||items!=expected_items||grounds!=expected_ground||
       stacks>l->max_stacks||equipment>l->max_equipment||items>l->max_instances||grounds+reserved_ground>l->max_ground_stacks||
       !world_identity_reservation_room(w,uint32_t(reserved_ground)))return false;
    if(clocks!=uint32_t(grid_profile))return false;
    if(grid_profile&&count){
        algorithm::heap_sort(rows,count,[](const auto &a,const auto &b){return a.stack_identity<b.stack_identity;});
        for(uint32_t i=0;i<count;++i)if(rows[i].stack_identity&&
            (rows[i].kind!=save_grid_stack||rows[i].stack_identity>grid_clock||(i&&rows[i].stack_identity==rows[i-1].stack_identity)))return false;
    }
    if(count)algorithm::heap_sort(rows,count,[](const auto &a,const auto &b){
        return a.item.index<b.item.index||(a.item.index==b.item.index&&a.item.generation<b.item.generation);
    });
    for(uint32_t i=1;i<count;++i)if(rows[i].item.generation&&rows[i].item==rows[i-1].item)return false;
    if(count)algorithm::heap_sort(rows,count,[](const auto &a,const auto &b){
        if(a.subject.index!=b.subject.index)return a.subject.index<b.subject.index;
        const uint32_t x=save_slot_row(a)?a.slot_or_tool:none,y=save_slot_row(b)?b.slot_or_tool:none;return x<y;
    });
    for(uint32_t i=1;i<count;++i)if(rows[i].subject==rows[i-1].subject&&save_slot_row(rows[i])&&save_slot_row(rows[i-1])&&rows[i].slot_or_tool==rows[i-1].slot_or_tool)return false;
    if(count)algorithm::heap_sort(rows,count,[](const auto &a,const auto &b){
        if(a.subject.index!=b.subject.index)return a.subject.index<b.subject.index;
        if(a.kind!=b.kind)return a.kind<b.kind;
        if(a.resource!=b.resource)return a.resource<b.resource;
        if(a.stack_identity!=b.stack_identity)return a.stack_identity<b.stack_identity;
        return a.item.index<b.item.index;
    });
    l->physical_enabled=true;l->grid_identity=grid_clock;
    // Fill each actual bag/warehouse's independent stock before attaching bags
    // to actors, so lift and parent capacity are checked with the real contents.
    for(uint32_t i=0;i<count;++i){const auto &r=rows[i];if(r.kind!=save_stack)continue;
        auto *c=static_cast<Container *>(ecs::ecs_get(l->world,r.subject,l->stock));const auto *cap=capacity(l,r.subject);
        Totals total{};Search search{};
        if(!c||!cap||!scan(l,r.subject,*c,r.resource,&total,&search)||search.found!=none||
           incoming(l,r.subject,*c,*cap,total,r.resource,r.quantity,search,false)!=INVENTORY_OK)return false;
        add(l,r.subject,*c,search,{r.resource,r.quantity});inventory_changed(l,r.subject,c);
    }
    if(grid_profile)for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];if(r.kind!=save_grid_stack&&r.kind!=save_grid_instance)continue;
        auto *c=static_cast<Container *>(ecs::ecs_get(l->world,r.subject,l->stock));const auto *grid=grid_layout(l,r.subject);
        const auto *shape=prefab_storage_footprint(*l->content->resources[r.resource]);
        if(!c||!grid||!shape||!grid_occupancy(l,r.subject,*c,*grid)||
           !storage_grid_fits({*grid,l->grid_words,l->grid_word_count},*shape,r.placement))return false;
        Totals final{};const uint32_t cell=uint32_t(uint64_t(r.placement.y)*grid->width+r.placement.x);
        if(r.kind==save_grid_stack){
            if(!l->free_count||!grid_final_totals(l,*c,&final,none,0,r.resource,r.quantity)||!within(*capacity(l,r.subject),final))return false;
            uint32_t previous=none;
            for(uint32_t at=c->head;at!=none&&l->stacks[at].resource<=r.resource;at=l->stacks[at].next)previous=at;
            auto &next=link(l,*c,previous);next=take_stack(l,r.subject,r.resource,r.quantity,next);
            l->grid_stacks[next]={r.stack_identity,cell,r.placement.rotated};
        }else{
            const StagedInstance extra{r.item,r.resource,none};const ItemLocation blank{};const GridItemPlacement placement{cell,r.placement.rotated};
            if(!grid_final_totals(l,*c,&final,none,0,none,0,&extra)||!within(*capacity(l,r.subject),final)||
               ecs::ecs_add(l->world,r.item,l->location,&blank)!=ecs::ECS_OK||
               ecs::ecs_add(l->world,r.item,l->grid_item,&placement)!=ecs::ECS_OK)return false;
            auto *location=item_location_mut(l,r.item);auto *next=instance_insertion_link(l,*c,r.item,r.resource);
            if(!location||!next)return false;
            insert_instance(*c,*next,*location,r.item,r.subject,r.resource);++l->instance_count;
        }
        inventory_changed(l,r.subject,c);
    }
    // A grid child must be non-container; ordinary unique parents are
    // non-item roots. Filled bags are fully reconstructed before mounting.
    for(uint32_t i=0;i<count;++i){const auto &r=rows[i];if(r.kind!=save_instance)continue;
        auto *c=static_cast<Container *>(ecs::ecs_get(l->world,r.subject,l->stock));
        if(!c||!instance_incoming(l,r.subject,*c,r.item,r.resource,r.slot_or_tool)||
           prepare_detachable_item(l,r.subject,r.slot_or_tool,r.item)!=INVENTORY_OK)return false;
        const ItemLocation blank{};
        if(ecs::ecs_add(l->world,r.item,l->location,&blank)!=ecs::ECS_OK)return false;
        c=static_cast<Container *>(ecs::ecs_get(l->world,r.subject,l->stock));auto *location=item_location_mut(l,r.item);
        auto *link=c?instance_insertion_link(l,*c,r.item,r.resource):nullptr;if(!location||!link)return false;
        insert_instance(*c,*link,*location,r.item,r.subject,r.resource);location->slot=r.slot_or_tool;
        ++l->instance_count;inventory_changed(l,r.subject,c);if(container(l,r.item))inventory_changed(l,r.item);
    }
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];
        if(r.kind==save_grip){
            auto *c=static_cast<Container *>(ecs::ecs_get(l->world,r.subject,l->stock));uint64_t held{};Search found{};
            const GripEdit edit{r.slot_or_tool,r.resource,r.quantity};
            if(!c||!grip_state(l,r.subject,*c,r.slot_or_tool,r.resource,&held,&found)||held||found.found!=none||
               !l->equipment_free_count||!grip_fits(l,*c,edit)||!lift_accepts_grip_edit(l,r.subject,*c,edit))return false;
            write_grip(l,r.subject,*c,edit);inventory_changed(l,r.subject,c);
        }else if(r.kind==save_reservation){
            if(inventory_equip_slot(l,ledger_owner(l,r.subject),r.subject,r.slot_or_tool,r.resource)!=INVENTORY_OK)return false;
        }else if(r.kind==save_deposit){
            auto *d=static_cast<Deposit *>(ecs::ecs_get(l->world,r.subject,l->deposit));if(!d)return false;d->remaining=r.quantity;
        }else if(r.kind==save_ground_instance||r.kind==save_ground_stack){
            scene::Matrix4 matrix{};if(!saved_scene_pose(l,r.subject,&matrix))return false;
            const GroundLocation location{++l->change_clock};
            if(r.kind==save_ground_instance){
                const ItemLocation item{{},{},r.resource,none};
                if(ecs::ecs_add(l->world,r.subject,l->location,&item)!=ecs::ECS_OK||
                   ecs::ecs_add(l->world,r.subject,l->ground,&location)!=ecs::ECS_OK)return false;
                ++l->instance_count;if(container(l,r.subject))inventory_changed(l,r.subject);
            }else{
                const GroundStack stack{r.quantity};
                if(ecs::ecs_add(l->world,r.subject,l->ground_stack,&stack)!=ecs::ECS_OK||
                   ecs::ecs_set(l->world,r.subject,l->ground,&location)!=ecs::ECS_OK)return false;
                ++l->ground_stack_count;
            }
            auto *global=static_cast<scene::GlobalTransform *>(ecs::ecs_get(l->world,r.subject,w.scene.global));
            if(!global)return false;
            global->matrix=matrix;
        }
    }
    if(!inventory_integrity(l)||l->change_clock==UINT64_MAX)return false;
    inventory_finish_bootstrap(l);return true;
}
}
bool inventory_save_restore(InventoryLedger *l,const World &w,InventorySaveNative *rows,uint32_t count){
    if(w.content&&w.content->physical_inventory_profile)return physical_save_restore(l,w,rows,count);
    if(!save_binding(l,w)||l->sealed||(count&&!rows)||l->free_count!=l->max_stacks||
       l->equipment_free_count!=l->max_equipment||l->instance_count||!legacy_save_profile(l)||!inventory_integrity(l))return false;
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
    if(!l||!checkpoint_claim(m,l->stock)||!checkpoint_claim(m,l->deposit)||(l->location!=UINT32_MAX&&!checkpoint_claim(m,l->location))||
       (l->grid_item!=none&&!checkpoint_claim(m,l->grid_item)))return false;
    if(l->content->physical_inventory_profile&&((l->ground!=none&&!checkpoint_claim(m,l->ground))||
       (l->ground_stack!=none&&!checkpoint_claim(m,l->ground_stack))))return false;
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
