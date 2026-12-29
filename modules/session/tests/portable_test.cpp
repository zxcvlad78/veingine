#include "veingine/session/server.hpp"
#include "veingine/session/client.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace n=veingine::net;
namespace s=veingine::session;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Portable Session: %s\n",label);abort();}
}
// Session accepts the caller's monotonic clock. The test increments it
// while giving the actual loopback socket a bounded opportunity to progress.
static void pace(const s::NetClient &client){
    if(!n::net_socket_assigned(client.session.peer.socket))return;
    unsigned events{};
    check(n::net_poll(client.session.peer.socket,n::net_readable,1,&events).status==n::net_ok,"poll client");
}
static void run(const char *ip){
    n::NetAddress address{};s::NetServer server{};s::NetClient client{};
    const s::NetSessionConfig config{{64,128},0x12345678,20000,20000};
    check(n::net_address(&address,ip,0).status==n::net_ok&&
          s::net_server_open(&server,&address,4,2,config).status==n::net_ok&&
          n::net_local_address(server.listener,&address).status==n::net_ok&&
          s::net_client_open(&client,&address,config,0).status==n::net_ok,"open native endpoints");
    uint64_t now=0;
    bool client_up=false,server_up=false;
    s::NetPeerId peer{};
    for(;now<10000&&(!client_up||!server_up);++now){
        s::NetSessionEvent event{};
        check(s::net_server_poll(&server,now,&event).status==n::net_ok,"server admission");
        if(event.kind==s::net_session_connected){server_up=true;peer=event.peer;}
        else check(event.kind==s::net_session_none,"server handshake event");
        check(s::net_client_poll(&client,now,&event).status==n::net_ok,"client admission");
        if(event.kind==s::net_session_connected)client_up=true;
        else check(event.kind==s::net_session_none,"client handshake event");
        if(!client_up||!server_up)pace(client);
    }
    check(client_up&&server_up&&peer.generation&&s::net_server_peer_count(&server)==1,"actual version handshake");
    const char request[]="ping";const char response[]="pong";
    check(s::net_client_send(&client,1,7,request,sizeof(request)).status==n::net_ok,"request queued");
    bool seen=false,reply=false;
    for(uint64_t end=now+10000;now<end&&!reply;++now){
        s::NetSessionEvent event{};
        check(s::net_server_poll(&server,now,&event).status==n::net_ok,"server pump");
        if(event.kind==s::net_session_message){
            check(!seen&&event.peer.slot==peer.slot&&event.peer.generation==peer.generation&&
                  event.message.channel==1&&event.message.type==7&&event.message.size==sizeof(request)&&
                  !memcmp(event.message.data,request,sizeof(request)),"exact request");
            seen=true;
            check(s::net_server_send(&server,peer,1,8,response,sizeof(response)).status==n::net_ok,"reply queued");
        }else check(event.kind==s::net_session_none,"server active event");
        check(s::net_client_poll(&client,now,&event).status==n::net_ok,"client pump");
        if(event.kind==s::net_session_message){
            check(seen&&event.message.channel==1&&event.message.type==8&&event.message.size==sizeof(response)&&
                  !memcmp(event.message.data,response,sizeof(response)),"exact reply");
            reply=true;
        }else check(event.kind==s::net_session_none,"client active event");
        if(!reply)pace(client);
    }
    check(seen&&reply,"bidirectional routed messages");
    check(s::net_client_disconnect(&client,now).status==n::net_ok,"disconnect queued");
    bool client_down=false,server_down=false;
    for(uint64_t end=now+10000;now<end&&(!client_down||!server_down);++now){
        s::NetSessionEvent event{};
        check(s::net_server_poll(&server,now,&event).status==n::net_ok,"server close pump");
        if(event.kind==s::net_session_disconnected)server_down=true;
        else check(event.kind==s::net_session_none,"server close event");
        if(!client_down){
            check(s::net_client_poll(&client,now,&event).status==n::net_ok,"client close pump");
            if(event.kind==s::net_session_disconnected)client_down=true;
            else check(event.kind==s::net_session_none,"client close event");
        }
        if(!client_down)pace(client);
    }
    check(client_down&&server_down&&!s::net_server_peer_count(&server),"orderly disconnect");
    s::net_client_close(&client);s::net_server_close(&server);
}
int main(){
    run(n::loopback_ipv4);run("::1");
    puts("Portable Session: IPv4/IPv6 real handshake, route, disconnect PASS");
}
