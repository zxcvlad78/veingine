#include "transport_internal.hpp"
#include "simulation/world/world_identity.hpp"
#include <limits.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::server {
using detail::Seat;using detail::Connection;using detail::Pending;using detail::ReplyKind;
using detail::NONE;using detail::AUTH;using detail::INFO;using detail::ORDER;using detail::SNAPSHOT;using detail::STOCK;using detail::ERROR;
namespace {
bool same(session::NetPeerId a,session::NetPeerId b){
    return a.slot==b.slot&&a.generation==b.generation&&a.generation!=0;
}
bool seat_valid(const LocalTransport &t,const Seat &seat){
    uint32_t player{};
    return match_player_index(*t.match,seat.owner,&player)&&player==seat.player;
}
void clear(LocalTransport &t,Connection &c){
    free(c.snapshot.logical);
    if(c.seat<t.seat_count)t.seats[c.seat].assigned=false;
    c={};
}
Connection *find(LocalTransport &t,session::NetPeerId peer){
    if(peer.slot>=t.count)return nullptr;
    auto &c=t.connections[peer.slot];
    return same(c.peer,peer)?&c:nullptr;
}
// The host policy is an exact live generation and phase check, not a
// credential verifier or gameplay authority. Actual request handlers keep
// ownership, visibility, synchronization, rate and domain validation.
bool authorize(void *context,session::NetPeerId peer,const rpc::MethodSchema &method,const void *){
    auto &t=*static_cast<LocalTransport *>(context);
    const auto *c=find(t,peer);
    if(!c||c->close_after_reply)return false;
    if(t.admission&&c->seat==detail::no_seat)return (method.access&awaiting_admission)!=0;
    return c->seat<t.seat_count&&t.seats[c->seat].assigned&&seat_valid(t,t.seats[c->seat])&&
        (method.access&assigned_seat)!=0;
}
void retire(LocalTransport &t,Connection &c,uint64_t now){
    const auto peer=c.peer;
    // Remove authority immediately even if the bounded close cannot drain.
    // No new seat can be bound to this generation after a failed reply.
    clear(t,c);
    session::net_server_disconnect(&t.listener,peer,now);
}
bool reply(LocalTransport &t,Pending &p,net::NetStatus *status){
    const void *value=p.kind==INFO?static_cast<const void *>(&p.info):
        p.kind==ORDER?static_cast<const void *>(&p.order):
        p.kind==SNAPSHOT?static_cast<const void *>(&p.snapshot):
        p.kind==STOCK?static_cast<const void *>(&p.stock):nullptr;
    const auto r=rpc::typed_reply(t.methods,&t.endpoint,p.event,p.status,value);
    *status=r.status;
    if(r.status==net::net_ok){p={};return true;}
    return false;
}
Pending pending_event(const rpc::TypedEvent &event,ReplyKind kind,rpc::RpcStatus status=rpc::rpc_success){
    Pending p{};p.event=event;p.event.value=nullptr;p.event.transport.data=nullptr;p.event.transport.size=0;
    p.kind=kind;p.status=status;return p;
}
void send(LocalTransport &t,Connection &c,Pending p,uint64_t now){
    net::NetStatus result{};
    if(reply(t,p,&result))return;
    if(result==net::net_backpressure&&c.pending.kind==NONE){
        c.pending=p;return;
    }
    // A second queued reply would exceed the per-peer bounded slot.
    // Revoke authority rather than apply more actions without acknowledgments.
    ++t.stats.reply_failures;retire(t,c,now);
}
net::NetResult queue_chunk(LocalTransport &t,Connection &c,const Pending &p,const uint8_t *wire,uint32_t index){
    const auto &a=p.snapshot;const uint64_t offset=uint64_t(index)*projection_chunk_payload_limit;
    if(offset>UINT32_MAX)return {net::net_invalid,0,0};
    const ProjectionChunk h{p.event.transport.call.value,a.tick,a.ordinal,a.processed_order,a.bytes,uint32_t(offset),index,a.chunks};
    size_t size{};if(!projection_chunk_write(h,wire,a.bytes,t.chunk_frame,sizeof(t.chunk_frame),&size))return {net::net_invalid,0,0};
    return session::net_server_send(&t.listener,c.peer,projection_channel,projection_type,t.chunk_frame,size);
}
bool blocked(net::NetStatus status){return status==net::net_backpressure||status==net::net_would_block;}
void snapshot_complete(LocalTransport &t,Connection &c,Pending p,uint64_t now){
    c.snapshot_ordinal=p.snapshot.ordinal;c.synchronized=true;send(t,c,p,now);
}
void snapshot_advance(LocalTransport &t,Connection &c,uint64_t now){
    auto &s=c.snapshot;
    if(!s.logical)return;
    const auto r=queue_chunk(t,c,s.ack,s.logical,s.next);
    if(blocked(r.status))return;
    if(r.status!=net::net_ok){++t.stats.reply_failures;retire(t,c,now);return;}
    if(++s.next==s.ack.snapshot.chunks){const auto ack=s.ack;free(s.logical);s={};snapshot_complete(t,c,ack,now);}
}
void snapshot_start(LocalTransport &t,Connection &c,const rpc::TypedEvent &event,const uint8_t *wire,size_t bytes,uint64_t now){
    if(!bytes||bytes>t.projection_limits.logical_bytes||bytes>UINT32_MAX||c.snapshot.logical){send(t,c,pending_event(event,ERROR,rpc::rpc_application_error),now);return;}
    auto p=pending_event(event,SNAPSHOT);p.snapshot={t.match->tick,c.snapshot_ordinal+1,c.processed_order,uint32_t(bytes),projection_chunk_count(uint32_t(bytes))};
    if(p.snapshot.chunks==1){
        const auto queued=queue_chunk(t,c,p,wire,0);
        if(blocked(queued.status)){send(t,c,pending_event(event,ERROR,rpc::rpc_busy),now);return;}
        if(queued.status!=net::net_ok){++t.stats.reply_failures;retire(t,c,now);return;}
        snapshot_complete(t,c,p,now);return;
    }
    // One retained immutable logical buffer per admitted seat. The effective
    // per-seat byte cap is bounded by the aggregate operator budget / seats.
    auto *logical=static_cast<uint8_t *>(malloc(bytes));
    if(!logical){send(t,c,pending_event(event,ERROR,rpc::rpc_busy),now);return;}
    memcpy(logical,wire,bytes);c.snapshot={logical,0,now,p};c.synchronized=false;
    snapshot_advance(t,c,now); // at most one chunk this pump; round-robin next tick
}
void scrub(LocalTransport &t,session::NetPeerId peer){
    rpc::typed_clear_sensitive(t.methods,&t.endpoint);
    if(peer.generation&&peer.slot<t.count&&t.listener.slots[peer.slot].generation==peer.generation)
        net::net_peer_clear_unused(&t.listener.slots[peer.slot].peer);
}
void deny_admission(LocalTransport &t,Connection &c,const rpc::TypedEvent &event,uint64_t now){
    ++t.stats.auth_denied;c.close_after_reply=true;
    send(t,c,pending_event(event,ERROR,rpc::rpc_application_error),now);
    if(c.peer.generation&&c.pending.kind==NONE)retire(t,c,now);
}
void authenticate(LocalTransport &t,Connection &c,const rpc::TypedEvent &event,uint64_t now){
    const auto seat=event.value?admission_verify(t.admission,*static_cast<const AdmissionRequest *>(event.value)):UINT32_MAX;
    scrub(t,c.peer); // consumes decoded request; replies use only method/call IDs
    if(seat>=t.seat_count||t.seats[seat].assigned||!seat_valid(t,t.seats[seat])||
       session::net_server_admit(&t.listener,c.peer).status!=net::net_ok){deny_admission(t,c,event,now);return;}
    c.seat=seat;t.seats[seat].assigned=true;++t.stats.connected;++t.stats.auth_accepted;
    send(t,c,pending_event(event,AUTH),now);
}
void event_session(LocalTransport &t,const rpc::RpcEvent &e,uint64_t now){
    if(e.session.kind==session::net_session_accept_deferred){++t.stats.admission_deferred;return;}
    const auto peer=e.peer;if(peer.slot>=t.count)return;
    auto &c=t.connections[peer.slot];
    if(e.session.kind==session::net_session_connected){
        if(c.peer.generation)clear(t,c);
        if(t.admission){c.peer=peer;c.admission_started=now;return;}
        uint32_t seat=0;
        while(seat<t.seat_count&&(t.seats[seat].assigned||!seat_valid(t,t.seats[seat])))++seat;
        if(seat==t.seat_count){session::net_server_disconnect(&t.listener,peer,now);return;}
        c.peer=peer;c.seat=seat;t.seats[seat].assigned=true;++t.stats.connected;
    }else if(e.session.kind==session::net_session_disconnected||
             e.session.kind==session::net_session_timeout||e.session.kind==session::net_session_fault||
             e.session.kind==session::net_session_version_mismatch){
        if(same(c.peer,peer))clear(t,c);
    }else if(e.session.kind==session::net_session_message&&same(c.peer,peer)){
        // This local protocol owns one RPC channel only. Do not silently
        // accept arbitrary state messages on a different application channel.
        ++t.stats.malformed;retire(t,c,now);
    }
}
}
LocalTransport *transport_open(MatchRuntime *m,LocalTransportConfig cfg,uint16_t *bound_port){
    net::NetAddress address{};
    // Protocol v14 carries authoritative effective speed. Opt-in armor and
    // persistent surface marks still lack matching wire projections.
    if(!m||!m->world.content||m->world.content->physical_inventory_profile||combat_has_armor(m->combat)||m->stains||!cfg.authority_fingerprint||!bound_port||!world_identity_enabled(m->world)||
       !net::net_security_valid(cfg.security,net::NetTlsRole::server)||!projection_limits_valid(cfg.projection_limits)||
       net::net_tcp_endpoint(&address,cfg.bind_address,cfg.port,true).status!=net::net_ok||
       (!net::net_address_is_loopback(&address)&&(cfg.security.mode!=net::NetSecurityMode::tls||!cfg.admission_file)))return nullptr;
    AdmissionTable *admission{};
    uint32_t seat_count=cfg.seat_count,pending=0;
    if(cfg.admission_file){
        if(cfg.security.mode!=net::NetSecurityMode::tls||cfg.seat_count||cfg.admission_timeout_ms>UINT32_MAX)return nullptr;
        admission=admission_read(*m,cfg.admission_file);
        if(!admission)return nullptr;
        seat_count=admission_count(admission);pending=cfg.admission_pending?cfg.admission_pending:seat_count;
    }else if(!cfg.seats||!cfg.seat_count||cfg.admission_pending||cfg.admission_timeout_ms)return nullptr;
    if(!seat_count||seat_count>m->player_count||pending>UINT32_MAX-seat_count||
       seat_count+pending>UINT32_MAX/events_per_peer_tick||seat_count+pending>uint32_t(INT_MAX)){
        admission_destroy(admission);return nullptr;}
    ProjectionLimits limits=cfg.projection_limits;
    if(cfg.projection_pending_bytes){const size_t share=cfg.projection_pending_bytes/seat_count;
        if(share<limits.logical_bytes)limits.logical_bytes=uint32_t(share);
    }
    // Every admitted seat can reserve one maximum-sized logical snapshot;
    // a faster peer cannot consume another seat's retention share.
    if(limits.logical_bytes<projection_wire_limit||size_t(limits.logical_bytes)>SIZE_MAX/seat_count){admission_destroy(admission);return nullptr;}
    const auto row_bytes=uint32_t(sizeof(uint64_t)+sizeof(uint32_t));const auto row_cap=limits.logical_bytes/row_bytes;
    if(limits.entity_rows>row_cap)limits.entity_rows=row_cap;
    if(limits.entity_rows>m->world.max_entities)limits.entity_rows=m->world.max_entities;
    if(!projection_limits_valid(limits)){admission_destroy(admission);return nullptr;}
    auto *t=static_cast<LocalTransport *>(calloc(1,sizeof(LocalTransport)));if(!t){admission_destroy(admission);return nullptr;}
    // NetSocket defaults to fd=-1, Connection defaults to no_seat. calloc
    // does not execute these initializers; establish the explicit state.
    t->listener={};t->endpoint={};t->match=m;t->count=seat_count+pending;t->seat_count=seat_count;
    t->authority_fingerprint=cfg.authority_fingerprint;t->admission=admission;
    t->admission_timeout_ms=cfg.admission_timeout_ms?cfg.admission_timeout_ms:call_timeout_ms;
    t->projection_limits=limits;t->projection=projection_writer_create(m,limits);
    t->seats=static_cast<Seat *>(calloc(t->seat_count,sizeof(Seat)));
    t->connections=static_cast<Connection *>(calloc(t->count,sizeof(Connection)));
    auto fail=[&]()->LocalTransport *{transport_close(t);return nullptr;};
    if(!t->seats||!t->connections||!t->projection)return fail();
    for(uint32_t i=0;i<t->count;++i)t->connections[i]={};
    for(uint32_t i=0;i<t->seat_count;++i){
        uint32_t player=0;
        if(admission)player=admission_player(admission,i);
        else {
            if(!cfg.seats[i])return fail();
            while(player<m->player_count&&strcmp(m->players[player].id,cfg.seats[i]))++player;
        }
        if(player>=m->player_count)return fail();
        for(uint32_t j=0;j<i;++j)if(t->seats[j].player==player)return fail();
        t->seats[i]={m->players[player].entity,player,false};
    }
    t->methods=local_methods({authorize,t});rpc::RpcConfig rpc_config{};
    auto session_cfg=local_session_config();session_cfg.security=cfg.security;session_cfg.pending_admission_limit=pending;
    // Endpoint and admission policy were checked before opening any socket.
    if(!t->methods||!local_rpc_config(t->methods,t->count,&rpc_config)||
       session::net_server_open(&t->listener,&address,int(t->count),t->count,session_cfg).status!=net::net_ok||
       net::net_local_address(t->listener.listener,&address).status!=net::net_ok||
       rpc::rpc_open(&t->endpoint,&t->listener,rpc_config).status!=net::net_ok)return fail();
    *bound_port=net::net_port(&address);return t;
}
bool transport_tick(LocalTransport *t,uint64_t now){
    if(!t)return true;
    projection_writer_invalidate(t->projection); // next authoritative transport epoch
    uint32_t active_seats=0; // ephemeral scheduling hint, not admission authority
    for(uint32_t i=0;i<t->count;++i){auto &c=t->connections[i];
        c.requests=0;
        if(t->admission&&c.peer.generation&&c.seat==detail::no_seat&&
           now>=c.admission_started&&now-c.admission_started>=t->admission_timeout_ms){
            ++t->stats.auth_timeout;retire(*t,c,now);continue;
        }
        if(c.snapshot.logical&&(now<c.snapshot.started_ms||now-c.snapshot.started_ms>=call_timeout_ms)){
            ++t->stats.reply_failures;retire(*t,c,now);continue;
        }
        if(c.pending.kind!=NONE){
            net::NetStatus status{};
            if(reply(*t,c.pending,&status)){if(c.close_after_reply)retire(*t,c,now);}
            else if(status!=net::net_backpressure){++t->stats.reply_failures;retire(*t,c,now);}
        }
        if(c.peer.generation&&c.snapshot.logical&&c.pending.kind==NONE)snapshot_advance(*t,c,now);
        if(c.peer.generation&&c.seat<t->seat_count)++active_seats;
    }
    const uint32_t budget=t->count*events_per_peer_tick;
    for(uint32_t i=0;i<budget;++i){
        rpc::TypedEvent event{};
        const auto result=rpc::typed_poll(t->methods,&t->endpoint,now,&event);
        if(result.status!=net::net_ok)return false;
        const auto &e=event.transport;if(e.kind==rpc::rpc_none)break;
        if(e.kind==rpc::rpc_session_event){event_session(*t,e,now);continue;}
        auto *c=find(*t,e.peer);
        if(e.kind==rpc::rpc_denied){
            if(t->admission||(event.method&&(event.method->access&awaiting_admission)))scrub(*t,e.peer);
            if(!c){session::net_server_disconnect(&t->listener,e.peer,now);continue;}
            if((t->admission&&c->seat==detail::no_seat)||(event.method&&(event.method->access&awaiting_admission)))++t->stats.auth_denied;
            else ++t->stats.rejected;
            if(c->requests>=requests_per_tick)++t->stats.rate_limited;
            else ++c->requests;
            // Do not retain authority for unassigned or invalid seats, or
            // accumulate denied responses behind a congested peer.
            if(c->seat>=t->seat_count||!t->seats[c->seat].assigned||!seat_valid(*t,t->seats[c->seat])||
               c->close_after_reply||e.transport.status!=net::net_ok)retire(*t,*c,now);
            continue;
        }
        if(e.kind==rpc::rpc_invalid_wire){
            ++t->stats.malformed;
            // A typed error reply may already have drained successfully. A
            // malformed peer unable to drain errors loses its authority,
            // rather than filling the global bounded RPC pending registry.
            if(t->admission||(event.method&&(event.method->access&awaiting_admission)))scrub(*t,e.peer);
            if(c&&t->admission&&c->seat==detail::no_seat){++t->stats.auth_denied;retire(*t,*c,now);}
            else if(c&&e.transport.status!=net::net_ok)retire(*t,*c,now);
            continue;
        }
        if(!c){
            if(t->admission||(event.method&&(event.method->access&awaiting_admission)))scrub(*t,e.peer);
            continue;
        }
        if(t->admission&&c->seat==detail::no_seat&&(e.kind==rpc::rpc_unknown_method||e.kind==rpc::rpc_overloaded)){
            scrub(*t,c->peer);++t->stats.auth_denied;retire(*t,*c,now);continue;
        }
        if((e.kind==rpc::rpc_unknown_method||e.kind==rpc::rpc_overloaded)&&e.transport.status!=net::net_ok){
            retire(*t,*c,now);continue;
        }
        if((e.kind==rpc::rpc_timeout||e.kind==rpc::rpc_cancelled||e.kind==rpc::rpc_disconnected)&&e.incoming&&c->snapshot.logical&&
           c->snapshot.ack.event.transport.call.value==e.call.value){++t->stats.reply_failures;retire(*t,*c,now);continue;}
        if((e.kind==rpc::rpc_timeout||e.kind==rpc::rpc_cancelled||e.kind==rpc::rpc_disconnected)&&e.incoming&&
           c->pending.kind!=NONE&&c->pending.event.transport.call.value==e.call.value){
            if(c->close_after_reply||c->pending.kind==AUTH||c->pending.kind==SNAPSHOT){++t->stats.reply_failures;retire(*t,*c,now);continue;}
            c->pending={};++t->stats.reply_failures;continue;
        }
        if(e.kind!=rpc::rpc_request||!event.valid||!event.method)continue;
        // A request reaching this point has already passed the phase and
        // live-seat gate in typed_poll. Admission still verifies credentials.
        if(event.method->access&awaiting_admission){authenticate(*t,*c,event,now);continue;}
        if(c->requests>=requests_per_tick||c->pending.kind!=NONE||c->snapshot.logical){
            ++t->stats.rate_limited;
            send(*t,*c,pending_event(event,ERROR,rpc::rpc_busy),now);continue;
        }
        ++c->requests;
        const auto &seat=t->seats[c->seat];
        if(!strcmp(event.method->key,info_method)){
            auto p=pending_event(event,INFO);strcpy(p.info.player,t->match->players[seat.player].id);
            p.info.tick=t->match->tick;p.info.authority_fingerprint=t->authority_fingerprint;p.info.projection_limits=t->projection_limits;send(*t,*c,p,now);
        }else if((!strcmp(event.method->key,order_method)||!strcmp(event.method->key,placement_method)||!strcmp(event.method->key,production_method))&&event.value){
            // MatchRuntime, not the transport, performs ownership, visibility,
            // target and native subsystem checks. Peer supplies only intent.
            // Compatibility must be established on this generation by an
            // actual matching snapshot enqueue. Info alone proves nothing.
            if(!c->synchronized){
                ++t->stats.rejected;send(*t,*c,pending_event(event,ERROR,rpc::rpc_application_error),now);continue;
            }
            if(e.call.value<=c->processed_order){
                send(*t,*c,pending_event(event,ERROR,rpc::rpc_application_error),now);continue;
            }
            c->processed_order=e.call.value;
            projection_writer_invalidate(t->projection); // same-tick mutation may change membership/centre
            bool accepted{};
            if(!strcmp(event.method->key,placement_method))accepted=match_place_portable(t->match,seat.owner,*static_cast<const PortablePlacementRequest *>(event.value));
            else if(!strcmp(event.method->key,production_method))accepted=match_production_portable(t->match,seat.owner,*static_cast<const PortableProductionRequest *>(event.value));
            else {const auto result=match_issue_portable(t->match,seat.owner,*static_cast<const PortableOrderRequest *>(event.value));accepted=result.status==PORTABLE_SUBMITTED&&result.order.accepted==1;}
            auto p=pending_event(event,ORDER);
            p.order={accepted,t->match->tick,c->processed_order};
            if(p.order.accepted)++t->stats.accepted;else ++t->stats.rejected;
            // Keep the rejection intentionally coarse: do not disclose the
            // existence or detailed state of enemy/hidden stable IDs.
            send(*t,*c,p,now);
        }else if(!strcmp(event.method->key,stock_method)&&event.value){
            StockReply response{};
            if((t->admission&&!c->synchronized)||!stock_query(*t->match,seat.owner,t->authority_fingerprint,*static_cast<const StockRequest *>(event.value),&response)){
                send(*t,*c,pending_event(event,ERROR,rpc::rpc_application_error),now);continue;
            }
            auto p=pending_event(event,STOCK);p.stock=response;send(*t,*c,p,now);
        }else if(!strcmp(event.method->key,snapshot_method)&&event.value){
            const auto &request=*static_cast<const SnapshotRequest *>(event.value);
            const uint8_t *wire{};size_t bytes{};
            if(request.authority_fingerprint!=t->authority_fingerprint){
                c->synchronized=false; // require revalidation after a mismatched request
                send(*t,*c,pending_event(event,ERROR,rpc::rpc_application_error),now);continue;
            }
            const auto limits=projection_limits_min(t->projection_limits,request.limits);
            if(c->snapshot_ordinal==UINT64_MAX||!projection_limits_valid(limits)||
               !(active_seats>1?projection_encode_batch(t->projection,*t->match,seat.owner,t->authority_fingerprint,&wire,&bytes,limits):
                 projection_encode(t->projection,*t->match,seat.owner,t->authority_fingerprint,&wire,&bytes,limits))){
                send(*t,*c,pending_event(event,ERROR,rpc::rpc_application_error),now);continue;
            }
            snapshot_start(*t,*c,event,wire,bytes,now);
        }else send(*t,*c,pending_event(event,ERROR,rpc::rpc_application_error),now);
    }
    return true;
}
TransportStats transport_stats(const LocalTransport *t){return t?t->stats:TransportStats{};}
void transport_close(LocalTransport *t){
    if(!t)return;
    rpc::rpc_close(&t->endpoint);session::net_server_close(&t->listener);rpc::typed_methods_destroy(t->methods);
    projection_writer_destroy(t->projection);admission_destroy(t->admission);
    if(t->connections)for(uint32_t i=0;i<t->count;++i)free(t->connections[i].snapshot.logical);
    free(t->seats);free(t->connections);free(t);
}
} // namespace veingine::examples::veinbash::server
