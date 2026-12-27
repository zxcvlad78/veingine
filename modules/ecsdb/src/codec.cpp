#include "detail.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
namespace veingine::ecsdb {
namespace {
constexpr uint32_t version=1;
constexpr size_t header_size=4+8+4;
// A fixed 256-byte stack budget; larger compositions use the original
// complete registry traversal, never a limit on supported component types.
constexpr uint32_t projection_capacity=64;
// Full scan wins for small catalogs and dense compositions; bound both
// the number of projected IDs and the cost of foreign active sparse pools.
constexpr uint32_t scan_threshold=16;
template<typename Next,typename Present,typename Value>
EncodeStatus encode(const Database *d,Next next,Present present,Value value,void *wire,size_t capacity,size_t *written){
    if(written)*written=0;
    if(!d||!wire||!written)return EncodeStatus::invalid;
    if(capacity<header_size)return EncodeStatus::limit;
    auto *p=static_cast<uint8_t *>(wire);wire_put(p,version,4);wire_put(p+4,database_signature(d),8);
    size_t pos=header_size;uint32_t count=0;
    for(uint32_t i=next();i!=UINT32_MAX;i=next()){
        const auto &e=*schema::registry_entry(d,i);if(!present(i,e))continue;
        if(capacity-pos<4||e.wire_size>capacity-pos-4)return EncodeStatus::limit;
        wire_put(p+pos,i,4);pos+=4;
        if(!schema::registry_wire_encode(e,value(i,e),p+pos,e.wire_size))return EncodeStatus::invalid;
        pos+=e.wire_size;++count;
    }
    wire_put(p+12,count,4);*written=pos;return EncodeStatus::ok;
}
}
EncodeStatus entity_encode_status(const Database *d,ecs::EcsEntity entity,void *wire,size_t capacity,size_t *written){
    if(written)*written=0;
    auto *world=schema::registry_world(d);if(!world||!ecs::ecs_alive(world,entity))return EncodeStatus::invalid;
    const auto value=[&](uint32_t,const Entry &e){return ecs::ecs_get_const(world,entity,e.binding.component);};
    const uint32_t total=database_count(d);
    if(total>scan_threshold&&wire&&written&&capacity>=header_size){
        ecs::EcsComponent ids[projection_capacity];
        uint32_t count{};
        const uint32_t budget=total/4<projection_capacity?total/4:projection_capacity;
        if(ecs::ecs_entity_components(world,entity,ids,budget,total/2,&count)==ecs::ECS_OK){
            uint32_t mapped=0;
            for(uint32_t i=0;i<count;++i){
                const auto *entry=schema::registry_find_component(d,ids[i]);
                if(!entry)continue;
                // Compact and insertion-sort canonical ordinals in the same
                // bounded buffer; native IDs need not follow wire order.
                const uint32_t ordinal=schema::registry_index(d,entry);
                uint32_t j=mapped;
                while(j&&ids[j-1]>ordinal){ids[j]=ids[j-1];--j;}
                ids[j]=ordinal;++mapped;
            }
            uint32_t cursor=0;
            return encode(d,[&](){return cursor<mapped?ids[cursor++]:UINT32_MAX;},
                [](uint32_t,const Entry &){return true;},value,wire,capacity,written);
        }
    }
    uint32_t cursor=0;
    return encode(d,[&](){return cursor<total?cursor++:UINT32_MAX;},
        [&](uint32_t,const Entry &e){return ecs::ecs_has(world,entity,e.binding.component);},value,wire,capacity,written);
}
bool entity_encode(const Database *d,ecs::EcsEntity entity,void *wire,size_t capacity,size_t *written){
    return entity_encode_status(d,entity,wire,capacity,written)==EncodeStatus::ok;
}
EncodeStatus draft_encode_status(const Draft *a,void *wire,size_t capacity,size_t *written){
    if(written)*written=0;
    if(!a)return EncodeStatus::invalid;
    PresenceCursor cursor{a,0,0};
    return encode(a->db,[&](){return next_present(cursor);},[](uint32_t,const Entry &){return true;},
        [&](uint32_t,const Entry &e)->const void *{return e.binding.schema->storage.size?a->bytes+e.native_offset:nullptr;},wire,capacity,written);
}
bool draft_encode(const Draft *a,void *wire,size_t capacity,size_t *written){return draft_encode_status(a,wire,capacity,written)==EncodeStatus::ok;}
bool draft_decode(Draft *a,const void *wire,size_t size){
    if(!a)return false;
    draft_reset(a);
    if(!wire||size<header_size)return false;
    const auto *p=static_cast<const uint8_t *>(wire);const auto *d=a->db;
    if(wire_get(p,4)!=version||wire_get(p+4,8)!=database_signature(d))return false;
    const auto count=wire_get(p+12,4),total=uint64_t(database_count(d));if(count>total)return false;
    size_t pos=header_size;uint32_t last=0;
    for(uint64_t j=0;j<count;++j){
        if(size-pos<4){draft_reset(a);return false;}
        const auto i=uint32_t(wire_get(p+pos,4));pos+=4;
        if(i>=total||(j&&i<=last)){draft_reset(a);return false;}last=i;
        const auto &e=*schema::registry_entry(d,i);
        if(e.wire_size>size-pos||!draft_add_entry(a,&e)||!schema::registry_wire_decode(e,p+pos,e.wire_size,a->bytes+e.native_offset)||
           !schema::schema_value_valid(*e.binding.schema,e.binding.schema->storage.size?a->bytes+e.native_offset:nullptr)){
            draft_reset(a);return false;
        }
        pos+=e.wire_size;
    }
    if(pos!=size){draft_reset(a);return false;}
    return true;
}
} // namespace veingine::ecsdb
