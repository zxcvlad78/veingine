#include "assets.hpp"
#include "projection_client.hpp"
#include "remote_client.hpp"
#include "security_config.hpp"
#include "transport_internal.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/map_seed.hpp"
#include "veingine/loop/clock.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace r=veingine::rpc;
namespace n=veingine::net;
namespace t=veingine::session;
namespace l=veingine::loop;
namespace {
constexpr s::ProjectionLimits limits{8192,4u<<20}; // explicit fixture opt-in, not runtime default
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Snapshot chunk: %s\n",label);exit(1);}}
uint64_t ns(){uint64_t value{};require(l::loop_monotonic_now(nullptr,&value),"clock");return value;}
uint64_t now(){return ns()/1000000;}
void sleep(){require(l::loop_sleep_until(nullptr,ns()+1000000),"poll sleep");}
void open(s::MatchSession &state,const char *root){s::Options o{};o.root=root;o.catalog="session_catalog.lua";o.map="multiseat_fixture";volatile sig_atomic_t stopping{};require(s::session_open(&state,o,&stopping)&&state.match->player_count==2,"actual authored match");}
uint64_t actor(const v::MatchRuntime &m,uint32_t seat){for(uint32_t i=0;i<m.initial_count;++i)if(v::world_owner(m.world,m.initial_entities[i])==m.players[seat].entity)return v::world_identity(m.world,m.initial_entities[i]);return 0;}
void count_owned(const s::Projection &p,uint32_t count){require(p.count==count,"actual complete owned rows");for(uint32_t i=0;i<p.count;++i)require(p.current[i].owned,"hidden foreign absent");}
r::TypedEvent frame_event(t::NetPeerId peer,const uint8_t *frame,size_t size){r::TypedEvent e{};e.transport.kind=r::rpc_session_event;e.transport.peer=peer;e.transport.session.kind=t::net_session_message;e.transport.session.peer=peer;e.transport.session.message={s::projection_channel,s::projection_type,frame,size};return e;}
r::TypedEvent ack_event(t::NetPeerId peer,r::RpcCallId call,const s::SnapshotReply *reply){static const r::MethodSchema method{s::snapshot_method,nullptr,nullptr,r::Direction::client_to_server};r::TypedEvent e{};e.transport.kind=r::rpc_response;e.transport.peer=peer;e.transport.call=call;e.transport.status=r::rpc_success;e.valid=true;e.method=&method;e.value=reply;return e;}
size_t frame(const uint8_t *wire,size_t bytes,s::ProjectionChunk h,uint32_t part,uint8_t *out){h.index=part;h.offset=uint32_t(uint64_t(part)*s::projection_chunk_payload_limit);size_t written{};require(s::projection_chunk_write(h,wire,bytes,out,s::projection_wire_limit,&written)&&written<=s::projection_wire_limit,"canonical bounded chunk");return written;}
void codec(const char *root,uint32_t expected){s::MatchSession state{};open(state,root);const auto &m=*state.match;const auto owner=m.players[0].entity;const auto sig=state.authority_fingerprint;
    auto *w=s::projection_writer_create(&m,limits),*fresh=s::projection_writer_create(&m,limits);require(w&&fresh,"configured writers");
    const uint8_t *wire{},*direct{};size_t bytes{},direct_bytes{};require(!s::projection_encode(w,m,owner,sig,&wire,&bytes)&&!wire&&!bytes,"legacy default remains fail closed above 512");
    require(s::projection_encode_batch(w,m,owner,sig,&wire,&bytes,limits)&&s::projection_encode(fresh,m,owner,sig,&direct,&direct_bytes,limits)&&bytes==direct_bytes&&!memcmp(wire,direct,bytes),"byte identical configured logical projection");
    s::Projection p{},small{};require(s::projection_init(&p,sig,limits)&&s::projection_init(&small,sig),"bounded candidates");
    require(s::projection_apply(&p,wire,bytes,m.tick,1,0)&&!s::projection_apply(&small,wire,bytes,m.tick,1,0)&&!small.count,"explicit client opt-in required");count_owned(p,expected);
    const auto *old=p.current;const auto old_count=p.count;const t::NetPeerId peer{1,1};const r::RpcCallId call{7};
    const s::ProjectionChunk h{call.value,m.tick,2,0,uint32_t(bytes),0,0,s::projection_chunk_count(uint32_t(bytes))};
    s::SnapshotReply reply{h.tick,h.ordinal,h.processed_order,h.total,h.count};const auto ack=ack_event(peer,call,&reply);
    auto *raw=static_cast<uint8_t *>(malloc(s::projection_wire_limit));require(raw,"one frame scratch");size_t first=frame(wire,bytes,h,0,raw);
    auto unchanged=[&](){require(p.current==old&&p.count==old_count&&p.ordinal==1,"bad/partial snapshot preserves prior candidate");};
    auto begin=[&](s::ProjectionInbox &in,t::NetPeerId who=t::NetPeerId{1,1},s::ProjectionLimits bound=limits){require(s::projection_inbox_begin(&in,who,call,bound),"one pending logical snapshot");};
    s::ProjectionInbox in{};begin(in);require(s::projection_inbox_frame(&in,frame_event(peer,raw,first)),"first chunk");unchanged();
    require(!s::projection_inbox_frame(&in,frame_event(peer,raw,first))&&s::projection_inbox_finish(&in,&p,ack)==s::ProjectionReceive::fault,"duplicate chunk rejected");unchanged();s::projection_inbox_destroy(&in);
    begin(in);require(!s::projection_inbox_frame(&in,frame_event({peer.slot,peer.generation+1},raw,first)),"wrong generation rejected");unchanged();s::projection_inbox_destroy(&in);
    auto inconsistent=frame_event(peer,raw,first);++inconsistent.transport.session.peer.generation;begin(in);require(!s::projection_inbox_frame(&in,inconsistent),"contradictory session generation rejected");unchanged();s::projection_inbox_destroy(&in);
    begin(in);require(!s::projection_inbox_frame(&in,frame_event(peer,raw,first-1)),"truncated chunk rejected");unchanged();s::projection_inbox_destroy(&in);
    auto wrong=h;wrong.call++;size_t bad=frame(wire,bytes,wrong,0,raw);begin(in);require(!s::projection_inbox_frame(&in,frame_event(peer,raw,bad)),"wrong call rejected");unchanged();s::projection_inbox_destroy(&in);
    first=frame(wire,bytes,h,0,raw);
    if(h.count>1){
        begin(in,peer,{});require(!s::projection_inbox_frame(&in,frame_event(peer,raw,first))&&!in.capacity,"over-budget logical header rejected before allocation");s::projection_inbox_destroy(&in);
        const auto second=frame(wire,bytes,h,1,raw);begin(in);require(!s::projection_inbox_frame(&in,frame_event(peer,raw,second)),"out-of-order chunk rejected");s::projection_inbox_destroy(&in);
        first=frame(wire,bytes,h,0,raw);begin(in);require(s::projection_inbox_frame(&in,frame_event(peer,raw,first))&&s::projection_inbox_finish(&in,&p,ack)==s::ProjectionReceive::fault,"early ACK rejected");unchanged();s::projection_inbox_destroy(&in);
        begin(in);require(s::projection_inbox_frame(&in,frame_event(peer,raw,first)),"first for mixed tick");wrong=h;++wrong.tick;bad=frame(wire,bytes,wrong,1,raw);require(!s::projection_inbox_frame(&in,frame_event(peer,raw,bad)),"mixed captured ticks rejected");unchanged();s::projection_inbox_destroy(&in);
    }
    begin(in);for(uint32_t part=0;part<h.count;++part){const auto size=frame(wire,bytes,h,part,raw);require(s::projection_inbox_frame(&in,frame_event(peer,raw,size)),"complete sequential chunks");unchanged();}
    auto wrong_ack=reply;++wrong_ack.ordinal;require(s::projection_inbox_finish(&in,&p,ack_event(peer,call,&wrong_ack))==s::ProjectionReceive::fault,"mismatched final ACK rejected");unchanged();s::projection_inbox_destroy(&in);
    begin(in);for(uint32_t part=0;part<h.count;++part){const auto size=frame(wire,bytes,h,part,raw);require(s::projection_inbox_frame(&in,frame_event(peer,raw,size)),"valid sequential chunk");unchanged();}
    require(s::projection_inbox_finish(&in,&p,ack)==s::ProjectionReceive::committed&&p.ordinal==2,"atomic completed candidate");count_owned(p,expected);
    printf("CHUNK_CODEC rows=%u logical_bytes=%zu chunks=%u frame_cap=%zu exact_bytes=1 malformed_atomic=1 PASS\n",expected,bytes,h.count,s::projection_wire_limit);
    free(raw);s::projection_inbox_destroy(&in);s::projection_destroy(&p);s::projection_destroy(&small);s::projection_writer_destroy(w);s::projection_writer_destroy(fresh);s::session_close(&state);
}
struct Raw {t::NetClient net{};r::Rpc rpc{};r::TypedMethods *methods{};t::NetPeerId peer{};s::Projection view{};s::ProjectionInbox inbox{};r::RpcCallId pull{},order{};bool done{},busy{};};
void raw_close(Raw &c){s::projection_inbox_destroy(&c.inbox);s::projection_destroy(&c.view);r::rpc_close(&c.rpc);t::net_client_close(&c.net);r::typed_methods_destroy(c.methods);c={};}
void raw_open(Raw &c,uint16_t port,uint64_t signature){n::NetAddress addr{};r::RpcConfig cfg{};c.methods=s::local_methods();require(c.methods&&s::local_rpc_config(c.methods,1,&cfg)&&s::projection_init(&c.view,signature,limits)&&n::net_address(&addr,"127.0.0.1",port).status==n::net_ok&&t::net_client_open(&c.net,&addr,s::local_session_config(),now()).status==n::net_ok&&r::rpc_open(&c.rpc,&c.net,cfg).status==n::net_ok,"raw TCP client");}
r::TypedEvent poll(Raw &c){r::TypedEvent e{};require(r::typed_poll(c.methods,&c.rpc,now(),&e).status==n::net_ok,"raw poll");return e;}
void pump(s::LocalTransport *transport){require(s::transport_tick(transport,now()),"actual transport tick");}
void connect(s::LocalTransport *transport,Raw &c){const auto deadline=now()+5000;while(now()<deadline){pump(transport);const auto e=poll(c);if(e.transport.kind==r::rpc_session_event&&e.transport.session.kind==t::net_session_connected){c.peer=e.transport.peer;return;}require(e.transport.kind==r::rpc_none,"handshake event");sleep();}require(false,"connect deadline");}
s::detail::Connection &server_seat(s::LocalTransport *transport,uint32_t seat){for(uint32_t i=0;i<transport->count;++i)if(transport->connections[i].peer.generation&&transport->connections[i].seat==seat)return transport->connections[i];require(false,"actual server seat");return transport->connections[0];}
void request(Raw &c,uint64_t sig){c.done=c.busy=false;c.order={};s::SnapshotRequest req{sig,limits};require(r::typed_call(c.methods,&c.rpc,c.peer,s::snapshot_method,&req,now(),s::call_timeout_ms,&c.pull).status==n::net_ok&&s::projection_inbox_begin(&c.inbox,c.peer,c.pull,limits),"large pull");}
void receive(Raw &c){const auto e=poll(c);if(e.transport.kind==r::rpc_none)return;
    if(e.transport.kind==r::rpc_session_event){require(s::projection_inbox_frame(&c.inbox,e),"real incoming chunk");return;}
    require(e.transport.kind==r::rpc_response&&e.valid,"raw typed response");
    if(c.order.value&&e.transport.call.value==c.order.value){require(e.transport.status==r::rpc_busy&&!e.value,"mutation during flight rejected busy");c.busy=true;return;}
    require(e.transport.call.value==c.pull.value&&s::projection_inbox_finish(&c.inbox,&c.view,e)==s::ProjectionReceive::committed,"real complete ACK");c.done=true;
}
void finish_pair(s::LocalTransport *transport,Raw &a,Raw &b){const auto deadline=now()+5000;while(now()<deadline){pump(transport);if(!a.done||(a.order.value&&!a.busy))receive(a);if(!b.done)receive(b);if(a.done&&b.done&&(!a.order.value||a.busy))return;sleep();}require(false,"pair snapshot deadline");}
void transport(const char *root,uint32_t expected){s::MatchSession state{};open(state,root);auto &m=*state.match;const auto sig=state.authority_fingerprint;
    const char *seats[]{m.players[0].id,m.players[1].id};uint16_t port{};s::LocalTransportConfig cfg{0,seats,2,sig};cfg.projection_limits=limits;cfg.projection_pending_bytes=4u<<20;
    auto *service=s::transport_open(&m,cfg,&port);require(service&&service->projection_limits.logical_bytes==2u<<20,"fair effective per-seat byte cap");Raw a{},b{};raw_open(a,port,sig);connect(service,a);raw_open(b,port,sig);connect(service,b);
    request(a,sig);request(b,sig);const uint64_t actor_a=actor(m,0);const auto entity=v::world_resolve_identity(m.world,actor_a);auto *ledger=v::logistics_inventory(m.logistics);uint32_t item{};require(actor_a&&entity.generation&&v::inventory_slot_resource(ledger,entity,0,&item)&&item!=v::inventory_no_item,"actual equipped actor before pull");
    const auto deadline=now()+5000;bool partial=false;uint64_t captured_tick{};uint32_t chunks{};size_t retained=0;
    while(now()<deadline){pump(service);receive(a);receive(b);if(a.inbox.next&&b.inbox.next){
        require(!a.done&&!b.done&&!a.view.count&&!b.view.count,"no partial publication on either peer");
        auto &left=server_seat(service,0).snapshot;auto &right=server_seat(service,1).snapshot;
        require(left.logical&&right.logical&&left.ack.snapshot.chunks>2&&right.ack.snapshot.chunks>2,"actual retained simultaneous multi-frame flights");
        captured_tick=a.inbox.first.tick;chunks=a.inbox.first.count;retained=size_t(left.ack.snapshot.bytes)+right.ack.snapshot.bytes;
        require(retained<=cfg.projection_pending_bytes&&left.ack.snapshot.bytes>service->listener.config.buffers.tx_capacity,"bounded retention beyond one TX ring");
        v::PortableOrderRequest stop{};strcpy(stop.key,v::order_key(v::ORDER_STOP));stop.actor=actor_a;
        require(r::typed_call(a.methods,&a.rpc,a.peer,s::order_method,&stop,now(),s::call_timeout_ms,&a.order).status==n::net_ok,"adversarial mutation while streaming");
        require(v::inventory_unequip_slot(ledger,m.players[0].entity,entity,0)==v::INVENTORY_OK&&v::match_tick(&m)&&m.tick>captured_tick,"actual native equipment and tick changed mid-flight");partial=true;break;}sleep();}
    require(partial,"both real flights began");finish_pair(service,a,b);count_owned(a.view,expected);count_owned(b.view,expected);
    uint32_t displayed{};const auto *row=s::projection_find(a.view,actor_a);require(row&&a.view.tick==captured_tick&&s::projection_equipped_resource(a.view,*row,0,&displayed)&&displayed==item&&a.busy&&!s::transport_stats(service).accepted,"captured tick/gear immutable and mutation gate");
    request(a,sig);request(b,sig);finish_pair(service,a,b);row=s::projection_find(a.view,actor_a);require(row&&a.view.tick>=m.tick&&s::projection_equipped_resource(a.view,*row,0,&displayed)&&displayed==v::inventory_no_item,"next logical snapshot sees actual gear change");
    // Disconnect a partially received pull. Retained bytes and seat must be
    // released; the previous published object has not received a partial update.
    const auto before=a.view.ordinal;request(a,sig);const auto disconnect_deadline=now()+5000;while(now()<disconnect_deadline){pump(service);receive(a);if(a.inbox.next)break;sleep();}
    require(a.inbox.next&&!a.done&&a.view.ordinal==before,"partial reconnect preserves previous projection");const auto old_peer=a.peer,old_server_peer=server_seat(service,0).peer;raw_close(a);
    while(now()<disconnect_deadline&&service->connections[old_server_peer.slot].peer.generation){pump(service);sleep();}
    require(!service->connections[old_server_peer.slot].peer.generation&&!service->connections[old_server_peer.slot].snapshot.logical,"disconnect frees retained logical bytes");
    raw_open(a,port,sig);connect(service,a);require(a.peer.generation!=old_peer.generation&&server_seat(service,0).peer.generation!=old_server_peer.generation,"new peer generations");request(a,sig);request(b,sig);finish_pair(service,a,b);count_owned(a.view,expected);require(s::projection_find(a.view,actor_a)&&s::projection_find(a.view,actor_a)->owned,"reconnect stable seat");
    // Genuine deterministic congestion after the TCP/reconnect proof. Keep
    // both sessions and replace only one idle stream; the other remains TCP.
    auto &left_socket=service->listener.slots[server_seat(service,0).peer.slot].peer;
    auto &a_socket=a.net.session.peer;
    require(!left_socket.tx_count&&!a_socket.tx_count,"idle streams before pressure fixture");
    int pair[2]{-1,-1};require(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0,pair),"actual nonblocking congested stream");
    n::net_close(&left_socket.socket);n::net_close(&a_socket.socket);left_socket.socket.fd=pair[0];a_socket.socket.fd=pair[1];
    const int small=32768;require(!setsockopt(left_socket.socket.fd,SOL_SOCKET,SO_SNDBUF,&small,sizeof(small)),"bounded kernel send pressure");
    request(a,sig);request(b,sig);
    require(n::net_peer_flush(&a_socket).status==n::net_ok&&!a_socket.tx_count,"flush request before stalling reader");
    const auto pressure_deadline=now()+s::call_timeout_ms/2;
    while(now()<pressure_deadline&&!b.done){pump(service);receive(b);sleep();}
    const auto &blocked=server_seat(service,0).snapshot;
    require(b.done&&!a.done&&blocked.logical&&blocked.next<blocked.ack.snapshot.chunks&&left_socket.tx_count>0,
            "stalled reader retains bounded flight without starving other TCP seat");
    require(blocked.ack.snapshot.bytes<=service->projection_limits.logical_bytes,"congested flight stays within negotiated share");
    finish_pair(service,a,b);count_owned(a.view,expected);count_owned(b.view,expected);
    require(!server_seat(service,0).snapshot.logical&&!server_seat(service,1).snapshot.logical,"drained stream releases flights");
    printf("CHUNK_TCP seats=2 visible_each=%u chunks=%u retained_bytes=%zu captured_tick=%llu current_tick=%llu mutation_busy=1 gear_immutable=1 reconnect=1 pressure_fairness=1 PASS\n",expected,chunks,retained,(unsigned long long)captured_tick,(unsigned long long)m.tick);
    raw_close(b);raw_close(a);s::transport_close(service);s::session_close(&state);
}
void live(const char *root,uint16_t port,const char *ca,const char *tickets,uint32_t expected){s::MatchSession state{};open(state,root);auto *tls=s::local_tls_client_context(ca,"localhost");require(tls,"verified TLS context");s::RemoteClient *clients[2]{};
    for(uint32_t i=0;i<2;++i){char principal[128]{},file[4096]{};const auto *seat=state.match->players[i].id;const int a=snprintf(principal,sizeof(principal),"principal-%s",seat),b=snprintf(file,sizeof(file),"%s/%s",tickets,seat);require(a>0&&size_t(a)<sizeof(principal)&&b>0&&size_t(b)<sizeof(file),"private ticket path");s::RemoteConfig cfg{state.authority_fingerprint,40,100,2,{n::NetSecurityMode::tls,tls},{principal,file},limits};clients[i]=s::remote_open(port,cfg,now());require(clients[i],"live authenticated opt-in client");}
    auto both=[&](){const auto clock=now();for(auto *c:clients)require(s::remote_tick(c,clock),"live client tick");};const auto deadline=now()+15000;while(now()<deadline&&(!s::remote_projection(clients[0])||!s::remote_projection(clients[1]))){both();sleep();}
    uint64_t seq[2]{};for(uint32_t i=0;i<2;++i){const auto *p=s::remote_projection(clients[i]);require(p&&p->limits.logical_bytes==2u<<20&&!strcmp(s::remote_player(clients[i]),state.match->players[i].id),"negotiated actual authenticated client");count_owned(*p,expected);v::PortableOrderRequest stop{};strcpy(stop.key,v::order_key(v::ORDER_STOP));stop.actor=actor(*state.match,i);require(s::remote_order(clients[i],stop,&seq[i]),"large projection owns actor");}
    while(now()<deadline){both();if(s::remote_order_result(clients[0],seq[0]).state==s::RemoteOrderState::reconciled&&s::remote_order_result(clients[1],seq[1]).state==s::RemoteOrderState::reconciled){printf("CHUNK_LIVE seats=2 visible_each=%u ticks=%llu/%llu reconciled=2 PASS\n",expected,(unsigned long long)s::remote_projection(clients[0])->tick,(unsigned long long)s::remote_projection(clients[1])->tick);for(auto *c:clients)s::remote_close(c);n::net_tls_context_release(tls);s::session_close(&state);return;}sleep();}require(false,"actual live reconcile deadline");
}
}
int main(int argc,char **argv){require(argc==4||argc==7,"codec/transport assets expected OR live assets expected port CA tickets");uint32_t count{};require(v::parse_map_seed(argv[3],&count)&&count,"expected rows");if(!strcmp(argv[1],"codec"))codec(argv[2],count);else if(!strcmp(argv[1],"transport"))transport(argv[2],count);else {uint32_t port{};require(argc==7&&!strcmp(argv[1],"live")&&v::parse_map_seed(argv[4],&port)&&port&&port<=UINT16_MAX,"live port");live(argv[2],uint16_t(port),argv[5],argv[6],count);}}
