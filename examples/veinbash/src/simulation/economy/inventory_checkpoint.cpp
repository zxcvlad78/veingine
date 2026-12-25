#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/economy/inventory_save_access.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/content.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
constexpr Property fields[]{
    {"subject","Container or deposit",PropertyType::u64,offsetof(InventoryCheckpointRow,subject),0},
    {"item","Unique item",PropertyType::u64,offsetof(InventoryCheckpointRow,item),0},
    {"quantity","Quantity",PropertyType::u64,offsetof(InventoryCheckpointRow,quantity),0},
    {"kind","Row kind",PropertyType::u32,offsetof(InventoryCheckpointRow,kind),0},
    {"resource","Resource",PropertyType::text,offsetof(InventoryCheckpointRow,resource),sizeof(InventoryCheckpointRow::resource)},
    {"slot","Equipment slot",PropertyType::text,offsetof(InventoryCheckpointRow,slot),sizeof(InventoryCheckpointRow::slot)},
    {"required_tool","Required tool",PropertyType::text,offsetof(InventoryCheckpointRow,required_tool),sizeof(InventoryCheckpointRow::required_tool)}};
constexpr Property grid_fields[]{
    fields[0],fields[1],fields[2],fields[3],fields[4],fields[5],fields[6],
    {"stack_identity","Grid stack identity",PropertyType::u64,offsetof(InventoryCheckpointRow,stack_identity),0},
    {"x","Grid column",PropertyType::u32,offsetof(InventoryCheckpointRow,x),0},
    {"y","Grid row",PropertyType::u32,offsetof(InventoryCheckpointRow,y),0},
    {"rotated","Grid rotation",PropertyType::boolean,offsetof(InventoryCheckpointRow,rotated),0}};
bool valid(const void *p){
    const auto &r=*static_cast<const InventoryCheckpointRow *>(p);
    if(!r.subject||r.item==r.subject)return false;
    switch(r.kind){
    case save_container:return !r.item&&!r.quantity&&!r.resource[0]&&!r.slot[0]&&!r.required_tool[0];
    case save_stack:return !r.item&&r.quantity&&r.resource[0]&&!r.slot[0]&&!r.required_tool[0];
    case save_reservation:return !r.item&&!r.quantity&&r.resource[0]&&r.slot[0]&&!r.required_tool[0];
    case save_instance:return r.item&&!r.quantity&&r.resource[0]&&!r.required_tool[0];
    case save_deposit:return !r.item&&r.resource[0]&&!r.slot[0];
    default:return false;
    }
}
bool physical_valid(const void *p){
    const auto &r=*static_cast<const InventoryCheckpointRow *>(p);
    if(!r.subject||r.item==r.subject)return false;
    switch(r.kind){
    case save_instance:return r.item&&!r.quantity&&!r.resource[0]&&!r.required_tool[0]; // type from immutable origin
    case save_grip:return !r.item&&r.quantity&&r.resource[0]&&r.slot[0]&&!r.required_tool[0];
    case save_ground_instance:return !r.item&&!r.quantity&&!r.resource[0]&&!r.slot[0]&&!r.required_tool[0];
    case save_ground_stack:return !r.item&&r.quantity&&!r.resource[0]&&!r.slot[0]&&!r.required_tool[0];
    default:return valid(p);
    }
}
bool grid_valid(const void *p){
    const auto &r=*static_cast<const InventoryCheckpointRow *>(p);
    const bool location=r.x||r.y||r.rotated;
    switch(r.kind){
    case save_grid_clock:return !r.subject&&!r.item&&!r.resource[0]&&!r.slot[0]&&!r.required_tool[0]&&!r.stack_identity&&!location;
    case save_grid_stack:return r.subject&&!r.item&&r.quantity&&r.resource[0]&&!r.slot[0]&&!r.required_tool[0]&&r.stack_identity;
    case save_grid_instance:return r.subject&&r.item&&r.item!=r.subject&&!r.quantity&&!r.resource[0]&&!r.slot[0]&&!r.required_tool[0]&&!r.stack_identity;
    default:return !r.stack_identity&&!location&&physical_valid(p);
    }
}
const schema::Schema &row_schema(const World &w){
    return w.content->storage_grid_profile?grid_inventory_checkpoint_schema:
           w.content->physical_inventory_profile?physical_inventory_checkpoint_schema:inventory_checkpoint_schema;
}
bool less(const InventoryCheckpointRow &a,const InventoryCheckpointRow &b){
    if(a.subject!=b.subject)return a.subject<b.subject;
    if(a.kind!=b.kind)return a.kind<b.kind;
    if(a.kind==save_instance||a.kind==save_grid_instance)return a.item<b.item;
    if(a.kind==save_grid_stack){const int cmp=strcmp(a.resource,b.resource);return cmp?cmp<0:a.stack_identity<b.stack_identity;}
    if(a.kind==save_stack)return strcmp(a.resource,b.resource)<0;
    if(a.kind==save_reservation||a.kind==save_grip)return strcmp(a.slot,b.slot)<0;
    return false;
}
template<size_t N> bool key(char (&out)[N],const char *name){
    if(!name||strlen(name)>=N)return false;
    strcpy(out,name);return true;
}
bool slot_index(const InventoryLedger *l,ecs::EcsEntity subject,const char *name,uint32_t *out){
    if(!*name){*out=inventory_no_item;return true;}
    const InventoryEquipmentSlot *slots{};uint32_t n{};
    if(!inventory_equipment_layout(l,subject,&slots,&n))return false;
    uint32_t lo=0,hi=n;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(slots[mid].id,name)<0)lo=mid+1;else hi=mid;}
    if(lo==n||strcmp(slots[lo].id,name))return false;
    *out=lo;return true;
}
struct Capture {const InventoryLedger *ledger;const World &world;InventoryCheckpointRow *rows;uint32_t capacity,count;};
bool visit(void *opaque,const InventorySaveNative &n){
    auto &c=*static_cast<Capture *>(opaque);
    if(c.count==c.capacity)return false;
    auto &r=c.rows[c.count++];r={};
    r.subject=world_identity(c.world,n.subject);r.kind=n.kind;r.quantity=n.quantity;
    r.stack_identity=n.stack_identity;r.x=n.placement.x;r.y=n.placement.y;r.rotated=n.placement.rotated;
    if(n.item.generation){r.item=world_identity(c.world,n.item);if(!r.item)return false;}
    const bool origin=c.world.content->physical_inventory_profile&&(n.kind==save_instance||n.kind==save_grid_instance||n.kind==save_ground_instance||n.kind==save_ground_stack);
    if(!origin&&n.resource!=inventory_no_item&&
       (n.resource>=c.world.content->resource_count||!key(r.resource,c.world.content->resources[n.resource]->id)))return false;
    if(n.slot_or_tool!=inventory_no_item){
        if(n.kind==save_deposit){
            if(n.slot_or_tool>=c.world.content->resource_count||!key(r.required_tool,c.world.content->resources[n.slot_or_tool]->id))return false;
        }else{
            const InventoryEquipmentSlot *slots{};uint32_t count{};
            if(!inventory_equipment_layout(c.ledger,n.subject,&slots,&count)||n.slot_or_tool>=count||!key(r.slot,slots[n.slot_or_tool].id))return false;
        }
    }
    return schema::schema_value_valid(row_schema(c.world),&r);
}
bool decode(const InventoryLedger *l,const World &w,const InventoryCheckpointRow &r,InventorySaveNative *out){
    if(!schema::schema_value_valid(row_schema(w),&r))return false;
    InventorySaveNative n{};n.subject=world_resolve_identity(w,r.subject);
    if(!n.subject.generation&&r.kind!=save_grid_clock)return false;
    if(r.item){n.item=world_resolve_identity(w,r.item);if(!n.item.generation)return false;}
    n.kind=InventorySaveKind(r.kind);n.quantity=r.quantity;
    if(!w.content->storage_grid_profile&&(r.stack_identity||r.x||r.y||r.rotated))return false;
    n.stack_identity=r.stack_identity;n.placement={r.x,r.y,r.rotated};
    if(r.resource[0]&&!content_find_resource(*w.content,r.resource,&n.resource))return false;
    if(w.content->physical_inventory_profile&&(n.kind==save_instance||n.kind==save_grid_instance||n.kind==save_ground_instance||n.kind==save_ground_stack)){
        const auto *origin=world_prefab(w,(n.kind==save_instance||n.kind==save_grid_instance)?n.item:n.subject);
        if(!origin||!content_find_resource(*w.content,origin->id,&n.resource)||w.content->resources[n.resource]!=origin)return false;
        if(n.kind==save_ground_instance)n.item=n.subject; // native duplicate detection only
    }
    if(n.kind==save_deposit){if(r.required_tool[0]&&!content_find_resource(*w.content,r.required_tool,&n.slot_or_tool))return false;}
    else if(r.slot[0]&&!slot_index(l,n.subject,r.slot,&n.slot_or_tool))return false;
    *out=n;return true;
}
}
const schema::Schema inventory_checkpoint_schema{"veinbash.save.inventory","Inventory checkpoint",fields,nullptr,
    {sizeof(InventoryCheckpointRow),alignof(InventoryCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid,1};
const schema::Schema physical_inventory_checkpoint_schema{"veinbash.save.inventory.physical","Physical inventory checkpoint",fields,nullptr,
    {sizeof(InventoryCheckpointRow),alignof(InventoryCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,physical_valid,3};
const schema::Schema grid_inventory_checkpoint_schema{"veinbash.save.inventory.grid","Physical grid inventory checkpoint",grid_fields,nullptr,
    {sizeof(InventoryCheckpointRow),alignof(InventoryCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(grid_fields)/sizeof(*grid_fields)),false,grid_valid,4};
bool inventory_checkpoint_collect(const InventoryLedger *l,const World &w,InventoryCheckpointRow *rows,uint32_t capacity,uint32_t *count){
    if(count)*count=0;
    if(!count||!w.content||!world_identity_enabled(w)||(capacity&&!rows))return false;
    Capture c{l,w,rows,capacity,0};
    if(!inventory_save_visit(l,w,visit,&c))return false;
    if(c.count)algorithm::heap_sort(rows,c.count,less);
    for(uint32_t i=1;i<c.count;++i)if(!less(rows[i-1],rows[i]))return false;
    *count=c.count;return true;
}
bool inventory_checkpoint_restore(InventoryLedger *l,const World &w,const InventoryCheckpointRow *rows,uint32_t count,size_t max_scratch_bytes){
    if(!l||!w.content||!world_identity_enabled(w)||w.placement_batch_active||(count&&!rows)||
       size_t(count)>max_scratch_bytes/sizeof(InventorySaveNative))return false;
    auto *native=count?static_cast<InventorySaveNative *>(malloc(size_t(count)*sizeof(InventorySaveNative))):nullptr;
    if(count&&!native)return false;
    bool ok=true;
    for(uint32_t i=0;i<count&&ok;++i){
        ok=decode(l,w,rows[i],native+i);
        // Compare strings only after the current and previous schemas validate.
        if(ok&&i)ok=less(rows[i-1],rows[i]);
    }
    if(ok)ok=inventory_save_restore(l,w,native,count);
    free(native);return ok;
}
}
