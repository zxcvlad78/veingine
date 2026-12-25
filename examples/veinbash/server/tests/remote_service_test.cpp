#include "assets.hpp"
#include "remote_service.hpp"
#include "security_config.hpp"
#include "transport.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/actors/mobility.hpp"
#include "veingine/loop/clock.hpp"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;namespace e=veingine::ecs;namespace l=veingine::loop;namespace n=veingine::net;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Remote service: %s\n",label);exit(1);}}
uint64_t ns(){uint64_t now{};require(l::loop_monotonic_now(nullptr,&now),"monotonic clock");return now;}
uint64_t ms(){return ns()/UINT64_C(1000000);}
void sleep_ms(uint64_t delay){require(l::loop_sleep_until(nullptr,ns()+delay*UINT64_C(1000000)),"real sleep");}
void open(s::MatchSession &session,const char *assets,volatile sig_atomic_t &stop){
    s::Options o{};o.root=assets;o.catalog="session_catalog.lua";o.map="reach_of_the_fallen";
    require(s::session_open(&session,o,&stop)&&session.match->player_count==2,"authored authority");
}
struct Authority {
    v::MatchRuntime *match;s::LocalTransport *transport;
    pthread_mutex_t lock;pthread_cond_t wake;pthread_t thread;
    bool paused,waiting,stop;
    s::TransportStats stats{};
};
void *serve(void *opaque){
    auto &a=*static_cast<Authority *>(opaque);uint64_t next=ns();
    for(;;){
        pthread_mutex_lock(&a.lock);
        while(a.paused&&!a.stop){a.waiting=true;pthread_cond_broadcast(&a.wake);pthread_cond_wait(&a.wake,&a.lock);next=ns();}
        a.waiting=false;const bool done=a.stop;pthread_mutex_unlock(&a.lock);
        if(done)break;
        const auto now=ns();
        require(s::transport_tick(a.transport,now/UINT64_C(1000000)),"actual TCP authority pump");
        if(now>=next){require(v::match_tick(a.match),"actual authored fixed step");next=now+a.match->step_ns;}
        pthread_mutex_lock(&a.lock);a.stats=s::transport_stats(a.transport);pthread_mutex_unlock(&a.lock);
        sleep_ms(1);
    }
    s::transport_close(a.transport);return nullptr;
}
void pause(Authority &a){
    pthread_mutex_lock(&a.lock);a.paused=true;while(!a.waiting)pthread_cond_wait(&a.wake,&a.lock);pthread_mutex_unlock(&a.lock);
}
void resume(Authority &a){pthread_mutex_lock(&a.lock);a.paused=false;pthread_cond_signal(&a.wake);pthread_mutex_unlock(&a.lock);}
s::TransportStats stats(Authority &a){pthread_mutex_lock(&a.lock);const auto value=a.stats;pthread_mutex_unlock(&a.lock);return value;}
void stop(Authority &a){
    pthread_mutex_lock(&a.lock);a.stop=true;pthread_cond_signal(&a.wake);pthread_mutex_unlock(&a.lock);
    require(!pthread_join(a.thread,nullptr),"authority join");pthread_cond_destroy(&a.wake);pthread_mutex_destroy(&a.lock);
}
v::PortableOrderRequest choose_move(const char *assets){
    // Separate actual identical author world, only to choose a legal route.
    // The test authority itself starts from its untouched authored state.
    volatile sig_atomic_t stopping{};s::MatchSession probe{};open(probe,assets,stopping);
    auto &m=*probe.match;const auto owner=m.players[0].entity;v::PortableOrderRequest order{};
    strcpy(order.key,v::order_key(v::ORDER_MOVE));
    bool chosen=false;
    for(uint32_t i=0;i<m.initial_count&&!chosen;++i){
        const auto actor=m.initial_entities[i];if(v::world_owner(m.world,actor)!=owner)continue;
        const auto *pose=static_cast<const veingine::scene::Transform *>(e::ecs_get_const(m.world.ecs,actor,m.world.scene.local));
        if(!pose||!v::world_motion(m.world,actor))continue;
        order.actor=v::world_identity(m.world,actor);
        for(int z=-3;z<=3&&!chosen;++z)for(int x=-3;x<=3&&!chosen;++x){
            if(!x&&!z)continue;
            order.x=pose->translation.x+x;order.z=pose->translation.z+z;
            const auto tried=v::match_issue_portable(&m,owner,order);chosen=tried.status==v::PORTABLE_SUBMITTED&&tried.order.accepted==1;
        }
    }
    require(chosen&&order.actor,"real legal fixture move");s::session_close(&probe);return order;
}
void ready(s::RemoteService *service,const char *seat){
    const auto deadline=ms()+5000;
    while(ms()<deadline){require(s::remote_service_begin_frame(service),"network service frame");
        if(s::remote_projection(service)){require(!strcmp(s::remote_player(service),seat),"actual seat ownership");return;}sleep_ms(1);}
    require(false,"service ready deadline");
}
uint64_t hash_bytes(uint64_t value,const void *data,size_t bytes){
    const auto *p=static_cast<const uint8_t *>(data);
    for(size_t i=0;i<bytes;++i){value^=p[i];value*=UINT64_C(1099511628211);}
    return value;
}
uint64_t frame_hash(const s::Projection &p){
    // Test only: raw memory equality of one pinned read lease (not a wire
    // format or persisted state, and never compares different native layouts).
    uint64_t hash=UINT64_C(14695981039346656037);
    hash=hash_bytes(hash,p.current,size_t(p.count)*sizeof(*p.current));
    hash=hash_bytes(hash,p.deposits,size_t(p.deposit_count)*sizeof(*p.deposits));
    hash=hash_bytes(hash,p.equipment.rows,size_t(p.equipment.count)*sizeof(*p.equipment.rows));
    hash=hash_bytes(hash,p.fog_wire,p.fog.bytes);
    hash=hash_bytes(hash,&p.environment,sizeof(p.environment));
    hash=hash_bytes(hash,&p.tick,sizeof(p.tick));
    return hash_bytes(hash,&p.processed_order,sizeof(p.processed_order));
}
double distance(const veingine::scene::Vec3 &a,const veingine::scene::Vec3 &b){return hypot(double(a.x)-b.x,double(a.z)-b.z);}
void service(const char *assets,n::NetTlsContext *listener,n::NetTlsContext *trust){
    const auto move=choose_move(assets);
    volatile sig_atomic_t stopping{};s::MatchSession session{};open(session,assets,stopping);
    auto &m=*session.match;const char *seats[]{m.players[0].id,m.players[1].id};
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m.world.ecs,m.players[1].entity,m.world.player));
    require(player&&player->headquarters.generation,"actual owned stock");
    const auto home=v::world_identity(m.world,player->headquarters);
    const auto *resource=m.world.content->resources[0]->id;uint64_t quantity{};
    require(v::inventory_quantity(v::logistics_inventory(m.logistics),player->headquarters,0,&quantity),"actual initial home stock");
    const n::NetSecurity sec_server{listener?n::NetSecurityMode::tls:n::NetSecurityMode::plaintext,listener};
    const n::NetSecurity sec_client{trust?n::NetSecurityMode::tls:n::NetSecurityMode::plaintext,trust};
    uint16_t port{};s::LocalTransportConfig cfg{0,seats,2,session.authority_fingerprint,sec_server};
    Authority authority{};authority.match=&m;authority.transport=s::transport_open(&m,cfg,&port);
    require(authority.transport&&port&&!pthread_mutex_init(&authority.lock,nullptr)&&!pthread_cond_init(&authority.wake,nullptr)&&
        !pthread_create(&authority.thread,nullptr,serve,&authority),"actual independent authority thread");
    // Long snapshot interval makes the following intentionally paused authority
    // fixture issue command/stock rather than an already outstanding idle pull.
    const s::RemoteConfig policy{session.authority_fingerprint,1000,100,4,sec_client};
    auto *a=s::remote_service_open(port,policy,5);require(a,"first client service");
    ready(a,seats[0]);
    auto *b=s::remote_service_open(port,policy,5);require(b,"second client service");
    ready(b,seats[1]);
    pause(authority);
    const auto *origin=s::projection_find(*s::remote_projection(a),move.actor);
    require(origin&&origin->owned&&!s::projection_find(*s::remote_projection(a),home),"initial own/foreign visibility gate");
    const auto actor=v::world_resolve_identity(m.world,move.actor);
    require(actor.generation&&isfinite(origin->effective_speed)&&origin->effective_speed>0&&
        origin->effective_speed==v::world_effective_speed(m.world,actor),"pinned wire speed equals authority");
    const auto before=origin->transform.translation;const float speed=origin->effective_speed;
    uint64_t sequence{};
    require(!s::remote_stock_request(a,home,resource)&&s::remote_order(a,move,&sequence)&&
        s::remote_stock_request(b,home,resource),"bounded existing mutation and own stock queue");
    const auto sent_deadline=ms()+600;
    while(ms()<sent_deadline){
        require(s::remote_service_begin_frame(a)&&s::remote_service_begin_frame(b),"capture queued service state");
        if(s::remote_order_result(a,sequence).state==s::RemoteOrderState::sent&&s::remote_stock_result(b).state==s::RemoteStockState::sent)break;
        sleep_ms(1);
    }
    require(s::remote_order_result(a,sequence).state==s::RemoteOrderState::sent&&
        s::remote_stock_result(b).state==s::RemoteStockState::sent,"real calls in flight before UI pause, no fake time");
    veingine::scene::Transform preview{},later{};uint64_t predicted{};
    const auto sample=ms();
    require(s::remote_preview(a,move.actor,sample+1000,&preview,&predicted)&&predicted==sequence&&
        distance(before,preview.translation)>0&&distance(before,preview.translation)<=double(speed)*policy.prediction_limit_ms/1000+1e-4&&
        s::remote_preview(a,move.actor,sample+5000,&later,&predicted)&&predicted==sequence&&distance(preview.translation,later.translation)==0,
        "worker immutable frame uses bounded authoritative speed");
    const auto *pinned_a=s::remote_projection(a),*pinned_b=s::remote_projection(b);
    require(pinned_a&&pinned_b&&!pinned_a->catalog&&!pinned_a->draft&&!pinned_a->candidate&&!pinned_b->equipment_candidate.rows,
        "read lease has no decoder or candidate");
    const auto hash_a=frame_hash(*pinned_a),hash_b=frame_hash(*pinned_b),ordinal=pinned_a->ordinal;
    const auto work_before=s::remote_service_stats(a);
    resume(authority);
    const auto begin=ms();sleep_ms(s::call_timeout_ms+1000);const auto elapsed=ms()-begin;
    // Neither client frame was pumped/acquired by the UI during this pause.
    const auto work_after=s::remote_service_stats(a);
    require(elapsed>s::call_timeout_ms&&work_after.polls>work_before.polls&&s::remote_projection(a)==pinned_a&&
        s::remote_projection(b)==pinned_b&&pinned_a->ordinal==ordinal&&frame_hash(*pinned_a)==hash_a&&frame_hash(*pinned_b)==hash_b,
        "pinned frames unchanged while service independently handles TCP");
    const auto finish=ms()+2000;
    bool done=false;
    while(ms()<finish){
        require(s::remote_service_begin_frame(a)&&s::remote_service_begin_frame(b),"resume read without RPC timeout");
        const auto *p=s::remote_projection(a);const auto *row=p?s::projection_find(*p,move.actor):nullptr;
        const auto stock=s::remote_stock_result(b);
        if(row&&p->ordinal>ordinal&&s::remote_order_result(a,sequence).state==s::RemoteOrderState::reconciled&&
           distance(before,row->transform.translation)>.1&&stock.state==s::RemoteStockState::ready&&stock.tick&&
           stock.building==home&&stock.quantity==quantity&&!strcmp(stock.resource,resource)){done=true;break;}
        sleep_ms(1);
    }
    require(done&&stats(authority).accepted==1&&stats(authority).connected==2,"real exact one Move, stock and authority reconciliation after pause");
    const auto measured=s::remote_service_stats(a);
    printf("REMOTE_SERVICE mode=%s ui_pause_ms=%llu polls=%llu frames=%llu copied_bytes=%llu reserved_bytes=%zu max_poll_gap_ms=%llu exact_one=1 pinned=1 PASS\n",
        trust?"tls":"plain",(unsigned long long)elapsed,(unsigned long long)(work_after.polls-work_before.polls),
        (unsigned long long)measured.frames,(unsigned long long)measured.copied_bytes,measured.reserved_bytes,(unsigned long long)measured.max_poll_gap_ms);
    // Pause authority, not the client. A real missing response must still
    // expire on its original 3000ms deadline; no replay/retry on connection.
    pause(authority);
    auto halt=move;strcpy(halt.key,v::order_key(v::ORDER_STOP));halt.x=halt.z=0;
    uint64_t halt_id{};require(s::remote_order(a,halt,&halt_id),"queue after prior reconciliation");
    const auto fault_deadline=ms()+s::call_timeout_ms+1500;
    while(ms()<fault_deadline&&s::remote_service_begin_frame(a))sleep_ms(2);
    require(s::remote_state(a)==s::RemoteState::fault&&!s::remote_projection(a)&&s::remote_failure(a)==s::RemoteFailure::transport&&
        s::remote_fault_detail(a).stage==s::RemoteFaultStage::deadline&&s::remote_fault_detail(a).call_age_ms>=s::call_timeout_ms&&
        s::remote_order_result(a,halt_id).state==s::RemoteOrderState::abandoned&&stats(authority).accepted==1,
        "genuine missing RPC still expires and local pending intent abandoned");
    printf("REMOTE_SERVICE_TIMEOUT mode=%s age_ms=%llu poll_gap_ms=%llu replay=0 PASS\n",trust?"tls":"plain",
        (unsigned long long)s::remote_fault_detail(a).call_age_ms,(unsigned long long)s::remote_fault_detail(a).poll_gap_ms);
    s::remote_service_close(a);s::remote_service_close(b);stop(authority);s::session_close(&session);
}
}
int main(int argc,char **argv){
    require(argc==2||argc==8,"assets [TLS fixture paths]");
    n::NetTlsContext *listener{},*trust{};
    if(argc==8){listener=s::local_tls_server_context(argv[4],argv[5]);trust=s::local_tls_client_context(argv[2],"localhost");require(listener&&trust,"verified TLS fixture");}
    service(argv[1],listener,trust);
    n::net_tls_context_release(listener);n::net_tls_context_release(trust);
}
