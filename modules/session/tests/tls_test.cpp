#include "veingine/session/server.hpp"
#include "veingine/session/client.hpp"
#include "veingine/threading/thread.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
namespace n=veingine::net;
namespace s=veingine::session;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"TLS session: %s\n",label);abort();}}
// Two live owners may retain and release their own references in parallel.
// Neither thread may touch the context after dropping its final reference.
void *context_owner(void *opaque){
    auto *context=static_cast<n::NetTlsContext *>(opaque);
    for(uint32_t i=0;i<50000;++i){
        require(n::net_tls_context_retain(context),"concurrent live context retain");
        n::net_tls_context_release(context);
    }
    n::net_tls_context_release(context);
    return nullptr;
}
void context_lifetime(n::NetTlsContext *context){
    namespace t=veingine::threading;
    require(context&&n::net_tls_context_retain(context),"independent worker reference");
    t::Thread worker{};
    require(!t::thread_start(&worker,context_owner,context),"context owner thread");
    context_owner(context); // consume the caller's own reference
    require(!t::thread_join(&worker),"context owner joined");
}
uint64_t now(){timespec t{};require(clock_gettime(CLOCK_MONOTONIC,&t)==0,"clock");return uint64_t(t.tv_sec)*1000+t.tv_nsec/1000000;}
constexpr size_t payload_limit=32768,ring_capacity=2*(payload_limit+n::net_frame_header_size)+15;
s::NetSessionConfig config(n::NetTlsContext *c){return {{payload_limit,ring_capacity},1,3000,3000,50,
    {c?n::NetSecurityMode::tls:n::NetSecurityMode::plaintext,c}};}
struct Pair{s::NetServer server{};s::NetClient client{};s::NetPeerId peer{};};
void open(Pair &p,n::NetTlsContext *server,n::NetTlsContext *client){
    n::NetAddress addr{};require(n::net_address(&addr,"127.0.0.1",0).status==n::net_ok,"explicit loopback");
    require(s::net_server_open(&p.server,&addr,2,1,config(server)).status==n::net_ok&&
        n::net_local_address(p.server.listener,&addr).status==n::net_ok,"listener");
    require(s::net_client_open(&p.client,&addr,config(client),now()).status==n::net_ok,"connect");
    // Open endpoints/peers retain the provider contexts, even before accept.
    n::net_tls_context_release(server);n::net_tls_context_release(client);
}
void close(Pair &p){s::net_client_close(&p.client);s::net_server_close(&p.server);}
void poll(Pair &p,s::NetSessionEvent &a,s::NetSessionEvent &b){
    const auto t=now();
    require(s::net_server_poll(&p.server,t,&a).status==n::net_ok&&s::net_client_poll(&p.client,t,&b).status==n::net_ok,"nonblocking poll");
}
void connected(Pair &p){
    bool a=false,b=false;const auto deadline=now()+4000;
    while(now()<deadline&&(!a||!b)){
        s::NetSessionEvent se{},ce{};poll(p,se,ce);
        if(se.kind==s::net_session_connected){require(!a&&se.peer.generation,"one server connected");a=true;p.peer=se.peer;}
        else require(se.kind==s::net_session_none,"server handshake result");
        if(ce.kind==s::net_session_connected){require(!b&&ce.peer.generation,"one client connected");b=true;}
        else require(ce.kind==s::net_session_none,"client handshake result");
        usleep(1000);
    }
    require(a&&b&&p.peer.generation&&p.client.config.security.mode==n::NetSecurityMode::tls&&
        p.client.config.security.context&&p.server.config.security.context,"TLS handshake then existing version handshake");
}
size_t payload_size(uint32_t index){constexpr size_t sizes[]{payload_limit,17777,25001};return sizes[index%3];}
void fill(uint8_t *bytes,size_t size,uint32_t index,uint32_t direction){
    for(size_t i=0;i<size;++i)bytes[i]=uint8_t(i*17u+index*29u+direction*103u);
}
void verify(const n::NetMessage &m,uint32_t index,uint32_t direction){
    require(m.channel==1&&m.type==index+1&&m.size==payload_size(index),"ordered exact frame header");
    for(size_t i=0;i<m.size;++i)require(m.data[i]==uint8_t(i*17u+index*29u+direction*103u),"ordered exact frame bytes");
}
void duplex(Pair &p){
    auto &server=p.server.slots[p.peer.slot].peer;auto &client=p.client.session.peer;
    // Test socket buffers only. No global process signals, limits or real network.
    int small=8192;
    const int fds[]{server.socket.fd,client.socket.fd};
    for(auto fd:fds){
        require(setsockopt(fd,SOL_SOCKET,SO_SNDBUF,&small,sizeof(small))==0&&
            setsockopt(fd,SOL_SOCKET,SO_RCVBUF,&small,sizeof(small))==0,"small test socket buffers");
    }
    constexpr uint32_t count=18;
    uint8_t bytes[payload_limit]{};uint32_t sent[2]{},received[2]{};bool ring_pressure[2]{},wrapped[2]{},wire_pressure[2]{};
    auto enqueue=[&](uint32_t side){
        auto &peer=side?client:server;
        while(sent[side]<count){
            const auto idx=sent[side];const auto size=payload_size(idx);fill(bytes,size,idx,side);
            const auto tail=(peer.tx_head+peer.tx_count)%peer.tx_capacity;
            const auto r=side?s::net_client_send(&p.client,1,uint16_t(idx+1),bytes,size):
                s::net_server_send(&p.server,p.peer,1,uint16_t(idx+1),bytes,size);
            if(r.status==n::net_backpressure){ring_pressure[side]=true;break;}
            require(r.status==n::net_ok,"queue bounded TLS framed data");
            if(tail+size+n::net_frame_header_size>peer.tx_capacity)wrapped[side]=true;
            ++sent[side];
        }
    };
    // First fill both application rings and ciphertext/socket buffers without
    // parsing either direction. SSL's strict write retry must not deadlock
    // when the peers subsequently start reading and writing together.
    for(unsigned i=0;i<32;++i){
        enqueue(0);enqueue(1);const auto a=n::net_peer_flush(&server),b=n::net_peer_flush(&client);
        require((a.status==n::net_ok||a.status==n::net_would_block)&&(b.status==n::net_ok||b.status==n::net_would_block),"TLS pressure flush");
        wire_pressure[0]=wire_pressure[0]||a.status==n::net_would_block;
        wire_pressure[1]=wire_pressure[1]||b.status==n::net_would_block;
        if(wire_pressure[0]&&wire_pressure[1]&&ring_pressure[0]&&ring_pressure[1])break;
    }
    require(wire_pressure[0]&&wire_pressure[1]&&ring_pressure[0]&&ring_pressure[1],"actual simultaneous wire/ring backpressure");
    const auto deadline=now()+15000;
    while(now()<deadline&&(received[0]<count||received[1]<count)){
        enqueue(0);enqueue(1);s::NetSessionEvent a{},b{};poll(p,a,b);
        if(a.kind==s::net_session_message){require(received[1]<count,"no duplicate server receive");verify(a.message,received[1]++,1);}
        else require(a.kind==s::net_session_none,"server remains active under duplex pressure");
        if(b.kind==s::net_session_message){require(received[0]<count,"no duplicate client receive");verify(b.message,received[0]++,0);}
        else require(b.kind==s::net_session_none,"client remains active under duplex pressure");
        usleep(1000);
    }
    require(sent[0]==count&&sent[1]==count&&received[0]==count&&received[1]==count&&wrapped[0]&&wrapped[1],"both directions complete exact large and wrapped frames");
    printf("TLS duplex: %u frames each direction, actual ring/wire backpressure and wrap PASS\n",count);
}
void graceful(Pair &p){
    // Fill each ring so the eight-byte existing disconnect frame cannot fit;
    // close must advance both TLS writes and reads until its alert is sent.
    uint8_t bytes[payload_limit]{};
    for(uint32_t i=0;i<2;++i){
        require(s::net_server_send(&p.server,p.peer,1,1,bytes,sizeof(bytes)).status==n::net_ok&&
            s::net_client_send(&p.client,1,1,bytes,sizeof(bytes)).status==n::net_ok,"queued close pressure");
    }
    require(s::net_server_send(&p.server,p.peer,1,1,nullptr,0).status==n::net_ok&&
        s::net_client_send(&p.client,1,1,nullptr,0).status==n::net_ok,"close ring exactly full");
    require(s::net_server_disconnect(&p.server,p.peer,now()).status==n::net_ok&&
        s::net_client_disconnect(&p.client,now()).status==n::net_ok,"simultaneous graceful close");
    require(p.server.slots[p.peer.slot].disconnect_pending&&p.client.session.disconnect_pending,"both disconnect controls actually deferred");
    bool a=false,b=false;const auto deadline=now()+4000;
    while(now()<deadline&&(!a||!b)){
        s::NetSessionEvent se{},ce{};poll(p,se,ce);
        if(se.kind==s::net_session_disconnected){require(!a&&!se.result.error,"server authenticated close");a=true;}
        else require(se.kind==s::net_session_none,"no server close timeout/fault");
        if(ce.kind==s::net_session_disconnected){require(!b&&!ce.result.error,"client authenticated close");b=true;}
        else require(ce.kind==s::net_session_none,"no client close timeout/fault");
        usleep(1000);
    }
    require(a&&b&&!s::net_server_peer_count(&p.server)&&!p.client.config.security.context,"both close_notify completed and client context released");close(p);
}
void one_way_close(Pair &p){
    uint8_t bytes[payload_limit]{};
    for(uint32_t i=0;i<2;++i){
        const auto size=payload_size(i);fill(bytes,size,i,0);
        require(s::net_server_send(&p.server,p.peer,1,uint16_t(i+1),bytes,size).status==n::net_ok,"queued server data before close");
    }
    require(s::net_server_disconnect(&p.server,p.peer,now()).status==n::net_ok,"one-way graceful disconnect");
    uint32_t delivered{};bool a=false,b=false;const auto deadline=now()+4000;
    while(now()<deadline&&(!a||!b)){
        s::NetSessionEvent se{},ce{};poll(p,se,ce);
        if(se.kind==s::net_session_disconnected){require(!a&&!se.result.error,"server sent notify");a=true;}
        else require(se.kind==s::net_session_none,"server close remains healthy");
        if(ce.kind==s::net_session_message){require(delivered<2,"no duplicate prior data");verify(ce.message,delivered++,0);}
        else if(ce.kind==s::net_session_disconnected){require(!b&&!ce.result.error&&delivered==2,"client receives preceding data before authenticated EOF");b=true;}
        else require(ce.kind==s::net_session_none,"client close remains healthy");
        usleep(1000);
    }
    require(a&&b&&delivered==2,"both close_notify and all preceding data delivered");close(p);
}
void rejected(n::NetTlsContext *server,n::NetTlsContext *client,bool verification){
    require((server||client)&&(!verification||(server&&client)),"test contexts");
    Pair p{};open(p,server,client);bool client_rejected=false,server_rejected=false;const auto deadline=now()+4000;
    while(now()<deadline&&(!client_rejected||!server_rejected)){
        s::NetSessionEvent a{},b{};poll(p,a,b);
        require(a.kind!=s::net_session_connected&&b.kind!=s::net_session_connected,"no session published on failure");
        if(a.kind==s::net_session_fault||a.kind==s::net_session_disconnected)server_rejected=true;
        if(b.kind==s::net_session_fault||b.kind==s::net_session_disconnected){
            if(verification)require(b.kind==s::net_session_fault&&b.result.status==n::net_tls_verify_failed,"provider certificate verification failure");
            client_rejected=true;
        }
        usleep(1000);
    }
    require(client_rejected&&server_rejected,"both reject failed secure handshake");close(p);
}
void incomplete(n::NetTlsContext *context){
    s::NetServer server{};n::NetAddress addr{};auto cfg=config(context);cfg.handshake_timeout_ms=25;
    require(n::net_address(&addr,"127.0.0.1",0).status==n::net_ok&&s::net_server_open(&server,&addr,1,1,cfg).status==n::net_ok&&
        n::net_local_address(server.listener,&addr).status==n::net_ok,"timeout listener");
    n::net_tls_context_release(context);
    n::NetSocket silent{};const auto r=n::net_tcp_connect(&silent,&addr);require(r.status==n::net_ok||r.status==n::net_would_block,"silent raw peer");
    s::NetSessionEvent e{};const auto deadline=now()+2000;
    while(!s::net_server_peer_count(&server)&&now()<deadline){require(s::net_server_poll(&server,10,&e).status==n::net_ok&&e.kind==s::net_session_none,"no pre-TLS session");usleep(1000);}
    require(s::net_server_peer_count(&server)==1,"actual pending TLS handshake");
    require(s::net_server_poll(&server,34,&e).status==n::net_ok&&e.kind==s::net_session_none,"before deadline");
    require(s::net_server_poll(&server,35,&e).status==n::net_ok&&e.kind==s::net_session_timeout&&e.peer.generation&&!s::net_server_peer_count(&server),"exact handshake deadline");
    n::net_close(&silent);s::net_server_close(&server);
}
void pending_reservations(n::NetTlsContext *server_ctx,n::NetTlsContext *client_ctx){
    Pair p{};n::NetAddress addr{};auto server_cfg=config(server_ctx);server_cfg.pending_admission_limit=1;
    require(n::net_address(&addr,"127.0.0.1",0).status==n::net_ok&&
        s::net_server_open(&p.server,&addr,2,2,server_cfg).status==n::net_ok&&
        n::net_local_address(p.server.listener,&addr).status==n::net_ok,"independent pending TLS socket pool");
    n::net_tls_context_release(server_ctx);
    n::NetSocket silent{};const auto connection=n::net_tcp_connect(&silent,&addr);
    require(connection.status==n::net_ok||connection.status==n::net_would_block,"silent raw TLS reservation");
    const auto start=now();s::NetSessionEvent event{};while(!p.server.pending_admissions&&now()<start+1000){
        require(s::net_server_poll(&p.server,now(),&event).status==n::net_ok&&event.kind==s::net_session_none,"accept raw before TLS");usleep(1000);
    }
    require(p.server.pending_admissions==1&&s::net_server_peer_count(&p.server)==1,"incomplete TLS counted before version");
    s::NetPeerId stale{};for(uint32_t i=0;i<p.server.capacity;++i)if(p.server.slots[i].state!=s::net_session_empty)stale={i,p.server.slots[i].generation};
    require(stale.generation&&s::net_server_admit(&p.server,stale).status==n::net_invalid,"incomplete TLS cannot be admitted");
    require(s::net_client_open(&p.client,&addr,config(client_ctx),now()).status==n::net_ok,"waiting legitimate TLS client");
    n::net_tls_context_release(client_ctx);
    const auto wait=now()+80;while(now()<wait){
        s::NetSessionEvent a{},b{};poll(p,a,b);
        require(a.kind==s::net_session_none&&b.kind==s::net_session_none&&s::net_server_peer_count(&p.server)==1,
                "pending handshake pool bounded independently of physical capacity");usleep(1000);
    }
    n::net_close(&silent);
    bool aborted=false,client_ready=false;const auto deadline=now()+3000;
    while(now()<deadline&&(!p.peer.generation||!client_ready)){
        s::NetSessionEvent a{},b{};poll(p,a,b);
        if(a.kind==s::net_session_fault){require(!aborted&&a.peer.generation==stale.generation,"old raw TLS failed");aborted=true;}
        else if(a.kind==s::net_session_connected)p.peer=a.peer;
        else require(a.kind==s::net_session_none,"server pending release");
        if(b.kind==s::net_session_connected)client_ready=true;
        else require(b.kind==s::net_session_none,"client after pending release");
        usleep(1000);
    }
    require(aborted&&client_ready&&p.peer.generation&&p.peer.generation!=stale.generation&&p.server.pending_admissions==1,
            "actual new version generation still reserved until higher admission");
    require(s::net_server_admit(&p.server,stale).status==n::net_invalid&&
        s::net_server_admit(&p.server,p.peer).status==n::net_ok&&
        s::net_server_admit(&p.server,p.peer).status==n::net_invalid&&!p.server.pending_admissions,
        "stale/duplicate reservation release denied");
    n::NetSocket next{};const auto again=n::net_tcp_connect(&next,&addr);
    require(again.status==n::net_ok||again.status==n::net_would_block,"new pending peer");
    const auto wait2=now()+1000;
    while(!p.server.pending_admissions&&now()<wait2){s::NetSessionEvent a{},b{};poll(p,a,b);require(a.kind==s::net_session_none&&b.kind==s::net_session_none,"admitted peer stays alive");usleep(1000);}
    require(p.server.pending_admissions==1&&s::net_server_peer_count(&p.server)==2,"admitted peer plus independent pending slot");
    n::net_close(&next);close(p);
    puts("TLS pending handshake capacity and exact generation admission release PASS");
}
void abort_without_notify(Pair &p){
    s::net_client_close(&p.client); // deliberately no close_notify
    const auto deadline=now()+2000;s::NetSessionEvent e{};
    while(now()<deadline){
        require(s::net_server_poll(&p.server,now(),&e).status==n::net_ok,"unexpected EOF poll");
        if(e.kind!=s::net_session_none)break;
        usleep(1000);
    }
    require(e.kind==s::net_session_fault&&(e.result.status==n::net_tls_error||e.result.status==n::net_system_error),"raw EOF is not graceful TLS disconnect");
    close(p);
}
}
int main(int argc,char **argv){
    require(argc==7&&n::net_tls_available(),"ephemeral TLS fixture");
    auto server=[&](){auto *c=n::net_tls_server_context(argv[3],argv[4]);require(c,"test server certificate/private key");return c;};
    auto client=[&](const char *trust,const char *name){auto *c=n::net_tls_client_context(trust,name);require(c,"test client trust");return c;};
    require(!n::net_tls_server_context(argv[3],argv[6])&&!n::net_tls_client_context(nullptr,"localhost")&&
        !n::net_tls_client_context(argv[1],"*.invalid"),"invalid contexts fail closed");
    context_lifetime(server());context_lifetime(client(argv[1],"localhost"));
    puts("TLS context: 200000 concurrent retain/release pairs and independent final owners PASS");
    Pair good{};open(good,server(),client(argv[1],"localhost"));connected(good);duplex(good);graceful(good);
    Pair numeric{};open(numeric,server(),client(argv[1],"127.0.0.1"));connected(numeric);one_way_close(numeric);
    Pair abrupt{};open(abrupt,server(),client(argv[1],"localhost"));connected(abrupt);abort_without_notify(abrupt);
    rejected(server(),client(argv[2],"localhost"),true);
    rejected(server(),client(argv[1],"wrong.invalid"),true); // CN matches, SAN does not
    rejected(server(),client(argv[1],"127.0.0.2"),true);
    auto *cn=n::net_tls_server_context(argv[5],argv[6]);require(cn,"CN-only fixture");
    rejected(cn,client(argv[1],"localhost"),true); // no legacy CN fallback
    rejected(server(),nullptr,false); // plaintext must not be interpreted by TLS listener
    rejected(nullptr,client(argv[1],"localhost"),false); // required TLS never falls back to plaintext
    // A caller cannot accidentally bind the wrong TLS role or set a context
    // with plaintext mode. Failed opens own no descriptor.
    s::NetServer wrong_server{};s::NetClient wrong_client{};n::NetAddress loop{};
    require(n::net_address(&loop,"127.0.0.1",0).status==n::net_ok,"role fixture");
    auto *client_ctx=client(argv[1],"localhost");auto *server_ctx=server();
    require(s::net_server_open(&wrong_server,&loop,1,1,config(client_ctx)).status==n::net_invalid&&
        wrong_server.listener.fd<0&&!wrong_server.slots&&
        s::net_client_open(&wrong_client,&loop,config(server_ctx),0).status==n::net_invalid&&
        wrong_client.session.peer.socket.fd<0,"role mismatch fails without opening sockets");
    auto bad=config(server_ctx);bad.security.mode=n::NetSecurityMode::plaintext;
    require(s::net_server_open(&wrong_server,&loop,1,1,bad).status==n::net_invalid,"plaintext with TLS context rejected");
    n::net_tls_context_release(client_ctx);n::net_tls_context_release(server_ctx);
    incomplete(server());
    pending_reservations(server(),client(argv[1],"localhost"));
    puts("TLS verified DNS/IP SAN, wrong trust/host/IP/CN, no downgrade, handshake timeout, close_notify and unexpected EOF PASS");
}
