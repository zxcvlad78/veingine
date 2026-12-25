#include "simulation/world/world_identity.hpp"
#include "veingine/net/replication.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <stdlib.h>
#include <assert.h>
#include "veingine/ecs/world.hpp"
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
struct Entry {uint64_t id;ecs::EcsEntity entity;};
// SplitMix64 finalizer: spread monotonic external IDs over a power-of-two table.
uint64_t hash(uint64_t x){x^=x>>30;x*=UINT64_C(0xbf58476d1ce4e5b9);x^=x>>27;x*=UINT64_C(0x94d049bb133111eb);return x^(x>>31);}
}
struct WorldIdentityIndex {Entry *entries;size_t capacity,used;uint64_t issued;uint32_t reserved;bool valid;};
namespace {
Entry *slot(const WorldIdentityIndex &index,uint64_t id){
    size_t i=size_t(hash(id))&(index.capacity-1);
    // Admission ensures at least half the slots are empty, even with stale rows.
    for(size_t n=0;n<index.capacity;++n){auto *e=index.entries+i;if(!e->id||e->id==id)return e;i=(i+1)&(index.capacity-1);}
    return nullptr;
}
bool insert(WorldIdentityIndex &index,uint64_t id,ecs::EcsEntity entity){
    auto *e=slot(index,id);if(!e||e->id)return false;
    *e={id,entity};++index.used;return true;
}
const net::NetworkIdentity *identity(const World &w,ecs::EcsEntity e){
    return static_cast<const net::NetworkIdentity *>(ecs::ecs_get_const(w.ecs,e,w.network_identity));
}
// Stale slots are harmless and preserve probe chains. Rebuild only on the
// next admission high-water mark, not on every move, tick, despawn or command.
bool rebuild(World &w){
    auto &index=*w.identities;index.valid=false;index.used=0;
    memset(index.entries,0,index.capacity*sizeof(Entry));
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus status{};
    if(ecs::ecs_query_begin(w.ecs,{&w.network_identity,1},{},&q)!=ecs::ECS_OK)return false;
    while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *ids=static_cast<const net::NetworkIdentity *>(ecs::ecs_batch_column_const(&b,w.network_identity,&stride));
        if(!ids||stride!=sizeof(*ids))return false;
        for(uint32_t i=0;i<b.count;++i)if(ids[i].id&&
            (ids[i].id>index.issued||index.used>=index.capacity/2||!insert(index,ids[i].id,b.entities[i])))return false;
    }
    index.valid=status==ecs::ECS_END;return index.valid;
}
}
bool world_identity_create(World &w,size_t budget){
    if(!budget)return true;
    if(!w.ecs||w.identities||!w.max_entities||size_t(w.max_entities)>SIZE_MAX/2)return false;
    size_t capacity=2,need=size_t(w.max_entities)*2;
    while(capacity<need){if(capacity>SIZE_MAX/2)return false;capacity*=2;}
    if(budget<sizeof(WorldIdentityIndex)||capacity>(budget-sizeof(WorldIdentityIndex))/sizeof(Entry))return false;
    auto *index=static_cast<WorldIdentityIndex *>(calloc(1,sizeof(WorldIdentityIndex)));if(!index)return false;
    index->entries=static_cast<Entry *>(calloc(capacity,sizeof(Entry)));index->capacity=capacity;index->valid=true;
    if(!index->entries){free(index);return false;}
    // Requirements allocate identity in the actual initial archetype rather
    // than migrate every new player, prefab or map object. Unaddressed scene
    // transforms never acquire an invalid zero identity for replication.
    if(net::net_register_identity(w.ecs,&w.network_identity)!=ecs::ECS_OK||
       ecs::ecs_require(w.ecs,w.map_object,w.network_identity)!=ecs::ECS_OK||
       ecs::ecs_require(w.ecs,w.player,w.network_identity)!=ecs::ECS_OK||
       ecs::ecs_require(w.ecs,w.prefab,w.network_identity)!=ecs::ECS_OK){free(index->entries);free(index);return false;}
    w.identities=index;return true;
}
void world_identity_destroy(World &w){if(w.identities){free(w.identities->entries);free(w.identities);w.identities=nullptr;}}
bool world_identity_enabled(const World &w){return w.identities&&w.identities->valid;}
uint32_t world_identity_reserved(const World &w){return w.identities?w.identities->reserved:0;}
bool world_identity_reservation_room(const World &w,uint32_t count,uint32_t credit,ecs::EcsEntity retiring){
    if(!w.identities)return !count&&!credit;
    const auto &index=*w.identities;
    if(!index.valid||credit>index.reserved)return false;
    const uint64_t required=uint64_t(index.reserved-credit)+count;
    const uint64_t reusable=uint64_t(ecs::ecs_available_entities(w.ecs))+
        (retiring.generation&&retiring.generation!=UINT32_MAX&&ecs::ecs_alive(w.ecs,retiring));
    return required<=reusable&&required<=UINT64_MAX-index.issued;
}
void world_identity_reservation_add(World &w){
    assert(w.identities&&world_identity_reservation_room(w,1));
    ++w.identities->reserved;
}
void world_identity_reservation_remove(World &w){
    assert(w.identities&&w.identities->reserved);
    --w.identities->reserved;
}
bool world_identity_prepare(World &w,uint32_t count,uint32_t credit){
    if(!w.identities)return !credit;
    auto &index=*w.identities;
    if(!world_identity_reservation_room(w,count,credit)||count>index.capacity/2)return false;
    if(count>index.capacity/2-index.used&&!rebuild(w))return false;
    return count<=index.capacity/2-index.used;
}
bool world_identity_can_publish(const World &w,const ecs::EcsEntity *entities,uint32_t count,uint32_t credit){
    if(!w.identities)return !credit;
    const auto &index=*w.identities;
    if(!index.valid||(count&&!entities)||credit>index.reserved||
       uint64_t(index.reserved-credit)+count>UINT64_MAX-index.issued||
       index.reserved-credit>ecs::ecs_available_entities(w.ecs)||count>index.capacity/2-index.used)return false;
    // Internal callers pass unique entities from one successful ECS spawn.
    // No structural or identity mutation is allowed in subsequent setup.
    for(uint32_t i=0;i<count;++i){const auto *id=identity(w,entities[i]);if(!id||id->id)return false;}
    return true;
}
bool world_identity_publish(World &w,const ecs::EcsEntity *entities,uint32_t count,uint32_t credit){
    if(!w.identities)return !credit;
    if(!world_identity_can_publish(w,entities,count,credit))return false;
    auto &index=*w.identities;
    // All capacity and component existence were preflighted. Writes are
    // nonstructural and no allocation can occur. A trusted invariant breach
    // fails closed and stops the caller rather than returning an invalid ID.
    for(uint32_t i=0;i<count;++i){
        auto *id=static_cast<net::NetworkIdentity *>(ecs::ecs_get(w.ecs,entities[i],w.network_identity));
        if(!id||id->id||!insert(index,index.issued+1,entities[i])){index.valid=false;return false;}
        id->id=++index.issued;
    }
    return true;
}
uint64_t world_identity(const World &w,ecs::EcsEntity e){
    if(!world_identity_enabled(w))return 0;
    const auto *id=identity(w,e);if(!id||!id->id)return 0;
    const auto *entry=slot(*w.identities,id->id);
    return entry&&entry->id==id->id&&entry->entity==e?id->id:0;
}
uint64_t world_arbitration_key(const World &w,ecs::EcsEntity e){
    if(!w.identities)return (uint64_t(e.index)<<32)|e.generation;
    if(!world_identity_enabled(w))return 0;
    // Trusted native owner-thread command path. The identity index was
    // validated on publication/restore; do not hash a handle again here.
    const auto *id=identity(w,e);return id?id->id:0;
}
ecs::EcsEntity world_resolve_identity(const World &w,uint64_t id){
    if(!world_identity_enabled(w)||!id)return {};
    const auto *entry=slot(*w.identities,id);
    if(!entry||entry->id!=id)return {};
    const auto *value=identity(w,entry->entity);
    return value&&value->id==id?entry->entity:ecs::EcsEntity{};
}
bool world_identity_collect(const World &w,ecsdb::SnapshotEntity *rows,uint32_t capacity,
                            uint32_t *count,uint64_t *issued){
    if(count)*count=0;
    if(issued)*issued=0;
    if(!count||!issued||!world_identity_enabled(w)||(capacity&&!rows))return false;
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus status{};uint32_t n=0;
    if(ecs::ecs_query_begin(w.ecs,{&w.network_identity,1},{},&q)!=ecs::ECS_OK)return false;
    while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        if(b.count>capacity-n)return false;
        for(uint32_t i=0;i<b.count;++i){
            const auto entity=b.entities[i];const auto id=world_identity(w,entity);
            if(!id)return false;
            rows[n++]={id,entity};
        }
    }
    if(status!=ecs::ECS_END)return false;
    algorithm::heap_sort(rows,n,[](const auto &a,const auto &b){return a.id<b.id;});
    for(uint32_t i=1;i<n;++i)if(rows[i-1].id>=rows[i].id)return false;
    *count=n;*issued=w.identities->issued;return true;
}
bool world_identity_restore(World &w,const ecsdb::SnapshotEntity *rows,uint32_t count,
                            uint64_t issued,uint64_t *scratch,size_t words){
    if(!world_identity_enabled(w)||w.identities->reserved||w.placement_batch_active||(count&&!rows)||
       count>w.max_entities||count>w.identities->capacity/2)return false;
    const size_t need=size_t(w.max_entities)/64+(w.max_entities%64!=0);
    if(!scratch||words<need)return false;
    memset(scratch,0,need*sizeof(*scratch));
    uint64_t previous=0;
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];const auto e=r.entity;
        if(!r.id||r.id<=previous||r.id>issued||!e.generation||e.index>=w.max_entities||
           !ecs::ecs_get(w.ecs,e,w.network_identity))return false;
        previous=r.id;
        const uint64_t bit=UINT64_C(1)<<(e.index%64);
        if(scratch[e.index/64]&bit)return false;
        scratch[e.index/64]|=bit;
    }
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus status{};uint32_t visited=0;
    if(ecs::ecs_query_begin(w.ecs,{&w.network_identity,1},{},&q)!=ecs::ECS_OK)return false;
    while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        if(b.count>count-visited)return false;
        for(uint32_t i=0;i<b.count;++i){const auto e=b.entities[i];
            if(e.index>=w.max_entities||!(scratch[e.index/64]&(UINT64_C(1)<<(e.index%64))))return false;
        }
        visited+=b.count;
    }
    if(status!=ecs::ECS_END||visited!=count)return false;
    // No callbacks, structural operations or allocations after validation:
    // existing native component addresses and bounded unique hash insertions
    // are guaranteed by the owner-thread contract and complete preflight.
    auto &index=*w.identities;
    index.valid=false;index.used=0;index.issued=issued;
    memset(index.entries,0,index.capacity*sizeof(Entry));
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];auto *native=static_cast<net::NetworkIdentity *>(ecs::ecs_get(w.ecs,r.entity,w.network_identity));
        if(!native||!insert(index,r.id,r.entity))return false;
        native->id=r.id;
    }
    index.valid=true;return true;
}
} // namespace veingine::examples::veinbash
