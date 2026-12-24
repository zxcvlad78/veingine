#include "assets.hpp"
#include "remote_client.hpp"
#include "security_config.hpp"
#include "content/map_seed.hpp"
#include "veingine/loop/clock.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace n=veingine::net;
namespace l=veingine::loop;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Game TLS: %s\n",label);exit(1);}}
uint64_t ns(){uint64_t x{};require(l::loop_monotonic_now(nullptr,&x),"clock");return x;}
uint64_t now(){return ns()/1000000;}
void sleep(){require(l::loop_sleep_until(nullptr,ns()+1000000),"poll sleep");}
s::RemoteClient *open(uint16_t port,uint64_t signature,const char *trust,const char *name){
    auto *ctx=trust?s::local_tls_client_context(trust,name):nullptr;require(!trust||ctx,"pinned trust context");
    s::RemoteConfig cfg{signature,40,100,2,{ctx?n::NetSecurityMode::tls:n::NetSecurityMode::plaintext,ctx}};
    auto *c=s::remote_open(port,cfg,now());n::net_tls_context_release(ctx);
    require(c,"actual remote TCP connect");return c;
}
void rejected(uint16_t port,uint64_t signature,const char *trust,const char *name,s::RemoteFailure expected,bool exact){
    auto *c=open(port,signature,trust,name);const auto deadline=now()+6000;
    while(now()<deadline&&s::remote_state(c)!=s::RemoteState::closed&&s::remote_state(c)!=s::RemoteState::fault){
        s::remote_tick(c,now());require(!s::remote_projection(c)&&!s::remote_player(c),"no frame/assigned seat before verification");sleep();
    }
    const auto state=s::remote_state(c);
    require(state==s::RemoteState::fault||state==s::RemoteState::closed,"actual failed remote session");
    if(exact)require(state==s::RemoteState::fault&&s::remote_failure(c)==expected,"precise rejection reason");
    v::PortableOrderRequest command{};strcpy(command.key,v::order_key(v::ORDER_STOP));command.actor=1;uint64_t sequence{};
    require(!s::remote_order(c,command,&sequence)&&!s::remote_projection(c),"no mutation or projection on failed session");
    s::remote_close(c);
    // Allow existing transport tick to retire the old generation before
    // opening the next independent connection.
    const auto end=now()+100;while(now()<end)sleep();
}
struct Peers{s::RemoteClient *a{},*b{};};
template<class F> void until(Peers p,F ready,const char *label){
    const auto deadline=now()+10000;
    while(now()<deadline){if(ready())return;const auto t=now();
        if(p.a)require(s::remote_tick(p.a,t),"peer A live");
        if(p.b)require(s::remote_tick(p.b,t),"peer B live");
        sleep();}
    require(false,label);
}
uint64_t owned_actor(s::RemoteClient *c){
    const auto *p=s::remote_projection(c);require(p,"published actual frame");
    for(uint32_t i=0;i<p->count;++i)if(p->current[i].owned&&p->current[i].movable)return p->current[i].id;
    return 0;
}
uint64_t hq(s::RemoteClient *c){
    const auto *p=s::remote_projection(c);require(p,"published actual frame");
    for(uint32_t i=0;i<p->count;++i)if(p->current[i].owned&&p->current[i].building&&p->current[i].finished&&p->current[i].has_stock)return p->current[i].id;
    return 0;
}
void reconcile(Peers p,s::RemoteClient *c,uint64_t sequence){
    until(p,[&](){return s::remote_order_result(c,sequence).state==s::RemoteOrderState::reconciled;},"real mutation accepted and reconciled");
}
}
int main(int argc,char **argv){
    require(argc==5,"assets port trust wrong-trust");
    uint32_t port{};require(v::parse_map_seed(argv[2],&port)&&port&&port<=UINT16_MAX,"port");
    s::Options o{};o.root=argv[1];o.catalog="session_catalog.lua";o.map="reach_of_the_fallen";
    volatile sig_atomic_t stop{};s::MatchSession state{};require(s::session_open(&state,o,&stop)&&state.match->player_count==2,"exact native source leases");
    const auto signature=state.authority_fingerprint;
    rejected(uint16_t(port),signature,argv[4],"localhost",s::RemoteFailure::certificate_verification,true);
    rejected(uint16_t(port),signature,argv[3],"wrong.invalid",s::RemoteFailure::certificate_verification,true);
    rejected(uint16_t(port),signature,nullptr,nullptr,s::RemoteFailure::transport,false);
    rejected(uint16_t(port),signature^1,argv[3],"localhost",s::RemoteFailure::content_mismatch,true);
    Peers p{};p.a=open(uint16_t(port),signature,argv[3],"localhost");
    until(p,[&](){return s::remote_projection(p.a)!=nullptr;},"verified TLS A snapshot");
    p.b=open(uint16_t(port),signature,argv[3],"127.0.0.1");
    until(p,[&](){return s::remote_projection(p.b)!=nullptr;},"verified TLS B snapshot");
    require(!strcmp(s::remote_player(p.a),"covenant")&&!strcmp(s::remote_player(p.b),"wayfarers"),"distinct server-assigned local seats");
    const auto actor_a=owned_actor(p.a),actor_b=owned_actor(p.b);
    require(actor_a&&actor_b&&actor_a!=actor_b&&!hq(p.a)&&hq(p.b),"actual distinct authority entities");
    const auto &start=*state.match->players[0].start;
    v::PortablePlacementRequest placement{};strcpy(placement.key,v::immediate_key(v::IMMEDIATE_FOUND));
    strcpy(placement.prefab,state.match->world.content->buildings[start.building]->id);placement.x=start.x;placement.z=start.z;
    uint64_t seq{};require(s::remote_place(p.a,placement,&seq),"native HQ over TLS");reconcile(p,p.a,seq);
    require(hq(p.a)&&hq(p.a)!=hq(p.b),"actual authored placement reflected");
    v::PortableOrderRequest command{};strcpy(command.key,v::order_key(v::ORDER_STOP));command.actor=actor_b;
    require(!s::remote_order(p.a,command,&seq),"foreign actor denied before send");
    require(s::remote_order(p.b,command,&seq),"native owned Stop B");reconcile(p,p.b,seq);
    command.actor=actor_a;require(s::remote_order(p.a,command,&seq),"native owned Stop A");reconcile(p,p.a,seq);
    printf("Actual game TLS: two verified local seats, HQ=%llu, actors=%llu/%llu, tick=%llu; bad CA/host/plaintext/content rejected before projection PASS\n",
        (unsigned long long)hq(p.a),(unsigned long long)actor_a,(unsigned long long)actor_b,(unsigned long long)s::remote_projection(p.a)->tick);
    s::remote_close(p.b);s::remote_close(p.a);s::session_close(&state);
}
