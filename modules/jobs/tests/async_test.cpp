#include "veingine/jobs/async.hpp"
#include "veingine/jobs/dispatch.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/threading/atomic.hpp"
#include "veingine/loop/clock.hpp"
#include <stdio.h>
#include <stdlib.h>
#if defined(VEINGINE_ASYNC_ALLOC_FAULTS)
namespace {
size_t allocation_calls{},allocation_fail{},live_allocations{};
bool allocation_armed{};
bool allocation_reject(){return allocation_armed&&++allocation_calls==allocation_fail;}
}
extern "C" void *__real_malloc(size_t);
extern "C" void *__real_calloc(size_t,size_t);
extern "C" void __real_free(void *);
extern "C" void *__wrap_malloc(size_t n){if(allocation_reject())return nullptr;auto *p=__real_malloc(n);if(p&&allocation_armed)++live_allocations;return p;}
extern "C" void *__wrap_calloc(size_t n,size_t bytes){if(allocation_reject())return nullptr;auto *p=__real_calloc(n,bytes);if(p&&allocation_armed)++live_allocations;return p;}
extern "C" void __wrap_free(void *p){if(p&&allocation_armed){if(!live_allocations)abort();--live_allocations;}__real_free(p);}
#endif
namespace {
using namespace veingine::jobs;
namespace th=veingine::threading;
#define CHECK(x) do{if(!(x)){fprintf(stderr,"async jobs:%d: %s\n",__LINE__,#x);abort();}}while(0)
void increment(uint64_t &v){auto n=th::atomic_load_relaxed(v);while(!th::atomic_compare_exchange_relaxed(v,n,n+1)){};}
uint64_t now(){uint64_t out{};CHECK(veingine::loop::loop_monotonic_now(nullptr,&out));return out;}
void serial(void *context,size_t a,size_t b){*static_cast<size_t*>(context)+=b-a;}
void count(void *context,size_t a,size_t b,uint32_t worker){CHECK(worker==0);serial(context,a,b);}
struct Barrier {uint64_t arrived;uint32_t indices[2];th::ThreadId threads[2];JobPool *pool;JobAsyncScope *scope;};
void rendezvous(void *context,size_t begin,size_t end,uint32_t worker){
    auto &b=*static_cast<Barrier*>(context);CHECK(begin==0&&end==1&&worker<2);
    b.indices[worker]=worker+1;b.threads[worker]=th::current_thread();
    increment(b.arrived);const auto deadline=now()+UINT64_C(3000000000);
    while(th::atomic_load_relaxed(b.arrived)<2){CHECK(now()<deadline);th::yield();}
    JobAsyncScope nested{};CHECK(job_async_begin(b.pool,&nested).status==job_busy&&job_async_end(b.scope).status==job_busy);
    size_t worked=0;JobStats stats{};CHECK(job_parallel_for(b.pool,5,1,job_parallel,serial,&worked,&stats).status==job_ok&&worked==5&&!stats.parallel);
}
struct Coverage{uint32_t items[17];uint64_t ranges;};
void cover(void *context,size_t begin,size_t end,uint32_t worker){
    auto &c=*static_cast<Coverage*>(context);CHECK(worker<2&&end>begin&&end-begin>=4);increment(c.ranges);
    for(size_t i=begin;i<end;++i){CHECK(i<17&&!c.items[i]);c.items[i]=worker+1;}
}
void throwing(void *context,size_t begin,size_t end,uint32_t){auto &n=*static_cast<uint64_t*>(context);for(size_t i=begin;i<end;++i)increment(n);if(!begin)throw 1;}
struct Foreign{JobAsyncScope *scope;JobTaskHandle *ticket;JobPool *pool;JobStatus submit{},finish{},end{},close{},begin{};};
void *foreign(void *context){auto &f=*static_cast<Foreign*>(context);size_t n=0;JobTaskHandle empty{};JobAsyncScope other{};
    f.submit=job_async_submit(*f.scope,1,1,count,&n,&empty).status;
    f.finish=job_async_finish(*f.scope,f.ticket).status;f.end=job_async_end(f.scope).status;
    f.close=job_pool_close(f.pool).status;f.begin=job_async_begin(f.pool,&other).status;return nullptr;}
#if defined(VEINGINE_ASYNC_ALLOC_FAULTS)
void allocation_failures(){
    JobConfig c{0,8,1,0,0,4};JobPool p{};
    allocation_armed=true;CHECK(job_pool_open(&p,c).status==job_ok&&job_pool_close(&p).status==job_ok&&!live_allocations);allocation_armed=false;
    const auto count=allocation_calls;CHECK(count>=5);
    for(size_t fail=1;fail<=count;++fail){allocation_calls=0;allocation_fail=fail;allocation_armed=true;
        CHECK(job_pool_open(&p,c).status==job_system_error&&!p.state&&!live_allocations);allocation_armed=false;
        allocation_fail=0;allocation_calls=0;allocation_armed=true;CHECK(job_pool_open(&p,c).status==job_ok&&job_pool_close(&p).status==job_ok&&!live_allocations);allocation_armed=false;
    }
    printf("async pool: %zu allocation failure paths fully reclaimed and retried\n",count);
}
#endif
void serial_capacity(){
    JobPool pool{};CHECK(job_pool_open(&pool,{0,2,1,0,0,3}).status==job_ok);
    JobAsyncLimits limits{};CHECK(job_async_limits(&pool,&limits)&&!limits.workers&&limits.tasks==3&&limits.ranges==2);
    JobAsyncScope scope{};CHECK(job_async_begin(&pool,&scope).status==job_ok);
    size_t a=0,b=0,c=0;JobTaskHandle x{},y{},z{};
    CHECK(job_async_submit(scope,1,1,count,&a,&x).status==job_ok&&job_async_submit(scope,1,1,count,&b,&y).status==job_ok);
    CHECK(job_async_submit(scope,1,1,count,&c,&z).status==job_capacity&&!z.serial&&a==0&&b==0&&c==0);
    CHECK(job_async_submit(scope,1,1,count,&a,&x).status==job_invalid);const auto stale=x;
    CHECK(job_async_finish(scope,&y).status==job_ok&&a==1&&b==1&&!y.serial);
    CHECK(job_async_submit(scope,1,1,count,&c,&z).status==job_ok);
    CHECK(job_async_end(&scope).status==job_busy&&job_pool_close(&pool).status==job_busy);
    CHECK(job_async_finish(scope,&x).status==job_ok&&!x.serial&&job_async_finish(scope,&z).status==job_ok&&c==1);
    auto bad=stale;CHECK(job_async_finish(scope,&bad).status==job_invalid&&bad.serial==stale.serial);
    // Task capacity exhausted even while range queue is empty (completed but unconsumed tickets).
    JobTaskHandle t[3]{};size_t totals[3]{};
    CHECK(job_async_submit(scope,1,1,count,&totals[0],&t[0]).status==job_ok&&job_async_submit(scope,1,1,count,&totals[1],&t[1]).status==job_ok);
    CHECK(job_async_finish(scope,&t[1]).status==job_ok&&totals[0]==1);
    CHECK(job_async_submit(scope,1,1,count,&totals[1],&t[1]).status==job_ok&&job_async_submit(scope,1,1,count,&totals[2],&t[2]).status==job_ok);
    CHECK(job_async_submit(scope,1,1,count,&c,&z).status==job_capacity);
    CHECK(job_async_finish(scope,&t[2]).status==job_ok&&job_async_finish(scope,&t[1]).status==job_ok&&job_async_finish(scope,&t[0]).status==job_ok);
    const auto old=scope;CHECK(job_async_end(&scope).status==job_ok&&!scope.id&&job_async_begin(&pool,&scope).status==job_ok&&scope.id!=old.id);
    CHECK(job_async_finish(scope,&bad).status==job_invalid&&job_async_submit(old,1,1,count,&a,&x).status==job_invalid);
    CHECK(job_async_end(&scope).status==job_ok&&job_pool_close(&pool).status==job_ok);
}
void parallel(){
    JobPool pool{};CHECK(job_pool_open(&pool,{1,16,1,0,0,8}).status==job_ok);
    JobAsyncScope scope{};CHECK(job_async_begin(&pool,&scope).status==job_ok);
    for(unsigned iteration=0;iteration<200;++iteration){
        Barrier b{};b.pool=&pool;b.scope=&scope;JobTaskHandle a{},c{};
        CHECK(job_async_submit(scope,1,1,rendezvous,&b,&a).status==job_ok&&job_async_submit(scope,1,1,rendezvous,&b,&c).status==job_ok);
        if(!iteration){Foreign f{&scope,&a,&pool};size_t no=0;CHECK(job_parallel_for(&pool,2,1,job_parallel,serial,&no).status==job_busy&&!no);th::Thread thread{};CHECK(!th::thread_start(&thread,foreign,&f)&&!th::thread_join(&thread));CHECK(f.submit==job_busy&&f.finish==job_busy&&f.end==job_busy&&f.close==job_busy&&f.begin==job_busy);}
        CHECK(job_async_finish(scope,&a).status==job_ok&&job_async_finish(scope,&c).status==job_ok);
        CHECK(th::atomic_load_relaxed(b.arrived)==2&&b.indices[0]==1&&b.indices[1]==2&&th::same_thread(b.threads[0],th::current_thread())&&!th::same_thread(b.threads[0],b.threads[1]));
    }
    Coverage c{};JobTaskHandle task{};CHECK(job_async_submit(scope,17,4,cover,&c,&task).status==job_ok);
    CHECK(job_async_finish(scope,&task).status==job_ok&&th::atomic_load_relaxed(c.ranges)==2);for(auto v:c.items)CHECK(v==1||v==2);
    uint64_t n=0;CHECK(job_async_submit(scope,11,1,throwing,&n,&task).status==job_ok&&job_async_finish(scope,&task).status==job_callback_exception&&!task.serial&&th::atomic_load_relaxed(n)==11);
    CHECK(job_async_end(&scope).status==job_ok);size_t worked=0;CHECK(job_parallel_for(&pool,8,1,job_serial,serial,&worked).status==job_ok&&worked==8);CHECK(job_pool_close(&pool).status==job_ok);
    puts("async: actual solver-style two-way rendezvous x200, physical worker indices, nested serial, foreign/busy/reuse and callback error PASS");
}
}
int main(){
#if defined(VEINGINE_ASYNC_ALLOC_FAULTS)
    allocation_failures();
#endif
    JobPool p{};CHECK(job_pool_open(&p,{0,4,1,0,0}).status==job_ok);JobAsyncScope s{};CHECK(job_async_begin(&p,&s).status==job_invalid&&job_pool_close(&p).status==job_ok);serial_capacity();parallel();}
