#include "projection_client.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::server {
namespace {
bool same(session::NetPeerId a,session::NetPeerId b){return a.generation&&a.slot==b.slot&&a.generation==b.generation;}
bool failure(ProjectionInbox *i){if(i)i->faulted=true;return false;}
void reset(ProjectionInbox &i){i.call={};i.first={};i.size=0;i.next=0;}
bool identity(const ProjectionChunk &a,const ProjectionChunk &b){return a.call==b.call&&a.tick==b.tick&&a.ordinal==b.ordinal&&a.processed_order==b.processed_order&&a.total==b.total&&a.count==b.count;}
}
void projection_inbox_destroy(ProjectionInbox *i){if(i){free(i->bytes);*i={};}}
bool projection_inbox_begin(ProjectionInbox *i,session::NetPeerId peer,rpc::RpcCallId call,ProjectionLimits limits){
    if(!i||i->faulted||i->call.value||!peer.generation||!call.value||!projection_limits_valid(limits))return false;
    if(i->capacity>limits.logical_bytes){free(i->bytes);i->bytes=nullptr;i->capacity=0;}
    reset(*i);i->peer=peer;i->call=call;i->limits=limits;return true;
}
bool projection_inbox_frame(ProjectionInbox *i,const rpc::TypedEvent &e){
    const auto &s=e.transport.session;const auto &m=s.message;ProjectionChunk h{};const uint8_t *payload{};size_t count{};
    if(!i||i->faulted||!i->call.value||!same(i->peer,e.transport.peer)||!same(i->peer,s.peer)||
       e.transport.kind!=rpc::rpc_session_event||s.kind!=session::net_session_message||
       m.channel!=projection_channel||m.type!=projection_type||!projection_chunk_read(m.data,m.size,&h,&payload,&count)||
       h.call!=i->call.value||h.total>i->limits.logical_bytes||h.index!=i->next||h.offset!=i->size)return failure(i);
    if(!i->next){
        if(h.total>i->capacity){auto *bytes=static_cast<uint8_t *>(realloc(i->bytes,h.total));if(!bytes)return failure(i);i->bytes=bytes;i->capacity=h.total;}
        i->first=h;
    }else if(!identity(i->first,h))return failure(i);
    if(i->next>=h.count||count>h.total-i->size||count>i->capacity-i->size)return failure(i);
    memcpy(i->bytes+i->size,payload,count);i->size+=count;++i->next;return true;
}
ProjectionReceive projection_inbox_finish(ProjectionInbox *i,Projection *p,const rpc::TypedEvent &e){
    auto fault=[&](){failure(i);return ProjectionReceive::fault;};
    if(!i||i->faulted||!i->call.value||!same(i->peer,e.transport.peer)||e.transport.kind!=rpc::rpc_response||
       i->call.value!=e.transport.call.value||!e.valid||!e.method||strcmp(e.method->key,snapshot_method))return fault();
    if(e.transport.status!=rpc::rpc_success){if(i->size||i->next||e.value)return fault();reset(*i);return ProjectionReceive::rejected;}
    if(!e.value)return fault();
    const auto &a=*static_cast<const SnapshotReply *>(e.value);const auto &h=i->first;
    if(!i->size||i->next!=h.count||i->size!=h.total||a.bytes!=h.total||a.chunks!=h.count||
       a.tick!=h.tick||a.ordinal!=h.ordinal||a.processed_order!=h.processed_order||
       !projection_apply(p,i->bytes,i->size,a.tick,a.ordinal,a.processed_order))return fault();
    reset(*i);return ProjectionReceive::committed;
}
}
