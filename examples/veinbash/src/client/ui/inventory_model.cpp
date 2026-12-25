#include "client/ui/inventory_model.hpp"
#include "simulation/match/match.hpp"
#include "simulation/world/world_identity.hpp"
#include <stdlib.h>
#include "veingine/ecs/query.hpp"
namespace veingine::examples::veinbash::client {
namespace {
template<typename T>bool reserve(T **p,uint32_t *capacity,uint32_t requested){
    if(requested<=*capacity)return true;
    if(uint64_t(requested)*sizeof(T)>SIZE_MAX)return false;
    auto *next=static_cast<T *>(realloc(*p,size_t(requested)*sizeof(T)));if(!next)return false;
    *p=next;*capacity=requested;return true;
}
bool physical_access(const MatchRuntime &m,ecs::EcsEntity target){
    return m.world.content->physical_inventory_profile&&world_physical_inventory(m.world,target)&&
        !world_inventory_capacity(m.world,target)&&world_body_lift(m.world,target)&&world_alive(m.world,target);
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
// Append only actual observed rows. Growing allocated scratch is amortized;
// no max-world preallocation or per-frame allocation at stable row counts.
bool physical_put(InventoryModel &m,uint32_t &count,InventoryRow row,bool *changed){
    if(count==UINT32_MAX)return false;
    if(count==m.capacity){const uint64_t next=m.capacity?uint64_t(m.capacity)*2:1;
        if(!reserve(&m.rows,&m.capacity,uint32_t(next>UINT32_MAX?UINT32_MAX:next)))return false;}
    if(changed&&(count>=m.count||!(m.rows[count].key==row.key)))*changed=true;
    m.rows[count++]=row;return true;
}
int ground_row_compare(const void *a,const void *b){
    const auto &x=*static_cast<const InventoryRow *>(a),&y=*static_cast<const InventoryRow *>(b);
    return x.identity<y.identity?-1:x.identity>y.identity?1:0;
}
bool read_ground_rows(InventoryModel &m,const MatchRuntime &match,ecs::EcsEntity owner,
        ecs::EcsEntity target,uint32_t &n){
    const auto *stock=logistics_inventory(match.logistics);const auto component=inventory_ground_component(stock);
    ecs::EcsQuery query{};ecs::EcsBatch batch{};ecs::EcsStatus rc{};
    if(component==UINT32_MAX||ecs::ecs_query_begin(match.world.ecs,{&component,1},{},&query)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        for(uint32_t i=0;i<batch.count;++i){
            const auto entity=batch.entities[i];
            const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(match.world.ecs,entity,match.world.scene.local));
            if(!pose)return false;
            // No resource/identity/mass or contents read before true reach/fog.
            if(!match_ground_observable(match,owner,target,pose->translation.x,pose->translation.y,pose->translation.z))continue;
            GroundItemView item{};GroundStackView stack{};InventoryRow row{};
            const bool unique=inventory_ground_view(stock,entity,&item),commodity=inventory_ground_stack_view(stock,entity,&stack);
            if(unique==commodity)return false;
            row.identity=world_identity(match.world,entity);if(!row.identity)return false;
            if(unique){
                row.key={InventoryRowKind::ground_item,row.identity};row.resource=item.item.resource;row.quantity=1;
                row.native_revision=item.revision;row.mass_kg=item.mass_kg;row.durability=item.item.durability;row.maximum=item.item.maximum;
                // No ground container contents queried or emitted, only physical total mass.
            }else{
                row.key={InventoryRowKind::ground_stack,row.identity};row.resource=stack.amount.resource;row.quantity=stack.amount.quantity;
                row.native_revision=stack.revision;row.mass_kg=stack.mass_kg;
            }
            // Query order may change independently of the visible sorted
            // identity order. Physical rows are observations, never authoritative writes;
            // only list shape changes require a new virtual layout revision.
            if(row.resource>=match.world.content->resource_count||!row.quantity||!row.native_revision||!physical_put(m,n,row,nullptr))return false;
        }
    }
    if(n>1)qsort(m.rows,n,sizeof(*m.rows),ground_row_compare);
    return rc==ecs::ECS_END;
}
int storage_row_compare(const void *a,const void *b){
    const auto &x=*static_cast<const InventoryRow *>(a),&y=*static_cast<const InventoryRow *>(b);
    if(x.container_identity!=y.container_identity)return x.container_identity<y.container_identity?-1:1;
    if(x.key.kind!=y.key.kind)return x.key.kind==InventoryRowKind::storage_header?-1:1;
    return x.identity<y.identity?-1:x.identity>y.identity?1:0;
}
bool read_storage_rows(InventoryModel &m,const MatchRuntime &match,ecs::EcsEntity owner,ecs::EcsEntity target,uint32_t &n){
    const auto *stock=logistics_inventory(match.logistics);const auto &w=match.world;
    const uint32_t first=n;ecs::EcsQuery query{};ecs::EcsBatch batch{};ecs::EcsStatus rc{};
    if(ecs::ecs_query_begin(w.ecs,{&w.inventory_capacity,1},{},&query)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK)for(uint32_t i=0;i<batch.count;++i){
        const auto storage=batch.entities[i];
        // Never inspect foreign storage, remote warehouses or the contents
        // of a bag merely because it has an InventoryCapacity component.
        if(!match_storage_observable(match,owner,target,storage))continue;
        InventoryTotals totals{};uint64_t revision{};uint32_t count{};
        const auto identity=world_identity(w,storage);
        if(!identity||!inventory_read_revision(stock,owner,storage,&revision)||!inventory_totals(stock,storage,&totals)||
           !reserve(&m.instances,&m.instance_capacity,totals.instances)||
           !inventory_read_instances(stock,owner,storage,m.instances,m.instance_capacity,&count)||count!=totals.instances)return false;
        InventoryRow header{};header.key={InventoryRowKind::storage_header,identity};header.identity=identity;header.container_identity=identity;
        header.native_revision=revision;header.quantity=count;header.capacity=totals.capacity;header.mass_kg=totals.mass_kg;
        if(!physical_put(m,n,header,nullptr))return false;
        for(uint32_t j=0;j<count;++j){const auto &item=m.instances[j];
            if(item.container!=storage||item.slot!=inventory_no_item||item.resource>=w.content->resource_count)return false;
            InventoryRow row{};row.identity=world_identity(w,item.entity);if(!row.identity)return false;
            row.key={InventoryRowKind::storage_item,row.identity};row.container_identity=identity;row.native_revision=revision;
            row.resource=item.resource;row.quantity=1;row.maximum=item.maximum;row.durability=item.durability;
            row.mass_kg=prefab_unit_mass(*w.content->resources[row.resource]);
            if(!physical_put(m,n,row,nullptr))return false;
        }
    }
    if(n-first>1)qsort(m.rows+first,n-first,sizeof(*m.rows),storage_row_compare);
    return rc==ecs::ECS_END;
}
int corpse_row_compare(const void *a,const void *b){
    const auto &x=*static_cast<const InventoryRow *>(a),&y=*static_cast<const InventoryRow *>(b);
    if(x.container_identity!=y.container_identity)return x.container_identity<y.container_identity?-1:1;
    if(x.key.kind!=y.key.kind)return x.key.kind==InventoryRowKind::corpse_header?-1:1;
    return x.slot<y.slot?-1:x.slot>y.slot?1:0;
}
bool read_corpse_rows(InventoryModel &m,const MatchRuntime &match,ecs::EcsEntity owner,ecs::EcsEntity target,uint32_t &n){
    const auto *stock=logistics_inventory(match.logistics);const auto &w=match.world;
    const uint32_t first=n;ecs::EcsQuery query{};ecs::EcsBatch batch{};ecs::EcsStatus rc{};
    if(ecs::ecs_query_begin(w.ecs,{&w.corpse,1},{},&query)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK)for(uint32_t i=0;i<batch.count;++i){
        const auto body=batch.entities[i];
        // Do not inspect foreign body contents until the chosen live unit
        // actually has visibility and three-dimensional reach.
        if(!match_corpse_observable(match,owner,target,body)||!world_physical_inventory(w,body))continue;
        const auto former=world_owner(w,body);
        const auto identity=world_identity(w,body);uint64_t revision{};const InventoryEquipmentSlot *slots{};uint32_t count{};
        if(!identity||!inventory_read_revision(stock,former,body,&revision)||!inventory_equipment_layout(stock,body,&slots,&count))return false;
        InventoryRow header{};header.key={InventoryRowKind::corpse_header,identity};header.identity=identity;
        header.container_identity=identity;header.native_revision=revision;
        const uint32_t heading=n;if(!physical_put(m,n,header,nullptr))return false;
        for(uint32_t j=0;j<count;++j){
            InventoryRow row{};row.slot=j;row.key={InventoryRowKind::corpse_slot,identity,j};
            row.container_identity=identity;row.native_revision=revision;ecs::EcsEntity exact{};
            if(!inventory_slot_resource(stock,body,j,&row.resource)||!inventory_slot_instance(stock,body,j,&exact))return false;
            if(row.resource==inventory_no_item)continue;
            if(row.resource>=w.content->resource_count)return false;
            if(exact.generation){
                ItemInstanceView item{};
                if(!inventory_instance_view(stock,exact,&item)||item.container!=body||item.slot!=j||item.resource!=row.resource)return false;
                row.identity=world_identity(w,exact);if(!row.identity)return false;
                row.quantity=1;row.durability=item.durability;row.maximum=item.maximum;
            }else if(!slots[j].grip||!inventory_endpoint_quantity(stock,{body,j},row.resource,&row.quantity)||!row.quantity)return false;
            row.mass_kg=double(row.quantity)*prefab_unit_mass(*w.content->resources[row.resource]);
            if(exact.generation&&inventory_has_container(stock,exact)){
                InventoryTotals carried{};if(!inventory_totals(stock,exact,&carried))return false;
                row.mass_kg+=carried.mass_kg; // entire container only, no nested grid rows
            }
            if(!physical_put(m,n,row,nullptr))return false;
        }
        m.rows[heading].quantity=n-heading-1;
    }
    if(n-first>1)qsort(m.rows+first,n-first,sizeof(*m.rows),corpse_row_compare);
    return rc==ecs::ECS_END;
}
bool physical_refresh(InventoryModel &m,const MatchRuntime &match,ecs::EcsEntity owner,ecs::EcsEntity target){
    const auto *stock=logistics_inventory(match.logistics);const auto &content=*match.world.content;
    const auto identity=world_identity(match.world,target),owner_id=world_identity(match.world,owner);
    const auto *lift=world_body_lift(match.world,target);uint64_t revision{};InventoryTotals totals{};
    const InventoryEquipmentSlot *slots{};uint32_t slot_count{};
    if(!identity||!owner_id||!lift||!inventory_read_revision(stock,owner,target,&revision)||
       !inventory_totals(stock,target,&totals)||totals.capacity.units||totals.capacity.mass_kg||
       !inventory_equipment_layout(stock,target,&slots,&slot_count))return false;
    uint32_t n=0;bool changed=!m.physical||m.target!=target||m.target_identity!=identity||m.owner!=owner;
    if(!read_ground_rows(m,match,owner,target,n)||!read_corpse_rows(m,match,owner,target,n)||
       (content.storage_grid_profile&&!read_storage_rows(m,match,owner,target,n)))return false;
    const uint32_t vicinity=n;
    // All authored body slots first; only worn actual unique item or grip.
    for(uint32_t i=0;i<slot_count;++i){
        InventoryRow row{};row.key={InventoryRowKind::slot,i};row.slot=i;ecs::EcsEntity exact{};
        if(!inventory_slot_resource(stock,target,i,&row.resource)||!inventory_slot_instance(stock,target,i,&exact))return false;
        if(exact.generation){
            ItemInstanceView item{};if(!inventory_instance_view(stock,exact,&item)||item.container!=target||item.slot!=i||item.resource!=row.resource)return false;
            row.identity=world_identity(match.world,exact);if(!row.identity)return false;
            row.quantity=1;row.maximum=item.maximum;row.durability=item.durability;
        }else if(row.resource!=inventory_no_item){
            if(!slots[i].grip||!inventory_endpoint_quantity(stock,{target,i},row.resource,&row.quantity)||!row.quantity)return false;
        }
        if(row.resource!=inventory_no_item){if(row.resource>=content.resource_count)return false;
            row.mass_kg=double(row.quantity)*prefab_unit_mass(*content.resources[row.resource]);}
        if(slots[i].grip&&!exact.generation)row.capacity={slots[i].grip->units,slots[i].grip->mass_kg};
        if(!physical_put(m,n,row,&changed))return false;
    }
    // Actual independently owned worn containers, in authored mount order.
    // Reuse scratch for each container; rows have exact stable identity.
    for(uint32_t i=0;i<slot_count;++i){
        const auto mounted=m.rows[vicinity+i];if(!mounted.identity)continue;
        ecs::EcsEntity exact{};if(!inventory_slot_instance(stock,target,i,&exact))return false;
        if(!inventory_has_container(stock,exact))continue;
        if(!world_inventory_capacity(match.world,exact)||!inventory_carrier_valid(stock,owner,target,{{exact},i}))return false;
        uint64_t bag_revision{};InventoryTotals bag{};uint32_t instances{};StorageGrid grid{};
        const bool has_grid=inventory_grid_layout(stock,owner,exact,&grid);
        if(!inventory_read_revision(stock,owner,exact,&bag_revision))return false;
        if(has_grid){if(!inventory_totals(stock,exact,&bag)||bag.equipped_slots)return false;}
        else if(!reserve(&m.stacks,&m.stack_capacity,content.resource_count)||
           !inventory_read_stacks(stock,owner,exact,m.stacks,m.stack_capacity,&bag)||
           !reserve(&m.instances,&m.instance_capacity,bag.instances)||
           !inventory_read_instances(stock,owner,exact,m.instances,m.instance_capacity,&instances)||instances!=bag.instances||bag.equipped_slots)return false;
        if(has_grid){
            // The actual worn slot is the grid selector. Do not duplicate
            // the same bag as a second selectable equipment row.
            auto &row=m.rows[vicinity+i];row.grid=grid;row.container_identity=mounted.identity;row.native_revision=bag_revision;
            row.capacity=bag.capacity;row.mass_kg=bag.mass_kg;
            continue;
        }
        InventoryRow header{};header.key={InventoryRowKind::container_header,mounted.identity};header.identity=mounted.identity;
        header.container_identity=mounted.identity;header.resource=mounted.resource;header.native_revision=bag_revision;header.slot=i;
        header.quantity=bag.units;header.mass_kg=bag.mass_kg;header.capacity=bag.capacity;
        if(!physical_put(m,n,header,&changed))return false;
        for(uint32_t j=0;j<bag.stacks;++j){const auto &stack=m.stacks[j];if(stack.resource>=content.resource_count||!stack.quantity)return false;
            if(prefab_instance_item(*content.resources[stack.resource]))continue;
            InventoryRow row{};row.key={InventoryRowKind::container_stock,mounted.identity,stack.resource};row.container_identity=mounted.identity;
            row.resource=stack.resource;row.native_revision=bag_revision;row.quantity=stack.quantity;
            row.mass_kg=double(row.quantity)*prefab_unit_mass(*content.resources[row.resource]);
            if(!physical_put(m,n,row,&changed))return false;
        }
        for(uint32_t j=0;j<instances;++j){const auto &item=m.instances[j];
            if(item.container!=exact||item.slot!=inventory_no_item||item.resource>=content.resource_count)return false;
            InventoryRow row{};row.identity=world_identity(match.world,item.entity);if(!row.identity)return false;
            row.key={InventoryRowKind::container_item,row.identity};row.container_identity=mounted.identity;row.native_revision=bag_revision;
            row.resource=item.resource;row.quantity=1;row.maximum=item.maximum;row.durability=item.durability;
            row.mass_kg=prefab_unit_mass(*content.resources[row.resource]);
            if(!physical_put(m,n,row,&changed))return false;
        }
    }
    changed|=m.count!=n||m.carried_count!=vicinity||m.slot_count!=slot_count;
    // Physical mode is read-only, no semantic drag token. Rebinding after a
    // revision/position change is safe even when the visible row keys match.
    if(changed){if(m.revision==UINT64_MAX)return false;++m.revision;}
    m.owner=owner;m.target=target;m.owner_identity=owner_id;m.target_identity=identity;m.inventory_revision=revision;
    m.count=n;m.carried_count=vicinity;m.slot_count=slot_count;m.slots=slots;m.totals=totals;m.physical=true;m.body_lift_kg=lift->max_kg;return true;
}
}
bool inventory_model_access(const MatchRuntime &m,ecs::EcsEntity owner,ecs::EcsEntity target){
    return owner.generation&&target.generation&&ecs::ecs_alive(m.world.ecs,owner)&&ecs::ecs_alive(m.world.ecs,target)&&
        world_owner(m.world,target)==owner&&!world_corpse(m.world,target)&&(world_inventory_capacity(m.world,target)||physical_access(m,target))&&
        inventory_has_container(logistics_inventory(m.logistics),target);
}
void inventory_model_destroy(InventoryModel &m){free(m.rows);free(m.stacks);free(m.instances);m={};}
bool inventory_model_refresh(InventoryModel &m,const MatchRuntime &match,ecs::EcsEntity owner,ecs::EcsEntity target){
    if(!inventory_model_access(match,owner,target))return false;
    if(physical_access(match,target))return physical_refresh(m,match,owner,target);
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
    bool changed=m.physical||m.target!=target||m.target_identity!=id||m.owner!=owner;uint32_t n=0;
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
    m.target=target;m.owner=owner;m.target_identity=id;m.owner_identity=owner_id;m.inventory_revision=inventory_revision;m.count=n;m.carried_count=carried;m.totals=totals;m.slots=slots;m.slot_count=slot_count;m.physical=false;m.body_lift_kg=0;return true;
}
const InventoryRow *inventory_model_find(const InventoryModel &m,InventoryRowKey key){
    if(key.kind==InventoryRowKind::none)return nullptr;
    for(uint32_t i=0;i<m.count;++i)if(m.rows[i].key==key)return m.rows+i;
    return nullptr;
}
InventoryAction inventory_model_action(const InventoryModel &m,const MatchRuntime &match,InventoryRowKey item,InventoryRowKey slot){
    const auto *s=inventory_model_find(m,slot);
    if(m.physical||!s||s->key.kind!=InventoryRowKind::slot||!current(m,match)||!exact_slot(m,match,*s)||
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
    return !m.physical&&m.owner_identity&&m.target_identity&&m.inventory_revision&&m.inventory_revision!=UINT64_MAX?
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
