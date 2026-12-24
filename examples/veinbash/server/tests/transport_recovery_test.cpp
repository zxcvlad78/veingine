#include "assets.hpp"
#include "remote_client.hpp"
#include "transport_internal.hpp"
#include "veingine/loop/clock.hpp"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace l=veingine::loop;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Admission recovery: %s\n",label);exit(1);}}
uint64_t ns(){uint64_t n{};require(l::loop_monotonic_now(nullptr,&n),"clock");return n;}
uint64_t ms(){return ns()/1000000;}
struct Test {v::MatchRuntime *match;s::LocalTransport *transport;s::RemoteClient *first{},*second{};};
void pump(Test &t){
    const auto now=ms();
    require(s::transport_tick(t.transport,now)&&v::match_tick(t.match),"actual authority fixed tick despite admission pressure");
    if(t.first)require(s::remote_tick(t.first,now),"established peer stays live");
    if(t.second)require(s::remote_tick(t.second,now),"waiting peer stays within handshake deadline");
    require(l::loop_sleep_until(nullptr,ns()+1000000),"poll sleep");
}
template<class F> void until(Test &t,F ready,const char *label){
    const auto deadline=ms()+2000;while(ms()<deadline){if(ready())return;pump(t);}require(false,label);
}
}
int main(int argc,char **argv){
    require(argc==2,"authored asset directory");
    s::Options o{};o.root=argv[1];o.catalog="session_catalog.lua";o.map="reach_of_the_fallen";
    volatile sig_atomic_t stop{};s::MatchSession state{};require(s::session_open(&state,o,&stop)&&state.match->player_count==2,"native match");
    const char *names[]{state.match->players[0].id,state.match->players[1].id};
    uint16_t port{};Test t{state.match,s::transport_open(state.match,{0,names,2,state.authority_fingerprint},&port)};
    require(t.transport&&port,"local TCP authority");
    t.first=s::remote_open(port,{state.authority_fingerprint,30,100,2},ms());require(t.first,"first client");
    until(t,[&](){return s::remote_projection(t.first)!=nullptr;},"first actual snapshot");
    const auto initial=s::remote_projection(t.first)->tick;
    uint64_t actor{};
    const auto *p=s::remote_projection(t.first);for(uint32_t i=0;i<p->count;++i)if(p->current[i].owned&&p->current[i].movable){actor=p->current[i].id;break;}
    require(actor,"native actor");
    // Open the second socket BEFORE filling only this process's fd table.
    // Its handshake cannot be admitted until the test releases capacity.
    t.second=s::remote_open(port,{state.authority_fingerprint,30,100,2},ms());require(t.second,"pending real client");
    rlimit original{},limited{};require(getrlimit(RLIMIT_NOFILE,&original)==0,"read process fd limit");
    limited=original;if(limited.rlim_cur>64)limited.rlim_cur=64;
    require(setrlimit(RLIMIT_NOFILE,&limited)==0,"isolate fd limit");
    int fillers[64]{};size_t count{};
    for(;;){int fd=open("/dev/null",O_RDONLY|O_CLOEXEC);if(fd<0){require(errno==EMFILE,"actual fd exhaustion");break;}
        require(count<sizeof(fillers)/sizeof(*fillers),"bounded filler handles");fillers[count++]=fd;}
    v::PortableOrderRequest command{};strcpy(command.key,v::order_key(v::ORDER_STOP));command.actor=actor;uint64_t sequence{};
    require(s::remote_order(t.first,command,&sequence),"queue established owned command");
    until(t,[&](){return t.transport->listener.admission_delayed&&s::remote_projection(t.first)->tick>initial&&
        s::remote_order_result(t.first,sequence).state==s::RemoteOrderState::reconciled;},"established authority command + data during EMFILE");
    require(!s::remote_projection(t.second)&&s::transport_stats(t.transport).connected==1&&
        s::transport_stats(t.transport).admission_deferred>0&&state.match->tick>initial,"deferred peer cannot claim seat while fd pressure exists");
    const auto pressure_tick=state.match->tick;
    for(size_t i=0;i<count;++i)close(fillers[i]);
    require(setrlimit(RLIMIT_NOFILE,&original)==0,"restore process fd limit");
    until(t,[&](){return s::remote_projection(t.second)!=nullptr;},"admission recovers after resources released");
    require(s::transport_stats(t.transport).connected==2&&state.match->tick>pressure_tick,"second peer admitted and authority advanced");
    // Closing the actual listener is NOT a transient accept fault. Existing
    // sessions are not magically disconnected, but authority sees the failure.
    veingine::net::net_close(&t.transport->listener.listener);
    require(!s::transport_tick(t.transport,ms()),"actual invalid listener remains fatal");
    printf("Actual MatchRuntime TCP: EMFILE deferred, existing order/snapshot tick %llu -> %llu; admission recovered tick %llu; invalid listener surfaced\n",
           (unsigned long long)initial,(unsigned long long)pressure_tick,(unsigned long long)state.match->tick);
    s::remote_close(t.second);s::remote_close(t.first);s::transport_close(t.transport);s::session_close(&state);
}
