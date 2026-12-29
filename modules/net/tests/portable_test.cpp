#include "veingine/net/peer.hpp"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#endif

namespace n=veingine::net;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Portable net: %s\n",label);abort();}
}
static void wait_for(n::NetSocket socket,unsigned interests){
    unsigned events{};
    check(n::net_poll(socket,interests,1000,&events).status==n::net_ok&&
          (events&(interests|n::net_hangup|n::net_error)),"native readiness");
}
static void check_owner(n::NetSocket socket){
    check(n::net_socket_assigned(socket),"assigned socket");
#if defined(_WIN32)
    static_assert(sizeof(decltype(n::NetSocket{}.fd))==sizeof(uintptr_t));
    DWORD flags{};
    check(socket.runtime_owned&&GetHandleInformation(reinterpret_cast<HANDLE>(socket.fd),&flags)&&
          !(flags&HANDLE_FLAG_INHERIT),"Windows full-width owner and noninheritable handle");
#else
    const int fd_flags=fcntl(socket.fd,F_GETFD),flags=fcntl(socket.fd,F_GETFL);
    check(fd_flags>=0&&(fd_flags&FD_CLOEXEC)&&flags>=0&&(flags&O_NONBLOCK),"POSIX descriptor flags");
#if !defined(MSG_NOSIGNAL) && defined(SO_NOSIGPIPE)
    int enabled{};socklen_t size=sizeof(enabled);
    check(getsockopt(socket.fd,SOL_SOCKET,SO_NOSIGPIPE,&enabled,&size)==0&&enabled,"native SIGPIPE suppression");
#endif
#endif
}
static void udp(const char *ip){
    n::NetAddress address{},aa{},bb{},source{};
    check(n::net_address(&address,ip,0).status==n::net_ok&&n::net_address_is_loopback(&address),"numeric loopback");
    n::NetSocket a{},b{};
    check(n::net_udp_open(&a,&address).status==n::net_ok&&n::net_udp_open(&b,&address).status==n::net_ok,"UDP owners");
    check_owner(a);check_owner(b);
    check(n::net_local_address(a,&aa).status==n::net_ok&&n::net_local_address(b,&bb).status==n::net_ok&&
          n::net_port(&aa)&&n::net_port(&bb),"ephemeral endpoints");
    char bytes[8]{};
    check(n::net_udp_receive(b,&source,bytes,sizeof(bytes)).status==n::net_would_block,"nonblocking UDP");
    check(n::net_udp_send(a,&bb,"abcdef",6).bytes==6,"send actual UDP");
    wait_for(b,n::net_readable);
    auto r=n::net_udp_receive(b,&source,bytes,3);
    check(r.status==n::net_truncated&&r.bytes==3&&!memcmp(bytes,"abc",3)&&
          n::net_port(&source)==n::net_port(&aa),"truncated datagram and sender");
    check(n::net_udp_send(b,&aa,nullptr,0).status==n::net_ok,"zero length datagram");
    wait_for(a,n::net_readable);
    r=n::net_udp_receive(a,nullptr,nullptr,0);
    check(r.status==n::net_ok&&!r.bytes,"empty datagram is not EOF");
    check(n::net_udp_send(a,&bb,"x",1).bytes==1,"datagram after empty");
    wait_for(b,n::net_readable);
    r=n::net_udp_receive(b,nullptr,nullptr,0);
    check(r.status==n::net_truncated&&!r.bytes,"zero capacity truncation");
    // Closing one owner must not tear down the other socket's runtime.
    n::net_close(&a);check(!n::net_socket_assigned(a),"UDP consumed");
    check(n::net_local_address(b,&bb).status==n::net_ok,"remaining UDP owner");
    n::net_close(&b);n::net_close(&b);
}
static void connected_pair(const char *ip,n::NetSocket *client,n::NetSocket *server){
    n::NetSocket listener{};
    n::NetAddress endpoint{};
    check(n::net_address(&endpoint,ip,0).status==n::net_ok&&n::net_tcp_listen(&listener,&endpoint,4).status==n::net_ok&&
          n::net_local_address(listener,&endpoint).status==n::net_ok,"TCP listener");
    check_owner(listener);
    check(n::net_tcp_finish_connect(listener).status!=n::net_ok,"listener is not a connected peer");
    check(n::net_tcp_accept(listener,server,nullptr).status==n::net_would_block,"nonblocking accept");
    auto r=n::net_tcp_connect(client,&endpoint);
    check(r.status==n::net_ok||r.status==n::net_would_block,"client initiation");
    if(r.status==n::net_would_block){
        wait_for(*client,n::net_writable);
        check(n::net_tcp_finish_connect(*client).status==n::net_ok,"connected peer verified");
    }
    wait_for(listener,n::net_readable);
    check(n::net_tcp_accept(listener,server,nullptr).status==n::net_ok,"actual accepted peer");
    check_owner(*client);check_owner(*server);
    n::net_close(&listener);
}
static void send_exact(n::NetSocket s,const char *bytes,size_t size){
    size_t sent=0;
    for(unsigned attempt=0;sent<size&&attempt<32;++attempt){
        auto r=n::net_tcp_send(s,bytes+sent,size-sent);
        if(r.status==n::net_would_block){wait_for(s,n::net_writable);continue;}
        check(r.status==n::net_ok&&r.bytes&&r.bytes<=size-sent,"native partial send");
        sent+=r.bytes;
    }
    check(sent==size,"complete native send");
}
static void receive_exact(n::NetSocket s,char *bytes,size_t size){
    size_t got=0;
    for(unsigned attempt=0;got<size&&attempt<32;++attempt){
        auto r=n::net_tcp_receive(s,bytes+got,size-got);
        if(r.status==n::net_would_block){wait_for(s,n::net_readable);continue;}
        check(r.status==n::net_ok&&r.bytes&&r.bytes<=size-got,"native partial receive");
        got+=r.bytes;
    }
    check(got==size,"complete native receive");
}
static void half_close(const char *ip){
    n::NetSocket a{},b{};connected_pair(ip,&a,&b);
    send_exact(a,"left",4);
    check(n::net_tcp_shutdown_write(a).status==n::net_ok,"half close write");
    char bytes[8]{};receive_exact(b,bytes,4);
    check(!memcmp(bytes,"left",4),"bytes before EOF");
    wait_for(b,n::net_readable);
    check(n::net_tcp_receive(b,bytes,sizeof(bytes)).status==n::net_closed,"peer EOF");
    // A write after local half-close must fail, not deliver SIGPIPE.
    check(n::net_tcp_send(a,"x",1).status==n::net_closed,"send after shutdown");
    send_exact(b,"right",5);receive_exact(a,bytes,5);
    check(!memcmp(bytes,"right",5),"reverse traffic after half close");
    n::net_close(&a);n::net_close(&b);
}
static void frame(const char *ip){
    n::NetSocket a{},b{};connected_pair(ip,&a,&b);
    n::NetPeer sender{},receiver{};const n::NetPeerConfig config{8,20};
    check(n::net_peer_attach(&sender,&a,config).status==n::net_ok&&!n::net_socket_assigned(a),"sender transfer");
    check(n::net_peer_attach(&receiver,&b,config).status==n::net_ok&&!n::net_socket_assigned(b),"receiver transfer");
    for(unsigned i=0;i<8;++i){
        const char payload[]{'a',char('0'+i),'b','c','d'};
        check(n::net_peer_queue(&sender,0xabcd,0x1234,payload,sizeof(payload)).status==n::net_ok,"queue frame");
        for(unsigned tries=0;sender.tx_count&&tries<32;++tries){
            auto r=n::net_peer_flush(&sender);
            check(r.status==n::net_ok||r.status==n::net_would_block,"wrapped scatter send");
            if(r.status==n::net_would_block)wait_for(sender.socket,n::net_writable);
        }
        check(!sender.tx_count,"drained TX");
        n::NetMessage message{};
        for(unsigned tries=0;tries<32;++tries){
            auto r=n::net_peer_receive(&receiver,&message);
            if(r.status==n::net_ok)break;
            check(r.status==n::net_would_block,"framed receive");wait_for(receiver.socket,n::net_readable);
        }
        check(message.size==sizeof(payload)&&message.channel==0xabcd&&message.type==0x1234&&
              !memcmp(message.data,payload,sizeof(payload)),"exact frame bytes and order");
    }
    n::net_peer_close(&sender);n::net_peer_close(&receiver);
}
int main(){
#if !defined(_WIN32)
    check(signal(SIGPIPE,SIG_DFL)!=SIG_ERR,"default SIGPIPE disposition");
#endif
    check(!n::net_peer_config_valid({0,SIZE_MAX}),"oversized buffers");
#if defined(_WIN32)
    check(!n::net_peer_config_valid({0,size_t(INT_MAX)+1}),"native signed count bound");
    n::NetSocket foreign{};foreign.fd=SOCKET(1);
    n::NetPeer peer{};
    check(n::net_peer_attach(&peer,&foreign,{8,20}).status==n::net_invalid,"unowned native handle refused");
#endif
    char secret[]{'a','b','c','d'};
    n::net_secure_clear(secret,sizeof(secret));for(char ch:secret)check(!ch,"secure clear");
    const char *ips[]{n::loopback_ipv4,"::1"};
    for(const char *ip:ips){udp(ip);half_close(ip);frame(ip);}
    puts("Portable network: IPv4/IPv6 UDP truncation, independent ownership, TCP half-close, wrapped frames PASS");
}
