#include "assets.hpp"
#include "security_config.hpp"
#include "projection_client.hpp"
#include "content/map_seed.hpp"
#include "veingine/loop/clock.hpp"
#include <linux/tcp.h>
#include <netinet/in.h>
#include <sys/resource.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace n=veingine::net;
namespace r=veingine::rpc;
namespace t=veingine::session;
namespace l=veingine::loop;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Admission scaling: %s\n",label);exit(1);}}
uint64_t ns(){uint64_t x{};require(l::loop_monotonic_now(nullptr,&x),"clock");return x;}
uint64_t now(){return ns()/1000000;}
void sleep(){require(l::loop_sleep_until(nullptr,ns()+1000000),"poll sleep");}
struct Peer {t::NetClient net; r::Rpc rpc; r::TypedMethods *methods; t::NetPeerId peer;
    s::Projection projection; s::ProjectionInbox inbox; r::RpcCallId call;uint64_t actor,hall,latency,tick;
    const char *seat;bool done;};
void close(Peer &p){r::rpc_close(&p.rpc);t::net_client_close(&p.net);r::typed_methods_destroy(p.methods);s::projection_destroy(&p.projection);s::projection_inbox_destroy(&p.inbox);p={};}
struct Group {Peer *peers;uint32_t count;uint64_t signature;};
void open(Peer &p,const char *seat,n::NetTlsContext *ctx,uint16_t port,uint64_t signature){
    p={};p.seat=seat;auto conf=s::local_session_config();conf.security={n::NetSecurityMode::tls,ctx};n::NetAddress a{};r::RpcConfig rpc{};
    p.methods=s::local_methods();require(p.methods&&s::local_rpc_config(p.methods,1,&rpc)&&s::projection_init(&p.projection,signature)&&
        n::net_address(&a,"127.0.0.1",port).status==n::net_ok&&t::net_client_open(&p.net,&a,conf,now()).status==n::net_ok&&r::rpc_open(&p.rpc,&p.net,rpc).status==n::net_ok,"connect");
}
template<class F> void collect(Group g,F handle,const char *label){
    const auto start=now(),deadline=start+8000;uint32_t done=0;
    for(uint32_t i=0;i<g.count;++i){g.peers[i].done=false;g.peers[i].latency=0;}
    while(done<g.count&&now()<deadline){const auto clock=now();for(uint32_t i=0;i<g.count;++i){auto &p=g.peers[i];r::TypedEvent e{};
        require(r::typed_poll(p.methods,&p.rpc,clock,&e).status==n::net_ok,label);
        if(e.transport.kind==r::rpc_none)continue;
        require(!p.done,"unexpected frame after completed stage");
        if(handle(p,i,e)){p.done=true;p.latency=now()-start;++done;}
    }if(done<g.count)sleep();}
    require(done==g.count,label);
    uint64_t lo=UINT64_MAX,hi=0,sum=0;for(uint32_t i=0;i<g.count;++i){auto ms=g.peers[i].latency;lo=ms<lo?ms:lo;hi=ms>hi?ms:hi;sum+=ms;}
    printf("SCALING_STAGED seats=%u phase=%s min_ms=%llu mean_ms=%.2f max_ms=%llu\n",g.count,label,(unsigned long long)lo,double(sum)/g.count,(unsigned long long)hi);
}
void call(Peer &p,const char *method,const void *data){require(r::typed_call(p.methods,&p.rpc,p.peer,method,data,now(),s::call_timeout_ms,&p.call).status==n::net_ok&&p.call.value,"queue typed request");}
void expect(const Peer &p,const r::TypedEvent &e,r::RpcStatus status){require(e.transport.kind==r::rpc_response&&e.transport.call.value==p.call.value&&e.valid&&e.transport.status==status,"matching response");}
void connect(Group g){collect(g,[](Peer &p,uint32_t,const r::TypedEvent &e){require(e.transport.kind==r::rpc_session_event&&e.transport.session.kind==t::net_session_connected,"version/TLS admission handshake");p.peer=e.transport.peer;return true;},"handshake");}
void authenticate(Group g,const char *tickets){
    for(uint32_t i=0;i<g.count;++i){auto &p=g.peers[i];char principal[128]{},file[4096]{};const int principal_size=snprintf(principal,sizeof(principal),"principal-%s",p.seat),file_size=snprintf(file,sizeof(file),"%s/%s",tickets,p.seat);require(principal_size>0&&size_t(principal_size)<sizeof(principal)&&file_size>0&&size_t(file_size)<sizeof(file),"fixture names");s::AdmissionRequest auth{};require(s::admission_client_read({principal,file},&auth),"private ticket");call(p,s::admission_method,&auth);s::admission_request_clear(&auth);r::typed_clear_sensitive(p.methods,&p.rpc);}
    collect(g,[](Peer &p,uint32_t,const r::TypedEvent &e){expect(p,e,r::rpc_success);require(!e.value,"empty auth acknowledgement");n::net_peer_clear_unused(&p.net.session.peer);return true;},"auth");
}
void snapshot(Group g){s::SnapshotRequest data{g.signature};for(uint32_t i=0;i<g.count;++i){auto &p=g.peers[i];call(p,s::snapshot_method,&data);require(s::projection_inbox_begin(&p.inbox,p.peer,p.call),"snapshot inbox");}
    collect(g,[](Peer &p,uint32_t,const r::TypedEvent &e){if(e.transport.kind==r::rpc_session_event){require(s::projection_inbox_frame(&p.inbox,e),"snapshot frame");return false;}expect(p,e,r::rpc_success);require(s::projection_inbox_finish(&p.inbox,&p.projection,e)==s::ProjectionReceive::committed,"snapshot committed");return true;},"snapshot");}
void order(Group g,bool foreign){for(uint32_t i=0;i<g.count;++i){auto &p=g.peers[i];v::PortableOrderRequest request{};strcpy(request.key,v::order_key(v::ORDER_STOP));request.actor=g.peers[foreign?(i+1)%g.count:i].actor;call(p,s::order_method,&request);}
    collect(g,[&](Peer &p,uint32_t,const r::TypedEvent &e){expect(p,e,r::rpc_success);require(e.value,"order result");const auto &reply=*static_cast<const s::OrderReply *>(e.value);require(reply.accepted!=foreign,"authoritative ownership gate");p.tick=reply.tick;return true;},foreign?"foreign_denied":"own_accepted");}
void stock(Group g,bool foreign){for(uint32_t i=0;i<g.count;++i){s::StockRequest req{g.signature,g.peers[foreign?(i+1)%g.count:i].hall,"timber"};call(g.peers[i],s::stock_method,&req);}
    collect(g,[&](Peer &p,uint32_t,const r::TypedEvent &e){expect(p,e,foreign?r::rpc_application_error:r::rpc_success);require(bool(e.value)!=foreign,"stock authorization");return true;},foreign?"foreign_stock_denied":"own_stock");}
void pressure(Group g,n::NetTlsContext *tls,uint16_t port){
    // Fill the independent pending pool while all authored seats remain live.
    Group pending{static_cast<Peer *>(calloc(g.count,sizeof(Peer))),g.count,g.signature};require(pending.peers,"pending allocation");
    for(uint32_t i=0;i<g.count;++i)open(pending.peers[i],nullptr,tls,port,g.signature);
    connect(pending);order(g,false);
    Peer extra{};open(extra,nullptr,tls,port,g.signature);
    const auto probe_deadline=now()+100;while(now()<probe_deadline){r::TypedEvent e{};
        require(r::typed_poll(extra.methods,&extra.rpc,now(),&e).status==n::net_ok&&e.transport.kind==r::rpc_none,"full pending pool admits no extra version peer");sleep();}
    close(extra);
    collect(pending,[](Peer &,uint32_t,const r::TypedEvent &e){require(e.transport.kind==r::rpc_session_event&&e.transport.session.kind==t::net_session_disconnected,"preauth timeout has no game data");return true;},"pending_timeout");
    for(uint32_t i=0;i<g.count;++i)close(pending.peers[i]);
    free(pending.peers);
    snapshot(g);order(g,false); // all retained their exact established authority
}
void malformed(Group g,n::NetTlsContext *tls,uint16_t port,bool oversize){
    // A deliberately incompatible test sender advertises a larger local frame
    // budget. The server remains at its actual configured bounded frame size.
    Peer p{};auto config=s::local_session_config();config.security={n::NetSecurityMode::tls,tls};
    if(oversize)++config.buffers.max_payload;
    p.methods=s::local_methods();r::RpcConfig rpc{};n::NetAddress addr{};
    require(p.methods&&s::local_rpc_config(p.methods,1,&rpc)&&n::net_address(&addr,"127.0.0.1",port).status==n::net_ok&&t::net_client_open(&p.net,&addr,config,now()).status==n::net_ok&&r::rpc_open(&p.rpc,&p.net,rpc).status==n::net_ok,"malformed test connection");
    Group one{&p,1,g.signature};connect(one);
    const size_t size=oversize?s::projection_wire_limit+1:1;auto *payload=static_cast<uint8_t *>(calloc(size,1));require(payload,"malformed test payload");
    require(t::net_client_send(&p.net,UINT16_MAX,1,payload,size).status==n::net_ok,"queued incompatible application frame");free(payload);
    collect(one,[](Peer &,uint32_t,const r::TypedEvent &e){require(e.transport.kind==r::rpc_session_event&&(e.transport.session.kind==t::net_session_disconnected||e.transport.session.kind==t::net_session_fault),"bad frame rejected without game data");return true;},oversize?"oversize_closed":"malformed_closed");
    close(p);snapshot(g); // no disturbance to any admitted peer
}
void bytes(Group g,uint64_t start){uint64_t sent=0,received=0,min_rx=UINT64_MAX,max_rx=0;for(uint32_t i=0;i<g.count;++i){tcp_info info{};socklen_t size=sizeof(info);require(getsockopt(g.peers[i].net.session.peer.socket.fd,IPPROTO_TCP,TCP_INFO,&info,&size)==0&&size>=offsetof(tcp_info,tcpi_bytes_received)+sizeof(info.tcpi_bytes_received),"Linux TCP_INFO");sent+=info.tcpi_bytes_acked;received+=info.tcpi_bytes_received;min_rx=info.tcpi_bytes_received<min_rx?info.tcpi_bytes_received:min_rx;max_rx=info.tcpi_bytes_received>max_rx?info.tcpi_bytes_received:max_rx;}
    rusage usage{};require(getrusage(RUSAGE_SELF,&usage)==0,"RSS");printf("SCALING_WIRE seats=%u elapsed_ms=%llu tcp_acked=%llu tcp_received=%llu min_rx=%llu max_rx=%llu client_peak_rss_kib=%ld\n",g.count,(unsigned long long)(now()-start),(unsigned long long)sent,(unsigned long long)received,(unsigned long long)min_rx,(unsigned long long)max_rx,usage.ru_maxrss);}
}
int main(int argc,char **argv){require(argc==5,"assets port trust tickets");uint32_t port{};require(v::parse_map_seed(argv[2],&port)&&port&&port<=UINT16_MAX,"port");
    s::Options o{};o.root=argv[1];o.catalog="session_catalog.lua";o.map="multiseat_fixture";volatile sig_atomic_t stopping{};s::MatchSession state{};require(s::session_open(&state,o,&stopping)&&state.match->player_count>1,"authored map");
    const uint32_t count=state.match->player_count;Group g{static_cast<Peer *>(calloc(count,sizeof(Peer))),count,state.authority_fingerprint};require(g.peers,"peer allocation");auto *tls=s::local_tls_client_context(argv[3],"localhost");require(tls,"verified TLS trust");const auto start=now();
    for(uint32_t i=0;i<count;++i)open(g.peers[i],state.match->players[i].id,tls,uint16_t(port),g.signature);
    connect(g);authenticate(g,argv[4]);
    for(uint32_t i=0;i<count;++i)call(g.peers[i],s::info_method,nullptr);
    collect(g,[](Peer &p,uint32_t,const r::TypedEvent &e){expect(p,e,r::rpc_success);require(e.value&&!strcmp(static_cast<const s::PeerInfo *>(e.value)->player,p.seat),"exact authored seat");return true;},"info");
    snapshot(g);for(uint32_t i=0;i<count;++i){auto &p=g.peers[i];for(uint32_t j=0;j<p.projection.count;++j){const auto &row=p.projection.current[j];if(row.owned){if(row.movable)p.actor=row.id;else if(row.building&&row.has_stock)p.hall=row.id;}}
        require(p.actor&&p.hall,"own actor and hall");for(uint32_t j=0;j<i;++j)require(p.actor!=g.peers[j].actor&&p.hall!=g.peers[j].hall,"distinct stable identity");}
    for(uint32_t step=0;step<4;++step){order(g,false);order(g,true);snapshot(g);stock(g,false);stock(g,true);}
    pressure(g,tls,uint16_t(port));malformed(g,tls,uint16_t(port),false);malformed(g,tls,uint16_t(port),true);
    bytes(g,start);const auto actor=g.peers[0].actor,hall=g.peers[0].hall;const auto *seat=g.peers[0].seat;close(g.peers[0]);
    const auto pause=now()+200;while(now()<pause)sleep();open(g.peers[0],seat,tls,uint16_t(port),g.signature);Group one{g.peers,1,g.signature};connect(one);authenticate(one,argv[4]);snapshot(one);
    require(s::projection_find(g.peers[0].projection,actor)&&s::projection_find(g.peers[0].projection,actor)->owned&&s::projection_find(g.peers[0].projection,hall)&&s::projection_find(g.peers[0].projection,hall)->owned,"stable reconnect");
    for(uint32_t i=0;i<count;++i)close(g.peers[i]);
    free(g.peers);n::net_tls_context_release(tls);s::session_close(&state);printf("SCALING_DONE seats=%u\n",count);
}
