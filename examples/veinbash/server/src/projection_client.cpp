#include "projection_client.hpp"
#include <string.h>
namespace veingine::examples::veinbash::server {
namespace {
bool same(session::NetPeerId a,session::NetPeerId b){return a.generation&&a.slot==b.slot&&a.generation==b.generation;}
bool failure(ProjectionInbox *i){if(i)i->faulted=true;return false;}
}
bool projection_inbox_begin(ProjectionInbox *i,session::NetPeerId peer,rpc::RpcCallId call){
    if(!i||i->faulted||i->call.value||!peer.generation||!call.value)return false;
    i->peer=peer;i->call=call;i->size=0;return true;
}
bool projection_inbox_frame(ProjectionInbox *i,const rpc::TypedEvent &e){
    const auto &s=e.transport.session;const auto &m=s.message;
    if(!i||i->faulted||!i->call.value||i->size||!same(i->peer,e.transport.peer)||
       e.transport.kind!=rpc::rpc_session_event||s.kind!=session::net_session_message||
       m.channel!=projection_channel||m.type!=projection_type||!m.data||!m.size||m.size>sizeof(i->bytes))return failure(i);
    memcpy(i->bytes,m.data,m.size);i->size=m.size;return true;
}
ProjectionReceive projection_inbox_finish(ProjectionInbox *i,Projection *p,const rpc::TypedEvent &e){
    auto fault=[&](){failure(i);return ProjectionReceive::fault;};
    if(!i||i->faulted||!i->call.value||!same(i->peer,e.transport.peer)||e.transport.kind!=rpc::rpc_response||
       i->call.value!=e.transport.call.value||!e.valid||!e.method||strcmp(e.method->key,snapshot_method))return fault();
    if(e.transport.status!=rpc::rpc_success){
        if(i->size||e.value)return fault();
        i->call={};return ProjectionReceive::rejected;
    }
    if(!e.value)return fault();
    const auto &a=*static_cast<const SnapshotReply *>(e.value);
    if(!i->size||a.bytes!=i->size||!projection_apply(p,i->bytes,i->size,a.tick,a.ordinal,a.processed_order))return fault();
    i->call={};i->size=0;return ProjectionReceive::committed;
}
}
