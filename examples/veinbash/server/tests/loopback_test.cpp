#include "assets.hpp"
#include "protocol.hpp"
#include "projection_client.hpp"
#include "remote_client.hpp"
#include "haul_input.hpp"
#include "order_input.hpp"
#include "production_input.hpp"
#include "motion_track.hpp"
#include "action_track.hpp"
#include "transport_internal.hpp"
#include <sys/socket.h>
#include <math.h>
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/loop/clock.hpp"
#include "veingine/scene/schema.hpp"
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
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Local RPC test: %s\n",label);exit(1);}}
uint64_t ns(){uint64_t now{};require(l::loop_monotonic_now(nullptr,&now),"monotonic clock");return now;}
uint64_t ms(){return ns()/UINT64_C(1000000);}
void wait(){require(l::loop_sleep_until(nullptr,ns()+UINT64_C(1000000)),"sleep");}
veingine::scene::Vec3 previous_motion_at(const v::remote::MotionTrack &track,uint64_t now,uint64_t duration){
    const auto elapsed=now-track.started;
    if(!duration||elapsed>=duration)return track.target;
    if(!elapsed)return track.displayed;
    const float weight=float(double(duration-elapsed)/double(duration));
    return {track.target.x+track.offset.x*weight,track.target.y+track.offset.y*weight,track.target.z+track.offset.z*weight};
}
struct TestPump {s::LocalTransport *transport;v::MatchRuntime *match;};
struct Client {t::NetClient net{};r::Rpc rpc{};r::TypedMethods *methods{};t::NetPeerId peer{};TestPump *pump{};};
void pump(Client &c){
    if(c.pump)require(s::transport_tick(c.pump->transport,ms())&&(!c.pump->match||v::match_tick(c.pump->match)),"local authority fixed step");
}
void close(Client &c){r::rpc_close(&c.rpc);t::net_client_close(&c.net);r::typed_methods_destroy(c.methods);c={};}
void connect(Client &c,uint16_t port,TestPump *test=nullptr){
    c.pump=test;
    n::NetAddress address{};r::RpcConfig config{};
    c.methods=s::local_methods();
    require(c.methods&&s::local_rpc_config(c.methods,1,&config),"typed registry");
    require(n::net_address(&address,"127.0.0.1",port).status==n::net_ok,"loopback address");
    require(t::net_client_open(&c.net,&address,s::local_session_config(),ms()).status==n::net_ok,"connect");
    require(r::rpc_open(&c.rpc,&c.net,config).status==n::net_ok,"rpc open");
    const auto deadline=ms()+5000;
    while(!c.peer.generation&&ms()<deadline){
        pump(c);r::TypedEvent event{};require(r::typed_poll(c.methods,&c.rpc,ms(),&event).status==n::net_ok,"handshake poll");
        if(event.transport.kind==r::rpc_session_event&&event.transport.session.kind==t::net_session_connected)c.peer=event.transport.peer;
        else if(event.transport.kind==r::rpc_session_event&&event.transport.session.kind!=t::net_session_none)require(false,"handshake failed");
        if(!c.peer.generation)wait();
    }
    require(c.peer.generation!=0,"connected generation");
}
r::TypedEvent response(Client &c,r::RpcCallId call){
    const auto deadline=ms()+5000;
    while(ms()<deadline){
        pump(c);r::TypedEvent event{};require(r::typed_poll(c.methods,&c.rpc,ms(),&event).status==n::net_ok,"response poll");
        if(event.transport.kind==r::rpc_response){
            require(event.transport.call.value==call.value&&event.valid,"valid matching reply");return event;
        }
        require(event.transport.kind==r::rpc_none||event.transport.kind==r::rpc_session_event,"unexpected RPC event");
        wait();
    }
    require(false,"response timeout");return {};
}
r::TypedEvent call(Client &c,const char *method,const void *request){
    r::RpcCallId id{};require(r::typed_call(c.methods,&c.rpc,c.peer,method,request,ms(),s::call_timeout_ms,&id).status==n::net_ok,"typed call");
    return response(c,id);
}
uint64_t info(Client &c,const char *expected){
    const auto event=call(c,s::info_method,nullptr);
    require(event.transport.status==r::rpc_success&&event.value,"seat info response");
    const auto &info=*static_cast<const s::PeerInfo *>(event.value);
    require(!strcmp(info.player,expected)&&info.authority_fingerprint,"server-assigned seat and exact authority signature");return info.authority_fingerprint;
}
void snapshot(Client &c,s::Projection &projection){
    s::SnapshotRequest request{projection.content_signature};r::RpcCallId id{};
    require(r::typed_call(c.methods,&c.rpc,c.peer,s::snapshot_method,&request,ms(),s::call_timeout_ms,&id).status==n::net_ok,"snapshot pull");
    s::ProjectionInbox inbox{};require(s::projection_inbox_begin(&inbox,c.peer,id),"single pending pull");
    const auto deadline=ms()+5000;
    while(ms()<deadline){
        pump(c);r::TypedEvent event{};require(r::typed_poll(c.methods,&c.rpc,ms(),&event).status==n::net_ok,"snapshot poll");
        if(event.transport.kind==r::rpc_session_event&&event.transport.session.kind==t::net_session_message){
            require(s::projection_inbox_frame(&inbox,event),"bounded sequential snapshot chunk");
        }else if(event.transport.kind==r::rpc_response){
            require(event.transport.call.value==id.value&&event.valid&&event.value&&event.transport.status==r::rpc_success,"snapshot typed ack");
            const auto reply=*static_cast<const s::SnapshotReply *>(event.value);
            const auto size=inbox.size;
            require(s::projection_inbox_finish(&inbox,&projection,event)==s::ProjectionReceive::committed,"full candidate accepted before publish");
            const auto saved_count=projection.count;auto *published=projection.current;
            require(!s::projection_apply(&projection,inbox.bytes,size,reply.tick,reply.ordinal,reply.processed_order)&&
                !s::projection_apply(&projection,inbox.bytes,size-1,reply.tick,reply.ordinal+1,reply.processed_order)&&
                !s::projection_apply(&projection,inbox.bytes,size,reply.tick+1,reply.ordinal+1,reply.processed_order)&&
                projection.count==saved_count&&projection.current==published,"stale/truncated/mismatched tick preserves published frame");
            // A different expected authored content fingerprint cannot
            // accept a structurally valid frame from this source.
            s::Projection incompatible{};require(s::projection_init(&incompatible,projection.content_signature^1),"incompatible checker");
            require(!s::projection_apply(&incompatible,inbox.bytes,size,reply.tick,reply.ordinal,reply.processed_order)&&!incompatible.count,
                "wrong content does not publish");
            s::projection_destroy(&incompatible);s::projection_inbox_destroy(&inbox);
            return;
        }else require(event.transport.kind==r::rpc_none,"unexpected snapshot event");
        wait();
    }
    require(false,"snapshot timeout");
}
bool order(Client &c,const v::PortableOrderRequest &request){
    const auto event=call(c,s::order_method,&request);
    require(event.transport.status==r::rpc_success&&event.value,"bounded order reply");
    return static_cast<const s::OrderReply *>(event.value)->accepted;
}
v::PortableOrderRequest move(v::MatchRuntime &m,uint32_t player){
    v::PortableOrderRequest request{};strcpy(request.key,v::order_key(v::ORDER_MOVE));
    const auto owner=m.players[player].entity;
    for(uint32_t i=0;i<m.initial_count;++i){
        const auto actor=m.initial_entities[i];if(v::world_owner(m.world,actor)!=owner)continue;
        request.actor=v::world_identity(m.world,actor);
        const auto *pose=static_cast<const veingine::scene::Transform *>(veingine::ecs::ecs_get_const(m.world.ecs,actor,m.world.scene.local));
        require(request.actor&&pose,"fixture stable actor and pose");
        const auto x=pose->translation.x,z=pose->translation.z;
        // Discover a real valid destination using the same native authority
        // in a test-only identical authored match; no guessed stable IDs.
        for(int dx=-2;dx<=2;++dx)for(int dz=-2;dz<=2;++dz){
            if(!dx&&!dz)continue;
            request.x=x+float(dx);request.z=z+float(dz);
            const auto tried=v::match_issue_portable(&m,owner,request);
            if(tried.status==v::PORTABLE_SUBMITTED&&tried.order.accepted==1)return request;
        }
    }
    require(false,"fixture reachable native move");return {};
}
void burst(Client &c){
    constexpr uint32_t count=s::requests_per_tick*3;
    r::RpcCallId calls[count]{};bool seen[count]{};
    for(uint32_t i=0;i<count;++i)
        require(r::typed_call(c.methods,&c.rpc,c.peer,s::info_method,nullptr,ms(),s::call_timeout_ms,&calls[i]).status==n::net_ok,"burst request");
    uint32_t complete=0,limited=0;const auto deadline=ms()+5000;
    while(complete<count&&ms()<deadline){
        r::TypedEvent event{};require(r::typed_poll(c.methods,&c.rpc,ms(),&event).status==n::net_ok,"burst poll");
        if(event.transport.kind==r::rpc_response){
            uint32_t i=0;while(i<count&&calls[i].value!=event.transport.call.value)++i;
            require(i<count&&!seen[i]&&event.valid,"one reply per burst request");seen[i]=true;++complete;
            if(event.transport.status==r::rpc_busy){require(!event.value,"busy has no payload");++limited;}
            else require(event.transport.status==r::rpc_success&&event.value,"burst info reply");
        }else require(event.transport.kind==r::rpc_none,"unexpected burst event");
        if(complete<count)wait();
    }
    require(complete==count&&limited>0&&limited<count,"actual per-peer rate bound observed");
}
veingine::scene::Transform pose(const v::MatchRuntime &m,uint64_t id){
    const auto actor=v::world_resolve_identity(m.world,id);
    const auto *p=static_cast<const veingine::scene::Transform *>(veingine::ecs::ecs_get_const(m.world.ecs,actor,m.world.scene.local));
    require(p,"actual authority pose");return *p;
}
void flush_client(Client &client){
    const auto deadline=ms()+1000;
    while(client.net.session.peer.tx_count&&ms()<deadline){
        const auto result=n::net_peer_flush(&client.net.session.peer);
        require(result.status==n::net_ok||result.status==n::net_would_block,"client flush");
        if(result.status==n::net_would_block)wait();
    }
    require(client.net.session.peer.tx_count==0,"flushed client request");
}
void backpressure(Client &client,s::LocalTransport &transport,const v::PortableOrderRequest &own){
    // Existing TCP handshake and authority are already tested separately.
    // Replace both idle, connected stream descriptors with an actual
    // nonblocking local socketpair solely for deterministic congestion. This
    // preserves the RPC/session generation and framing state, while avoiding
    // TCP ACK/window timing and emulator-specific buffering races.
    auto &peer=transport.listener.slots[0].peer;
    auto &remote=client.net.session.peer;
    require(!peer.tx_count&&!remote.tx_count,"idle framed streams before fault injection");
    int pair[2]{-1,-1};
    require(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0,pair),"actual local stream pair");
    n::net_close(&peer.socket);n::net_close(&remote.socket);
    peer.socket.fd=pair[0];remote.socket.fd=pair[1];
    const int small=4096;
    require(!setsockopt(peer.socket.fd,SOL_SOCKET,SO_SNDBUF,&small,sizeof(small)),"small kernel send budget");
    const uint8_t pad[1024]{};uint32_t blocked=0;
    for(uint32_t i=0;i<4096&&blocked<4;++i){
        while(n::net_peer_queue(&peer,2,1,pad,sizeof(pad)).status==n::net_ok){}
        while(n::net_peer_queue(&peer,2,1,nullptr,0).status==n::net_ok){}
        const auto result=n::net_peer_flush(&peer);
        require(result.status==n::net_ok||result.status==n::net_would_block,"saturate actual server socket");
        if(result.status==n::net_would_block&&!result.bytes&&peer.tx_capacity-peer.tx_count<8){++blocked;wait();}
        else blocked=0;
    }
    require(blocked==4,"actual bounded server TX full under backpressure");
    auto stop_order=own;strcpy(stop_order.key,v::order_key(v::ORDER_STOP));stop_order.x=stop_order.z=0;
    const auto before=s::transport_stats(&transport).accepted;r::RpcCallId id{};
    require(r::typed_call(client.methods,&client.rpc,client.peer,s::order_method,&stop_order,ms(),s::call_timeout_ms,&id).status==n::net_ok,"one order during congestion");
    flush_client(client);
    const auto deadline=ms()+1000;
    while(s::transport_stats(&transport).accepted==before&&ms()<deadline){pump(client);wait();}
    require(s::transport_stats(&transport).accepted==before+1&&transport.connections[0].pending.kind==s::detail::ORDER,
        "real native order executed once, validated reply deferred");
    for(unsigned i=0;i<4;++i){pump(client);wait();require(s::transport_stats(&transport).accepted==before+1,"reply retry does not execute order");}
    const auto received=response(client,id);
    require(received.transport.status==r::rpc_success&&received.value&&
        static_cast<const s::OrderReply *>(received.value)->accepted&&
        s::transport_stats(&transport).accepted==before+1&&transport.connections[0].pending.kind==s::detail::NONE,
        "deferred acknowledgement delivered exactly once without re-execution");
    puts("Actual congested socket: deferred reply, one accepted action, drained acknowledgement PASS");
}
void remote_fixture(const s::Options &options,const v::PortableOrderRequest &own,const v::PortableOrderRequest &foreign,const char *player,const char *other){
    s::MatchSession state{};volatile sig_atomic_t stop{};require(s::session_open(&state,options,&stop),"remote fixture");
    const char *seats[]{player,other};uint16_t port{};
    auto *transport=s::transport_open(state.match,{0,seats,2,state.authority_fingerprint},&port);require(transport&&port,"remote server");
    s::RemoteConfig cfg{state.authority_fingerprint,50,100,2};
    auto *a=s::remote_open(port,cfg,ms());require(a,"first remote");
    auto step=[&](s::RemoteClient *b=nullptr){
        require(s::transport_tick(transport,ms())&&v::match_tick(state.match),"remote authority tick");
        require(s::remote_tick(a,ms()),"remote A poll");if(b)require(s::remote_tick(b,ms()),"remote B poll");wait();
    };
    auto deadline=ms()+5000;
    while(!s::remote_projection(a)&&ms()<deadline)step();
    require(s::remote_projection(a)&&!strcmp(s::remote_player(a),player),"remote A verified");
    auto *b=s::remote_open(port,cfg,ms());require(b,"second remote");
    deadline=ms()+5000;while(!s::remote_projection(b)&&ms()<deadline)step(b);
    require(s::remote_projection(b)&&!strcmp(s::remote_player(b),other),"remote B verified");
    // The slow graphical owner drains the outstanding call without launching
    // new periodic pulls. Use actual TCP and actual monotonic deadlines.
    uint64_t call_remaining{};
    auto drain_a=[&](){
        const auto until=ms()+s::call_timeout_ms;
        while(s::remote_call_pending(a,ms(),&call_remaining)&&ms()<until){
            require(s::transport_tick(transport,ms())&&v::match_tick(state.match)&&s::remote_poll_only(a,ms())&&s::remote_tick(b,ms()),"poll-only actual socket progress");
            wait();
        }
        require(!s::remote_call_pending(a,ms(),&call_remaining),"single issued call drained");
    };
    drain_a();const auto idle_ordinal=s::remote_projection(a)->ordinal;
    require(l::loop_sleep_until(nullptr,ns()+(cfg.snapshot_interval_ms+1)*UINT64_C(1000000)),"slow render interval before poll-only");
    require(s::remote_poll_only(a,ms())&&!s::remote_call_pending(a,ms(),&call_remaining)&&s::remote_projection(a)->ordinal==idle_ordinal,
            "poll-only never dispatches a periodic pull");
    require(s::remote_tick(a,ms())&&s::remote_call_pending(a,ms(),&call_remaining)&&call_remaining<=s::call_timeout_ms,
            "normal dispatch exposes original real call deadline");
    drain_a();require(s::remote_projection(a)->ordinal>idle_ordinal,"drained actual snapshot publishes whole view");
    puts("Actual TCP poll-only slow-frame service: no rescheduling, exact snapshot PASS");
    const auto *b_player=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(state.match->world.ecs,state.match->players[1].entity,state.match->world.player));
    require(b_player&&b_player->headquarters.generation,"remote stock fixture building");
    const auto b_hq=v::world_identity(state.match->world,b_player->headquarters);
    const auto *resource=state.match->world.content->resources[0]->id;uint64_t amount{};
    require(v::inventory_quantity(v::logistics_inventory(state.match->logistics),b_player->headquarters,0,&amount)&&
        !s::remote_stock_request(a,b_hq,resource)&&s::remote_stock_request(b,b_hq,resource),"reusable API rejects foreign and queues own stock");
    auto stop_b=foreign;strcpy(stop_b.key,v::order_key(v::ORDER_STOP));stop_b.x=stop_b.z=0;
    uint64_t stop_b_seq{};require(s::remote_order(b,stop_b,&stop_b_seq),"queue mutation behind optional stock read");
    deadline=ms()+5000;while(s::remote_order_result(b,stop_b_seq).state!=s::RemoteOrderState::reconciled&&ms()<deadline)step(b);
    require(s::remote_order_result(b,stop_b_seq).state==s::RemoteOrderState::reconciled&&
        s::remote_stock_result(b).state!=s::RemoteStockState::ready,"queued mutation prioritizes user intent over stock scan");
    deadline=ms()+5000;while(s::remote_stock_result(b).state!=s::RemoteStockState::ready&&ms()<deadline)step(b);
    const auto result=s::remote_stock_result(b);
    require(result.state==s::RemoteStockState::ready&&result.building==b_hq&&result.quantity==amount&&!strcmp(result.resource,resource),"reusable typed actual stock reply");
    // Real socket, polling slower than the periodic snapshot cadence. Before
    // the fairness guard every idle frame launched another pull, leaving the
    // queued read permanently unsent; mutation/required reconciliation still
    // outrank optional queries as checked just above.
    require(s::remote_stock_request(b,b_hq,resource),"queue stock on slow render cadence");
    deadline=ms()+2000;
    while(s::remote_stock_result(b).state!=s::RemoteStockState::ready&&ms()<deadline){
        require(l::loop_sleep_until(nullptr,ns()+(cfg.snapshot_interval_ms+1)*UINT64_C(1000000)),"slow frame cadence");
        step(b);
    }
    const auto slow=s::remote_stock_result(b);
    require(slow.state==s::RemoteStockState::ready&&slow.building==b_hq&&slow.quantity==amount,"stock query cannot starve at low FPS");
    puts("Actual TCP low-FPS queued stock fairness PASS");

    const auto *row=s::projection_find(*s::remote_projection(a),own.actor);
    require(row&&row->owned&&!s::projection_find(*s::remote_projection(a),foreign.actor)&&
        s::projection_find(*s::remote_projection(b),foreign.actor)&&s::projection_find(*s::remote_projection(b),foreign.actor)->owned,"initial isolated snapshots");
    uint64_t seq{},seq2{},extra{};
    const auto base=row->transform;const auto before=s::transport_stats(transport).accepted;
    v::remote::MotionTrack local_track{};veingine::scene::Transform preview{},later{},displayed{};
    require(v::remote::motion_present(local_track,a,own.actor,2,ms(),&displayed),"initial actual displayed pose");
    require(!s::remote_order(a,foreign,&extra)&&s::remote_order(a,own,&seq),"local queue rejects foreign");
    uint64_t predicted{};
    require(s::remote_preview(a,own.actor,2,ms()+20,&preview,&predicted)&&predicted==seq&&
        (preview.translation.x!=base.translation.x||preview.translation.z!=base.translation.z)&&
        s::remote_order_result(a,seq).state==s::RemoteOrderState::queued&&s::transport_stats(transport).accepted==before,
        "queued input predicts before send/authority");
    deadline=ms()+1000;
    while(s::remote_order_result(a,seq).state==s::RemoteOrderState::queued&&ms()<deadline)step(b);
    require(s::remote_order_result(a,seq).state==s::RemoteOrderState::sent,"order outstanding");
    // Delay authority delivery while sampling real-time bounded presentation.
    const auto delayed=ms()+30;
    while(ms()<delayed){require(s::remote_tick(a,ms()),"flush pending order");require(v::remote::motion_present(local_track,a,own.actor,2,ms(),&displayed),"sample queued motion");wait();}
    require(s::remote_preview(a,own.actor,2.0f,ms()+100,&preview)&&s::remote_preview(a,own.actor,2.0f,ms()+1000,&later),"preview sampled");
    require(preview.translation.x==later.translation.x&&preview.translation.z==later.translation.z&&
        (preview.translation.x!=base.translation.x||preview.translation.z!=base.translation.z)&&
        s::projection_find(*s::remote_projection(a),own.actor)->transform.translation.x==base.translation.x&&
        s::transport_stats(transport).accepted==before,"delay: bounded presentation only, immutable authority");
    auto stop_order=own;strcpy(stop_order.key,v::order_key(v::ORDER_STOP));stop_order.x=stop_order.z=0;
    require(s::remote_order(a,stop_order,&seq2)&&seq2>seq&&!s::remote_order(a,own,&extra),"bounded ordered queue");
    require(s::remote_preview(a,own.actor,2,ms()+50,&preview,&predicted)&&predicted==seq2&&
        s::remote_preview(a,own.actor,2,ms()+1000,&later)&&preview.translation.x==later.translation.x&&preview.translation.z==later.translation.z,
        "queued Stop halts earlier predicted Move before ACK");
    deadline=ms()+5000;while(s::remote_order_result(a,seq).state!=s::RemoteOrderState::reconciled&&ms()<deadline)step(b);
    require(s::remote_order_result(a,seq).state==s::RemoteOrderState::reconciled&&
        s::remote_order_result(a,seq2).state!=s::RemoteOrderState::reconciled&&
        s::remote_preview(a,own.actor,2,ms()+100,&preview,&predicted)&&predicted==seq2&&
        preview.translation.x==s::projection_find(*s::remote_projection(a),own.actor)->transform.translation.x&&
        preview.translation.z==s::projection_find(*s::remote_projection(a),own.actor)->transform.translation.z,
        "first ACK rebases remaining Stop over fresh authoritative snapshot, not old predicted position");
    while(s::remote_order_result(a,seq2).state!=s::RemoteOrderState::reconciled&&ms()<deadline)step(b);
    require(s::remote_order_result(a,seq2).state==s::RemoteOrderState::reconciled&&s::transport_stats(transport).accepted==before+2,"two orders each accepted once and snapshot reconciled");
    const auto correction_time=ms();const auto prior_ack=previous_motion_at(local_track,correction_time,cfg.snapshot_interval_ms);
    require(v::remote::motion_present(local_track,a,own.actor,2,correction_time,&preview)&&
        preview.translation.x==prior_ack.x&&preview.translation.z==prior_ack.z&&
        v::remote::motion_present(local_track,a,own.actor,2,correction_time+cfg.snapshot_interval_ms,&later)&&
        later.translation.x==s::projection_find(*s::remote_projection(a),own.actor)->transform.translation.x&&
        later.translation.z==s::projection_find(*s::remote_projection(a),own.actor)->transform.translation.z,
        "ACK correction starts at displayed position then reaches exact authority");
    // Authored append order remains authoritative-only even before transmission.
    auto appended=own;appended.append=true;const auto append_base=s::projection_find(*s::remote_projection(a),own.actor)->transform;
    require(s::remote_order(a,appended,&seq)&&s::remote_preview(a,own.actor,2,ms()+100,&preview,&predicted)&&!predicted&&
        preview.translation.x==append_base.translation.x&&preview.translation.z==append_base.translation.z,
        "queued append is never locally predicted");
    require(s::remote_order(a,stop_order,&seq2),"stop after authoritative append");
    deadline=ms()+5000;while(s::remote_order_result(a,seq2).state!=s::RemoteOrderState::reconciled&&ms()<deadline)step(b);
    require(s::remote_order_result(a,seq).state==s::RemoteOrderState::reconciled&&s::remote_order_result(a,seq2).state==s::RemoteOrderState::reconciled,
        "append and stop each reach native authority");
    const auto &start=*state.match->players[0].start;
    v::PortablePlacementRequest found{};strcpy(found.key,v::immediate_key(v::IMMEDIATE_FOUND));strcpy(found.prefab,state.match->world.content->buildings[start.building]->id);
    found.x=start.x;found.z=start.z;const auto count_before=s::remote_projection(a)->count;
    require(s::remote_place(a,found,&seq)&&s::remote_projection(a)->count==count_before,"placement queued with no local predicted entity");
    deadline=ms()+5000;while(s::remote_order_result(a,seq).state!=s::RemoteOrderState::reconciled&&ms()<deadline)step(b);
    const auto *founded=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(state.match->world.ecs,state.match->players[0].entity,state.match->world.player));
    require(s::remote_order_result(a,seq).state==s::RemoteOrderState::reconciled&&founded&&founded->headquarters.generation,"placement shares accepted snapshot reconciliation");
    const auto hq=v::world_identity(state.match->world,founded->headquarters);const auto *projected=s::projection_find(*s::remote_projection(a),hq);
    require(projected&&projected->building&&projected->owned&&projected->finished,"actual authority HQ, not client-created");
    require(s::remote_place(a,found,&seq),"duplicate placement queued as intent");
    deadline=ms()+5000;while(s::remote_order_result(a,seq).state!=s::RemoteOrderState::rejected&&ms()<deadline)step(b);
    require(s::remote_order_result(a,seq).state==s::RemoteOrderState::rejected,"native placement denial through reusable queue");
    auto invalid=own;invalid.x=1e20f;invalid.z=1e20f;
    v::remote::MotionTrack reject_track{};
    require(s::remote_order(a,invalid,&seq),"queue invalid native destination");
    const auto first_reject_sample=ms(),delay_reject=first_reject_sample+30;
    require(v::remote::motion_present(reject_track,a,own.actor,2,first_reject_sample,&displayed)&&
        v::remote::motion_present(reject_track,a,own.actor,2,delay_reject,&displayed),"deterministic delayed visual samples");
    while(ms()<delay_reject){require(s::remote_tick(a,ms()),"delay invalid input delivery");wait();}
    const auto rejected_origin=s::projection_find(*s::remote_projection(a),own.actor)->transform;
    require(displayed.translation.x!=rejected_origin.translation.x||displayed.translation.z!=rejected_origin.translation.z,"nontrivial predicted visual displacement before reject");
    deadline=ms()+5000;while(s::remote_order_result(a,seq).state!=s::RemoteOrderState::rejected&&ms()<deadline)step(b);
    require(s::remote_order_result(a,seq).state==s::RemoteOrderState::rejected,"server rejection retires prediction");
    const auto *p=s::remote_projection(a);require(p,"last immutable snapshot");
    require(s::remote_preview(a,own.actor,2,ms()+100,&preview)&&preview.translation.x==s::projection_find(*p,own.actor)->transform.translation.x,"rejected prediction removed");
    const auto reject_time=ms();const auto prior_reject=previous_motion_at(reject_track,reject_time,cfg.snapshot_interval_ms);
    require(v::remote::motion_present(reject_track,a,own.actor,2,reject_time,&preview)&&
        preview.translation.x==prior_reject.x&&preview.translation.z==prior_reject.z&&
        v::remote::motion_present(reject_track,a,own.actor,2,reject_time+cfg.snapshot_interval_ms,&later)&&
        later.translation.x==s::projection_find(*p,own.actor)->transform.translation.x&&
        later.translation.z==s::projection_find(*p,own.actor)->transform.translation.z,
        "rejected input corrects exactly without snap or authority mutation");
    const auto enemy=v::world_resolve_identity(state.match->world,foreign.actor);
    auto *enemy_pose=static_cast<veingine::scene::Transform *>(veingine::ecs::ecs_get(state.match->world.ecs,enemy,state.match->world.scene.local));
    require(enemy_pose,"foreign actor live transform fixture");
    enemy_pose->translation=pose(*state.match,own.actor).translation;
    deadline=ms()+5000;while(!s::projection_find(*s::remote_projection(a),foreign.actor)&&ms()<deadline)step(b);
    const auto *visible=s::projection_find(*s::remote_projection(a),foreign.actor);
    require(visible&&!visible->owned&&!s::remote_order(a,foreign,&extra),"currently visible foreign actor remains ineligible for local intent");
    require(s::remote_preview(a,foreign.actor,100,ms()+1000,&preview)&&preview.translation.x==visible->transform.translation.x&&preview.translation.z==visible->transform.translation.z,"foreign actor never predicted");
    puts("Actual TCP movement: pre-send replay, delayed Move/Stop and exact ACK/reject correction PASS");
    require(s::remote_order(a,own,&seq),"queue before loss");
    deadline=ms()+1000;
    while(s::remote_order_result(a,seq).state==s::RemoteOrderState::queued&&ms()<deadline)step(b);
    require(s::remote_order_result(a,seq).state==s::RemoteOrderState::sent,"loss test has unacknowledged command");
    // Simulate absent authority for the full RPC deadline with caller-provided
    // monotonic time; no wall-clock stall and no request retries.
    require(!s::remote_tick(a,ms()+s::call_timeout_ms+1)&&s::remote_state(a)==s::RemoteState::fault&&
        s::remote_fault_detail(a).stage==s::RemoteFaultStage::deadline&&!s::remote_projection(a)&&s::remote_order_result(a,seq).state==s::RemoteOrderState::abandoned,"missing response faults and abandons");
    s::remote_close(a);a=b;b=nullptr;
    auto wrong_cfg=cfg;wrong_cfg.authority_fingerprint^=1;
    auto *wrong=s::remote_open(port,wrong_cfg,ms());require(wrong,"incompatible remote open");
    deadline=ms()+5000;while(s::remote_state(wrong)!=s::RemoteState::fault&&ms()<deadline){
        step();s::remote_tick(wrong,ms());
    }
    require(s::remote_state(wrong)==s::RemoteState::fault&&s::remote_failure(wrong)==s::RemoteFailure::content_mismatch&&!s::remote_projection(wrong),"independent fingerprint mismatch never commits");
    s::remote_close(wrong);
    require(s::remote_order(a,foreign,&seq),"queue before disconnect");
    s::transport_close(transport);deadline=ms()+5000;
    while(s::remote_tick(a,ms())&&ms()<deadline)wait();
    require(!s::remote_projection(a)&&s::remote_order_result(a,seq).state==s::RemoteOrderState::abandoned,"disconnect clears frame, ambiguous intent never replayed");
    const auto abandoned_stock=s::remote_stock_result(a);require(abandoned_stock.state==s::RemoteStockState::abandoned&&!abandoned_stock.building&&!abandoned_stock.quantity,"disconnect clears sampled private stock");
    s::remote_close(a);s::remote_close(b);s::session_close(&state);
    puts("Reusable two-client remote state machine: bounded queue, delayed preview, ACK/reconcile, foreign rejection, disconnect PASS");
}
void fog_fixture(const s::Options &options,const char *player,const char *other){
    s::MatchSession state{};volatile sig_atomic_t stopping{};
    require(s::session_open(&state,options,&stopping),"fog authority fixture");
    auto &m=*state.match;const auto owner=m.players[0].entity;
    const char *seats[]{player,other};uint16_t port{};
    auto *transport=s::transport_open(&m,{0,seats,2,state.authority_fingerprint},&port);require(transport&&port,"fog real TCP authority");
    TestPump driver{transport,&m};Client a{},b{};connect(a,port,&driver);info(a,player);connect(b,port,&driver);info(b,other);
    s::Projection pa{},pb{};require(s::projection_init(&pa,state.authority_fingerprint)&&s::projection_init(&pb,state.authority_fingerprint),"fog projections");
    auto exact=[&](const s::Projection &p,uint32_t player_index){
        require(p.fog.columns==v::map_columns(m.world.map)&&p.fog.rows==v::map_rows(m.world.map)&&p.fog.revision==v::fog_revision(m.fog,player_index),"actual fog dimensions/revision");
        for(uint32_t cell=0;cell<v::map_cell_count(m.world.map);++cell)
            require(s::projection_fog_at(p,cell)==v::fog_at(m.fog,player_index,cell),"every projected fog cell exact");
        uint32_t visible=0;
        for(uint32_t i=0;i<m.economy.deposit_count;++i){
            v::LogisticsAccess access{};uint32_t cell{};
            const auto entity=v::logistics_deposit_entity(m.logistics,i);
            const auto *deposit=s::projection_find_deposit(p,v::world_identity(m.world,entity));
            require(v::logistics_deposit_access(m.logistics,i,&access)&&v::map_world_to_cell(m.world.map,access.x,access.z,&cell),"actual harvest access");
            if(v::fog_at(m.fog,player_index,cell)!=v::FOG_VISIBLE){require(!deposit,"hidden current quantity absent");continue;}
            ++visible;uint64_t left{};
            require(deposit&&deposit->render.deposit==i&&deposit->render.resource==m.economy.deposits[i].resource&&deposit->render.access_cell==cell&&
                v::inventory_deposit_remaining(v::logistics_inventory(m.logistics),entity,&left)&&left==deposit->render.remaining,"visible finite deposit exact");
        }
        require(visible==p.deposit_count,"complete visible deposit set");
    };
    snapshot(a,pa);snapshot(b,pb);exact(pa,0);exact(pb,1);
    require(pa.fog.bytes&&pa.fog.bytes==pb.fog.bytes&&memcmp(pa.fog_wire,pb.fog_wire,pa.fog.bytes),"distinct player fog grids");
    // Select a real single-unit resource visible to A only, with any required tool.
    auto *ledger=v::logistics_inventory(m.logistics);veingine::ecs::EcsEntity worker{},source{};
    uint32_t access_cell{};uint64_t remaining{};uint64_t id{};v::LogisticsAccess access{};
    for(uint32_t i=0;i<pa.deposit_count&&!worker.generation;++i){
        const auto &row=pa.deposits[i];const auto &def=m.economy.deposits[row.render.deposit];
        if(row.render.remaining!=1||s::projection_find_deposit(pb,row.id))continue;
        for(uint32_t j=0;j<m.initial_count;++j){
            const auto actor=m.initial_entities[j];
            if(v::world_owner(m.world,actor)!=owner||(def.required_tool!=v::inventory_no_tool&&!v::inventory_has_equipped(ledger,actor,def.required_tool)))continue;
            worker=actor;source=v::logistics_deposit_entity(m.logistics,row.render.deposit);id=row.id;remaining=row.render.remaining;access_cell=row.render.access_cell;
            require(v::logistics_deposit_access(m.logistics,row.render.deposit,&access),"visible source access");break;
        }
    }
    require(worker.generation&&source.generation&&remaining==1&&id,"real own-visible finite source and tool");
    // Fixture moves a worker to the native access point, then uses the actual
    // ledger extraction operation (which itself enforces ownership/tool/capacity).
    auto *pose=static_cast<veingine::scene::Transform *>(veingine::ecs::ecs_get(m.world.ecs,worker,m.world.scene.local));
    require(pose,"worker transform");pose->translation.x=access.x;pose->translation.z=access.z;
    require(v::match_tick(&m)&&v::inventory_extract(ledger,owner,worker,source,1)==v::INVENTORY_OK,"actual finite extraction");
    snapshot(a,pa);snapshot(b,pb);exact(pa,0);exact(pb,1);
    const auto *observed=s::projection_find_deposit(pa,id);
    require(observed&&observed->render.remaining==0&&!s::projection_find_deposit(pb,id),"actual visible depletion to zero not sent to hidden peer");
    // Corrupt a complete otherwise valid envelope. The fog revision, entity
    // membership and deposits must publish atomically, no partial replacement.
    const uint8_t *wire{};size_t size{},prefix{},cells{},fog_bytes{};s::ProjectionEnvelope h{};
    require(s::projection_encode(transport->projection,m,owner,state.authority_fingerprint,&wire,&size)&&
        veingine::schema::schema_wire_size(s::projection_envelope_schema(),&prefix)&&
        veingine::schema::schema_wire_decode(s::projection_envelope_schema(),wire,prefix,&h)&&
        s::fog_projection_size(h.columns,h.rows,&cells,&fog_bytes),"actual fog envelope");
    const size_t fog_pos=size-fog_bytes;uint8_t bad[s::projection_wire_limit]{};
    auto *published=pa.current;auto *published_deposits=pa.deposits;auto *published_fog=pa.fog_wire;const auto old_revision=pa.fog.revision;
    auto reject=[&](){require(!s::projection_apply(&pa,bad,size,m.tick,pa.ordinal+1,pa.processed_order)&&pa.current==published&&
        pa.deposits==published_deposits&&pa.fog_wire==published_fog&&pa.fog.revision==old_revision,"invalid fog/deposit envelope preserves all published groups");};
    memcpy(bad,wire,size);bad[fog_pos]|=3;reject();
    memcpy(bad,wire,size);bad[fog_pos+access_cell/4]&=uint8_t(~(3u<<((access_cell%4)*2)));reject(); // changed data under same revision
    ++h.fog_revision;require(veingine::schema::schema_wire_encode(s::projection_envelope_schema(),&h,bad,prefix),"new revision test");
    reject(); // deposit remains encoded while its access cell became hidden
    // All A observers leave the source; it becomes explored, no current quantity.
    const auto &far=*m.players[1].start;
    for(uint32_t i=0;i<m.initial_count;++i){
        const auto actor=m.initial_entities[i];if(v::world_owner(m.world,actor)!=owner)continue;
        auto *p=static_cast<veingine::scene::Transform *>(veingine::ecs::ecs_get(m.world.ecs,actor,m.world.scene.local));
        require(p,"fixture observer move");p->translation.x=far.x;p->translation.z=far.z;
    }
    require(v::match_tick(&m)&&v::fog_at(m.fog,0,access_cell)==v::FOG_EXPLORED,"actual explored history after observers leave");
    snapshot(a,pa);exact(pa,0);require(s::projection_fog_at(pa,access_cell)==v::FOG_EXPLORED&&!s::projection_find_deposit(pa,id),"explored fog with no current hidden stock");
    close(a);close(b);s::projection_destroy(&pa);s::projection_destroy(&pb);s::transport_close(transport);s::session_close(&state);
    puts("Actual two-client fog/deposits: byte-exact per-seat cells, finite extraction to zero, hidden/ explored stock excluded, atomic malformed frame PASS");
}
void generated_work_route_fixture(const s::Options &base,const char *player){
    s::Options options=base;options.map="reach_of_the_fallen_shoregroves";options.has_map_seed=true;options.map_seed=0;
    s::MatchSession state{};volatile sig_atomic_t stopping{};
    require(s::session_open(&state,options,&stopping),"actual V4 route probe");
    auto &m=*state.match;const auto owner=m.players[0].entity;const auto &start=*m.players[0].start;
    const char *seats[]{player};uint16_t port{};
    auto *transport=s::transport_open(&m,{0,seats,1,state.authority_fingerprint},&port);require(transport&&port,"V4 native TCP route fixture");
    TestPump driver{transport,&m};Client client{};connect(client,port,&driver);info(client,player);
    s::Projection projection{};require(s::projection_init(&projection,state.authority_fingerprint),"V4 projection");snapshot(client,projection);
    v::PortablePlacementRequest placement{};strcpy(placement.key,v::immediate_key(v::IMMEDIATE_FOUND));
    strcpy(placement.prefab,m.world.content->buildings[start.building]->id);placement.x=start.x;placement.z=start.z;
    const auto placed=call(client,s::placement_method,&placement);
    require(placed.transport.status==r::rpc_success&&placed.value&&static_cast<const s::OrderReply *>(placed.value)->accepted,"V4 actual founding");
    snapshot(client,projection);
    const auto *owner_state=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(m.world.ecs,owner,m.world.player));
    require(owner_state&&owner_state->headquarters.generation,"V4 real HQ");
    const auto home=owner_state->headquarters;const uint64_t home_id=v::world_identity(m.world,home);
    const auto *hq=s::projection_find(projection,home_id);require(hq,"V4 actual HQ projection");
    v::PortableOrderRequest gather{};strcpy(gather.key,v::order_key(v::ORDER_GATHER));gather.target=home_id;
    auto *ledger=v::logistics_inventory(m.logistics);double best=INFINITY;uint32_t resource=UINT32_MAX;
    for(uint32_t i=0;i<projection.count;++i){
        const auto &actor=projection.current[i];if(!actor.owned||!actor.movable)continue;
        const auto e=v::world_resolve_identity(m.world,actor.id);if(!v::inventory_has_container(ledger,e))continue;
        for(uint32_t j=0;j<projection.deposit_count;++j){
            const auto &d=projection.deposits[j];const auto &def=m.economy.deposits[d.render.deposit];
            if(!d.render.remaining||!v::prefab_cargo_visible(*m.world.content->resources[d.render.resource])||
               (def.required_tool!=v::inventory_no_tool&&!v::inventory_has_equipped(ledger,e,def.required_tool)))continue;
            const auto &x=actor.transform.translation,&y=d.transform.translation,&z=hq->transform.translation;
            const double distance=hypot(double(x.x)-y.x,double(x.z)-y.z)+hypot(double(z.x)-y.x,double(z.z)-y.z);
            if(distance<best){best=distance;gather.actor=actor.id;gather.source=d.id;resource=d.render.resource;}
        }
    }
    require(gather.actor&&gather.source&&resource!=UINT32_MAX,"V4 same nearest equipped visible candidate as actual client");
    printf("V4_ROUTE_SELECTED actor=%llu source=%llu home=%llu resource=%s\n",(unsigned long long)gather.actor,
        (unsigned long long)gather.source,(unsigned long long)home_id,m.world.content->resources[resource]->id);
    const auto worker=v::world_resolve_identity(m.world,gather.actor);
    uint64_t initial{},stock{},carried{};require(v::inventory_quantity(ledger,home,resource,&initial)&&order(client,gather),"V4 real typed Gather");
    v::LogisticsPhase last_phase=v::LOGISTICS_COMPLETE;v::LogisticsStatus last_status=v::LOGISTICS_LIMIT;
    bool saw_extract=false,saw_cargo=false,saw_drop=false;
    const uint64_t ticks=UINT64_C(90000000000)/m.step_ns;
    for(uint64_t i=0;i<ticks&&stock<=initial;++i){
        require(v::match_tick(&m)&&v::inventory_quantity(ledger,home,resource,&stock)&&v::inventory_quantity(ledger,worker,resource,&carried),"V4 route tick");
        v::LogisticsTask task{};require(v::logistics_task(m.logistics,worker,&task),"V4 native task");
        if(task.phase!=last_phase||task.status!=last_status||i%(UINT64_C(5000000000)/m.step_ns)==0){
            const auto pos=pose(m,gather.actor).translation;v::RouteProgress route{};
            const bool progress=v::actors_route_progress(m.actors,worker,&route);
            printf("V4_ROUTE tick=%llu phase=%u status=%u carried=%llu stock=%llu x=%.3f z=%.3f route=%u destination=%u rank=%llu\n",
                (unsigned long long)m.tick,unsigned(task.phase),unsigned(task.status),(unsigned long long)carried,
                (unsigned long long)stock,double(pos.x),double(pos.z),unsigned(progress),route.destination,(unsigned long long)route.rank);
            last_phase=task.phase;last_status=task.status;
        }
        saw_extract|=task.phase==v::LOGISTICS_EXTRACTING;saw_cargo|=carried>0;saw_drop|=task.phase==v::LOGISTICS_DELIVERING;
    }
    require(saw_extract&&saw_cargo&&saw_drop&&stock>initial,"V4 same native route completes physical delivery");
    close(client);s::projection_destroy(&projection);s::transport_close(transport);s::session_close(&state);
}
void action_track_fixture(){
    // One fresh ordinal on EVERY rendered frame, slower than interpolation.
    // Old code continuously restarted at the last displayed position and
    // therefore never moved/advanced even with valid new observations.
    v::remote::MotionTrack motion{};veingine::scene::Vec3 position{};
    constexpr uint64_t interval=50,frame_gap=100;
    for(uint64_t i=0;i<5;++i){
        const float target=float(i)*2,expected=i?float(i-1)*2:0;
        require(v::remote::motion_track_sample(motion,{target,0,0},false,i+1,0,100+i*frame_gap,interval,&position)&&
                position.x==expected,"fresh ordinal low-FPS motion advances previous known target");
    }
    require(v::remote::motion_track_sample(motion,{8,0,0},false,6,0,600,interval,&position)&&position.x==8&&
            v::remote::motion_track_sample(motion,{8,0,0},false,7,0,700,interval,&position)&&position.x==8,
            "unchanged/Stop authority exact without extrapolation or restart");
    require(v::remote::motion_track_sample(motion,{1,0,0},true,8,0,800,interval,&position)&&position.x==1&&
            v::remote::motion_track_sample(motion,{3,0,0},true,1,0,900,interval,&position)&&position.x==3,
            "ownership and ordinal reset do not inherit stale motion");
    motion={};
    require(v::remote::motion_track_sample(motion,{0,0,0},true,1,0,100,interval,&position)&&
            v::remote::motion_track_sample(motion,{10,0,0},true,2,1,200,interval,&position)&&position.x==0&&
            v::remote::motion_track_sample(motion,{20,0,0},true,3,1,225,interval,&position)&&position.x==5&&
            v::remote::motion_track_sample(motion,{20,0,0},true,3,1,275,interval,&position)&&position.x==20,
            "fast retarget starts from elapsed prior correction then exact target");
    v::remote::ActionTrack slow{};v::ActorActionSample work{},seen{};work.kind=v::ACTOR_ACTION_EXTRACT;
    for(uint64_t i=0;i<5;++i){
        work.phase=float(i)*.125f;const float expected=i?float(i-1)*.125f:0;
        require(v::remote::action_present(slow,work,i+1,100+i*frame_gap,interval,&seen)&&seen.phase==expected,
                "fresh ordinal low-FPS work advances previous known phase");
    }
    work.flags=v::ACTOR_ACTION_COMMITTED;work.phase=0;
    require(v::remote::action_present(slow,work,6,600,interval,&seen)&&seen.phase==0&&seen.flags==work.flags,
            "work commit snaps even after a skipped render interval");
    work={};require(v::remote::action_present(slow,work,7,700,interval,&seen)&&seen.kind==v::ACTOR_ACTION_IDLE&&seen.phase==0,
            "interrupted work/Stop exact reset");
    puts("Deterministic low-FPS fresh ordinals: bounded motion/action progress and exact stop/commit PASS");
    v::remote::ActionTrack track{};v::ActorActionSample sample{},display{};
    sample.kind=v::ACTOR_ACTION_EXTRACT;sample.phase=.2f;
    require(v::remote::action_present(track,sample,1,100,50,&display)&&display.phase==sample.phase,"first received action sample");
    sample.phase=.6f;
    require(v::remote::action_present(track,sample,2,200,50,&display)&&display.phase==.2f&&
        v::remote::action_present(track,sample,2,225,50,&display)&&display.phase>.2f&&display.phase<sample.phase&&
        v::remote::action_present(track,sample,2,400,50,&display)&&display.phase==sample.phase,"bounded interpolation no extrapolation");
    sample.flags=v::ACTOR_ACTION_COMMITTED;sample.phase=0;
    require(v::remote::action_present(track,sample,3,401,50,&display)&&display.phase==0&&display.flags==sample.flags,"actual commit snaps");
    sample={};sample.cargo=0;
    require(v::remote::action_present(track,sample,4,402,50,&display)&&display.kind==v::ACTOR_ACTION_IDLE&&display.cargo==0,"Stop/cargo update immediate");
    sample.phase=1;
    require(!v::remote::action_present(track,sample,5,403,50,&display),"invalid idle phase rejected");
}
void gather_fixture(const s::Options &options,const char *player,const char *other){
    s::MatchSession state{};volatile sig_atomic_t stopping{};
    require(s::session_open(&state,options,&stopping),"gather authority fixture");
    auto &m=*state.match;const auto owner=m.players[0].entity;const auto &start=*m.players[0].start;
    auto *ledger=v::logistics_inventory(m.logistics);
    const char *seats[]{player,other};uint16_t port{};
    auto *transport=s::transport_open(&m,{0,seats,2,state.authority_fingerprint},&port);require(transport&&port,"gather TCP authority");
    TestPump driver{transport,&m};Client a{},b{};connect(a,port,&driver);info(a,player);connect(b,port,&driver);info(b,other);
    s::Projection pa{},pb{};require(s::projection_init(&pa,state.authority_fingerprint)&&s::projection_init(&pb,state.authority_fingerprint),"gather projections");
    snapshot(a,pa);snapshot(b,pb);
    const auto *initial=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(m.world.ecs,owner,m.world.player));
    const auto *enemy=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(m.world.ecs,m.players[1].entity,m.world.player));
    require(initial&&!initial->headquarters_placed&&enemy&&enemy->headquarters.generation,"distinct authored HQ policy");
    const auto enemy_hq=enemy->headquarters;
    const auto initial_count=veingine::ecs::ecs_entity_count(m.world.ecs);
    auto place=[&](Client &c,const v::PortablePlacementRequest &request,uint64_t *processed=nullptr){
        const auto ack=call(c,s::placement_method,&request);
        require(ack.transport.status==r::rpc_success&&ack.value,"bounded placement reply");
        const auto &r=*static_cast<const s::OrderReply *>(ack.value);
        require(r.processed_order==ack.transport.call.value&&r.tick<=m.tick,"shared processed command ack");
        if(processed)*processed=r.processed_order;
        return r.accepted;
    };
    v::PortablePlacementRequest found{};strcpy(found.key,v::immediate_key(v::IMMEDIATE_FOUND));
    strcpy(found.prefab,m.world.content->buildings[start.building]->id);found.x=start.x;found.z=start.z;
    auto wrong=found;strcpy(wrong.key,v::immediate_key(v::IMMEDIATE_RECIPE));
    require(!place(a,wrong),"placement cannot invoke another immediate capability");
    wrong=found;strcpy(wrong.prefab,"not_an_authored_building");require(!place(a,wrong),"unknown prefab denied");
    wrong=found;wrong.x=m.players[1].start->x;wrong.z=m.players[1].start->z;
    require(!place(a,wrong)&&!place(b,found)&&veingine::ecs::ecs_entity_count(m.world.ecs)==initial_count,"hidden/foreign HQ denied without mutation");
    require(place(a,found),"real typed HQ placement");
    const auto *founded=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(m.world.ecs,owner,m.world.player));
    require(founded&&founded->headquarters_placed&&founded->headquarters.generation,"authority owns installed HQ");
    const auto home=founded->headquarters;const auto home_id=v::world_identity(m.world,home);
    require(home_id&&v::world_owner(m.world,home)==owner&&v::world_owner(m.world,enemy_hq)==m.players[1].entity,"distinct seat ownership intact");
    const auto installed=veingine::ecs::ecs_entity_count(m.world.ecs);
    require(!place(a,found)&&veingine::ecs::ecs_entity_count(m.world.ecs)==installed,"fresh duplicate HQ intent denied");
    snapshot(a,pa);snapshot(b,pb);
    const auto *local_hq=s::projection_find(pa,home_id);
    require(local_hq&&local_hq->owned&&local_hq->building&&local_hq->finished&&local_hq->has_stock&&!s::projection_find(pb,home_id),"actual own HQ snapshot only");
    v::PortableOrderRequest gather{};strcpy(gather.key,v::order_key(v::ORDER_GATHER));gather.target=home_id;
    uint64_t before{},stock_before{};uint32_t resource{};bool accepted=false;
    for(uint32_t i=0;i<pa.deposit_count&&!accepted;++i){
        const auto &row=pa.deposits[i];const auto &def=m.economy.deposits[row.render.deposit];
        if(!row.render.remaining||!v::prefab_cargo_visible(*m.world.content->resources[def.resource])||s::projection_find_deposit(pb,row.id))continue;
        for(uint32_t j=0;j<m.initial_count&&!accepted;++j){
            const auto actor=m.initial_entities[j];if(v::world_owner(m.world,actor)!=owner||
               (def.required_tool!=v::inventory_no_tool&&!v::inventory_has_equipped(ledger,actor,def.required_tool)))continue;
            gather.actor=v::world_identity(m.world,actor);gather.source=row.id;
            resource=def.resource;before=row.render.remaining;
            require(v::inventory_quantity(ledger,home,resource,&stock_before),"real starting stock");
            accepted=order(a,gather);
        }
    }
    require(accepted,"visible native typed Gather accepted");
    auto foreign=gather;require(!order(b,foreign),"foreign typed Gather denied");
    const auto source=v::world_resolve_identity(m.world,gather.source),gather_worker=v::world_resolve_identity(m.world,gather.actor);
    uint64_t left=before,stock=stock_before;bool saw_extract=false,saw_cargo=false,stopped_with_cargo=false,saw_drop=false;
    // Freeze only fixture ticking while both real TCP pulls sample the same
    // authoritative tick; no position/inventory injection or local simulation.
    auto sample=[&](){driver.match=nullptr;snapshot(a,pa);snapshot(b,pb);driver.match=&m;
        const auto *actual=s::projection_find(pa,gather.actor);require(actual&&actual->owned&&!s::projection_find(pb,gather.actor),"owned action only, foreign worker hidden");return actual;};
    for(uint32_t i=0;i<6000&&stock<=stock_before;++i){
        require(v::match_tick(&m)&&v::inventory_deposit_remaining(ledger,source,&left)&&
                v::inventory_quantity(ledger,home,resource,&stock),"native gather tick");
        v::LogisticsTask task{};uint32_t cargo{};
        require(v::logistics_task(m.logistics,gather_worker,&task)&&v::inventory_visual_cargo(ledger,gather_worker,&cargo),"actual native work and cargo");
        const auto &deposit=m.economy.deposits[task.deposit_index];
        if(!saw_extract&&task.phase==v::LOGISTICS_EXTRACTING&&task.elapsed_ns&&task.elapsed_ns<deposit.work_ns){
            const auto *visual=sample();
            require(visual->action.kind==v::ACTOR_ACTION_EXTRACT&&visual->action.tool==deposit.required_tool&&
                fabsf(visual->action.phase-float(double(task.elapsed_ns)/deposit.work_ns))<1e-6f,"actual extraction phase and required tool");
            saw_extract=true;
        }
        if(!saw_cargo&&cargo==resource){
            const auto *visual=sample();require(visual->action.cargo==resource,"actual unreserved cargo identity");
            v::PortableOrderRequest stop{};stop.actor=gather.actor;strcpy(stop.key,v::order_key(v::ORDER_STOP));
            require(order(a,stop),"native Stop while carrying");
            visual=sample();require(visual->action.kind==v::ACTOR_ACTION_IDLE&&visual->action.cargo==resource,"Stop retained actual visible cargo, no fake work");
            stopped_with_cargo=true;require(order(a,gather),"resume physical Gather");saw_cargo=true;
        }
        if(!saw_drop&&task.phase==v::LOGISTICS_DELIVERING){
            const auto *visual=sample();require(visual->action.kind==v::ACTOR_ACTION_DROP,"actual unloading phase");saw_drop=true;
        }
    }
    require(left<before&&stock>stock_before&&saw_extract&&saw_cargo&&stopped_with_cargo&&saw_drop,
        "native typed Gather extracts and delivers actual finite stock, visible work and cargo");
    const auto *delivered=sample();uint32_t now_cargo{};
    require(v::inventory_visual_cargo(ledger,gather_worker,&now_cargo)&&delivered->action.cargo==now_cargo&&now_cargo==v::inventory_no_item,
        "actual delivered cargo removed");
    puts("Actual TCP extraction phase/tool, visible cargo, Stop retained cargo, unload and hidden foreign PASS");
    snapshot(a,pa);snapshot(b,pb);require(!s::projection_find_deposit(pb,gather.source),"hidden gathering quantity absent for foreign client");
    const auto *seen=s::projection_find_deposit(pa,gather.source);
    require(!seen||seen->render.remaining==left,"visible source updated by native Gather");
    // Site placement is physical: create an empty unfinished entity, not an
    // abstract purchase or production resource mutation.
    v::PortablePlacementRequest site{};strcpy(site.key,v::immediate_key(v::IMMEDIATE_PLACE_SITE));
    uint32_t definition=UINT32_MAX;
    for(uint32_t i=0;i<m.economy.building_count;++i)if(i!=start.building&&m.economy.buildings[i]->construction_input_count){definition=i;break;}
    require(definition<m.economy.building_count,"authored construction capability");
    strcpy(site.prefab,m.world.content->buildings[definition]->id);site.x=start.x;site.z=start.z;
    require(!place(a,site),"occupied HQ footprint rejects site");
    bool legal=false;
    for(uint32_t i=0;i<v::map_cell_count(m.world.map)&&!legal;++i){
        require(v::map_cell_center(m.world.map,i,&site.x,&site.z),"map cell center");
        legal=v::match_check_placement(m,owner,definition,site.x,site.z,false)==v::PLACEMENT_OK;
    }
    require(legal,"native legal visible construction cell");
    v::InventoryTotals prior{},after{};require(v::inventory_totals(ledger,home,&prior),"prior real stock");
    uint64_t placed_call{};const auto count_before=veingine::ecs::ecs_entity_count(m.world.ecs);
    require(place(a,site,&placed_call),"typed site placement");
    require(!place(a,site)&&!place(b,site)&&v::inventory_totals(ledger,home,&after)&&prior.units==after.units&&prior.mass_kg==after.mass_kg&&prior.stacks==after.stacks&&
            veingine::ecs::ecs_entity_count(m.world.ecs)==count_before+1,"duplicate/foreign site no extra entity or fabricated cost");
    snapshot(a,pa);snapshot(b,pb);uint64_t site_id{};
    for(uint32_t i=0;i<pa.count;++i){
        const auto &row=pa.current[i];if(row.owned&&row.building&&!row.finished&&!strcmp(row.render.prefab,site.prefab)){
            require(!site_id&&row.has_stock&&!row.stock.units&&!row.stock.stacks,"single empty physical site");site_id=row.id;
        }
    }
    require(site_id&&!s::projection_find(pb,site_id),"new authoritative unfinished site, hidden foreign");
    auto construct=gather;strcpy(construct.key,v::order_key(v::ORDER_CONSTRUCT));construct.source=0;construct.target=site_id;
    require(!order(a,construct)&&!order(b,construct),"native insufficient materials/foreign construction denied");
    // Existing portable Haul/Stop capabilities, no parallel transport
    // command schema or invented stock. Read actual owned finite source.
    v::PortableOrderRequest stop_order{};strcpy(stop_order.key,v::order_key(v::ORDER_STOP));stop_order.actor=gather.actor;
    require(order(a,stop_order)&&!order(b,stop_order),"own Stop/foreign Stop denial");
    const auto worker=v::world_resolve_identity(m.world,gather.actor),destination=v::world_resolve_identity(m.world,site_id);
    const auto *resource_key=m.world.content->resources[resource]->id;
    s::StockRequest query{state.authority_fingerprint,home_id,{}};strcpy(query.resource,resource_key);
    const auto sampled=call(a,s::stock_method,&query);
    require(sampled.transport.status==r::rpc_success&&sampled.value,"actual owned source stock query");
    const auto quantity=static_cast<const s::StockReply *>(sampled.value)->quantity;
    const auto denied_stock=call(b,s::stock_method,&query);
    require(denied_stock.transport.status==r::rpc_application_error&&!denied_stock.value,"foreign source quantity denied");
    uint64_t source_before{},site_before{},worker_before{};
    require(quantity&&v::inventory_quantity(ledger,home,resource,&source_before)&&source_before==quantity&&
        v::inventory_quantity(ledger,destination,resource,&site_before)&&!site_before&&
        v::inventory_quantity(ledger,worker,resource,&worker_before),"exact actual stock before Haul");
    v::PortableOrderRequest haul{};strcpy(haul.key,v::order_key(v::ORDER_HAUL));
    haul.actor=gather.actor;haul.source=home_id;haul.target=site_id;strcpy(haul.resource,resource_key);haul.quantity=1;
    auto foreign_haul=haul;foreign_haul.source=v::world_identity(m.world,enemy_hq);
    require(!order(a,foreign_haul)&&!order(b,haul)&&order(a,haul),"foreign source/worker denied, native Haul accepted");
    uint64_t source_after=source_before,site_after=site_before,worker_after=worker_before;
    for(uint32_t i=0;i<6000&&site_after<site_before+haul.quantity;++i)
        require(v::match_tick(&m)&&v::inventory_quantity(ledger,home,resource,&source_after)&&
            v::inventory_quantity(ledger,destination,resource,&site_after)&&v::inventory_quantity(ledger,worker,resource,&worker_after),"physical Haul ticks");
    require(site_after==site_before+haul.quantity&&source_after+site_after+worker_after==source_before+site_before+worker_before,
        "real delivered site supply, exact source/site/worker stock conserved");
    snapshot(a,pa);snapshot(b,pb);const auto *projected_site=s::projection_find(pa,site_id);
    v::InventoryTotals site_total{};
    require(projected_site&&projected_site->owned&&projected_site->has_stock&&v::inventory_totals(ledger,destination,&site_total)&&
        projected_site->stock.units==site_total.units&&!s::projection_find(pb,site_id),"actual own delivered stock projected, hidden site absent");
    printf("Actual typed TCP Haul: source %llu -> %llu, site %llu -> %llu, worker %llu -> %llu; conserved stock, foreign denied\n",
        (unsigned long long)source_before,(unsigned long long)source_after,(unsigned long long)site_before,(unsigned long long)site_after,
        (unsigned long long)worker_before,(unsigned long long)worker_after);
    // Inject the same previous placement call ordinal after its ACK drained.
    const auto accepted_count=s::transport_stats(transport).accepted,malformed=s::transport_stats(transport).malformed;
    a.rpc.next_call=placed_call;r::RpcCallId replay{};
    require(r::typed_call(a.methods,&a.rpc,a.peer,s::placement_method,&site,ms(),s::call_timeout_ms,&replay).status==n::net_ok&&replay.value==placed_call,"duplicate placement RPC ordinal");
    flush_client(a);const auto replay_deadline=ms()+1000;
    while(s::transport_stats(transport).malformed==malformed&&ms()<replay_deadline){pump(a);wait();}
    require(s::transport_stats(transport).malformed==malformed+1&&s::transport_stats(transport).accepted==accepted_count&&
        veingine::ecs::ecs_entity_count(m.world.ecs)==count_before+1,"replay discarded before any duplicate site");
    puts("Typed TCP placement: real HQ and empty site, hidden/foreign/duplicate rejection, insufficient construction, replay no mutation PASS");
    // Reconnect through the actual reusable client after the deliberate
    // raw replay revoked A. Exercise the same stock-selection helper used by
    // the graphical diagnostic, not a bespoke inventory read or prediction.
    close(a);
    auto *remote=s::remote_open(port,{state.authority_fingerprint,50,100,s::calls_per_peer},ms());require(remote,"actual reconnect remote haul client");
    auto step=[&](){require(s::transport_tick(transport,ms())&&v::match_tick(&m)&&s::remote_tick(remote,ms()),"remote haul step");wait();};
    auto deadline=ms()+5000;while(!s::remote_projection(remote)&&ms()<deadline)step();
    require(s::remote_projection(remote)&&!strcmp(s::remote_player(remote),player),"fresh remote owner verified");
    v::remote::HaulInput input{};require(v::remote::haul_select(input,*m.world.content,*s::remote_projection(remote),home_id,false),"CPU-only actual remote source selector");
    require(!v::remote::haul_select(input,*m.world.content,*s::remote_projection(remote),v::world_identity(m.world,enemy_hq),false),"foreign source selector denied");
    deadline=ms()+5000;while(input.state==v::remote::HaulState::searching&&ms()<deadline){step();v::remote::haul_poll(input,remote);}
    const auto *selected_key=v::remote::haul_resource(input);uint64_t observed_stock{};
    require(selected_key&&!strcmp(selected_key,resource_key)&&input.quantity&&
        v::inventory_quantity(ledger,home,resource,&observed_stock)&&observed_stock==input.quantity,"actual sampled positive owned resource");
    v::PortableOrderRequest next_haul{};next_haul.actor=gather.actor;
    v::remote::ContextOrderPick pick{};pick.haul=true;uint64_t delivery{};
    pick.own=home_id;require(v::remote::context_order(*s::remote_projection(remote),gather.actor,input,&delivery,pick,&next_haul)==v::remote::ContextOrderStatus::stock,"same source destination context denied");
    pick.own=v::world_identity(m.world,enemy_hq);require(v::remote::context_order(*s::remote_projection(remote),gather.actor,input,&delivery,pick,&next_haul)==v::remote::ContextOrderStatus::stock,"foreign source destination context denied");
    pick.own=site_id;require(v::remote::context_order(*s::remote_projection(remote),gather.actor,input,&delivery,pick,&next_haul)==v::remote::ContextOrderStatus::ready&&
        !strcmp(next_haul.key,v::order_key(v::ORDER_HAUL))&&next_haul.quantity==observed_stock,"actual remote context source/destination and sampled quantity");
    uint64_t sequence{};
    require(s::remote_order(remote,next_haul,&sequence),"reusable Haul intent queued");
    deadline=ms()+5000;while(s::remote_order_result(remote,sequence).state!=s::RemoteOrderState::reconciled&&ms()<deadline)step();
    require(s::remote_order_result(remote,sequence).state==s::RemoteOrderState::reconciled,"actual reusable Haul accepted and snapshot reconciled");
    const auto prior_site=site_after,prior_total=source_after+site_after+worker_after;
    for(uint32_t i=0;i<6000&&site_after<prior_site+next_haul.quantity;++i)
        require(v::match_tick(&m)&&v::inventory_quantity(ledger,home,resource,&source_after)&&
                v::inventory_quantity(ledger,destination,resource,&site_after)&&v::inventory_quantity(ledger,worker,resource,&worker_after),"remote native Haul fixed tick");
    require(site_after==prior_site+next_haul.quantity&&source_after+site_after+worker_after==prior_total,"real reusable selected stock delivered and conserved");
    printf("Actual RemoteClient haul input: sampled %llu units, site %llu -> %llu, total %llu conserved; same/foreign destination denied\n",
        (unsigned long long)observed_stock,(unsigned long long)prior_site,(unsigned long long)site_after,(unsigned long long)prior_total);
    s::remote_close(remote);close(b);s::projection_destroy(&pa);s::projection_destroy(&pb);s::transport_close(transport);s::session_close(&state);
    printf("Actual typed TCP Gather: finite quantity %llu -> %llu, owned delivered stock %llu -> %llu; foreign order denied\n",
        (unsigned long long)before,(unsigned long long)left,(unsigned long long)stock_before,(unsigned long long)stock);
}
void production_fixture(const char *root){
    s::Options options{};options.root=root;options.catalog="session_catalog.lua";options.map="production_fixture";
    s::MatchSession state{};volatile sig_atomic_t stop{};
    require(s::session_open(&state,options,&stop),"production authority fixture");
    auto &m=*state.match;const auto owner=m.players[0].entity,enemy=m.players[1].entity;
    auto hq=[&](auto o){return static_cast<const v::Player *>(veingine::ecs::ecs_get_const(m.world.ecs,o,m.world.player))->headquarters;};
    const auto home=hq(owner),hostile=hq(enemy);
    const auto home_id=v::world_identity(m.world,home),hostile_id=v::world_identity(m.world,hostile);
    auto *ledger=v::logistics_inventory(m.logistics);
    uint32_t timber{},plank{},camp{};
    require(v::content_find_resource(*m.world.content,"timber",&timber)&&v::content_find_resource(*m.world.content,"plank",&plank)&&
        v::content_find_building(*m.world.content,"camp",&camp),"authored production catalog");
    auto quantity=[&](auto e,uint32_t resource){uint64_t q{};require(v::inventory_quantity(ledger,e,resource,&q),"real production stock");return q;};
    const char *seats[]{m.players[0].id,m.players[1].id};uint16_t port{};
    auto *transport=s::transport_open(&m,{0,seats,2,state.authority_fingerprint},&port);require(transport&&port,"production TCP authority");
    TestPump driver{transport,&m};Client a{},b{};connect(a,port,&driver);info(a,seats[0]);connect(b,port,&driver);info(b,seats[1]);
    v::PortableProductionRequest recipe{};strcpy(recipe.key,v::immediate_key(v::IMMEDIATE_RECIPE));recipe.building=home_id;strcpy(recipe.choice,"split");
    const auto pre=call(a,s::production_method,&recipe);
    require(pre.transport.status==r::rpc_application_error&&!pre.value,"production denied prior to matching snapshot");
    s::Projection pa{},pb{};require(s::projection_init(&pa,state.authority_fingerprint)&&s::projection_init(&pb,state.authority_fingerprint),"production projections");
    snapshot(a,pa);snapshot(b,pb);
    require(home_id&&hostile_id&&!s::projection_find(pb,home_id),"hidden enemy production site");
    auto production=[&](Client &c,const v::PortableProductionRequest &request,uint64_t *processed=nullptr){
        const auto ack=call(c,s::production_method,&request);
        require(ack.transport.status==r::rpc_success&&ack.value,"typed production acknowledgement");
        const auto &result=*static_cast<const s::OrderReply *>(ack.value);
        require(result.processed_order==ack.transport.call.value&&result.tick<=m.tick,"shared production ordinal");
        if(processed)*processed=result.processed_order;
        return result.accepted;
    };
    auto wrong=recipe;wrong.building=hostile_id;
    require(!production(a,recipe)&&!production(b,recipe)&&!production(a,wrong),"insufficient stock and foreign production denied");
    wrong=recipe;strcpy(wrong.choice,"unknown");require(!production(a,wrong),"unknown recipe key denied");
    wrong=recipe;strcpy(wrong.key,v::immediate_key(v::IMMEDIATE_FOUND));require(!production(a,wrong),"arbitrary immediate key denied");
    v::PortableOrderRequest gather{};strcpy(gather.key,v::order_key(v::ORDER_GATHER));gather.target=home_id;
    for(uint32_t i=0;i<m.initial_count;++i)if(v::world_owner(m.world,m.initial_entities[i])==owner)gather.actor=v::world_identity(m.world,m.initial_entities[i]);
    require(pa.deposit_count==1&&gather.actor,"finite authored resource and worker");
    gather.source=pa.deposits[0].id;
    require(order(a,gather)&&!order(b,gather),"typed production Gather");
    for(uint32_t i=0;i<6000&&quantity(home,timber)<4;++i)require(v::match_tick(&m),"gather production input");
    v::PortableOrderRequest halt{};halt.actor=gather.actor;strcpy(halt.key,v::order_key(v::ORDER_STOP));
    require(quantity(home,timber)>=4&&order(a,halt),"finite input delivered and Stop");
    const auto timber_before=quantity(home,timber);
    require(production(a,recipe)&&!production(a,recipe)&&!production(b,recipe),"start recipe, busy and foreign denied");
    for(uint32_t i=0;i<6000&&quantity(home,plank)<2;++i)require(v::match_tick(&m),"recipe work");
    require(quantity(home,timber)==timber_before-2&&quantity(home,plank)==2,"recipe exact authored conversion");
    v::PortablePlacementRequest placement{};strcpy(placement.key,v::immediate_key(v::IMMEDIATE_PLACE_SITE));strcpy(placement.prefab,"camp");
    bool legal=false;for(uint32_t i=0;i<v::map_cell_count(m.world.map)&&!legal;++i){
        require(v::map_cell_center(m.world.map,i,&placement.x,&placement.z),"placement cell");
        legal=v::match_check_placement(m,owner,camp,placement.x,placement.z,false)==v::PLACEMENT_OK;
    }
    require(legal,"camp visible placement cell");
    const auto placed=call(a,s::placement_method,&placement);
    require(placed.transport.status==r::rpc_success&&placed.value&&static_cast<const s::OrderReply *>(placed.value)->accepted,"typed camp placement");
    snapshot(a,pa);uint64_t site_id{};
    for(uint32_t i=0;i<pa.count;++i)if(pa.current[i].owned&&pa.current[i].building&&!strcmp(pa.current[i].render.prefab,"camp"))site_id=pa.current[i].id;
    require(site_id,"actual site projection");
    const auto site=v::world_resolve_identity(m.world,site_id);
    auto haul=[&](uint32_t resource,uint64_t amount){
        const auto origin=quantity(home,resource),dest=quantity(site,resource);
        v::PortableOrderRequest intent{};strcpy(intent.key,v::order_key(v::ORDER_HAUL));
        intent.actor=gather.actor;intent.source=home_id;intent.target=site_id;intent.quantity=amount;
        strcpy(intent.resource,m.world.content->resources[resource]->id);
        require(order(a,intent)&&!order(b,intent),"typed production Haul");
        for(uint32_t i=0;i<6000&&quantity(site,resource)<dest+amount;++i)require(v::match_tick(&m),"haul physical input");
        require(quantity(site,resource)==dest+amount&&quantity(home,resource)==origin-amount,"haul exact stock conserved");
    };
    haul(timber,1);
    auto construct=halt;strcpy(construct.key,v::order_key(v::ORDER_CONSTRUCT));construct.target=site_id;
    require(order(a,construct),"native construct");
    v::BuildingView building{};bool saw_construct=false;
    for(uint32_t i=0;i<6000;++i){
        require(v::world_building_view(m.world,site,&building),"native site");if(building.finished)break;
        require(v::match_tick(&m),"construction work");v::ConstructionTask task{};
        if(!saw_construct&&v::construction_task(m.construction,site,&task)&&task.phase==v::CONSTRUCTION_WORKING){
            driver.match=nullptr;snapshot(a,pa);driver.match=&m;
            const auto *actual=s::projection_find(pa,gather.actor);
            require(actual&&actual->action.kind==v::ACTOR_ACTION_CONSTRUCT,"actual projected construction work");
            saw_construct=true;
        }
    }
    require(building.finished&&quantity(site,timber)==0&&saw_construct,"site finished consumes real material and shows actual work");
    haul(plank,2);
    v::PortableProductionRequest recruit{};strcpy(recruit.key,v::immediate_key(v::IMMEDIATE_RECRUIT));recruit.building=site_id;strcpy(recruit.choice,"train");
    const auto before=veingine::ecs::ecs_entity_count(m.world.ecs);
    require(production(a,recruit)&&!production(b,recruit)&&!production(a,recruit),"recruit start, foreign and busy rejected");
    auto cancel=recruit;strcpy(cancel.key,v::immediate_key(v::IMMEDIATE_CANCEL_RECRUIT));cancel.choice[0]=0;
    require(!production(b,cancel)&&production(a,cancel),"own cancel only");
    for(uint32_t i=0;i<120;++i)require(v::match_tick(&m),"cancelled recruitment ticks");
    require(quantity(site,plank)==2&&veingine::ecs::ecs_entity_count(m.world.ecs)==before,"cancel no material cost or spawned actor");
    uint64_t ordinal{};
    require(production(a,recruit,&ordinal),"restart native recruitment");
    v::RecruitmentTask task{};
    for(uint32_t i=0;i<6000;++i){require(v::recruitment_task(m.recruitment,site,&task),"native recruitment task");if(task.phase==v::RECRUITMENT_COMPLETE)break;require(v::match_tick(&m),"native recruitment work");}
    require(task.phase==v::RECRUITMENT_COMPLETE&&task.spawned.generation&&v::world_owner(m.world,task.spawned)==owner&&quantity(site,plank)==1,"one actual recruited actor and exact material cost");
    snapshot(a,pa);snapshot(b,pb);require(s::projection_find(pa,v::world_identity(m.world,task.spawned))&&!s::projection_find(pb,site_id),"newborn only in authorized projection");
    const auto accepted=s::transport_stats(transport).accepted,malformed=s::transport_stats(transport).malformed;
    a.rpc.next_call=ordinal;r::RpcCallId replay{};
    require(r::typed_call(a.methods,&a.rpc,a.peer,s::production_method,&recruit,ms(),s::call_timeout_ms,&replay).status==n::net_ok&&replay.value==ordinal,"replay production RPC ordinal");
    flush_client(a);const auto deadline=ms()+1000;
    while(s::transport_stats(transport).malformed==malformed&&ms()<deadline){pump(a);wait();}
    require(s::transport_stats(transport).malformed==malformed+1&&s::transport_stats(transport).accepted==accepted&&quantity(site,plank)==1,"replay no duplicate recruitment");
    close(a);
    auto *remote=s::remote_open(port,{state.authority_fingerprint,50,100,s::calls_per_peer},ms());require(remote,"actual production reconnect");
    auto step=[&](){require(s::transport_tick(transport,ms())&&v::match_tick(&m)&&s::remote_tick(remote,ms()),"remote production step");wait();};
    auto until=ms()+5000;while(!s::remote_projection(remote)&&ms()<until)step();
    require(s::remote_projection(remote)&&!strcmp(s::remote_player(remote),seats[0]),"fresh verified production owner");
    uint64_t sequence{};
    wrong=recruit;wrong.building=hostile_id;
    v::remote::ProductionInput input{};v::PortableProductionRequest chosen{};const char *choice{};
    using Action=v::remote::ProductionAction;using Result=v::remote::ProductionStatus;
    require(v::remote::production_input(input,*m.economy.source,*s::remote_projection(remote),hostile_id,Action::select_recruitment,&chosen,&choice)==Result::unavailable&&
        v::remote::production_input(input,*m.economy.source,*s::remote_projection(remote),site_id,Action::start_recruitment,&chosen,&choice)==Result::unavailable&&
        v::remote::production_input(input,*m.economy.source,*s::remote_projection(remote),site_id,Action::select_recruitment,&chosen,&choice)==Result::chosen&&!strcmp(choice,recruit.choice)&&
        v::remote::production_input(input,*m.economy.source,*s::remote_projection(remote),site_id,Action::start_recruitment,&chosen,&choice)==Result::ready,
        "contextual production selects actual authored choice, no foreign or unselected commands");
    require(!s::remote_production(remote,wrong,&sequence)&&s::remote_production(remote,chosen,&sequence),"remote owned production queued, foreign denied");
    until=ms()+5000;while(s::remote_order_result(remote,sequence).state!=s::RemoteOrderState::reconciled&&ms()<until)step();
    require(s::remote_order_result(remote,sequence).state==s::RemoteOrderState::reconciled,"production accepted and snapshot reconciled");
    const auto first_spawn=task.spawned;
    // The first actor occupies the physical recruitment exit. Clear it by
    // issuing an actual remote Move, then retry the waiting training task.
    for(uint32_t i=0;i<6000;++i){require(v::recruitment_task(m.recruitment,site,&task),"second native recruitment task");if(task.phase!=v::RECRUITMENT_TRAINING)break;require(v::match_tick(&m),"second native recruitment work");}
    require(task.phase==v::RECRUITMENT_WAITING&&task.status==v::RECRUITMENT_BLOCKED&&quantity(site,plank)==1,"occupied exit does not consume stock");
    v::PortableOrderRequest clear{};strcpy(clear.key,v::order_key(v::ORDER_MOVE));clear.actor=v::world_identity(m.world,first_spawn);
    clear.x=m.players[0].start->x+3;clear.z=m.players[0].start->z+2;
    require(s::remote_order(remote,clear,&sequence),"remote Move clears real exit");
    until=ms()+5000;while(s::remote_order_result(remote,sequence).state!=s::RemoteOrderState::reconciled&&ms()<until)step();
    require(s::remote_order_result(remote,sequence).state==s::RemoteOrderState::reconciled,"real Move accepted");
    for(uint32_t i=0;i<600;++i)require(v::match_tick(&m),"exit clear movement");
    require(s::remote_production(remote,recruit,&sequence),"retry blocked training");
    until=ms()+5000;while(s::remote_order_result(remote,sequence).state!=s::RemoteOrderState::reconciled&&ms()<until)step();
    require(s::remote_order_result(remote,sequence).state==s::RemoteOrderState::reconciled,"retry accepted");
    for(uint32_t i=0;i<6000;++i){require(v::recruitment_task(m.recruitment,site,&task),"retried recruitment task");if(task.phase!=v::RECRUITMENT_TRAINING)break;require(v::match_tick(&m),"retried recruitment work");}
    require(task.phase==v::RECRUITMENT_COMPLETE&&task.spawned.generation&&task.spawned!=first_spawn&&v::world_owner(m.world,task.spawned)==owner&&quantity(site,plank)==0,"remote queue creates one actual second recruited actor");
    // Open authored fixture gives the second seat a real clear path into
    // first-seat vision. No position injection/teleport for interpolation.
    auto foreign_move=move(m,1);
    foreign_move.x=m.players[0].start->x+(m.players[1].start->x-m.players[0].start->x)/8;
    foreign_move.z=pose(m,foreign_move.actor).translation.z;
    require(order(b,foreign_move),"second seat actual Move towards first vision");
    until=ms()+5000;const s::ProjectedEntity *visible{};
    while(ms()<until&&!visible){step();visible=s::projection_find(*s::remote_projection(remote),foreign_move.actor);}
    require(visible&&!visible->owned,"real foreign actor entered projected visibility");
    v::remote::MotionTrack foreign_track{};const auto foreign_base=visible->transform;
    veingine::scene::Transform preview{},displayed{},later{};
    require(v::remote::motion_present(foreign_track,remote,foreign_move.actor,100,ms(),&preview),"initial foreign display");
    bool changed=false;until=ms()+5000;
    while(ms()<until&&!changed){
        step();const auto *next=s::projection_find(*s::remote_projection(remote),foreign_move.actor);
        changed=next&&(next->transform.translation.x!=foreign_base.translation.x||next->transform.translation.z!=foreign_base.translation.z);
    }
    const auto *actual=s::projection_find(*s::remote_projection(remote),foreign_move.actor);
    require(changed&&actual,"actual visible foreign authority pose moved");
    const auto new_pose_time=ms(),interval=s::remote_interpolation_ms(remote);
    require(v::remote::motion_present(foreign_track,remote,foreign_move.actor,100,new_pose_time,&preview)&&
        preview.translation.x==foreign_base.translation.x&&preview.translation.z==foreign_base.translation.z&&
        v::remote::motion_present(foreign_track,remote,foreign_move.actor,100,new_pose_time+interval/2,&displayed)&&
        fabs(double(displayed.translation.x)-(double(foreign_base.translation.x)+actual->transform.translation.x)*.5)<.0001&&
        fabs(double(displayed.translation.z)-(double(foreign_base.translation.z)+actual->transform.translation.z)*.5)<.0001&&
        v::remote::motion_present(foreign_track,remote,foreign_move.actor,100,new_pose_time+interval,&later)&&
        later.translation.x==actual->transform.translation.x&&later.translation.z==actual->transform.translation.z,
        "visible foreign interpolates from known old to new authority pose, no extrapolation");
    puts("Actual two seat native Move: foreign interpolation between authorized visible snapshots PASS");
    s::remote_close(remote);close(b);s::projection_destroy(&pa);s::projection_destroy(&pb);s::transport_close(transport);s::session_close(&state);
    puts("Typed TCP production: finite Gather, actual recipe conversion, physical Haul/Construct, cancel conserves, recruitment, replay and RemoteClient PASS");
}
void stock_fixture(const s::Options &options,const char *player,const char *other){
    s::MatchSession state{};volatile sig_atomic_t stopping{};
    require(s::session_open(&state,options,&stopping),"stock authority fixture");
    auto &m=*state.match;const auto owner=m.players[0].entity,enemy=m.players[1].entity;
    veingine::ecs::EcsEntity home{};
    const auto &start=*m.players[0].start;
    require(v::match_place_headquarters(&m,owner,start.x,start.z,&home)==v::PLACEMENT_OK,"real HQ placement");
    const auto *enemy_player=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(m.world.ecs,enemy,m.world.player));
    require(enemy_player&&enemy_player->headquarters.generation,"authored hostile HQ");
    const auto hostile=enemy_player->headquarters;
    const auto own_id=v::world_identity(m.world,home),foreign_id=v::world_identity(m.world,hostile);
    auto *stock=v::logistics_inventory(m.logistics);
    require(own_id&&foreign_id&&stock,"stable building stock");
    veingine::ecs::EcsEntity worker{};uint32_t resource=UINT32_MAX,slot=UINT32_MAX;
    for(uint32_t i=0;i<m.initial_count&&!worker.generation;++i){
        auto e=m.initial_entities[i];if(v::world_owner(m.world,e)!=owner)continue;
        const v::InventoryEquipmentSlot *slots{};uint32_t count{};
        if(!v::inventory_equipment_layout(stock,e,&slots,&count))continue;
        for(uint32_t j=0;j<count;++j){
            uint32_t item{};if(v::inventory_slot_resource(stock,e,j,&item)&&item!=v::inventory_no_item){
                worker=e;slot=j;resource=item;break;
            }
        }
    }
    require(worker.generation&&resource<m.world.content->resource_count,"actual provisioned worker slot");
    const auto *resource_key=m.world.content->resources[resource]->id;
    const char *seats[]{player,other};uint16_t port{};
    auto *transport=s::transport_open(&m,{0,seats,2,state.authority_fingerprint},&port);require(transport&&port,"stock TCP authority");
    TestPump driver{transport,&m};Client a{},b{};connect(a,port,&driver);info(a,player);connect(b,port,&driver);info(b,other);
    s::Projection pa{},pb{};require(s::projection_init(&pa,state.authority_fingerprint)&&s::projection_init(&pb,state.authority_fingerprint),"stock projections");
    auto stock_read=[&](Client &c,uint64_t building,const char *key,bool accepted,uint64_t expected,uint64_t signature){
        s::StockRequest req{signature,building,{}};require(strlen(key)<sizeof(req.resource),"resource key bound");strcpy(req.resource,key);
        const auto e=call(c,s::stock_method,&req);
        if(accepted){require(e.transport.status==r::rpc_success&&e.value,"owned stock read");const auto &reply=*static_cast<const s::StockReply *>(e.value);
            require(reply.quantity==expected&&reply.tick<=m.tick,"actual ledger quantity and tick");
        }else require(e.transport.status==r::rpc_application_error&&!e.value,"uniform stock denial");
    };
    uint64_t before{},enemy_before{};require(v::inventory_quantity(stock,home,resource,&before)&&v::inventory_quantity(stock,hostile,resource,&enemy_before),"actual initial quantities");
    snapshot(a,pa);snapshot(b,pb);
    const auto worker_id=v::world_identity(m.world,worker);
    const auto *row=s::projection_find(pa,worker_id);v::ActorView actual{};
    uint32_t displayed{};
    require(row&&row->owned&&v::world_actor_view(m.world,worker,&actual)&&row->appearance_code==actual.appearance_code&&
        s::projection_equipped_resource(pa,*row,slot,&displayed)&&displayed==resource,"actual equipped item and appearance projected");
    require(!s::projection_find(pb,worker_id),"hidden worker appearance and equipment absent");
    for(uint32_t i=0;i<pb.equipment.count;++i)require(pb.equipment.rows[i].actor!=worker_id,"hidden worker has no visual equipment row");
    const auto *own_building=s::projection_find(pa,own_id),*enemy_building=s::projection_find(pb,foreign_id);
    require(own_building&&own_building->owned&&own_building->building&&own_building->finished&&own_building->has_stock&&
        enemy_building&&enemy_building->owned&&enemy_building->building&&enemy_building->has_stock&&
        !s::projection_find(pa,foreign_id)&&!s::projection_find(pb,own_id),"own buildings and stock only, hidden foreign absent");
    stock_read(a,own_id,resource_key,true,before,state.authority_fingerprint);
    stock_read(b,foreign_id,resource_key,true,enemy_before,state.authority_fingerprint);
    stock_read(a,foreign_id,resource_key,false,0,state.authority_fingerprint);
    stock_read(a,UINT64_MAX,resource_key,false,0,state.authority_fingerprint);
    stock_read(a,own_id,resource_key,false,0,state.authority_fingerprint^1);
    // Actual authored starting item, unequipped through the authoritative match
    // and transferred through the same inventory ledger. No post-bootstrap seed.
    require(v::match_unequip_slot(&m,owner,worker,slot)==v::INVENTORY_OK,"actual unequip");
    uint32_t private_cargo{};
    require(!v::prefab_cargo_visible(*m.world.content->resources[resource])&&v::inventory_visual_cargo(stock,worker,&private_cargo)&&
        private_cargo==v::inventory_no_item,"unreserved private item is not visible cargo");
    require(v::inventory_transfer(stock,owner,worker,home,{resource,1})==v::INVENTORY_OK,"actual owned stock change");
    uint64_t changed{};v::InventoryTotals total{};
    require(v::inventory_quantity(stock,home,resource,&changed)&&changed==before+1&&v::inventory_totals(stock,home,&total),"ledger updated");
    stock_read(a,own_id,resource_key,true,changed,state.authority_fingerprint);snapshot(a,pa);
    row=s::projection_find(pa,worker_id);
    require(row&&s::projection_equipped_resource(pa,*row,slot,&displayed)&&displayed==v::inventory_no_item,
        "actual unequip removed projected attachment");
    own_building=s::projection_find(pa,own_id);
    require(own_building&&own_building->has_stock&&own_building->stock.units==total.units&&own_building->stock.stacks==total.stacks&&
        own_building->stock.mass_kg==total.mass_kg,"snapshot actual owned aggregate stock");
    // Make the existing foreign building genuinely visible to the first
    // player by repositioning a fixture observer and running authoritative fog.
    const auto *foot=static_cast<const v::Footprint *>(veingine::ecs::ecs_get_const(m.world.ecs,hostile,m.world.footprint));
    auto *observer=static_cast<veingine::scene::Transform *>(veingine::ecs::ecs_get(m.world.ecs,worker,m.world.scene.local));
    require(foot&&observer,"fixture live observer and footprint");observer->translation=pose(m,foreign_id).translation;observer->translation.x+=foot->width*.5f+2;
    require(v::match_tick(&m)&&v::match_visible(m,owner,pose(m,foreign_id).translation.x,pose(m,foreign_id).translation.z),"actual fog-visible foreign HQ");
    snapshot(a,pa);enemy_building=s::projection_find(pa,foreign_id);
    require(enemy_building&&enemy_building->building&&!enemy_building->owned&&!enemy_building->has_stock&&
        !enemy_building->stock.units&&!enemy_building->stock.stacks&&!enemy_building->stock.mass_kg,"visible foreign building with no economy metadata");
    stock_read(a,foreign_id,resource_key,false,0,state.authority_fingerprint);
    stock_read(a,foreign_id,"not_a_resource",false,0,state.authority_fingerprint);
    stock_read(b,own_id,resource_key,false,0,state.authority_fingerprint);
    // Even a structurally valid but improperly grouped frame must not
    // publish private stock in the foreign group.
    const uint8_t *wire{};size_t bytes{};
    require(s::projection_encode(transport->projection,m,owner,state.authority_fingerprint,&wire,&bytes),"actual grouped stock wire");
    size_t prefix{};s::ProjectionEnvelope envelope{};
    require(veingine::schema::schema_wire_size(s::projection_envelope_schema(),&prefix)&&
        veingine::schema::schema_wire_decode(s::projection_envelope_schema(),wire,prefix,&envelope),"actual projection header");
    const auto own_bytes=envelope.own_bytes,other_bytes=envelope.foreign_bytes;uint8_t swapped[s::projection_wire_limit]{};
    envelope.own_bytes=other_bytes;envelope.foreign_bytes=own_bytes;
    require(veingine::schema::schema_wire_encode(s::projection_envelope_schema(),&envelope,swapped,prefix),"swapped header");
    memcpy(swapped+prefix,wire+prefix+own_bytes,other_bytes);memcpy(swapped+prefix+other_bytes,wire+prefix,own_bytes);
    memcpy(swapped+prefix+own_bytes+other_bytes,wire+prefix+own_bytes+other_bytes,bytes-prefix-own_bytes-other_bytes);
    auto *published=pa.current;
    require(!s::projection_apply(&pa,swapped,bytes,m.tick,pa.ordinal+1,pa.processed_order)&&pa.current==published,"foreign stock schema rejected atomically");
    // Delete a genuinely empty owned building through its native detach and
    // removal contract. The previous stable ID is now stale, not a local handle.
    require(!enemy_before&&v::inventory_detach(stock,hostile,enemy)==v::INVENTORY_OK&&v::world_remove_building(&m.world,hostile)&&
        !v::world_resolve_identity(m.world,foreign_id).generation,"retired building identity");
    stock_read(b,foreign_id,resource_key,false,0,state.authority_fingerprint);
    snapshot(a,pa);require(!s::projection_find(pa,foreign_id),"retired visible building absent");
    const auto stale=a.peer;close(a);connect(a,port,&driver);info(a,player);
    s::StockRequest req{state.authority_fingerprint,own_id,{}};strcpy(req.resource,resource_key);
    r::RpcCallId old{};
    require(r::typed_call(a.methods,&a.rpc,stale,s::stock_method,&req,ms(),s::call_timeout_ms,&old).status==n::net_invalid,"stale peer generation cannot read stock");
    stock_read(a,own_id,resource_key,true,changed,state.authority_fingerprint);
    close(a);close(b);s::projection_destroy(&pa);s::projection_destroy(&pb);s::transport_close(transport);s::session_close(&state);
    puts("Actual two-client building/stock: ownership, fog, live quantity, foreign/private denial, stale ID and peer generation PASS");
}
void combat_fixture(const s::Options &options,const char *player,const char *other){
    s::MatchSession state{};volatile sig_atomic_t stopping{};
    require(s::session_open(&state,options,&stopping),"attack authority fixture");
    auto &m=*state.match;const auto owner=m.players[0].entity,enemy=m.players[1].entity;
    veingine::ecs::EcsEntity attacker{},victim{};const v::Attack *attack{};
    for(uint32_t i=0;i<m.initial_count&&!attacker.generation;++i){
        const auto e=m.initial_entities[i];const auto *capability=v::world_attack(m.world,e);
        if(v::world_owner(m.world,e)==owner&&capability&&capability->damage>0&&capability->reach>0&&v::world_alive(m.world,e)){attacker=e;attack=capability;}
    }
    require(attacker.generation&&attack,"actual authored attack capability");
    for(uint32_t i=0;i<m.initial_count&&!victim.generation;++i){
        const auto e=m.initial_entities[i];
        if(v::world_owner(m.world,e)==enemy&&v::world_motion(m.world,e)&&v::world_health(m.world,e)>attack->damage)victim=e;
    }
    require(victim.generation,"actual rival live durable actor");
    const auto attacker_id=v::world_identity(m.world,attacker),victim_id=v::world_identity(m.world,victim);
    const char *seats[]{player,other};uint16_t port{};
    auto *transport=s::transport_open(&m,{0,seats,2,state.authority_fingerprint},&port);require(transport&&port,"attack TCP authority");
    TestPump driver{transport,&m};Client a{},b{};connect(a,port,&driver);info(a,player);connect(b,port,&driver);info(b,other);
    s::Projection pa{},pb{};require(s::projection_init(&pa,state.authority_fingerprint)&&s::projection_init(&pb,state.authority_fingerprint),"combat projections");
    snapshot(a,pa);snapshot(b,pb);
    require(!s::projection_find(pa,victim_id)&&s::projection_find(pb,victim_id),"actual hidden foreign target before Attack");
    v::PortableOrderRequest command{};strcpy(command.key,v::order_key(v::ORDER_ATTACK));command.actor=attacker_id;command.target=victim_id;
    v::remote::ContextOrderPick pick{};pick.hostile=victim_id;v::remote::HaulInput none{};
    uint64_t delivery{};v::PortableOrderRequest contextual{};
    require(v::remote::context_order(pa,attacker_id,none,&delivery,pick,&contextual)==v::remote::ContextOrderStatus::target,
        "actual remote context does not target hidden foreign actor");
    v::remote::ContextOrderPick ground{};ground.ground=true;ground.append=true;ground.x=pose(m,attacker_id).translation.x;ground.z=pose(m,attacker_id).translation.z;
    require(v::remote::context_order(pa,attacker_id,none,&delivery,ground,&contextual)==v::remote::ContextOrderStatus::ready&&
        !strcmp(contextual.key,v::order_key(v::ORDER_MOVE))&&contextual.append,"actual context preserves authored Shift-append intent");
    const float hp=v::world_health(m.world,victim);
    auto self=command;self.target=attacker_id;
    require(!order(a,command)&&!order(a,self)&&!order(b,command)&&v::world_health(m.world,victim)==hp,
        "hidden, own or foreign actor attack rejected, no damage");
    // Fixture arrangement only: bring the real rival into a clear nearby
    // cell, then use normal fog, typed combat and authoritative fixed steps.
    auto *position=static_cast<veingine::scene::Transform *>(veingine::ecs::ecs_get(m.world.ecs,victim,m.world.scene.local));
    require(position,"live rival pose fixture");const auto origin=pose(m,attacker_id).translation;
    const float radius=v::actor_collision_radius(m.world,victim),distance=v::actor_collision_radius(m.world,attacker)+radius+attack->reach*.5f;
    constexpr float directions[][2]={{1,0},{-1,0},{0,1},{0,-1}};
    bool nearby=false;
    for(const auto &d:directions){
        float x=origin.x+d[0]*distance,z=origin.z+d[1]*distance,y{};
        if(v::map_footprint_clear(m.world.map,x,z,2*radius,2*radius)&&v::map_sample(m.world.map,x,z,&y)&&v::match_visible(m,owner,x,z)){
            position->translation={x,y,z};nearby=true;break;
        }
    }
    require(nearby&&v::match_tick(&m),"actual clear visible opponent setup");
    snapshot(a,pa);snapshot(b,pb);
    const auto *visible=s::projection_find(pa,victim_id);require(visible&&!visible->owned&&visible->has_health&&visible->health.hp==hp,"actual visible rival health");
    require(v::remote::context_order(pa,attacker_id,none,&delivery,pick,&contextual)==v::remote::ContextOrderStatus::ready&&
        !strcmp(contextual.key,v::order_key(v::ORDER_ATTACK))&&contextual.actor==attacker_id&&contextual.target==victim_id&&
        order(a,contextual),"actual remote context selected visible hostile Attack");
    bool saw_strike=false;
    for(uint32_t i=0;i<600&&v::world_health(m.world,victim)==hp;++i){
        require(v::match_tick(&m),"actual combat tick");v::CombatTask task{};
        if(!saw_strike&&v::combat_task(m.combat,attacker,&task)&&task.phase==v::COMBAT_STRIKING&&task.elapsed_ns&&!task.committed_hits){
            driver.match=nullptr;snapshot(a,pa);snapshot(b,pb);driver.match=&m;
            const auto *local=s::projection_find(pa,attacker_id),*foreign=s::projection_find(pb,attacker_id);
            const float phase=float(double(task.elapsed_ns)/attack->period_ns);
            require(local&&local->action.kind==v::ACTOR_ACTION_STRIKE&&fabsf(local->action.phase-phase)<1e-6f,
                "actual visible strike phase");
            require(foreign&&!foreign->owned&&foreign->action.kind==local->action.kind&&foreign->action.phase==local->action.phase,
                "visible foreign actor has same actual pose without target or private stock");
            saw_strike=true;
        }
    }
    const float damaged=v::world_health(m.world,victim);
    require(damaged>0&&damaged<hp&&saw_strike,"real native combat damage and sampled strike without client simulation");
    v::PortableOrderRequest stop{};strcpy(stop.key,v::order_key(v::ORDER_STOP));stop.actor=attacker_id;
    require(!order(b,stop)&&order(a,stop),"foreign Stop denied, actual own Stop accepted");
    const uint64_t wait_ticks=2*(attack->period_ns/m.step_ns+1);
    for(uint64_t i=0;i<wait_ticks;++i)require(v::match_tick(&m),"post-Stop combat tick");
    require(v::world_health(m.world,victim)==damaged,"actual Stop canceled future strikes");
    snapshot(a,pa);snapshot(b,pb);
    const auto *projected_a=s::projection_find(pa,victim_id),*projected_b=s::projection_find(pb,victim_id);
    require(projected_a&&projected_b&&!projected_a->owned&&projected_b->owned&&projected_a->health.hp==damaged&&projected_b->health.hp==damaged,
        "both actual TCP seats see same native health, ownership intact");
    close(a);close(b);s::projection_destroy(&pa);s::projection_destroy(&pb);s::transport_close(transport);s::session_close(&state);
    printf("Actual typed TCP Attack/Stop: rival HP %.2f -> %.2f, hidden/foreign denied; Stop cancels future damage PASS\n",double(hp),double(damaged));
}
void environment_fixture(const s::Options &options,const char *player,const char *other){
    s::MatchSession state{};volatile sig_atomic_t stopping{};
    require(s::session_open(&state,options,&stopping),"environment authority fixture");
    auto &m=*state.match;const auto owner=m.players[0].entity;const auto &cfg=*m.environment.config;
    const char *seats[]{player,other};uint16_t port{};
    auto *transport=s::transport_open(&m,{0,seats,2,state.authority_fingerprint},&port);require(transport&&port,"environment TCP authority");
    // Pause fixed steps while both real TCP requests are serviced at the
    // same authoritative tick. Only this fixture controls the native clock.
    TestPump driver{transport,nullptr};Client a{},b{};connect(a,port,&driver);info(a,player);connect(b,port,&driver);info(b,other);
    s::Projection pa{},pb{};require(s::projection_init(&pa,state.authority_fingerprint)&&s::projection_init(&pb,state.authority_fingerprint),"environment projections");
    size_t sample_bytes{};require(veingine::schema::schema_valid(v::environment_sample_schema)&&
        veingine::schema::schema_wire_size(v::environment_sample_schema,&sample_bytes)&&sample_bytes<=sizeof(v::EnvironmentSample),"native visible sample schema");
    auto exact=[&](const v::EnvironmentSample &value,const v::EnvironmentSample &actual){
        uint8_t x[sizeof(v::EnvironmentSample)]{},y[sizeof(v::EnvironmentSample)]{};
        return veingine::schema::schema_wire_encode(v::environment_sample_schema,&value,x,sample_bytes)&&
            veingine::schema::schema_wire_encode(v::environment_sample_schema,&actual,y,sample_bytes)&&!memcmp(x,y,sample_bytes);
    };
    auto pull=[&](){
        snapshot(a,pa);snapshot(b,pb);const auto *actual=v::environment_sample(m.environment);
        require(actual&&pa.tick==m.tick&&pb.tick==m.tick&&exact(pa.environment,*actual)&&exact(pb.environment,*actual),
            "two actual TCP seats byte-exact current authority sample at same tick");
    };
    pull();const auto day=pa.environment;
    uint32_t night=UINT32_MAX,rain=UINT32_MAX;
    for(uint32_t i=0;i<cfg.day_count;++i)if(night==UINT32_MAX||cfg.day_keys[i].night>cfg.day_keys[night].night)night=i;
    for(uint32_t i=0;i<cfg.weather_count;++i)if(rain==UINT32_MAX||cfg.weather[i].rain>cfg.weather[rain].rain)rain=i;
    require(night<cfg.day_count&&rain<cfg.weather_count&&cfg.day_keys[night].night>day.night&&cfg.weather[rain].rain>0,"authored night and wet profile");
    v::EnvironmentState checkpoint{};
    require(v::environment_checkpoint_capture(m.environment,&checkpoint),"actual authoritative checkpoint fixture");
    checkpoint.day_time_ns=uint64_t(cfg.day_keys[night].phase*cfg.day_duration_ns);
    checkpoint.weather_from=checkpoint.weather_to=rain;checkpoint.weather_age_ns=0;
    checkpoint.weather_duration_ns=cfg.weather[rain].duration_min_ns;
    require(v::environment_checkpoint_restore(m.environment,checkpoint)&&v::match_tick(&m),"actual fixture state and fixed step");
    pull();const auto wet=pa.environment;
    require(wet.night>day.night&&wet.rain>0&&wet.phase!=day.phase,"actual night/rain transition observed");
    const uint8_t *wire{};size_t bytes{};
    require(s::projection_encode(transport->projection,m,owner,state.authority_fingerprint,&wire,&bytes)&&
        bytes>pa.fog.bytes+sample_bytes,"full authority wire with current sample");
    const auto offset=bytes-pa.fog.bytes-sample_bytes;
    uint8_t bad[s::projection_wire_limit]{};auto *published=pa.current;auto *deposits=pa.deposits;auto *fog=pa.fog_wire;const auto ordinal=pa.ordinal;
    auto reject=[&](){require(!s::projection_apply(&pa,bad,bytes,m.tick,ordinal+1,pa.processed_order)&&
        pa.current==published&&pa.deposits==deposits&&pa.fog_wire==fog&&pa.ordinal==ordinal&&exact(pa.environment,wet),
        "invalid sample preserves atomically published entities, deposits, fog and environment");};
    memcpy(bad,wire,bytes); // first scalar is phase f64, canonical little-endian 2.0 is outside [0,1)
    const uint8_t invalid_phase[8]{0,0,0,0,0,0,0,0x40};memcpy(bad+offset,invalid_phase,sizeof(invalid_phase));reject();
    memcpy(bad,wire,bytes);require(veingine::schema::schema_wire_encode(v::environment_sample_schema,&day,bad+offset,sample_bytes),"otherwise valid altered current sample");reject();
    close(a);close(b);s::projection_destroy(&pa);s::projection_destroy(&pb);s::transport_close(transport);s::session_close(&state);
    printf("Actual two-seat environment: exact same-tick current sample, day phase %.4f -> %.4f, night %.3f -> %.3f, rain %.3f, atomic malformed/same-tick rejection PASS\n",day.phase,wet.phase,day.night,wet.night,wet.rain);
}
void compatibility_fixture(const s::Options &options,const v::PortableOrderRequest &own,const v::PortableOrderRequest &foreign,const char *player,const char *other){
    s::MatchSession state{};volatile sig_atomic_t stopping{};
    require(s::session_open(&state,options,&stopping),"compatibility authority fixture");
    auto &m=*state.match;const auto owner=m.players[0].entity;const auto &start=*m.players[0].start;
    const char *seats[]{player,other};uint16_t port{};
    auto *transport=s::transport_open(&m,{0,seats,2,state.authority_fingerprint},&port);require(transport&&port,"compatibility TCP authority");
    TestPump driver{transport,&m};Client a{},b{};connect(a,port,&driver);info(a,player);connect(b,port,&driver);info(b,other);
    auto connection=[&](uint32_t seat)->s::detail::Connection *{
        for(uint32_t i=0;i<transport->count;++i){auto &c=transport->connections[i];if(c.peer.generation&&c.seat==seat)return &c;}
        return nullptr;
    };
    auto denied=[&](Client &c,const char *method,const void *request){
        const auto ack=call(c,method,request);
        require(ack.transport.status==r::rpc_application_error&&!ack.value,"pre-sync mutation denied without typed commit");
    };
    v::PortablePlacementRequest found{};strcpy(found.key,v::immediate_key(v::IMMEDIATE_FOUND));
    strcpy(found.prefab,m.world.content->buildings[start.building]->id);found.x=start.x;found.z=start.z;
    auto *ca=connection(0),*cb=connection(1);require(ca&&cb&&!ca->synchronized&&!cb->synchronized,"Info does not establish compatibility");
    const auto count=veingine::ecs::ecs_entity_count(m.world.ecs);
    const auto *foreign_player=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(m.world.ecs,m.players[1].entity,m.world.player));
    require(foreign_player&&foreign_player->headquarters.generation,"foreign actual stock building");
    const auto foreign_hq=foreign_player->headquarters;v::InventoryTotals baseline{};
    auto *ledger=v::logistics_inventory(m.logistics);require(v::inventory_totals(ledger,foreign_hq,&baseline),"foreign real baseline stock");
    const auto own_before=pose(m,own.actor),other_before=pose(m,foreign.actor);
    auto unchanged=[&](){
        const auto *player_state=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(m.world.ecs,owner,m.world.player));
        v::InventoryTotals stock{};
        return v::inventory_totals(ledger,foreign_hq,&stock)&&stock.units==baseline.units&&stock.stacks==baseline.stacks&&stock.mass_kg==baseline.mass_kg&&
            player_state&&!player_state->headquarters_placed&&!player_state->headquarters.generation&&
            veingine::ecs::ecs_entity_count(m.world.ecs)==count&&pose(m,own.actor).translation.x==own_before.translation.x&&
            pose(m,own.actor).translation.z==own_before.translation.z&&pose(m,foreign.actor).translation.x==other_before.translation.x&&
            pose(m,foreign.actor).translation.z==other_before.translation.z;
    };
    denied(a,s::order_method,&own);denied(a,s::placement_method,&found);denied(b,s::order_method,&foreign);
    s::SnapshotRequest wrong{state.authority_fingerprint^1};const auto mismatch=call(a,s::snapshot_method,&wrong);
    require(mismatch.transport.status==r::rpc_application_error&&!mismatch.value&&!ca->synchronized,"mismatched raw peer rejected");
    denied(a,s::order_method,&own);denied(a,s::placement_method,&found);
    require(!ca->processed_order&&!cb->processed_order&&!ca->snapshot_ordinal&&!cb->snapshot_ordinal&&
        !s::transport_stats(transport).accepted&&unchanged(),"pre-sync/mismatch no sequence, stock, entity or actor mutation");
    s::Projection pa{},pb{};require(s::projection_init(&pa,state.authority_fingerprint)&&s::projection_init(&pb,state.authority_fingerprint),"compatibility projections");
    snapshot(a,pa);require(ca->synchronized&&!cb->synchronized&&ca->snapshot_ordinal==1&&!ca->processed_order,"one matching generation only");
    denied(b,s::order_method,&foreign);
    const auto placed=call(a,s::placement_method,&found);
    require(placed.transport.status==r::rpc_success&&placed.value&&static_cast<const s::OrderReply *>(placed.value)->accepted&&
        ca->processed_order==placed.transport.call.value,"matching peer native placement executes");
    const auto *p=static_cast<const v::Player *>(veingine::ecs::ecs_get_const(m.world.ecs,owner,m.world.player));
    require(p&&p->headquarters.generation,"actual resulting HQ");
    const auto hq=p->headquarters;
    snapshot(b,pb);require(cb->synchronized&&order(b,foreign),"second verified peer native move");
    const auto before=s::transport_stats(transport).accepted,processed=ca->processed_order;
    const auto late=call(a,s::snapshot_method,&wrong);
    require(late.transport.status==r::rpc_application_error&&!late.value&&!ca->synchronized,"later mismatched pull invalidates prior gate");
    denied(a,s::order_method,&own);require(ca->processed_order==processed&&s::transport_stats(transport).accepted==before,"no gate bypass after mismatch");
    snapshot(a,pa);require(ca->synchronized&&order(a,own),"matching refresh restores mutation gate");
    const auto stale=ca->peer;close(a);connect(a,port,&driver);info(a,player);
    ca=connection(0);require(ca&&ca->peer.generation!=stale.generation&&!ca->synchronized&&!ca->processed_order&&!ca->snapshot_ordinal,"new peer generation resets compatibility/sequence");
    const auto still=s::transport_stats(transport).accepted;const auto entities=veingine::ecs::ecs_entity_count(m.world.ecs);
    denied(a,s::order_method,&own);denied(a,s::placement_method,&found);
    require(!ca->processed_order&&s::transport_stats(transport).accepted==still&&veingine::ecs::ecs_entity_count(m.world.ecs)==entities&&
        v::world_owner(m.world,hq)==owner,"reconnect cannot mutate before matching snapshot");
    s::projection_destroy(&pa);require(s::projection_init(&pa,state.authority_fingerprint),"fresh generation projection");
    snapshot(a,pa);require(ca->synchronized&&order(a,own),"fresh verified generation can act");
    close(a);close(b);s::projection_destroy(&pa);s::projection_destroy(&pb);s::transport_close(transport);s::session_close(&state);
    puts("Actual TCP compatibility gate: pre-sync/mismatch denied, no sequence/stock/entity mutation, per-seat isolation, mismatch revalidation and reconnect generation reset PASS");
}
void authority_fixture(const s::Options &options,const v::PortableOrderRequest &own,const v::PortableOrderRequest &foreign,const char *player){
    s::MatchSession state{};volatile sig_atomic_t stop{};
    require(s::session_open(&state,options,&stop),"independent authority fixture");
    const char *seats[]{player};uint16_t port{};
    auto *transport=s::transport_open(state.match,{0,seats,1,state.authority_fingerprint},&port);require(transport&&port,"in-process local transport");
    TestPump driver{transport,state.match};Client client{};connect(client,port,&driver);
    s::Projection projection{};require(info(client,player)==state.authority_fingerprint&&s::projection_init(&projection,state.authority_fingerprint),"projection init");
    snapshot(client,projection);require(s::projection_find(projection,own.actor)&&!s::projection_find(projection,foreign.actor),"initial fog private projection");
    const auto before=pose(*state.match,own.actor),enemy_before=pose(*state.match,foreign.actor);
    require(!order(client,foreign)&&order(client,own),"actual isolated authority gate");
    for(unsigned i=0;i<180;++i)require(v::match_tick(state.match),"actual movement ticks");
    const auto after=pose(*state.match,own.actor),enemy_after=pose(*state.match,foreign.actor);
    const float dx=after.translation.x-before.translation.x,dz=after.translation.z-before.translation.z;
    require(dx*dx+dz*dz>.01f,"accepted network movement changes actual authority pose");
    require(enemy_before.translation.x==enemy_after.translation.x&&enemy_before.translation.z==enemy_after.translation.z,
        "foreign actor pose unchanged after rejected network order");
    const auto stats=s::transport_stats(transport);
    require(stats.accepted==1&&stats.rejected==1,"one native accepted / one native rejected");
    auto stop_order=own;strcpy(stop_order.key,v::order_key(v::ORDER_STOP));stop_order.x=stop_order.z=0;
    require(order(client,stop_order),"stop for exact tick projection comparison");
    snapshot(client,projection);
    const auto *projected=s::projection_find(projection,own.actor);
    const auto stable=pose(*state.match,own.actor);
    require(projected&&projected->render.prefab[0]&&projected->render.player==0&&projected->transform.translation.x==stable.translation.x&&projected->transform.translation.z==stable.translation.z&&
        projection.processed_order>0&&!s::projection_find(projection,foreign.actor),"actual authoritative movement projection + processed order ack; foreign hidden");
    // Current foreign visibility is tested with actual fog at a real pose.
    // Move the foreign actor's transform only in this test fixture, then
    // recompute through the normal authoritative tick, never via RPC.
    const auto enemy=v::world_resolve_identity(state.match->world,foreign.actor);
    auto *enemy_pose=static_cast<veingine::scene::Transform *>(veingine::ecs::ecs_get(state.match->world.ecs,enemy,state.match->world.scene.local));
    require(enemy_pose,"foreign actor live pose");
    enemy_pose->translation=stable.translation;
    require(v::match_tick(state.match),"actual fog recompute tick");
    const auto visible_pose=pose(*state.match,foreign.actor);
    require(v::match_visible(*state.match,state.match->players[0].entity,visible_pose.translation.x,visible_pose.translation.z),
        "actual fog recomputed around visible foreign actor");
    snapshot(client,projection);
    require(s::projection_find(projection,foreign.actor)&&!s::projection_find(projection,foreign.actor)->owned&&s::projection_find(projection,own.actor)->owned,"currently visible foreign actor included with correct ownership");
    const auto *enemy_row=s::projection_find(projection,foreign.actor);v::ActorView appearance{};
    require(v::world_actor_view(state.match->world,enemy,&appearance)&&enemy_row->appearance_code==appearance.appearance_code&&
        !enemy_row->has_stock,"visible foreign appearance only");
    auto *ledger=v::logistics_inventory(state.match->logistics);
    const v::InventoryEquipmentSlot *layout{};uint32_t slot_count{};
    if(v::inventory_equipment_layout(ledger,enemy,&layout,&slot_count))for(uint32_t slot=0;slot<slot_count;++slot){
        uint32_t item{},display{};
        require(v::inventory_slot_resource(ledger,enemy,slot,&item)&&s::projection_equipped_resource(projection,*enemy_row,slot,&display)&&item==display,
            "visible foreign attachment matches actual native slot");
    }

    auto *health=static_cast<v::Health *>(veingine::ecs::ecs_get(state.match->world.ecs,enemy,state.match->world.health));
    require(health,"foreign actual health component");
    const auto hp=health->hp;health->hp=0;
    const uint8_t *wire{};size_t size{};
    require(s::projection_encode(transport->projection,*state.match,state.match->players[0].entity,state.authority_fingerprint,&wire,&size)&&
        s::projection_apply(&projection,wire,size,state.match->tick,projection.ordinal+1,projection.processed_order)&&
        !s::projection_find(projection,foreign.actor),"non-live actor excluded even in visible area");
    health->hp=hp;
    // Valid generic ECSDB equipment rows still require a current projected
    // actor and strictly one occupied item per slot. Reject atomically.
    {
        s::ProjectionEnvelope h{};size_t prefix{};
        require(veingine::schema::schema_wire_size(s::projection_envelope_schema(),&prefix)&&
            veingine::schema::schema_wire_decode(s::projection_envelope_schema(),wire,prefix,&h),"visual candidate envelope");
        auto *equipment_draft=veingine::ecsdb::draft_create(projection.equipment_catalog);
        require(equipment_draft,"visual candidate draft");
        const size_t offset=prefix+h.own_bytes+h.foreign_bytes+h.deposit_bytes;
        const size_t suffix=size-offset-h.equipment_bytes;
        uint8_t bad[s::projection_wire_limit]{};
        memcpy(bad,wire,offset);
        const veingine::ecsdb::SnapshotEntity rows[]{{1,{}},{2,{}}};
        s::VisualEquipmentRow visual{foreign.actor,0,0};
        auto populate=[](veingine::ecsdb::Draft *d,const veingine::ecsdb::SnapshotEntity &,void *ctx){
            return veingine::ecsdb::draft_set_native(d,0,ctx);
        };
        auto invalid=[&](uint32_t count){
            size_t bytes{};
            require(veingine::ecsdb::snapshot_encode_drafts(equipment_draft,state.authority_fingerprint,state.match->tick,rows,count,populate,&visual,
                bad+offset,sizeof(bad)-offset-suffix,&bytes)==veingine::ecsdb::SNAPSHOT_OK,"generic visual candidate encoding");
            memcpy(bad+offset+bytes,wire+offset+h.equipment_bytes,suffix);
            auto copy=h;copy.equipment_bytes=uint32_t(bytes);
            require(veingine::schema::schema_wire_encode(s::projection_envelope_schema(),&copy,bad,prefix),"visual candidate header");
            const auto *prior=projection.current;const auto *prior_equipment=projection.equipment.rows;const auto prior_count=projection.equipment.count;
            require(!s::projection_apply(&projection,bad,offset+bytes+suffix,state.match->tick,projection.ordinal+1,projection.processed_order)&&
                projection.current==prior&&projection.equipment.rows==prior_equipment&&projection.equipment.count==prior_count,"invalid visual rows cannot publish");
        };
        invalid(1); // dead actor was removed by the actual authority snapshot
        visual.actor=own.actor;invalid(2); // duplicate occupied slot
        veingine::ecsdb::draft_destroy(equipment_draft);
    }
    // A valid ECSDB composition without the required transform is not a
    // valid actor projection. Reject even after generic wire validation.
    auto *draft=veingine::ecsdb::draft_create(projection.catalog);require(draft,"shared projection draft");
    const auto player_entity=state.match->players[0].entity;
    veingine::ecsdb::SnapshotEntity wrong_row{v::world_identity(state.match->world,player_entity),player_entity};
    uint8_t wrong_wire[s::projection_wire_limit]{};
    s::ProjectionEnvelope header{};size_t prefix{},row_bytes{};
    require(veingine::schema::schema_wire_size(s::projection_envelope_schema(),&prefix)&&
        veingine::schema::schema_wire_decode(s::projection_envelope_schema(),wire,prefix,&header),"valid projection header for malformed membership");
    auto empty=[](veingine::ecsdb::Draft *,const veingine::ecsdb::SnapshotEntity &,void *){return true;};
    require(veingine::ecsdb::snapshot_encode_drafts(draft,state.authority_fingerprint,state.match->tick,&wrong_row,1,empty,nullptr,wrong_wire+prefix,sizeof(wrong_wire)-prefix,&row_bytes)==veingine::ecsdb::SNAPSHOT_OK,
        "valid generic non-actor row in shared projection schema");
    const size_t suffix=size-prefix-header.own_bytes;require(row_bytes<=sizeof(wrong_wire)-prefix-suffix,"malformed row envelope bound");
    memcpy(wrong_wire+prefix+row_bytes,wire+prefix+header.own_bytes,suffix);
    header.own_bytes=uint32_t(row_bytes);size=prefix+row_bytes+suffix;
    require(veingine::schema::schema_wire_encode(s::projection_envelope_schema(),&header,wrong_wire,prefix),"malformed row enclosing header");
    auto *published=projection.current;
    require(!s::projection_apply(&projection,wrong_wire,size,state.match->tick,projection.ordinal+1,projection.processed_order)&&projection.current==published,
        "invalid projected membership leaves published candidate intact");
    veingine::ecsdb::draft_destroy(draft);
    s::projection_destroy(&projection);
    puts("Actual projected movement, visible foreign, dead exclusion and candidate rollback PASS");
    printf("Actual authority pose moved %.3fm, foreign actor unchanged\n",double(sqrtf(dx*dx+dz*dz)));
    const auto stale_client=client.peer,stale_server=transport->connections[0].peer;
    // Simulate malicious duplicate order RPC ID after its previous ACK drained.
    const auto accepted_before=s::transport_stats(transport).accepted;
    const auto next=client.rpc.next_call;
    client.rpc.next_call=next-1;
    const auto malformed_before=s::transport_stats(transport).malformed;
    r::RpcCallId replay{};
    require(r::typed_call(client.methods,&client.rpc,client.peer,s::order_method,&own,ms(),s::call_timeout_ms,&replay).status==n::net_ok,"inject duplicate prior order ordinal");
    flush_client(client);const auto replay_deadline=ms()+1000;
    while(s::transport_stats(transport).malformed==malformed_before&&ms()<replay_deadline){pump(client);wait();}
    require(s::transport_stats(transport).malformed==malformed_before+1&&s::transport_stats(transport).accepted==accepted_before,
        "replayed prior order ordinal discarded by RPC before re-execution");
    require(!transport->connections[0].peer.generation,"replayed peer revoked");

    close(client);connect(client,port,&driver);info(client,player);
    require(client.peer.generation!=stale_client.generation&&transport->connections[0].peer.generation!=stale_server.generation,
        "reconnect creates new peer generations");
    r::RpcCallId stale_call{};
    require(r::typed_call(client.methods,&client.rpc,stale_client,s::order_method,&own,ms(),s::call_timeout_ms,&stale_call).status==n::net_invalid,
        "old client peer rejected");
    require(t::net_server_send(&transport->listener,stale_server,2,1,nullptr,0).status==n::net_invalid,"old server peer rejected");
    s::Projection replacement{};require(s::projection_init(&replacement,state.authority_fingerprint),"reconnected projection");
    snapshot(client,replacement);s::projection_destroy(&replacement);
    backpressure(client,*transport,own);
    const auto accepted=s::transport_stats(transport).accepted,rejected=s::transport_stats(transport).rejected;
    // Fault-inject an invalid owner generation in private binding storage.
    // The true ECS entity is unchanged. The production gate must revoke the
    // stale peer authority instead of trusting an index or reused seat.
    ++transport->seats[0].owner.generation;
    require(r::typed_call(client.methods,&client.rpc,client.peer,s::order_method,&own,ms(),s::call_timeout_ms,&stale_call).status==n::net_ok,
        "request with stale server owner binding");
    flush_client(client);
    const auto stale_deadline=ms()+1000;
    while(s::transport_stats(transport).rejected==rejected&&ms()<stale_deadline){pump(client);wait();}
    require(s::transport_stats(transport).rejected==rejected+1&&s::transport_stats(transport).accepted==accepted&&
        !transport->connections[0].peer.generation,"stale owner revoked without mutation");
    puts("Stale peer/owner generation rejected PASS");
    close(client);s::transport_close(transport);s::session_close(&state);
}
}
int main(int argc,char **argv){
    require(argc==4,"usage PORT ASSETS PRODUCTION_FIXTURE");
    char *end{};const unsigned long port=strtoul(argv[1],&end,10);
    require(end&&!*end&&port&&port<=UINT16_MAX,"port");
    // This local match is strictly test data for the stable identity mapping,
    // never a replica or source of remote state. Dedicated process runs apart.
    s::MatchSession fixture{};volatile sig_atomic_t stop{};
    s::Options options{};options.root=argv[2];options.catalog="session_catalog.lua";options.map="reach_of_the_fallen";
    require(s::session_open(&fixture,options,&stop)&&fixture.match->player_count==2,"authored fixture");
    auto own_a=move(*fixture.match,0),own_b=move(*fixture.match,1);
    const auto fingerprint=fixture.authority_fingerprint;
    char player_a[128]{},player_b[128]{};
    strcpy(player_a,fixture.match->players[0].id);strcpy(player_b,fixture.match->players[1].id);
    s::session_close(&fixture);

    Client a{},b{};connect(a,uint16_t(port));require(info(a,player_a)==fingerprint,"first authority content");
    connect(b,uint16_t(port));require(info(b,player_b)==fingerprint,"second authority content");
    s::Projection pa{},pb{};require(s::projection_init(&pa,fingerprint)&&s::projection_init(&pb,fingerprint),"two candidate projections");
    snapshot(a,pa);snapshot(b,pb);
    require(s::projection_find(pa,own_a.actor)&&!s::projection_find(pa,own_b.actor)&&s::projection_find(pb,own_b.actor)&&
        !s::projection_find(pb,own_a.actor),"two TCP clients see only their own initially");
    s::SnapshotRequest wrong{fingerprint^1};const auto incompatible=call(a,s::snapshot_method,&wrong);
    require(incompatible.transport.status==r::rpc_application_error&&!incompatible.value,"incompatible content rejected before raw output");
    snapshot(a,pa); // mismatch clears compatibility; matching pull re-establishes it
    s::projection_destroy(&pa);s::projection_destroy(&pb);
    require(order(a,own_a)&&order(b,own_b),"two actual native movement intents accepted");
    require(!order(a,own_b)&&!order(b,own_a),"foreign actor commands rejected");
    auto unknown=own_a;unknown.actor=UINT64_MAX;require(!order(a,unknown),"unknown stable ID rejected");
    // Raw transport bytes cannot bypass the typed schema validator. The
    // order method sorts before info in the common method registry.
    const uint8_t malformed[]{0xff};r::RpcCallId call_id{};
    require(r::rpc_call(&a.rpc,a.peer,{1},malformed,sizeof(malformed),ms(),s::call_timeout_ms,&call_id).status==n::net_ok,
        "raw malformed request queued");
    const auto rejected=response(a,call_id);
    require(rejected.transport.status==r::rpc_application_error&&!rejected.value,"raw malformed request rejected");
    burst(b);
    close(a);connect(a,uint16_t(port));info(a,player_a);
    require(s::projection_init(&pa,fingerprint),"replacement peer projection");snapshot(a,pa);s::projection_destroy(&pa);
    auto stop_order=own_a;strcpy(stop_order.key,v::order_key(v::ORDER_STOP));stop_order.x=stop_order.z=0;
    require(order(a,stop_order)&&!order(a,own_b),"replacement generation obtains only assigned seat");
    const uint8_t other_channel[]{1,2,3};
    require(t::net_client_send(&b.net,2,1,other_channel,sizeof(other_channel)).status==n::net_ok,
        "arbitrary application channel test");
    flush_client(b);
    const auto channel_deadline=ms()+3000;bool revoked=false;
    while(!revoked&&ms()<channel_deadline){
        r::TypedEvent e{};require(r::typed_poll(b.methods,&b.rpc,ms(),&e).status==n::net_ok,"channel revoke poll");
        revoked=e.transport.kind==r::rpc_session_event&&e.transport.session.kind==t::net_session_disconnected;
        if(!revoked)wait();
    }
    require(revoked,"unexpected application channel revoked");
    close(a);close(b);
    authority_fixture(options,own_a,own_b,player_a);
    remote_fixture(options,own_a,own_b,player_a,player_b);
    stock_fixture(options,player_a,player_b);
    fog_fixture(options,player_a,player_b);
    action_track_fixture();gather_fixture(options,player_a,player_b);generated_work_route_fixture(options,player_a);
    compatibility_fixture(options,own_a,own_b,player_a,player_b);
    environment_fixture(options,player_a,player_b);
    combat_fixture(options,player_a,player_b);
    production_fixture(argv[3]);
    puts("Local typed RPC: 2 players, 3 accepted, 4 rejected, malformed/channel/rate rejected, reconnect and real movement authority PASS");
    return 0;
}
