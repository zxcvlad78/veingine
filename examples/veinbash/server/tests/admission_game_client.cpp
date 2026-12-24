#include "assets.hpp"
#include "remote_client.hpp"
#include "security_config.hpp"
#include "content/map_seed.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/loop/clock.hpp"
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
constexpr const char *principals[]{"test-principal-alpha","test-principal-beta","test-principal-gamma","test-principal-delta"};
constexpr const char *seats[]{"gold","green","red","blue"};
constexpr uint32_t count=sizeof(seats)/sizeof(*seats);
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Authenticated game: %s\n",label);exit(1);}}
uint64_t ns(){uint64_t x{};require(l::loop_monotonic_now(nullptr,&x),"clock");return x;}
uint64_t now(){return ns()/1000000;}
void sleep(){require(l::loop_sleep_until(nullptr,ns()+1000000),"poll sleep");}
struct Config {const char *ca,*tickets;uint16_t port;uint64_t signature;};
struct Peers{s::RemoteClient *items[count]{};};
void pump(Peers &p){const auto tick=now();for(auto *c:p.items)if(c)require(s::remote_tick(c,tick),"an existing authenticated peer remains live");}
template<class F> void until(Peers &p,F ready,const char *label){
    const auto deadline=now()+8000;while(now()<deadline){if(ready())return;pump(p);sleep();}require(false,label);
}
void ticket_path(const Config &cfg,const char *file,char (&path)[4096]){
    const int size=snprintf(path,sizeof(path),"%s/%s",cfg.tickets,file);require(size>0&&size_t(size)<sizeof(path),"ticket path");
}
s::RemoteClient *open(const Config &cfg,const char *principal,const char *file){
    auto *tls=s::local_tls_client_context(cfg.ca,"localhost");require(tls,"verified TLS context");
    char path[4096]{};if(file)ticket_path(cfg,file,path);
    s::RemoteConfig remote{cfg.signature,40,100,2,{n::NetSecurityMode::tls,tls},{principal,file?path:nullptr}};
    auto *c=s::remote_open(cfg.port,remote,now());n::net_tls_context_release(tls);return c;
}
void rejected(Peers &p,const Config &cfg,const char *principal,const char *file){
    auto *c=open(cfg,principal,file);require(c,"failed auth still establishes verified TLS");
    until(p,[&](){
        s::remote_tick(c,now());require(!s::remote_projection(c)&&!s::remote_player(c),"no player or data for rejected principal");
        return s::remote_state(c)==s::RemoteState::fault||s::remote_state(c)==s::RemoteState::closed;
    },"admission rejection");
    require(s::remote_state(c)==s::RemoteState::fault&&s::remote_failure(c)==s::RemoteFailure::admission_denied,"explicit generic admission deny");
    s::remote_close(c);
}
struct Raw {t::NetClient net{};r::Rpc rpc{};r::TypedMethods *methods{};t::NetPeerId peer{};bool closed{};};
void raw_close(Raw &c){r::rpc_close(&c.rpc);t::net_client_close(&c.net);r::typed_methods_destroy(c.methods);c={};}
r::TypedEvent raw_poll(Raw &c){r::TypedEvent e{};require(r::typed_poll(c.methods,&c.rpc,now(),&e).status==n::net_ok,"raw typed poll");return e;}
void raw_open(Raw &c,Peers &p,const Config &cfg){
    auto *ctx=s::local_tls_client_context(cfg.ca,"localhost");require(ctx,"verified raw context");
    auto nc=s::local_session_config();nc.security={n::NetSecurityMode::tls,ctx};n::NetAddress addr{};r::RpcConfig rc{};
    c.methods=s::local_methods();require(c.methods&&s::local_rpc_config(c.methods,1,&rc)&&
        n::net_address(&addr,"127.0.0.1",cfg.port).status==n::net_ok&&t::net_client_open(&c.net,&addr,nc,now()).status==n::net_ok&&
        r::rpc_open(&c.rpc,&c.net,rc).status==n::net_ok,"raw TLS typed peer");
    n::net_tls_context_release(ctx);
    until(p,[&](){auto e=raw_poll(c);if(e.transport.kind==r::rpc_session_event&&e.transport.session.kind==t::net_session_connected)c.peer=e.transport.peer;
        else require(e.transport.kind==r::rpc_none,"no preauth frame on version handshake");
        return c.peer.generation!=0;},"raw version handshake");
}
r::TypedEvent raw_call(Raw &c,Peers &p,const char *key,const void *request,s::Projection *projection=nullptr){
    r::RpcCallId id{};require(r::typed_call(c.methods,&c.rpc,c.peer,key,request,now(),s::call_timeout_ms,&id).status==n::net_ok,"raw typed request");
    if(!strcmp(key,s::admission_method))r::typed_clear_sensitive(c.methods,&c.rpc);
    auto *inbox=projection?static_cast<s::ProjectionInbox *>(calloc(1,sizeof(s::ProjectionInbox))):nullptr;
    if(projection)require(inbox&&s::projection_inbox_begin(inbox,c.peer,id),"actual snapshot inbox");
    r::TypedEvent response{};
    until(p,[&](){auto e=raw_poll(c);
        if(e.transport.kind==r::rpc_session_event&&e.transport.session.kind==t::net_session_message){
            require(inbox&&s::projection_inbox_frame(inbox,e),"no raw frame before authorized snapshot");return false;}
        if(e.transport.kind!=r::rpc_response){require(e.transport.kind==r::rpc_none,"no unexpected connection revocation before reply");return false;}
        require(e.valid&&e.transport.call.value==id.value,"coherent typed response");
        if(inbox)require(s::projection_inbox_finish(inbox,projection,e)==s::ProjectionReceive::committed,"authorized real snapshot");
        response=e;return true;},"raw typed response");
    s::projection_inbox_destroy(inbox);free(inbox);return response;
}
void raw_denied(Peers &p,const Config &cfg,const char *key,const void *request){
    Raw c{};raw_open(c,p,cfg);const auto e=raw_call(c,p,key,request);
    require(e.transport.status==r::rpc_application_error&&!e.value,"preauth typed request denied without state");
    raw_close(c);
}
uint64_t owned(s::RemoteClient *c,bool building){
    const auto *p=s::remote_projection(c);require(p,"actual frame");
    for(uint32_t i=0;i<p->count;++i){const auto &row=p->current[i];if(row.owned&&(building?row.building&&row.has_stock:row.movable))return row.id;}
    return 0;
}
void check_seat(s::RemoteClient *c,uint32_t index){
    require(c&&s::remote_projection(c)&&!strcmp(s::remote_player(c),seats[index])&&owned(c,false)&&owned(c,true),"principal maps to explicit authored seat");
}
void stop(Peers &p,uint32_t index){
    v::PortableOrderRequest command{};strcpy(command.key,v::order_key(v::ORDER_STOP));command.actor=owned(p.items[index],false);
    uint64_t seq{};require(s::remote_order(p.items[index],command,&seq),"owned Stop");
    until(p,[&](){return s::remote_order_result(p.items[index],seq).state==s::RemoteOrderState::reconciled;},"actual accepted and reconciled mutation");
}
void pending_pressure(Peers &p,const Config &cfg){
    // One authorized peer is already live; two unauthenticated version peers
    // fill only the configured independent pending pool. A valid next peer
    // waits, never displaces the authorized one, and is admitted after timeout.
    Raw a{},b{};raw_open(a,p,cfg);raw_open(b,p,cfg);
    auto *next=open(cfg,principals[1],"ticket1");require(next,"waiting valid ticket");
    const auto deadline=now()+100;while(now()<deadline){pump(p);s::remote_tick(next,now());
        require(!s::remote_projection(next),"pending pool prevents excess preauth admission");sleep();}
    until(p,[&](){
        Raw *pending[]{&a,&b};for(auto *c:pending){if(c->closed)continue;const auto e=raw_poll(*c);
            if(e.transport.kind==r::rpc_session_event&&e.transport.session.kind==t::net_session_disconnected)c->closed=true;
            else require(e.transport.kind==r::rpc_none,"idle preauth receives no game data");}
        require(s::remote_tick(next,now()),"valid waiting peer stays live");
        return a.closed&&b.closed&&s::remote_projection(next)!=nullptr;},"unauthenticated deadline frees pending capacity");
    raw_close(b);raw_close(a);p.items[1]=next;check_seat(next,1);
}
void raw_authenticated(Peers &p,const Config &cfg,uint32_t index,uint64_t own_actor,uint64_t foreign_actor,uint64_t foreign_hq){
    Raw c{};raw_open(c,p,cfg);char ticket[4096]{};ticket_path(cfg,"ticket2",ticket);
    s::AdmissionRequest auth{};require(s::admission_client_read({principals[index],ticket},&auth),"read private fixture");
    const auto accepted=raw_call(c,p,s::admission_method,&auth);s::admission_request_clear(&auth);
    n::net_peer_clear_unused(&c.net.session.peer);
    require(!c.net.session.peer.tx_count&&!c.net.session.peer.rx_published_size,"sensitive frame consumed");
    for(size_t i=0;i<c.net.session.peer.tx_capacity;++i)require(!c.net.session.peer.tx[i],"consumed ticket TX ring erased");
    for(size_t i=0;i<c.rpc.config.max_payload;++i)require(!c.rpc.scratch[i],"RPC encoded secret scratch erased");
    require(accepted.transport.status==r::rpc_success&&!accepted.value,"typed authentication acknowledgement");
    const auto info=raw_call(c,p,s::info_method,nullptr);
    require(info.transport.status==r::rpc_success&&info.value&&!strcmp(static_cast<const s::PeerInfo *>(info.value)->player,seats[index]),"raw explicit seat authority");
    s::Projection projection{};require(s::projection_init(&projection,cfg.signature),"projection candidate");
    s::SnapshotRequest req{cfg.signature};raw_call(c,p,s::snapshot_method,&req,&projection);
    require(s::projection_find(projection,own_actor)&&s::projection_find(projection,own_actor)->owned,"raw restored own actor");
    v::PortableOrderRequest command{};strcpy(command.key,v::order_key(v::ORDER_STOP));command.actor=foreign_actor;
    const auto denied=raw_call(c,p,s::order_method,&command);require(denied.transport.status==r::rpc_success&&denied.value&&!static_cast<const s::OrderReply *>(denied.value)->accepted,"authenticated peer cannot mutate foreign actor");
    s::StockRequest stock{cfg.signature,foreign_hq,"timber"};const auto private_stock=raw_call(c,p,s::stock_method,&stock);
    require(private_stock.transport.status==r::rpc_application_error&&!private_stock.value,"authenticated peer cannot read foreign stock");
    command.actor=own_actor;const auto own=raw_call(c,p,s::order_method,&command);
    require(own.transport.status==r::rpc_success&&own.value&&static_cast<const s::OrderReply *>(own.value)->accepted,"same raw peer owns only its seat");
    // Authenticated generation cannot be rebound, even with another valid ticket.
    ticket_path(cfg,"ticket3",ticket);require(s::admission_client_read({principals[3],ticket},&auth),"read second private fixture");
    const auto repeat=raw_call(c,p,s::admission_method,&auth);s::admission_request_clear(&auth);n::net_peer_clear_unused(&c.net.session.peer);
    require(repeat.transport.status==r::rpc_application_error&&!repeat.value,"no same-generation reauthentication");
    const auto again=raw_call(c,p,s::info_method,nullptr);require(again.value&&!strcmp(static_cast<const s::PeerInfo *>(again.value)->player,seats[index]),"original seat retained");
    s::projection_destroy(&projection);raw_close(c);
}
}
int main(int argc,char **argv){
    require(argc==5||argc==6,"assets port trust tickets [checkpoint]");
    uint32_t port{};require(v::parse_map_seed(argv[2],&port)&&port&&port<=UINT16_MAX,"port");
    s::Options o{};o.root=argv[1];o.catalog="session_catalog.lua";o.map="multiseat_fixture";if(argc==6)o.load_save=argv[5];
    volatile sig_atomic_t stopping{};s::MatchSession state{};require(s::session_open(&state,o,&stopping)&&state.match->player_count==count,"native exact roster source");
    Config cfg{argv[3],argv[4],uint16_t(port),state.authority_fingerprint};Peers p{};
    if(argc==5){
        require(!open(cfg,principals[0],"insecure"),"insecure client ticket refused before networking");
        char ticket[4096]{};ticket_path(cfg,"ticket0",ticket);
        require(!s::remote_open(cfg.port,{cfg.signature,40,100,2,{}, {principals[0],ticket}},now()),"ticket never used over plaintext");
        rejected(p,cfg,principals[0],"wrong");
        rejected(p,cfg,"test-principal-unknown","ticket0");
        rejected(p,cfg,nullptr,nullptr);
        s::SnapshotRequest snap{cfg.signature};s::StockRequest stock{cfg.signature,1,"timber"};
        v::PortableOrderRequest command{};strcpy(command.key,v::order_key(v::ORDER_STOP));command.actor=1;
        v::PortablePlacementRequest place{};strcpy(place.key,v::immediate_key(v::IMMEDIATE_FOUND));strcpy(place.prefab,"hall");
        v::PortableProductionRequest production{};strcpy(production.key,v::immediate_key(v::IMMEDIATE_CANCEL_RECRUIT));production.building=1;
        raw_denied(p,cfg,s::info_method,nullptr);raw_denied(p,cfg,s::snapshot_method,&snap);raw_denied(p,cfg,s::stock_method,&stock);
        raw_denied(p,cfg,s::order_method,&command);raw_denied(p,cfg,s::placement_method,&place);raw_denied(p,cfg,s::production_method,&production);
    }
    p.items[0]=open(cfg,principals[0],"ticket0");require(p.items[0],"principal A");
    until(p,[&](){return s::remote_projection(p.items[0])!=nullptr;},"principal A snapshot");check_seat(p.items[0],0);
    if(argc==5)pending_pressure(p,cfg);
    for(uint32_t i=1;i<count;++i)if(!p.items[i]){
        char file[16]{};snprintf(file,sizeof(file),"ticket%u",i);
        p.items[i]=open(cfg,principals[i],file);require(p.items[i],"valid client");
        until(p,[&](){return s::remote_projection(p.items[i])!=nullptr;},"valid authenticated snapshot");check_seat(p.items[i],i);
    }
    uint64_t actors[count]{},buildings[count]{};
    for(uint32_t i=0;i<count;++i){
        actors[i]=owned(p.items[i],false);buildings[i]=owned(p.items[i],true);
        for(uint32_t j=0;j<i;++j)require(actors[i]!=actors[j]&&buildings[i]!=buildings[j],"distinct stable ownership");
        if(argc==6){
            const auto entity=v::world_resolve_identity(state.match->world,actors[i]);require(entity.generation,"saved actor ID");
            uint32_t player=0;while(player<state.match->player_count&&strcmp(state.match->players[player].id,seats[i]))++player;
            require(player<state.match->player_count&&v::world_owner(state.match->world,entity)==state.match->players[player].entity&&
                s::remote_projection(p.items[i])->tick>=state.match->tick,"restart retains native owner and tick");
        }
        stop(p,i);
    }
    // Leave an empty physical connection slot? The separate pending pool
    // still permits duplicate principal attempts without harming the four.
    rejected(p,cfg,principals[0],"ticket0");
    s::remote_close(p.items[2]);p.items[2]=nullptr;
    const auto release=now()+150;while(now()<release){pump(p);sleep();}
    p.items[2]=open(cfg,principals[2],"ticket2");require(p.items[2],"same principal reconnect");
    until(p,[&](){return s::remote_projection(p.items[2])!=nullptr;},"same principal authenticated reconnect");check_seat(p.items[2],2);
    require(owned(p.items[2],false)==actors[2]&&owned(p.items[2],true)==buildings[2],"reconnect retains explicit seat identities");stop(p,2);
    s::remote_close(p.items[2]);p.items[2]=nullptr;
    const auto free_again=now()+150;while(now()<free_again){pump(p);sleep();}
    raw_authenticated(p,cfg,2,actors[2],actors[0],buildings[0]);
    printf("Four authenticated TLS principals: explicit stable seats, duplicate/preauth/foreign denied; tick=%llu%s PASS\n",
           (unsigned long long)s::remote_projection(p.items[0])->tick,argc==6?" after restart":"");
    for(auto *c:p.items)if(c)s::remote_close(c);
    s::session_close(&state);
}
