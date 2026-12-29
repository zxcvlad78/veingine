#include "veingine/net/prediction.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#if defined(VEINGINE_TEST_WRAP_PREDICTION_ALLOC)
static volatile bool track_alloc{};
static volatile uint64_t allocations{};
extern "C" void *__real_malloc(size_t);
extern "C" void *__real_calloc(size_t,size_t);
extern "C" void *__real_realloc(void *,size_t);
extern "C" void *__wrap_malloc(size_t n){if(track_alloc)allocations=allocations+1;return __real_malloc(n);}
extern "C" void *__wrap_calloc(size_t n,size_t size){if(track_alloc)allocations=allocations+1;return __real_calloc(n,size);}
extern "C" void *__wrap_realloc(void *ptr,size_t n){if(track_alloc)allocations=allocations+1;return __real_realloc(ptr,n);}
#endif
namespace n=veingine::net;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Prediction: %s\n",label);exit(1);}}
struct Transition {uint64_t fail_sequence{},throw_sequence{};n::PredictionHistory *history{};bool reenter{};uint32_t visits{};};
bool step(void *state,const void *input,size_t bytes,uint64_t seq,void *user){
    auto &ctx=*static_cast<Transition *>(user);++ctx.visits;
    if(bytes!=sizeof(int32_t))return false;
    int32_t delta{};memcpy(&delta,input,sizeof(delta));
    auto &x=*static_cast<int32_t *>(state);
    const int64_t next=int64_t(x)+delta;if(next<INT32_MIN||next>INT32_MAX)return false;
    x=int32_t(next);
    if(ctx.reenter){
        require(!n::prediction_reset(ctx.history)&&!n::prediction_destroy(ctx.history),"callback reentry cannot mutate/destroy history");
        ctx.reenter=false;
    }
    if(seq==ctx.throw_sequence)throw 1;
    return seq!=ctx.fail_sequence;
}
bool same(const n::PredictionStats &a,const n::PredictionStats &b){
    return a.allocated_bytes==b.allocated_bytes&&a.capacity==b.capacity&&a.pending==b.pending&&
        a.last_input==b.last_input&&a.acknowledged==b.acknowledged&&a.last_snapshot==b.last_snapshot;
}
void contract(){
    constexpr n::PredictionConfig config{3,sizeof(int32_t),sizeof(int32_t),alignof(int32_t),4096};
    auto *h=n::prediction_create(config);require(h,"bounded history");
    auto bad=config;bad.max_history_bytes=n::prediction_stats(h).allocated_bytes-1;require(!n::prediction_create(bad),"explicit budget");
    bad=config;bad.state_alignment=3;require(!n::prediction_create(bad),"invalid alignment");
    bad=config;bad.input_bytes=SIZE_MAX;bad.max_history_bytes=SIZE_MAX;require(!n::prediction_create(bad),"checked capacity overflow");
    int32_t state{},scratch{},authority{};n::PredictionBuffers buffers{&state,&scratch,sizeof(state),sizeof(scratch)};
    Transition transition{};transition.history=h;
    auto push=[&](uint64_t seq,int32_t d){return n::prediction_push(h,seq,&d,sizeof(d),buffers,step,&transition);};
    auto reconcile=[&](uint64_t snapshot,uint64_t ack,int32_t x){authority=x;return n::prediction_reconcile(h,snapshot,ack,&authority,sizeof(authority),buffers,step,&transition);};
    auto preserve=[&](n::PredictionStatus got,n::PredictionStatus expected,const n::PredictionStats &before,int32_t old){
        require(got==expected&&same(before,n::prediction_stats(h))&&state==old,"failure leaves history and live predicted state unchanged");
    };
    transition.reenter=true;require(push(1,2)==n::PREDICTION_OK&&state==2&&!transition.reenter,"actual local prediction");
    require(push(2,3)==n::PREDICTION_OK&&push(3,-1)==n::PREDICTION_OK&&state==4,"fill three-entry ring");
    const auto full=n::prediction_stats(h);require(full.pending==3&&full.last_input==3&&full.acknowledged==0,"full state");
    preserve(push(4,4),n::PREDICTION_LIMIT,full,4);
    preserve(push(3,2),n::PREDICTION_STALE,full,4);
    preserve(push(5,2),n::PREDICTION_INVALID,full,4);
    preserve(reconcile(1,4,0),n::PREDICTION_INVALID,full,4);
    transition.fail_sequence=3;preserve(reconcile(1,1,1),n::PREDICTION_REJECTED,full,4);
    transition.fail_sequence=0;transition.throw_sequence=3;preserve(reconcile(1,1,1),n::PREDICTION_REJECTED,full,4);
    transition.throw_sequence=0;
    require(reconcile(1,1,1)==n::PREDICTION_OK&&state==3&&n::prediction_stats(h).pending==2,"replay only unacknowledged");
    require(push(4,4)==n::PREDICTION_OK&&state==7,"ring wrap");
    for(uint64_t seq=2;seq<=4;++seq){
        const int32_t expected[]{3,-1,4};const void *input{};size_t bytes{};
        require(n::prediction_input(h,seq,&input,&bytes)&&bytes==sizeof(int32_t)&&
                !memcmp(input,expected+(seq-2),bytes),"exact pending wire retained across wrap for retry");
    }
    const void *retired=&state;size_t retired_bytes=123;
    require(!n::prediction_input(h,1,&retired,&retired_bytes)&&!retired&&!retired_bytes,"acknowledged input no longer borrowable");
    require(reconcile(2,3,0)==n::PREDICTION_OK&&state==4&&n::prediction_stats(h).pending==1,"discard acked prefix");
    const auto before=n::prediction_stats(h);
    preserve(reconcile(2,3,12),n::PREDICTION_STALE,before,4);
    preserve(reconcile(3,2,12),n::PREDICTION_STALE,before,4);
    require(reconcile(3,3,10)==n::PREDICTION_OK&&state==14,"new authority with same ack");
    require(reconcile(4,4,4)==n::PREDICTION_OK&&state==4&&n::prediction_stats(h).pending==0,"exact final authority");
    const auto empty=n::prediction_stats(h);int32_t d=5;
    auto alias=buffers;alias.scratch=&state;
    preserve(n::prediction_push(h,5,&d,sizeof(d),alias,step,&transition),n::PREDICTION_INVALID,empty,4);
    alias=buffers;alias.scratch_capacity=sizeof(scratch)-1;
    preserve(n::prediction_push(h,5,&d,sizeof(d),alias,step,&transition),n::PREDICTION_INVALID,empty,4);
    preserve(n::prediction_push(h,5,&state,sizeof(state),buffers,step,&transition),n::PREDICTION_INVALID,empty,4);
    preserve(n::prediction_reconcile(h,5,4,&state,sizeof(state),buffers,step,&transition),n::PREDICTION_INVALID,empty,4);
    transition.fail_sequence=5;preserve(push(5,2),n::PREDICTION_REJECTED,empty,4);
    transition.fail_sequence=0;transition.throw_sequence=5;preserve(push(5,2),n::PREDICTION_REJECTED,empty,4);transition.throw_sequence=0;
    require(n::prediction_reset(h,UINT64_MAX-1,10)&&push(UINT64_MAX,1)==n::PREDICTION_OK&&
            reconcile(11,UINT64_MAX,10)==n::PREDICTION_OK&&state==10&&n::prediction_stats(h).pending==0,
            "terminal sequence, explicit new baseline");
    preserve(push(1,1),n::PREDICTION_STALE,n::prediction_stats(h),10);
    require(n::prediction_reset(h)&&n::prediction_stats(h).last_input==0&&n::prediction_stats(h).last_snapshot==0,"new stream reset");
    require(n::prediction_destroy(h),"destroy");require(n::prediction_destroy(nullptr),"null destroy");
}
void differential(){
    constexpr uint32_t cap=17;
    auto *h=n::prediction_create({cap,sizeof(int32_t),sizeof(int32_t),alignof(int32_t),4096});require(h,"differential history");
    const size_t bytes=n::prediction_stats(h).allocated_bytes;
    int32_t predicted{},scratch{},authority{},pending[cap]{};
    uint32_t size{};uint64_t issued{},acked{},snapshot{};
    Transition transition{};transition.history=h;
    const n::PredictionBuffers buffers{&predicted,&scratch,sizeof(predicted),sizeof(scratch)};
    uint32_t random=0xfedcba9u;
    const auto start=clock();
#if defined(VEINGINE_TEST_WRAP_PREDICTION_ALLOC)
    track_alloc=true;
#endif
    for(uint32_t i=0;i<100000;++i){
        random=random*1664525u+1013904223u;
        if(size<cap&&(random&3u)){
            const int32_t d=int32_t((random>>16)%7)-3;
            require(n::prediction_push(h,++issued,&d,sizeof(d),buffers,step,&transition)==n::PREDICTION_OK,"random push");
            pending[size++]=d;
        }else{
            const uint32_t consumed=size?uint32_t((random>>8)%(size+1)):0;
            authority=int32_t((random>>10)%100)-50;
            acked+=consumed;
            for(uint32_t k=consumed;k<size;++k)pending[k-consumed]=pending[k];
            size-=consumed;
            require(n::prediction_reconcile(h,++snapshot,acked,&authority,sizeof(authority),buffers,step,&transition)==n::PREDICTION_OK,"random correction");
        }
        int32_t expected=authority;for(uint32_t k=0;k<size;++k)expected+=pending[k];
        const auto stats=n::prediction_stats(h);
        require(predicted==expected&&stats.pending==size&&stats.last_input==issued&&stats.acknowledged==acked&&
                stats.last_snapshot==snapshot&&stats.allocated_bytes==bytes,"independent history/state oracle each operation");
    }
    const auto elapsed=clock()-start;
#if defined(VEINGINE_TEST_WRAP_PREDICTION_ALLOC)
    track_alloc=false;require(allocations==0,"no wrapped allocations on 100k actual state transitions");
    printf("Prediction wrapped allocations %llu\n",static_cast<unsigned long long>(allocations));
#endif
    printf("Prediction 100000 operations CPU time %.3fms\n",1000.0*double(elapsed)/CLOCKS_PER_SEC);
    require(n::prediction_destroy(h),"random destroy");
    printf("Prediction: 100000 exact operations, capacity %u, %zu persistent bytes, no per-command allocation\n",cap,bytes);
}
}
int main(){contract();differential();puts("Prediction: bounded history, rollback, wrap, replay, reentry and reset PASS");}
