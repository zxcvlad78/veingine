#pragma once
#include "projection.hpp"
namespace veingine::examples::veinbash::server {
// Every application frame is independently bounded. All chunks in one logical
// snapshot share immutable identity; the existing logical ECSDB codec is unchanged.
struct ProjectionChunk {uint64_t call,tick,ordinal,processed_order;uint32_t total,offset,index,count;};
inline constexpr size_t projection_chunk_header_bytes=4*sizeof(uint64_t)+4*sizeof(uint32_t);
inline constexpr size_t projection_chunk_payload_limit=projection_wire_limit-projection_chunk_header_bytes;
uint32_t projection_chunk_count(uint32_t logical_bytes);
bool projection_chunk_write(const ProjectionChunk &,const uint8_t *logical,size_t logical_size,void *frame,size_t frame_capacity,size_t *written);
bool projection_chunk_read(const void *frame,size_t frame_size,ProjectionChunk *,const uint8_t **payload,size_t *payload_bytes);
}
