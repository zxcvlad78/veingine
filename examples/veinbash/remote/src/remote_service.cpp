#include "remote_service.hpp"
#include "remote_frame.hpp"
#include "veingine/loop/clock.hpp"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <assert.h>
namespace veingine::examples::veinbash::server {
namespace {
constexpr uint32_t no_frame=UINT32_MAX,frame_count=3;
}
struct RemoteService {
    RemoteClient *client;
    pthread_mutex_t lock;pthread_cond_t wake;pthread_t worker;
    bool stop,want,terminal;
    uint32_t pinned,latest,poll_ms;
    uint64_t revision,min_revision,interpolation;
    // Worker publishes a frame only on demand (or on a terminal state).
    // Mutable array ownership: pinned=UI only, latest=queued read only,
    // free third slot=worker copy only. Indices exchange under lock.
    detail::RemoteFrame frames[frame_count];
    RemoteReadStatus read_status;RemoteReplay read_replay;
    RemoteServiceStats stats;
};
bool remote_service_clock(uint64_t *ms){
    uint64_t ns{};if(!ms||!loop::loop_monotonic_now(nullptr,&ns))return false;
    *ms=ns/UINT64_C(1000000);return true;
}
namespace {
void add_sat(uint64_t &value,uint64_t add){value=add>UINT64_MAX-value?UINT64_MAX:value+add;}
void terminal_status(RemoteReadStatus &status,RemoteFaultStage stage){
    status.state=RemoteState::fault;status.failure=RemoteFailure::transport;status.detail.stage=stage;
    status.player[0]=0;status.stock={};status.stock.state=RemoteStockState::abandoned;
    for(uint32_t i=0;i<status.count;++i){
        auto &r=status.orders[i];
        if(r.state==RemoteOrderState::queued||r.state==RemoteOrderState::sent||r.state==RemoteOrderState::accepted)
            r.state=RemoteOrderState::abandoned;
    }
}
void *run(void *opaque){
    auto &s=*static_cast<RemoteService *>(opaque);
    RemoteFaultStage local_failure=RemoteFaultStage::clock;
    pthread_mutex_lock(&s.lock);
    while(!s.stop){
        bool publish=s.want;
        uint64_t now{};
        if(!s.terminal){
            if(!remote_service_clock(&now)){
                s.terminal=true;publish=true;
            }else{
                const bool live=remote_tick(s.client,now);
                add_sat(s.stats.polls,1);
                const auto gap=remote_fault_detail(s.client).poll_gap_ms;
                if(gap>s.stats.max_poll_gap_ms)s.stats.max_poll_gap_ms=gap;
                if(!live){s.terminal=true;publish=true;}
            }
            if(s.revision==UINT64_MAX){s.terminal=true;publish=true;local_failure=RemoteFaultStage::presentation;}
            else ++s.revision;
        }
        if(publish){
            uint32_t slot=0;
            while(slot==s.pinned||slot==s.latest)++slot;
            // Exactly two distinct unavailable slots at most.
            assert(slot<frame_count);
            auto &frame=s.frames[slot];
            remote_read_status(s.client,&frame.status);
            const auto *source=s.terminal?nullptr:remote_projection(s.client);
            if(!source)frame.replay={};
            else if(!remote_replay_capture(s.client,&frame.replay)){s.terminal=true;source=nullptr;terminal_status(frame.status,RemoteFaultStage::presentation);}
            if(s.terminal&&frame.status.state!=RemoteState::fault&&frame.status.state!=RemoteState::closed)
                terminal_status(frame.status,local_failure);
            frame.revision=s.revision;s.want=false;
            // Only the worker changes the decoder/projection. UI enqueue
            // holds this mutex but cannot alter source arrays; long copies
            // never hold the command/exchange lock.
            pthread_mutex_unlock(&s.lock);
            size_t copied{};
            const bool ok=detail::frame_copy_projection(frame,source,&copied);
            pthread_mutex_lock(&s.lock);
            if(!ok){
                s.terminal=true;terminal_status(frame.status,RemoteFaultStage::presentation);frame.replay={};
                detail::frame_copy_projection(frame,nullptr,&copied);
            }
            s.latest=slot;
            add_sat(s.stats.frames,1);add_sat(s.stats.copied_bytes,copied);
            s.stats.reserved_bytes=0;
            for(const auto &f:s.frames){const auto bytes=detail::frame_reserved(f);
                s.stats.reserved_bytes=bytes>SIZE_MAX-s.stats.reserved_bytes?SIZE_MAX:s.stats.reserved_bytes+bytes;
            }
            if(s.terminal){remote_close(s.client);s.client=nullptr;}
        }
        if(s.stop)break;
        if(s.terminal){while(!s.stop&&!pthread_cond_wait(&s.wake,&s.lock)){}break;}
        // Wake promptly for input/publication; otherwise a real monotonic
        // bounded network service cadence, not a spin on the GPU thread.
        uint64_t ns{};const uint64_t interval=uint64_t(s.poll_ms)*UINT64_C(1000000);
        if(!loop::loop_monotonic_now(nullptr,&ns)||ns>UINT64_MAX-interval){s.terminal=true;s.want=true;continue;}
        ns+=interval;const uint64_t seconds=ns/UINT64_C(1000000000);
        const time_t sec=time_t(seconds);
        if(sec<0||uint64_t(sec)!=seconds){s.terminal=true;s.want=true;continue;}
        const timespec until{sec,long(ns%UINT64_C(1000000000))};
        if(!s.want){
            const int error=pthread_cond_timedwait(&s.wake,&s.lock,&until);
            if(error&&error!=ETIMEDOUT){s.terminal=true;s.want=true;local_failure=RemoteFaultStage::presentation;}
        }
    }
    remote_close(s.client);s.client=nullptr;
    pthread_mutex_unlock(&s.lock);return nullptr;
}
void refresh_after_enqueue(RemoteService &s){
    ++s.revision;s.min_revision=s.revision;s.want=true;
    const auto *live=remote_projection(s.client);
    if(s.pinned!=no_frame&&live&&live->ordinal==s.frames[s.pinned].view.ordinal){
        remote_read_status(s.client,&s.read_status);
        remote_replay_capture(s.client,&s.read_replay);
    }
    pthread_cond_signal(&s.wake);
}
template<class Submit>bool enqueue(RemoteService *s,Submit submit){
    if(!s)return false;
    pthread_mutex_lock(&s->lock);
    const bool ok=!s->terminal&&s->client&&s->revision!=UINT64_MAX&&submit(*s->client);
    if(ok)refresh_after_enqueue(*s);
    pthread_mutex_unlock(&s->lock);return ok;
}
}
RemoteService *remote_service_open(uint16_t port,RemoteConfig cfg,uint32_t poll){
    if(!poll||poll>cfg.snapshot_interval_ms||poll>=call_timeout_ms)return nullptr;
    uint64_t now{};if(!remote_service_clock(&now))return nullptr;
    auto *s=static_cast<RemoteService *>(calloc(1,sizeof(RemoteService)));if(!s)return nullptr;
    s->pinned=s->latest=no_frame;s->poll_ms=poll;s->interpolation=cfg.snapshot_interval_ms;s->want=true;s->read_status={};
    if(pthread_mutex_init(&s->lock,nullptr)){free(s);return nullptr;}
    pthread_condattr_t attr{};
    if(pthread_condattr_init(&attr)){pthread_mutex_destroy(&s->lock);free(s);return nullptr;}
    const bool cond_ok=!pthread_condattr_setclock(&attr,CLOCK_MONOTONIC)&&!pthread_cond_init(&s->wake,&attr);
    pthread_condattr_destroy(&attr);
    if(!cond_ok){pthread_mutex_destroy(&s->lock);free(s);return nullptr;}
    s->client=remote_open(port,cfg,now);
    if(!s->client||pthread_create(&s->worker,nullptr,run,s)){
        remote_close(s->client);pthread_cond_destroy(&s->wake);pthread_mutex_destroy(&s->lock);free(s);return nullptr;
    }
    return s;
}
void remote_service_close(RemoteService *s){
    if(!s)return;
    pthread_mutex_lock(&s->lock);s->stop=true;pthread_cond_signal(&s->wake);pthread_mutex_unlock(&s->lock);
    pthread_join(s->worker,nullptr);
    for(auto &frame:s->frames)detail::frame_destroy(frame);
    pthread_cond_destroy(&s->wake);pthread_mutex_destroy(&s->lock);free(s);
}
bool remote_service_begin_frame(RemoteService *s){
    if(!s)return false;
    pthread_mutex_lock(&s->lock);
    if(s->latest!=no_frame){
        const auto &next=s->frames[s->latest];
        if(next.revision>=s->min_revision||next.status.state==RemoteState::fault||next.status.state==RemoteState::closed){
            s->pinned=s->latest;s->latest=no_frame;s->read_status=next.status;s->read_replay=next.replay;
        }
    }
    if(!s->terminal){s->want=true;pthread_cond_signal(&s->wake);}
    pthread_mutex_unlock(&s->lock);
    return s->read_status.state!=RemoteState::fault&&s->read_status.state!=RemoteState::closed;
}
RemoteServiceStats remote_service_stats(RemoteService *s){
    if(!s)return {};
    pthread_mutex_lock(&s->lock);const auto stats=s->stats;pthread_mutex_unlock(&s->lock);return stats;
}
RemoteState remote_state(const RemoteService *s){return s?s->read_status.state:RemoteState::closed;}
RemoteFailure remote_failure(const RemoteService *s){return s?s->read_status.failure:RemoteFailure::none;}
RemoteFaultDetail remote_fault_detail(const RemoteService *s){return s?s->read_status.detail:RemoteFaultDetail{};}
const Projection *remote_projection(const RemoteService *s){return s&&s->read_status.state==RemoteState::ready&&s->pinned!=no_frame?&s->frames[s->pinned].view:nullptr;}
const char *remote_player(const RemoteService *s){return remote_projection(s)?s->read_status.player:nullptr;}
RemoteOrderResult remote_order_result(const RemoteService *s,uint64_t seq){return s?remote_read_order(s->read_status,seq):RemoteOrderResult{seq,RemoteOrderState::unknown};}
RemoteStockResult remote_stock_result(const RemoteService *s){return s?s->read_status.stock:RemoteStockResult{};}
bool remote_order(RemoteService *s,const PortableOrderRequest &q,uint64_t *seq){return enqueue(s,[&](RemoteClient &c){return remote_order(&c,q,seq);});}
bool remote_place(RemoteService *s,const PortablePlacementRequest &q,uint64_t *seq){return enqueue(s,[&](RemoteClient &c){return remote_place(&c,q,seq);});}
bool remote_production(RemoteService *s,const PortableProductionRequest &q,uint64_t *seq){return enqueue(s,[&](RemoteClient &c){return remote_production(&c,q,seq);});}
bool remote_stock_request(RemoteService *s,uint64_t building,const char *resource){
    if(!enqueue(s,[&](RemoteClient &c){return remote_stock_request(&c,building,resource);}))return false;
    // Even when a newer authority ordinal prevented an in-frame replay
    // refresh, a newly accepted local query must not display an old result.
    s->read_status.stock={};s->read_status.stock.state=RemoteStockState::queued;
    s->read_status.stock.building=building;strcpy(s->read_status.stock.resource,resource);
    return true;
}
bool remote_preview(const RemoteService *s,uint64_t actor,float speed,uint64_t now,scene::Transform *out,uint64_t *seq){
    const auto *p=remote_projection(s);return p&&remote_preview_read(*p,s->read_replay,actor,speed,now,out,seq);
}
uint64_t remote_interpolation_ms(const RemoteService *s){return s?s->interpolation:0;}
}
