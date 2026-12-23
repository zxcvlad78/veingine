#include "detail.hpp"
#include "veingine/ecs/component.hpp"
namespace veingine::ecsdb {
namespace {
constexpr uint32_t version=1;
constexpr size_t header_size=4+8+4;
void put(uint8_t *p,uint64_t v,size_t n){for(size_t i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
uint64_t get(const uint8_t *p,size_t n){uint64_t v=0;for(size_t i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
template<typename Present,typename Value> bool encode(const Database *d,Present present,Value value,void *wire,size_t capacity,size_t *written){
    if(written)*written=0;
    if(!d||!wire||!written||capacity<header_size)return false;
    auto *p=static_cast<uint8_t *>(wire);put(p,version,4);put(p+4,database_signature(d),8);
    size_t pos=header_size;uint32_t count=0;
    for(uint32_t i=0;i<database_count(d);++i){
        const auto &e=*schema::registry_entry(d,i);if(!present(i,e))continue;
        if(capacity-pos<4||e.wire_size>capacity-pos-4)return false;
        put(p+pos,i,4);pos+=4;
        if(!schema::schema_wire_encode(*e.binding.schema,value(i,e),p+pos,e.wire_size))return false;
        pos+=e.wire_size;++count;
    }
    put(p+12,count,4);*written=pos;return true;
}
}
bool entity_encode(const Database *d,ecs::EcsEntity entity,void *wire,size_t capacity,size_t *written){
    if(written)*written=0;
    auto *world=schema::registry_world(d);if(!world||!ecs::ecs_alive(world,entity))return false;
    return encode(d,[&](uint32_t,const Entry &e){return ecs::ecs_has(world,entity,e.binding.component);},
        [&](uint32_t,const Entry &e){return ecs::ecs_get_const(world,entity,e.binding.component);},wire,capacity,written);
}
bool draft_encode(const Draft *a,void *wire,size_t capacity,size_t *written){
    if(written)*written=0;
    if(!a)return false;
    return encode(a->db,[&](uint32_t i,const Entry &){return a->present[i]!=0;},
        [&](uint32_t,const Entry &e)->const void *{return e.binding.schema->storage.size?a->bytes+e.native_offset:nullptr;},wire,capacity,written);
}
bool draft_decode(Draft *a,const void *wire,size_t size){
    if(!a)return false;
    draft_reset(a);
    if(!wire||size<header_size)return false;
    const auto *p=static_cast<const uint8_t *>(wire);const auto *d=a->db;
    if(get(p,4)!=version||get(p+4,8)!=database_signature(d))return false;
    const auto count=get(p+12,4),total=uint64_t(database_count(d));if(count>total)return false;
    size_t pos=header_size;uint32_t last=0;
    for(uint64_t j=0;j<count;++j){
        if(size-pos<4){draft_reset(a);return false;}
        const auto i=uint32_t(get(p+pos,4));pos+=4;
        if(i>=total||(j&&i<=last)){draft_reset(a);return false;}last=i;
        const auto &e=*schema::registry_entry(d,i);
        if(e.wire_size>size-pos||!draft_add_entry(a,&e)||!schema::schema_wire_decode(*e.binding.schema,p+pos,e.wire_size,a->bytes+e.native_offset)||
           !schema::schema_value_valid(*e.binding.schema,e.binding.schema->storage.size?a->bytes+e.native_offset:nullptr)){
            draft_reset(a);return false;
        }
        pos+=e.wire_size;
    }
    if(pos!=size){draft_reset(a);return false;}
    return true;
}
} // namespace veingine::ecsdb
