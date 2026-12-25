#include "client/ui/inventory_vicinity_view.hpp"
#include <stdlib.h>
namespace veingine::examples::veinbash::client {
namespace {
bool matches(VicinityFilter filter,InventoryRowKind kind){
    if(filter==VicinityFilter::all)return true;
    if(filter==VicinityFilter::ground)return kind==InventoryRowKind::ground_item||kind==InventoryRowKind::ground_stack;
    if(filter==VicinityFilter::bodies)return kind==InventoryRowKind::corpse_header||kind==InventoryRowKind::corpse_slot;
    if(filter==VicinityFilter::storage)return kind==InventoryRowKind::storage_header||kind==InventoryRowKind::storage_item;
    return false;
}
}
bool inventory_vicinity_rebind(InventoryVicinityView &v,const InventoryModel &m,VicinityFilter filter){
    if(filter>=VicinityFilter::count||!v.revision||v.revision==UINT64_MAX||m.carried_count>m.count||
       (m.carried_count&&!m.rows))return false;
    bool changed=v.source_revision!=m.revision||v.filter!=filter;
    uint32_t count=0;
    for(uint32_t i=0;i<m.carried_count;++i)if(matches(filter,m.rows[i].key.kind))++count;
    if(count>v.capacity){
        if(uint64_t(count)*sizeof(VicinityBinding)>SIZE_MAX)return false;
        auto *rows=static_cast<VicinityBinding *>(realloc(v.rows,size_t(count)*sizeof(VicinityBinding)));
        if(!rows)return false;
        v.rows=rows;v.capacity=count;
    }
    changed|=count!=v.count;
    uint32_t at=0;
    for(uint32_t i=0;i<m.carried_count;++i){
        const auto key=m.rows[i].key;if(!matches(filter,key.kind))continue;
        if(at>=v.count||v.rows[at].index!=i||!(v.rows[at].key==key))changed=true;
        v.rows[at++]={key,i};
    }
    v.count=count;v.filter=filter;v.source_revision=m.revision;if(changed)++v.revision;
    return true;
}
const InventoryRow *inventory_vicinity_row(const InventoryVicinityView &v,const InventoryModel &m,uint32_t index){
    if(index>=v.count||!m.rows||v.source_revision!=m.revision)return nullptr;
    const auto &binding=v.rows[index];
    return binding.index<m.carried_count&&binding.key==m.rows[binding.index].key?m.rows+binding.index:nullptr;
}
void inventory_vicinity_destroy(InventoryVicinityView &v){free(v.rows);v={};}
}
