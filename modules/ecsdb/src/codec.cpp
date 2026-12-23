#include "detail.hpp"
#include "veingine/ecs/component.hpp"
namespace veingine::ecsdb {
namespace {
// Payload version is a format constant, not an ECS type or a project ID.
constexpr uint32_t version=1;
constexpr size_t header_size=4+8+4;
void put(uint8_t *p,uint64_t v,size_t n){for(size_t i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
uint64_t get(const uint8_t *p,size_t n){uint64_t v=0;for(size_t i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
}
bool entity_encode(const Database *d,ecs::EcsEntity entity,void *wire,size_t capacity,size_t *written){
    if(written)*written=0;
    if(!d||!wire||!written||capacity<header_size||!ecs::ecs_alive(d->world,entity))return false;
    auto *p=static_cast<uint8_t *>(wire);put(p,version,4);put(p+4,d->signature,8);
    size_t pos=header_size;uint32_t count=0;
    for(uint32_t i=0;i<d->count;++i){
        const auto &e=d->entries[i];if(!ecs::ecs_has(d->world,entity,e.binding.component))continue;
        if(capacity-pos<4||e.wire_size>capacity-pos-4)return false;
        put(p+pos,i,4);pos+=4;
        if(!schema::schema_wire_encode(*e.binding.schema,ecs::ecs_get_const(d->world,entity,e.binding.component),p+pos,e.wire_size))return false;
        pos+=e.wire_size;++count;
    }
    put(p+12,count,4);*written=pos;return true;
}
bool draft_decode(Draft *a,const void *wire,size_t size){
    if(!a)return false;
    draft_reset(a);
    if(!wire||size<header_size)return false;
    const auto *p=static_cast<const uint8_t *>(wire);const auto &d=*a->db;
    if(get(p,4)!=version||get(p+4,8)!=d.signature)return false;
    const auto count=get(p+12,4);if(count>d.count)return false;
    size_t pos=header_size;uint32_t last=0;
    for(uint64_t j=0;j<count;++j){
        if(size-pos<4){draft_reset(a);return false;}
        const auto i=uint32_t(get(p+pos,4));pos+=4;
        if(i>=d.count||(j&&i<=last)){draft_reset(a);return false;}last=i;
        const auto &e=d.entries[i];
        if(e.wire_size>size-pos||!draft_add_entry(a,&e)||!schema::schema_wire_decode(*e.binding.schema,p+pos,e.wire_size,a->bytes+e.offset)||
           !schema::schema_value_valid(*e.binding.schema,e.binding.schema->storage.size?a->bytes+e.offset:nullptr)){
            draft_reset(a);return false;
        }
        pos+=e.wire_size;
    }
    if(pos!=size){draft_reset(a);return false;}
    return true;
}
} // namespace veingine::ecsdb
