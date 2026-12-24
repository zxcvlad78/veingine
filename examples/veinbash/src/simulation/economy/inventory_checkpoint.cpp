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
bool less(const InventoryCheckpointRow &a,const InventoryCheckpointRow &b){
    if(a.subject!=b.subject)return a.subject<b.subject;
    if(a.kind!=b.kind)return a.kind<b.kind;
    if(a.kind==save_instance)return a.item<b.item;
    if(a.kind==save_stack)return strcmp(a.resource,b.resource)<0;
    if(a.kind==save_reservation)return strcmp(a.slot,b.slot)<0;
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
    if(n.item.generation){r.item=world_identity(c.world,n.item);if(!r.item)return false;}
    if(n.resource!=inventory_no_item&&
       (n.resource>=c.world.content->resource_count||!key(r.resource,c.world.content->resources[n.resource]->id)))return false;
    if(n.slot_or_tool!=inventory_no_item){
        if(n.kind==save_deposit){
            if(n.slot_or_tool>=c.world.content->resource_count||!key(r.required_tool,c.world.content->resources[n.slot_or_tool]->id))return false;
        }else{
            const InventoryEquipmentSlot *slots{};uint32_t count{};
            if(!inventory_equipment_layout(c.ledger,n.subject,&slots,&count)||n.slot_or_tool>=count||!key(r.slot,slots[n.slot_or_tool].id))return false;
        }
    }
    return schema::schema_value_valid(inventory_checkpoint_schema,&r);
}
bool decode(const InventoryLedger *l,const World &w,const InventoryCheckpointRow &r,InventorySaveNative *out){
    if(!schema::schema_value_valid(inventory_checkpoint_schema,&r))return false;
    InventorySaveNative n{};n.subject=world_resolve_identity(w,r.subject);
    if(!n.subject.generation)return false;
    if(r.item){n.item=world_resolve_identity(w,r.item);if(!n.item.generation)return false;}
    n.kind=InventorySaveKind(r.kind);n.quantity=r.quantity;
    if(r.resource[0]&&!content_find_resource(*w.content,r.resource,&n.resource))return false;
    if(n.kind==save_deposit){if(r.required_tool[0]&&!content_find_resource(*w.content,r.required_tool,&n.slot_or_tool))return false;}
    else if(r.slot[0]&&!slot_index(l,n.subject,r.slot,&n.slot_or_tool))return false;
    *out=n;return true;
}
}
const schema::Schema inventory_checkpoint_schema{"veinbash.save.inventory","Inventory checkpoint",fields,nullptr,
    {sizeof(InventoryCheckpointRow),alignof(InventoryCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid,1};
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
