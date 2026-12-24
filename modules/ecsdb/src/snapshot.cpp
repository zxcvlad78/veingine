#include "veingine/ecsdb/snapshot.hpp"
#include "detail.hpp"
#include <string.h>

namespace veingine::ecsdb {
namespace {
constexpr uint8_t magic[]{'V','D','B','S','N','A','P',0};
constexpr uint32_t version=1;
// Wire widths are fixed protocol constants, independent of host ABI.
constexpr size_t version_pos=sizeof(magic),schema_pos=version_pos+4,content_pos=schema_pos+8,
                 tick_pos=content_pos+8,count_pos=tick_pos+8,header_bytes=count_pos+4,row_bytes=8+4;
SnapshotStatus walk(Draft *draft,const uint8_t *p,size_t size,uint32_t count,SnapshotVisit visit,void *context){
    size_t pos=header_bytes;uint64_t previous=0;
    for(uint32_t i=0;i<count;++i){
        if(size-pos<row_bytes)return SNAPSHOT_INVALID;
        const uint64_t id=wire_get(p+pos,8);const size_t bytes=size_t(wire_get(p+pos+8,4));pos+=row_bytes;
        if(id<=previous||bytes>size-pos||!draft_decode(draft,p+pos,bytes))return SNAPSHOT_INVALID;
        if(visit&&!visit(id,draft,context))return SNAPSHOT_VISITOR_REJECTED;
        previous=id;pos+=bytes;
    }
    return pos==size?SNAPSHOT_OK:SNAPSHOT_INVALID;
}
template<typename Encode> SnapshotStatus encode_rows(const Database *db,uint64_t content_signature,uint64_t tick,
                               const SnapshotEntity *entities,uint32_t count,void *wire,size_t capacity,size_t *written,Encode encode){
    if(written)*written=0;
    if(!db||!content_signature||(count&&!entities)||!wire||!written)return SNAPSHOT_INVALID;
    if(capacity<header_bytes||uint64_t(count)>(capacity-header_bytes)/row_bytes)return SNAPSHOT_LIMIT;
    uint64_t previous=0;
    for(uint32_t i=0;i<count;++i){if(entities[i].id<=previous)return SNAPSHOT_INVALID;previous=entities[i].id;}
    auto *p=static_cast<uint8_t *>(wire);
    memcpy(p,magic,sizeof(magic));wire_put(p+version_pos,version,4);wire_put(p+schema_pos,database_signature(db),8);
    wire_put(p+content_pos,content_signature,8);wire_put(p+tick_pos,tick,8);wire_put(p+count_pos,count,4);
    size_t pos=header_bytes;
    for(uint32_t i=0;i<count;++i){
        if(capacity-pos<row_bytes)return SNAPSHOT_LIMIT;
        size_t bytes=0;const size_t available=capacity-pos-row_bytes;
        const size_t bounded=available<UINT32_MAX?available:UINT32_MAX;
        // Same ECSDB encoder, with internal capacity/error classification.
        const auto status=encode(entities[i],p+pos+row_bytes,bounded,&bytes);
        if(status!=EncodeStatus::ok)return status==EncodeStatus::limit?SNAPSHOT_LIMIT:SNAPSHOT_INVALID;
        if(bytes>bounded)return SNAPSHOT_INVALID;
        wire_put(p+pos,entities[i].id,8);wire_put(p+pos+8,bytes,4);pos+=row_bytes+bytes;
    }
    *written=pos;return SNAPSHOT_OK;
}
}
SnapshotStatus snapshot_encode(const Database *db,uint64_t content_signature,uint64_t tick,
                               const SnapshotEntity *entities,uint32_t count,void *wire,size_t capacity,size_t *written){
    if(!schema::registry_world(db)){if(written)*written=0;return SNAPSHOT_INVALID;}
    return encode_rows(db,content_signature,tick,entities,count,wire,capacity,written,
        [&](const SnapshotEntity &row,void *out,size_t bytes,size_t *n){return entity_encode_status(db,row.entity,out,bytes,n);});
}
SnapshotStatus snapshot_encode_drafts(Draft *draft,uint64_t content_signature,uint64_t tick,
    const SnapshotEntity *entities,uint32_t count,SnapshotPopulate populate,void *context,void *wire,size_t capacity,size_t *written){
    if(!draft||!populate){if(written)*written=0;return SNAPSHOT_INVALID;}
    const auto status=encode_rows(draft->db,content_signature,tick,entities,count,wire,capacity,written,
        [&](const SnapshotEntity &row,void *out,size_t bytes,size_t *n){draft_reset(draft);
            if(!populate(draft,row,context))return EncodeStatus::invalid;
            return draft_encode_status(draft,out,bytes,n);});
    draft_reset(draft);return status;
}
SnapshotStatus snapshot_visit(Draft *draft,const void *wire,size_t size,uint64_t expected_signature,
                              uint32_t max_entities,SnapshotVisit visit,void *context,SnapshotMetadata *out){
    if(!draft)return SNAPSHOT_INVALID;
    draft_reset(draft);
    if(!wire||!expected_signature||size<header_bytes)return SNAPSHOT_INVALID;
    const auto *p=static_cast<const uint8_t *>(wire);
    if(memcmp(p,magic,sizeof(magic))||wire_get(p+version_pos,4)!=version||
       wire_get(p+schema_pos,8)!=database_signature(draft->db)||wire_get(p+content_pos,8)!=expected_signature)return SNAPSHOT_INVALID;
    const auto count=uint32_t(wire_get(p+count_pos,4));
    if(count>max_entities)return SNAPSHOT_LIMIT;
    if(uint64_t(count)>(size-header_bytes)/row_bytes)return SNAPSHOT_INVALID;
    auto status=walk(draft,p,size,count,nullptr,nullptr);
    if(status==SNAPSHOT_OK&&visit)status=walk(draft,p,size,count,visit,context);
    draft_reset(draft);
    if(status==SNAPSHOT_OK&&out)*out={expected_signature,wire_get(p+tick_pos,8),count};
    return status;
}
}
