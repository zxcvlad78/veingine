#include "assets.hpp"
#include "remote_client.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/loop/clock.hpp"
#include "content/map_seed.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace l=veingine::loop;
namespace {
constexpr const char *names[]{"blue","red","green","gold"};
constexpr uint32_t seats=sizeof(names)/sizeof(*names); // authored fixture count, not a transport constraint
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Four-player authority: %s\n",label);exit(1);}}
uint64_t ns(){uint64_t n{};require(l::loop_monotonic_now(nullptr,&n),"clock");return n;}
uint64_t now(){return ns()/1000000;}
struct Seat {s::RemoteClient *client{};uint64_t actor{},hq{},seq{};float x{},z{};};
void pump(Seat (&table)[seats]){
    const auto t=now();
    for(auto &seat:table)if(seat.client)require(s::remote_tick(seat.client,t),"poll all live remote clients");
    require(l::loop_sleep_until(nullptr,ns()+1000000),"poll sleep");
}
template<class F> void until(Seat (&table)[seats],F ready,const char *label){
    const auto deadline=now()+12000;while(now()<deadline){if(ready())return;pump(table);}require(false,label);
}
s::RemoteClient *open(uint16_t port,uint64_t signature){
    auto *c=s::remote_open(port,{signature,40,100,2},now());require(c,"open connection");return c;
}
void own(Seat &seat,const s::Projection &p){
    for(uint32_t i=0;i<p.count;++i){
        const auto &r=p.current[i];if(!r.owned)continue;
        if(r.movable){require(!seat.actor,"one native owned actor");seat.actor=r.id;seat.x=r.transform.translation.x;seat.z=r.transform.translation.z;}
        if(r.building&&r.finished&&r.has_stock){require(!seat.hq,"one native owned HQ");seat.hq=r.id;}
    }
    require(seat.actor&&seat.hq&&seat.actor!=seat.hq,"stable actor/HQ identity");
}
v::PortableOrderRequest movement(const Seat &seat){
    v::PortableOrderRequest r{};strcpy(r.key,v::order_key(v::ORDER_MOVE));r.actor=seat.actor;r.x=seat.x;r.z=seat.z+1;return r;
}
void verify_peers(Seat (&table)[seats]){
    for(uint32_t i=0;i<seats;++i){
        require(!strcmp(s::remote_player(table[i].client),names[i]),"distinct expected seat");
        const auto *p=s::remote_projection(table[i].client);require(p,"published projection");
        for(uint32_t j=0;j<seats;++j){
            if(i!=j)require(table[i].actor!=table[j].actor&&table[i].hq!=table[j].hq,"no duplicate roster identity");
            const auto *actor=s::projection_find(*p,table[j].actor),*hq=s::projection_find(*p,table[j].hq);
            if(i==j)require(actor&&actor->owned&&hq&&hq->owned,"own authority records");
            else require((!actor||!actor->owned)&&(!hq||(!hq->owned&&!hq->has_stock)),"foreign actor/stock private");
        }
    }
}
// This test uses the same public typed wire API directly after releasing one
// seat, proving server authority rather than only RemoteClient UI eligibility.
void wire_owner_check(Seat (&table)[seats],uint16_t port,uint64_t signature,const char *expected,uint64_t own_actor){
    namespace n=veingine::net;namespace r=veingine::rpc;namespace t=veingine::session;
    t::NetClient net{};r::Rpc rpc{};auto *methods=s::local_methods();r::RpcConfig cfg{};n::NetAddress address{};
    require(methods&&s::local_rpc_config(methods,1,&cfg)&&n::net_address(&address,"127.0.0.1",port).status==n::net_ok&&
        t::net_client_open(&net,&address,s::local_session_config(),now()).status==n::net_ok&&r::rpc_open(&rpc,&net,cfg).status==n::net_ok,"raw typed peer");
    auto event=[&](){r::TypedEvent e{};require(r::typed_poll(methods,&rpc,now(),&e).status==n::net_ok,"wire poll");return e;};
    t::NetPeerId peer{};
    until(table,[&](){const auto e=event();if(e.transport.kind==r::rpc_session_event&&e.transport.session.kind==t::net_session_connected)peer=e.transport.peer;return peer.generation!=0;},"raw peer connected");
    auto call=[&](const char *method,const void *request,s::ProjectionInbox *inbox=nullptr,s::Projection *projection=nullptr){
        r::RpcCallId id{};require(r::typed_call(methods,&rpc,peer,method,request,now(),s::call_timeout_ms,&id).status==n::net_ok,"raw typed call");
        if(inbox)require(s::projection_inbox_begin(inbox,peer,id),"raw snapshot inbox");
        r::TypedEvent result{};
        until(table,[&](){const auto e=event();
            if(e.transport.kind==r::rpc_session_event&&e.transport.session.kind==t::net_session_message){require(inbox&&s::projection_inbox_frame(inbox,e),"snapshot bytes");return false;}
            if(e.transport.kind!=r::rpc_response)return false;
            require(e.valid&&e.transport.call.value==id.value,"matching reply");
            if(inbox)require(s::projection_inbox_finish(inbox,projection,e)==s::ProjectionReceive::committed,"wire snapshot committed");
            result=e;return true;},"raw typed response");
        return result;
    };
    auto info=call(s::info_method,nullptr);require(info.value&&info.transport.status==r::rpc_success&&
        !strcmp(static_cast<const s::PeerInfo *>(info.value)->player,expected),"raw seat reuse");
    s::Projection projection{};auto *inbox=static_cast<s::ProjectionInbox *>(calloc(1,sizeof(s::ProjectionInbox)));require(inbox,"wire scratch");
    require(s::projection_init(&projection,signature),"wire projection");s::SnapshotRequest req{signature};call(s::snapshot_method,&req,inbox,&projection);
    require(s::projection_find(projection,own_actor)&&s::projection_find(projection,own_actor)->owned,"raw seat own identity");
    for(uint32_t j=0;j<seats;++j)if(table[j].client){
        const auto foreign=movement(table[j]);const auto response=call(s::order_method,&foreign);
        require(response.transport.status==r::rpc_success&&response.value&&!static_cast<const s::OrderReply *>(response.value)->accepted,"server rejects foreign actor raw command");
        s::StockRequest stock{signature,table[j].hq,{}};strcpy(stock.resource,"timber");const auto denied=call(s::stock_method,&stock);
        require(denied.transport.status==r::rpc_application_error&&!denied.value,"server denies foreign raw stock");
    }
    v::PortableOrderRequest stop{};strcpy(stop.key,v::order_key(v::ORDER_STOP));stop.actor=own_actor;
    const auto accepted=call(s::order_method,&stop);require(accepted.transport.status==r::rpc_success&&accepted.value&&static_cast<const s::OrderReply *>(accepted.value)->accepted,"same raw peer owns only its seat");
    s::projection_inbox_destroy(inbox);free(inbox);s::projection_destroy(&projection);r::rpc_close(&rpc);t::net_client_close(&net);r::typed_methods_destroy(methods);
}

}
int main(int argc,char **argv){
    require(argc==3||argc==4,"root port [checkpoint]");
    uint32_t port{};require(v::parse_map_seed(argv[2],&port)&&port&&port<=UINT16_MAX,"port");
    s::Options o{};o.root=argv[1];o.catalog="session_catalog.lua";o.map="multiseat_fixture";if(argc==4)o.load_save=argv[3];
    volatile sig_atomic_t stop{};s::MatchSession state{};require(s::session_open(&state,o,&stop)&&state.match->player_count==seats,"native authored four-player world");
    Seat table[seats]{};
    // Each new connection gets the server's next free seat while previously
    // established clients continue polling and remain connected.
    for(uint32_t i=0;i<seats;++i){
        table[i].client=open(uint16_t(port),state.authority_fingerprint);
        until(table,[&](){return s::remote_projection(table[i].client)!=nullptr;},"matching snapshot");
        own(table[i],*s::remote_projection(table[i].client));
    }
    verify_peers(table);
    if(argc==4){
        const auto &match=*state.match;
        for(uint32_t i=0;i<seats;++i){
            const auto &seat=table[i];
            require(s::remote_projection(seat.client)->tick>=match.tick,"restart retains tick");
            const auto actor=v::world_resolve_identity(match.world,seat.actor),hq=v::world_resolve_identity(match.world,seat.hq);
            uint32_t player=0;while(player<match.player_count&&strcmp(match.players[player].id,names[i]))++player;
            require(player<match.player_count&&actor.generation&&hq.generation&&
                v::world_owner(match.world,actor)==match.players[player].entity&&v::world_owner(match.world,hq)==match.players[player].entity,"restored IDs retain exact native seat owners");
            const auto *pose=static_cast<const veingine::scene::Transform *>(veingine::ecs::ecs_get_const(match.world.ecs,actor,match.world.scene.local));
            require(pose&&seat.x==pose->translation.x&&seat.z==pose->translation.z,"remote positions equal native checkpoint");
        }
    }
    auto *extra=open(uint16_t(port),state.authority_fingerprint);
    const auto deadline=now()+4000;
    while(now()<deadline&&s::remote_state(extra)!=s::RemoteState::fault&&s::remote_state(extra)!=s::RemoteState::closed){
        s::remote_tick(extra,now());require(!s::remote_projection(extra),"fifth client cannot acquire any seat");pump(table);
    }
    require(s::remote_state(extra)==s::RemoteState::fault||s::remote_state(extra)==s::RemoteState::closed,"excess client refused");
    s::remote_close(extra);
    for(uint32_t i=0;i<seats;++i){
        uint64_t ignored{};auto foreign=movement(table[(i+1)%seats]);
        require(!s::remote_order(table[i].client,foreign,&ignored),"foreign actor local intent denied");
        require(!s::remote_stock_request(table[i].client,table[(i+1)%seats].hq,"timber"),"foreign HQ local read denied");
        require(s::remote_order(table[i].client,movement(table[i]),&table[i].seq),"queue simultaneous independent move");
    }
    until(table,[&](){for(auto &seat:table)if(s::remote_order_result(seat.client,seat.seq).state!=s::RemoteOrderState::reconciled)return false;return true;},"all four server ACK and reconciliation");
    until(table,[&](){for(auto &seat:table){const auto *a=s::projection_find(*s::remote_projection(seat.client),seat.actor);if(!a||a->transform.translation.z<seat.z+.5f)return false;}return true;},"all four actual authoritative positions advance");
    const auto old_actor=table[1].actor,old_hq=table[1].hq;
    s::remote_close(table[1].client);table[1]={};
    // Wait long enough for server's next 60 Hz transport poll before reuse.
    const auto release=now()+100;while(now()<release)pump(table);
    table[1].client=open(uint16_t(port),state.authority_fingerprint);
    until(table,[&](){return s::remote_projection(table[1].client)!=nullptr;},"replacement peer snapshot");
    own(table[1],*s::remote_projection(table[1].client));
    require(table[1].actor==old_actor&&table[1].hq==old_hq,"only vacated seat reused");
    verify_peers(table);
    require(s::remote_order(table[1].client,movement(table[1]),&table[1].seq),"replacement move");
    until(table,[&](){return s::remote_order_result(table[1].client,table[1].seq).state==s::RemoteOrderState::reconciled;},"replacement accepted");
    printf("Four simultaneous TCP seats, excess refused, owned moves reconciled, vacant seat reused; tick=%llu%s\n",(unsigned long long)s::remote_projection(table[1].client)->tick,argc==4?" after actual restart":"");
    s::remote_close(table[1].client);table[1].client=nullptr;
    const auto free_again=now()+100;while(now()<free_again)pump(table);
    wire_owner_check(table,uint16_t(port),state.authority_fingerprint,names[1],old_actor);
    puts("Raw fourth peer: three foreign actor mutations and three private stock reads denied; own Stop accepted");
    for(auto &seat:table)if(seat.client)s::remote_close(seat.client);
    s::session_close(&state);
}
