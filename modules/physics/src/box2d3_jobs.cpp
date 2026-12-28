#include "box2d3_internal.hpp"
#include "veingine/physics/box2d3.hpp"
#include "veingine/jobs/async.hpp"
#include "veingine/threading/sync.hpp"
#include <errno.h>
#include <stdlib.h>
namespace veingine::physics {
uint32_t box2d3_required_job_capacity(uint32_t additional_workers){
    // Pinned SDK constants.h: at most 64 total participants. Solver peers
    // can coexist with one tree task and one split-island task; other
    // parallel-for phases finish before the next phase. Thus W+2 slots
    // cover both task tickets and ranges, where W includes the caller.
    constexpr uint32_t native_max_workers=64;
    return additional_workers&&additional_workers<native_max_workers?additional_workers+3:0;
}
}
namespace veingine::physics::box2d3_detail {
struct NativeTask {jobs::JobTaskHandle ticket;b2TaskCallback *fn;void *context;};
struct NativeJobs {
    jobs::JobPool *pool;
    jobs::JobAsyncScope scope;
    NativeTask *tokens;
    uint32_t workers,capacity;
};
namespace {
bool limits(jobs::JobPool *pool,uint32_t *workers){
    jobs::JobAsyncLimits limit{};
    if(!jobs::job_async_limits(pool,&limit))return false;
    const uint32_t required=box2d3_required_job_capacity(limit.workers);
    if(!required)return false;
    const uint32_t total=limit.workers+1;
    if(limit.tasks<required||limit.ranges<required)return false;
    *workers=total;return true;
}
void require_job(jobs::JobResult r){
    // Native task callbacks cannot report admission failure. At this point
    // solver peers may already be at a barrier. Never fall back to serial,
    // discard tasks or let a partially executed native step escape.
    if(r.status==jobs::job_ok)return;
    int error=r.error;
    if(!error){
        switch(r.status){
        case jobs::job_capacity:error=EOVERFLOW;break;
        case jobs::job_invalid:error=EINVAL;break;
        case jobs::job_busy:error=EBUSY;break;
        case jobs::job_callback_exception:error=ECANCELED;break;
        default:error=EIO;break;
        }
    }
    threading::require_sync(error,"Box2D3 shared jobs");
}
void run(void *opaque,size_t begin,size_t end,uint32_t worker){
    auto &task=*static_cast<NativeTask*>(opaque);
    task.fn(int(begin),int(end),worker,task.context);
}
void *enqueue(b2TaskCallback *fn,int count,int minimum,void *context,void *opaque){
    auto &s=*static_cast<NativeJobs*>(opaque);
    if(!fn||count<0||minimum<=0||!s.scope.id)threading::require_sync(EINVAL,"Box2D3 task admission");
    if(!count)return nullptr;
    NativeTask *token=nullptr;
    for(uint32_t i=0;i<s.capacity;++i)if(!s.tokens[i].ticket.serial){token=&s.tokens[i];break;}
    if(!token)threading::require_sync(EOVERFLOW,"Box2D3 task tokens");
    token->fn=fn;token->context=context;
    require_job(jobs::job_async_submit(s.scope,size_t(count),size_t(minimum),run,token,&token->ticket));
    return token;
}
void finish(void *opaque,void *user){
    auto &s=*static_cast<NativeJobs*>(user);
    const auto ptr=reinterpret_cast<uintptr_t>(opaque),base=reinterpret_cast<uintptr_t>(s.tokens);
    if(ptr<base||(ptr-base)%sizeof(NativeTask)||(ptr-base)/sizeof(NativeTask)>=s.capacity)
        threading::require_sync(EINVAL,"Box2D3 task finish identity");
    auto &token=*static_cast<NativeTask*>(opaque);
    require_job(jobs::job_async_finish(s.scope,&token.ticket));
    token.fn=nullptr;token.context=nullptr;
}
}
bool configure_jobs(Context &c,jobs::JobPool *pool,b2WorldDef &def){
    if(!pool)return true;
    uint32_t workers{};if(!limits(pool,&workers))return false;
    auto *s=static_cast<NativeJobs*>(calloc(1,sizeof(NativeJobs)));if(!s)return false;
    s->pool=pool;s->workers=workers;s->capacity=box2d3_required_job_capacity(workers-1);
    s->tokens=static_cast<NativeTask*>(calloc(s->capacity,sizeof(NativeTask)));
    if(!s->tokens){free(s);return false;}
    c.jobs=s;def.workerCount=int(workers);def.enqueueTask=enqueue;def.finishTask=finish;def.userTaskContext=s;
    return true;
}
void destroy_jobs(Context &c){
    if(c.jobs){if(c.jobs->scope.id)threading::require_sync(EBUSY,"Box2D3 active task scope destruction");free(c.jobs->tokens);free(c.jobs);c.jobs=nullptr;}
}
PhysicsStatus begin_step(void *opaque){
    auto &c=*static_cast<Context*>(opaque);if(!c.jobs)return PhysicsStatus::ok;
    auto &s=*c.jobs;
    const auto admitted=jobs::job_async_begin(s.pool,&s.scope);
    if(admitted.status!=jobs::job_ok){
        if(admitted.status==jobs::job_busy)return PhysicsStatus::busy;
        if(admitted.status==jobs::job_capacity)return PhysicsStatus::capacity;
        return admitted.status==jobs::job_invalid?PhysicsStatus::invalid:PhysicsStatus::backend_failed;
    }
    // Borrowed pool can be reconfigured only while idle. Reject a different
    // worker count or insufficient budget before touching native bodies.
    uint32_t workers{};
    if(!limits(s.pool,&workers)||workers!=s.workers){require_job(jobs::job_async_end(&s.scope));return PhysicsStatus::invalid;}
    return PhysicsStatus::ok;
}
void end_step(void *opaque){auto &c=*static_cast<Context*>(opaque);if(c.jobs)require_job(jobs::job_async_end(&c.jobs->scope));}
bool jobs_ready(const Context &c){return !c.jobs||c.jobs->scope.id!=0;}
}
