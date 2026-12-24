#include "projection_chunk.hpp"
#include <string.h>
namespace veingine::examples::veinbash::server {
namespace {
using schema::Property;using schema::PropertyType;
constexpr Property fields[]{
    {"call","Snapshot RPC call",PropertyType::u64,offsetof(ProjectionChunk,call),0},
    {"tick","Captured authority tick",PropertyType::u64,offsetof(ProjectionChunk,tick),0},
    {"ordinal","Snapshot ordinal",PropertyType::u64,offsetof(ProjectionChunk,ordinal),0},
    {"processed_order","Captured order watermark",PropertyType::u64,offsetof(ProjectionChunk,processed_order),0},
    {"total","Logical encoded bytes",PropertyType::u32,offsetof(ProjectionChunk,total),0},
    {"offset","Logical payload offset",PropertyType::u32,offsetof(ProjectionChunk,offset),0},
    {"index","Sequential chunk index",PropertyType::u32,offsetof(ProjectionChunk,index),0},
    {"count","Canonical chunk count",PropertyType::u32,offsetof(ProjectionChunk,count),0}};
constexpr schema::Schema header{"veinbash.snapshot.chunk","Immutable logical snapshot chunk",fields,nullptr,
    {sizeof(ProjectionChunk),alignof(ProjectionChunk),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false};
bool payload_size(const ProjectionChunk &h,size_t *out){
    if(!out||!h.call||!h.ordinal||!h.total||h.count!=projection_chunk_count(h.total)||h.index>=h.count||
       uint64_t(h.index)*projection_chunk_payload_limit!=h.offset||h.offset>=h.total)return false;
    const size_t remaining=h.total-h.offset;*out=remaining<projection_chunk_payload_limit?remaining:projection_chunk_payload_limit;return true;
}
}
uint32_t projection_chunk_count(uint32_t bytes){return bytes?1+uint32_t((bytes-1)/projection_chunk_payload_limit):0;}
bool projection_chunk_write(const ProjectionChunk &h,const uint8_t *logical,size_t logical_size,void *frame,size_t capacity,size_t *written){
    if(!written)return false;
    *written=0;size_t payload{},prefix{};
    if(!logical||!frame||logical_size!=h.total||!payload_size(h,&payload)||
       !schema::schema_wire_size(header,&prefix)||prefix!=projection_chunk_header_bytes||capacity<prefix||payload>capacity-prefix)return false;
    auto *out=static_cast<uint8_t *>(frame);
    if(!schema::schema_wire_encode(header,&h,out,prefix))return false;
    memcpy(out+prefix,logical+h.offset,payload);*written=prefix+payload;return true;
}
bool projection_chunk_read(const void *frame,size_t size,ProjectionChunk *h,const uint8_t **payload,size_t *payload_bytes){
    if(!h||!payload||!payload_bytes)return false;
    *h={};*payload=nullptr;*payload_bytes=0;size_t prefix{},expected{};
    ProjectionChunk candidate{};
    if(!frame||size>projection_wire_limit||!schema::schema_wire_size(header,&prefix)||prefix!=projection_chunk_header_bytes||size<=prefix||
       !schema::schema_wire_decode(header,frame,prefix,&candidate)||!payload_size(candidate,&expected)||expected!=size-prefix)return false;
    *h=candidate;*payload=static_cast<const uint8_t *>(frame)+prefix;*payload_bytes=expected;return true;
}
}
