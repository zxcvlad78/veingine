#include "assets.hpp"
#include "remote_client.hpp"
#include "transport_internal.hpp"
#include "veingine/loop/clock.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace n=veingine::net;
namespace l=veingine::loop;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Endpoint: %s\n",label);exit(1);}}
uint64_t ns(){uint64_t now{};require(l::loop_monotonic_now(nullptr,&now),"clock");return now;}
template<size_t N> bool parse(const char *const (&args)[N],s::Options *out){
    const char *scratch[N*2]{};return s::options_parse(int(N),args,scratch,out);
}
void parser(){
    n::NetAddress address{};
    const char *local[]{"127.0.0.1","127.0.0.2","::1","localhost"};
    for(const char *host:local){
        require(n::net_tcp_endpoint(&address,host,12345,false).status==n::net_ok&&
                n::net_address_is_loopback(&address)&&n::net_port(&address)==12345,"explicit loopback literal/alias");
    }
    const char *invalid[]{"","example.org","https://127.0.0.1","127.0.0.1:99","[::1]","::1%lo",
        "127.1","0177.0.0.1","127.0.0.1 ","127.0.0.256","::ffff:127.0.0.1","ff02::1","224.0.0.1",
        "255.255.255.255","0.0.0.0","::","fe80::1"};
    for(const auto *host:invalid)require(n::net_tcp_endpoint(&address,host,2222,false).status==n::net_invalid,"malformed or nonconnectable endpoint rejected");
    require(n::net_tcp_endpoint(&address,"127.0.0.1",0,false).status==n::net_invalid&&
        n::net_tcp_endpoint(&address,"127.0.0.1",0,true).status==n::net_ok,"ephemeral listener only");
    require(n::net_tcp_endpoint(&address,"192.0.2.1",2222,false).status==n::net_ok&&!n::net_address_is_loopback(&address)&&
        n::net_tcp_endpoint(&address,"2001:db8::1",2222,false).status==n::net_ok&&!n::net_address_is_loopback(&address),"nonloopback IP literals recognized");
    s::Options o{};
    const char *plain[]{"server","--assets","data","--catalog","catalog","--map","map","--port","0","--seat","a","--bind-address","127.0.0.2"};
    const char *legacy[]{"server","--assets","data","--catalog","catalog","--map","map","--loopback-port","0","--seat","a","--bind-address","::1"};
    const char *public_plain[]{"server","--assets","data","--catalog","catalog","--map","map","--port","1234","--seat","a","--bind-address","0.0.0.0"};
    const char *public_tls_no_auth[]{"server","--assets","data","--catalog","catalog","--map","map","--port","1234","--seat","a","--bind-address","192.0.2.1","--tls-cert","cert","--tls-key","key"};
    const char *secure[]{"server","--assets","data","--catalog","catalog","--map","map","--port","1234","--bind-address","192.0.2.1","--tls-cert","cert","--tls-key","key","--admission-file","roster"};
    const char *legacy_nonlocal[]{"server","--assets","data","--catalog","catalog","--map","map","--loopback-port","1234","--bind-address","192.0.2.1","--tls-cert","cert","--tls-key","key","--admission-file","roster"};
    const char *orphan[]{"server","--assets","data","--catalog","catalog","--map","map","--bind-address","127.0.0.2"};
    const char *duplicate[]{"server","--assets","data","--catalog","catalog","--map","map","--port","0","--loopback-port","0","--seat","a"};
    const char *overflow[]{"server","--assets","data","--catalog","catalog","--map","map","--port","65536","--seat","a"};
    require(parse(plain,&o)&&o.listening&&!o.loopback_only&&!strcmp(o.bind_address,"127.0.0.2")&&
        parse(legacy,&o)&&o.loopback_only&&!strcmp(o.bind_address,"::1"),"explicit bind and compatible loopback flag");
    require(!parse(public_plain,&o)&&!parse(public_tls_no_auth,&o)&&parse(secure,&o)&&
        !parse(legacy_nonlocal,&o)&&!parse(orphan,&o)&&!parse(duplicate,&o)&&!parse(overflow,&o),"CLI secure-only nonloopback, no bind with no listener");
}
void actual(s::MatchSession &state,const char *host){
    const char *seat[]{state.match->players[0].id};
    s::LocalTransportConfig config{0,seat,1,state.authority_fingerprint};config.bind_address=host;
    uint16_t port{};auto *transport=s::transport_open(state.match,config,&port);require(transport&&port,"explicit local bind");
    n::NetAddress observed{},expected{};
    require(n::net_local_address(transport->listener.listener,&observed).status==n::net_ok&&
        n::net_tcp_endpoint(&expected,host,port,true).status==n::net_ok&&observed.size==expected.size&&
        !memcmp(&observed.storage,&expected.storage,observed.size),"actual listener address equals configured address");
    s::RemoteConfig remote{state.authority_fingerprint,40,100,2};remote.address=host;
    auto *client=s::remote_open(port,remote,ns()/1000000);require(client,"explicit TCP endpoint");
    const auto deadline=ns()+UINT64_C(3000000000);
    while(ns()<deadline&&!s::remote_projection(client)){
        const auto now=ns()/1000000;
        require(s::transport_tick(transport,now)&&v::match_tick(state.match)&&s::remote_tick(client,now),"actual authority and remote tick");
        require(l::loop_sleep_until(nullptr,ns()+1000000),"poll sleep");
    }
    require(s::remote_projection(client)&&!strcmp(s::remote_player(client),seat[0]),"actual authorized projection over configured endpoint");
    printf("Explicit actual TCP endpoint %s:%u authority tick %llu\n",host,unsigned(port),(unsigned long long)s::remote_projection(client)->tick);
    s::remote_close(client);s::transport_close(transport);
}
}
int main(int argc,char **argv){
    require(argc==2,"authored asset directory");parser();
    s::Options o{};o.root=argv[1];o.catalog="session_catalog.lua";o.map="reach_of_the_fallen";
    s::MatchSession state{};volatile sig_atomic_t stop{};require(s::session_open(&state,o,&stop),"native match");
    const char *seat[]{state.match->players[0].id};uint16_t port=123;
    s::LocalTransportConfig config{0,seat,1,state.authority_fingerprint};config.bind_address="0.0.0.0";
    require(!s::transport_open(state.match,config,&port)&&port==123,"runtime rejects public plaintext before socket");
    config.bind_address="::";require(!s::transport_open(state.match,config,&port)&&port==123,"runtime rejects public IPv6 plaintext");
    s::RemoteConfig remote{state.authority_fingerprint,40,100,2};remote.address="192.0.2.1";
    require(!s::remote_open(1234,remote,ns()/1000000),"runtime rejects public plaintext client before socket");
    remote.address="2001:db8::1";require(!s::remote_open(1234,remote,ns()/1000000),"runtime rejects public IPv6 plaintext client");
    actual(state,"127.0.0.2");actual(state,"::1");s::session_close(&state);
}
