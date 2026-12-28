#include "jolt_internal.hpp"
#include "veingine/jobs/async.hpp"
#include "veingine/threading/sync.hpp"
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/JobSystemWithBarrier.h>
#include <Jolt/Core/FixedSizeFreeList.h>
#include <Jolt/Core/FPException.h>
#include <Jolt/Physics/PhysicsUpdateContext.h>
#include <errno.h>

namespace veingine::physics {
namespace {constexpr uint32_t max_helpers=JPH::PhysicsUpdateContext::cMaxConcurrency-1;}
uint32_t jolt_required_job_capacity(uint32_t additional_workers){
    return additional_workers>max_helpers?max_helpers:additional_workers;
}
}
namespace veingine::physics::jolt_detail {
namespace {
void require_sync(int error){threading::require_sync(error,"Jolt shared jobs");}
void require_job(jobs::JobResult result){
    if(result.status!=jobs::job_ok)require_sync(result.error?result.error:EIO);
}
PhysicsStatus admission_status(jobs::JobResult r){
    switch(r.status){
    case jobs::job_ok:return PhysicsStatus::ok;
    case jobs::job_busy:return PhysicsStatus::busy;
    case jobs::job_capacity:return PhysicsStatus::capacity;
    case jobs::job_invalid:return PhysicsStatus::invalid;
    default:return PhysicsStatus::backend_failed;
    }
}
uint32_t helpers(jobs::JobPool *pool){
    jobs::JobAsyncLimits limit{};
    if(!jobs::job_async_limits(pool,&limit))return 0;
    const auto count=jolt_required_job_capacity(limit.workers);
    return limit.tasks>=count&&limit.ranges>=count?count:0;
}
}

// The native SDK requires this virtual adapter. All engine ownership and
// admission stay procedural; only native JobSystem methods are overridden.
struct SharedJobs final : JPH::JobSystemWithBarrier {
    JPH::FixedSizeFreeList<Job> jobs;
    jobs::JobPool *pool{};
    jobs::JobAsyncScope scope{};
    jobs::JobTaskHandle tickets[max_helpers]{};
    Job *queue[JPH::cMaxPhysicsJobs]{};
    threading::Mutex mutex{};
    threading::Condition ready{};
    uint32_t workers{},submitted{},first{},count{};
    // Step state is owner-only; stop is the ready-queue predicate.
    enum class StepState : uint8_t {idle,reserved,claimed,dispatched};
    StepState state{};
    bool stop{true},mutex_ready{},condition_ready{};

    // This adapter owns one native PhysicsSystem and one synchronous Update
    // at a time. Pinned PhysicsSystem.cpp creates exactly one live barrier.
    SharedJobs():JPH::JobSystemWithBarrier(1){
        jobs.Init(JPH::cMaxPhysicsJobs,JPH::cMaxPhysicsJobs);
    }
    ~SharedJobs() override {
        require_sync(scope.id||count||submitted||state!=StepState::idle?EBUSY:0);
        if(condition_ready)require_sync(threading::condition_destroy(&ready));
        if(mutex_ready)require_sync(threading::mutex_destroy(&mutex));
    }
    int GetMaxConcurrency() const override{return int(workers+1);}
    Job *allocate(const char *name,JPH::ColorArg color,const JobFunction &fn,JPH::uint32 deps){
        const auto i=jobs.ConstructObject(name,color,this,fn,deps);
        // No recoverable allocation result exists in the SDK callback: a
        // missing native dependency would strand the barrier. Fail closed
        // at the SDK's documented fixed job bound, never drop or fake work.
        require_sync(i==decltype(jobs)::cInvalidObjectIndex?EOVERFLOW:0);
        return &jobs.Get(i);
    }
    JobHandle CreateJob(const char *name,JPH::ColorArg color,const JobFunction &fn,JPH::uint32 deps=0) override {
        auto *job=allocate(name,color,fn,deps);JobHandle handle(job);
        if(!deps)QueueJob(job);
        return handle;
    }
    void CreateJobs(const char *name,JPH::ColorArg color,const JobFunction &fn,JobHandle *out,JPH::uint n,JPH::uint32 deps=0) override {
        for(JPH::uint i=0;i<n;++i)out[i]=JobHandle(allocate(name,color,fn,deps));
        if(!deps&&n){
            require_sync(threading::mutex_lock(&mutex));
            for(JPH::uint i=0;i<n;++i)enqueue_locked(out[i].GetPtr());
            require_sync(threading::condition_broadcast(&ready));
            require_sync(threading::mutex_unlock(&mutex));
        }
    }
    void FreeJob(Job *job) override {jobs.DestructObject(job);}
    void enqueue_locked(Job *job){
        require_sync(!scope.id||stop?EINVAL:count==JPH::cMaxPhysicsJobs?EOVERFLOW:0);
        job->AddRef();queue[(first+count)%JPH::cMaxPhysicsJobs]=job;++count;
    }
    void QueueJob(Job *job) override {
        require_sync(threading::mutex_lock(&mutex));enqueue_locked(job);
        require_sync(threading::condition_signal(&ready));
        require_sync(threading::mutex_unlock(&mutex));
    }
    void QueueJobs(Job **batch,JPH::uint n) override {
        if(!n)return;
        require_sync(threading::mutex_lock(&mutex));
        for(JPH::uint i=0;i<n;++i)enqueue_locked(batch[i]);
        require_sync(threading::condition_broadcast(&ready));
        require_sync(threading::mutex_unlock(&mutex));
    }
};
namespace {
void run(void *opaque,size_t,size_t,uint32_t){
    auto &s=*static_cast<SharedJobs*>(opaque);
    // Match the native worker FP scope and restore the borrowed thread's
    // prior state on return; do not install a second native thread pool.
    JPH::FPExceptionsEnable fp;JPH_UNUSED(fp);
    for(;;){
        require_sync(threading::mutex_lock(&s.mutex));
        while(!s.count&&!s.stop)require_sync(threading::condition_wait(&s.ready,&s.mutex));
        if(!s.count){require_sync(threading::mutex_unlock(&s.mutex));return;}
        auto *job=s.queue[s.first];s.first=(s.first+1)%JPH::cMaxPhysicsJobs;--s.count;
        require_sync(threading::mutex_unlock(&s.mutex));
        // Barrier and helper can race to Execute; the native job owns the
        // atomic once-only execution. The queue retains its own reference.
        try{job->Execute();job->Release();}
        catch(...){require_sync(ECANCELED);}
    }
}
void join(SharedJobs &s){
    require_sync(threading::mutex_lock(&s.mutex));s.stop=true;
    require_sync(threading::condition_broadcast(&s.ready));
    require_sync(threading::mutex_unlock(&s.mutex));
    for(uint32_t i=0;i<s.submitted;++i)require_job(jobs::job_async_finish(s.scope,&s.tickets[i]));
    s.submitted=0;
    require_sync(s.count?EBUSY:0);
}
}
bool create_jobs(Context &c,jobs::JobPool *pool){
    if(!pool){c.jobs=new JPH::JobSystemSingleThreaded(JPH::cMaxPhysicsJobs);return true;}
    const auto count=helpers(pool);if(!count)return false;
    auto *s=new SharedJobs;
    s->pool=pool;s->workers=count;
    s->mutex_ready=threading::mutex_init(&s->mutex)==0;
    if(s->mutex_ready)s->condition_ready=threading::condition_init(&s->ready)==0;
    if(!s->condition_ready){delete s;return false;}
    c.shared_jobs=s;c.jobs=s;return true;
}
void destroy_jobs(Context &c){delete c.jobs;c.jobs=nullptr;c.shared_jobs=nullptr;}
PhysicsStatus begin_step(void *opaque){
    auto &c=*static_cast<Context*>(opaque);if(!c.shared_jobs)return PhysicsStatus::ok;
    auto &s=*c.shared_jobs;
    const auto admitted=jobs::job_async_begin(s.pool,&s.scope);
    if(admitted.status!=jobs::job_ok)return admission_status(admitted);
    if(helpers(s.pool)!=s.workers){require_job(jobs::job_async_end(&s.scope));return PhysicsStatus::invalid;}
    s.state=SharedJobs::StepState::reserved;
    return PhysicsStatus::ok;
}
bool claim_step(Context &c){
    if(!c.shared_jobs)return true;
    auto &s=*c.shared_jobs;
    if(!s.scope.id||s.state!=SharedJobs::StepState::reserved)return false;
    s.state=SharedJobs::StepState::claimed;
    return true;
}
bool start_jobs(Context &c){
    if(!c.shared_jobs)return true;
    auto &s=*c.shared_jobs;
    if(!s.scope.id||s.state!=SharedJobs::StepState::claimed)return false;
    // Only the owner enters here, before any native job is published.
    s.state=SharedJobs::StepState::dispatched;s.stop=false;
    for(;s.submitted<s.workers;++s.submitted){
        const auto result=jobs::job_async_submit(s.scope,1,1,run,&s,&s.tickets[s.submitted]);
        if(result.status!=jobs::job_ok){
            // Native synchronization/loads may already have mutated the
            // backend. Drain admitted helpers; the step now faults instead
            // of pretending this was a recoverable pre-mutation rejection.
            JPH::Trace("Jolt shared helper admission failed: status %u error %d",uint32_t(result.status),result.error);
            join(s);return false;
        }
    }
    return true;
}
void join_jobs(Context &c){if(c.shared_jobs&&c.shared_jobs->submitted)join(*c.shared_jobs);}
void end_step(void *opaque){
    auto &c=*static_cast<Context*>(opaque);
    if(c.shared_jobs){
        auto &s=*c.shared_jobs;join_jobs(c);require_job(jobs::job_async_end(&s.scope));
        s.state=SharedJobs::StepState::idle;
    }
}
}
