#include "veingine/net/prediction.hpp"
#include "veingine/memory/byte_range.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::net {
struct PredictionHistory {
    PredictionConfig config;
    size_t allocated;
    uint32_t head,count;
    uint64_t last_input,acknowledged,last_snapshot;
    bool busy;
};
namespace {
using memory::ByteRange;
bool alignment_valid(size_t a){return a&&!(a&(a-1));}
bool aligned(const void *p,size_t a){return p&&!(reinterpret_cast<uintptr_t>(p)&(a-1));}
uint8_t *input_data(PredictionHistory &h,uint32_t offset){
    const auto index=(uint64_t(h.head)+offset)%h.config.capacity;
    return reinterpret_cast<uint8_t *>(&h+1)+size_t(index)*h.config.input_bytes;
}
bool buffers_valid(const PredictionHistory &h,const PredictionBuffers &b,const void *data,size_t bytes){
    const auto &c=h.config;
    if(b.predicted_capacity<c.state_bytes||b.scratch_capacity<c.state_bytes||
       !aligned(b.predicted,c.state_alignment)||!aligned(b.scratch,c.state_alignment))return false;
    ByteRange ranges[4]{};
    if(!memory::byte_range(&h,h.allocated,&ranges[0])||!memory::byte_range(b.predicted,c.state_bytes,&ranges[1])||
       !memory::byte_range(b.scratch,c.state_bytes,&ranges[2])||!memory::byte_range(data,bytes,&ranges[3]))return false;
    for(size_t i=0;i<sizeof(ranges)/sizeof(*ranges);++i)
        for(size_t j=0;j<i;++j)if(!memory::disjoint(ranges[i],ranges[j]))return false;
    return true;
}
bool invoke(PredictionStep step,void *state,const void *input,size_t bytes,uint64_t sequence,void *ctx){
    try{return step(state,input,bytes,sequence,ctx);}catch(...){return false;}
}
}
PredictionHistory *prediction_create(PredictionConfig c){
    if(!c.capacity||!c.input_bytes||!c.state_bytes||!alignment_valid(c.state_alignment)||
       c.max_history_bytes<sizeof(PredictionHistory)||
       c.capacity>(c.max_history_bytes-sizeof(PredictionHistory))/c.input_bytes||
       c.state_bytes>size_t(PTRDIFF_MAX)||c.state_alignment>size_t(PTRDIFF_MAX))return nullptr;
    const size_t bytes=sizeof(PredictionHistory)+size_t(c.capacity)*c.input_bytes;
    if(bytes>size_t(PTRDIFF_MAX))return nullptr;
    auto *h=static_cast<PredictionHistory *>(malloc(bytes));if(!h)return nullptr;
    *h={c,bytes,0,0,0,0,0,false};return h;
}
bool prediction_destroy(PredictionHistory *h){if(h&&h->busy)return false;free(h);return true;}
PredictionStats prediction_stats(const PredictionHistory *h){
    return h?PredictionStats{h->allocated,h->config.capacity,h->count,h->last_input,h->acknowledged,h->last_snapshot}:PredictionStats{};
}
bool prediction_input(const PredictionHistory *h,uint64_t seq,const void **out,size_t *bytes){
    if(out)*out=nullptr;
    if(bytes)*bytes=0;
    if(!h||!out||!bytes||h->busy||seq<=h->acknowledged||seq>h->last_input)return false;
    const auto offset=seq-h->acknowledged-1;
    if(offset>=h->count)return false;
    const auto idx=(uint64_t(h->head)+offset)%h->config.capacity;
    *out=reinterpret_cast<const uint8_t *>(h+1)+size_t(idx)*h->config.input_bytes;
    *bytes=h->config.input_bytes;return true;
}
bool prediction_reset(PredictionHistory *h,uint64_t ack,uint64_t snapshot){
    if(!h||h->busy)return false;
    h->head=h->count=0;h->last_input=h->acknowledged=ack;h->last_snapshot=snapshot;return true;
}
PredictionStatus prediction_push(PredictionHistory *h,uint64_t seq,const void *input,size_t bytes,const PredictionBuffers &b,PredictionStep step,void *ctx){
    if(!h||!step||!seq)return PREDICTION_INVALID;
    if(h->busy)return PREDICTION_BUSY;
    if(seq<=h->last_input)return PREDICTION_STALE;
    if(seq-h->last_input!=1||bytes!=h->config.input_bytes||!buffers_valid(*h,b,input,bytes))return PREDICTION_INVALID;
    if(h->count==h->config.capacity)return PREDICTION_LIMIT;
    memcpy(b.scratch,b.predicted,h->config.state_bytes);
    h->busy=true;const bool ok=invoke(step,b.scratch,input,bytes,seq,ctx);h->busy=false;
    if(!ok)return PREDICTION_REJECTED;
    memcpy(input_data(*h,h->count),input,bytes);memcpy(b.predicted,b.scratch,h->config.state_bytes);
    ++h->count;h->last_input=seq;return PREDICTION_OK;
}
PredictionStatus prediction_reconcile(PredictionHistory *h,uint64_t snapshot,uint64_t ack,const void *authority,size_t bytes,
                                      const PredictionBuffers &b,PredictionStep step,void *ctx){
    if(!h||!step||!snapshot)return PREDICTION_INVALID;
    if(h->busy)return PREDICTION_BUSY;
    if(snapshot<=h->last_snapshot||ack<h->acknowledged)return PREDICTION_STALE;
    if(ack>h->last_input||bytes!=h->config.state_bytes||!aligned(authority,h->config.state_alignment)||
       !buffers_valid(*h,b,authority,bytes))return PREDICTION_INVALID;
    const uint64_t consumed=ack-h->acknowledged;
    if(consumed>h->count)return PREDICTION_INVALID;
    memcpy(b.scratch,authority,bytes);
    h->busy=true;
    for(uint32_t i=uint32_t(consumed);i<h->count;++i){
        if(!invoke(step,b.scratch,input_data(*h,i),h->config.input_bytes,h->acknowledged+uint64_t(i)+1,ctx)){
            h->busy=false;return PREDICTION_REJECTED;
        }
    }
    h->busy=false;
    memcpy(b.predicted,b.scratch,bytes);
    h->head=uint32_t((uint64_t(h->head)+consumed)%h->config.capacity);h->count-=uint32_t(consumed);
    h->acknowledged=ack;h->last_snapshot=snapshot;return PREDICTION_OK;
}
}
