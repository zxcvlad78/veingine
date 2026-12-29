#pragma once
#include "veingine/jobs/async.hpp"
#include "veingine/jobs/dispatch.hpp"
#include "veingine/threading/thread.hpp"
#include "veingine/threading/sync.hpp"
namespace veingine::jobs {
struct JobRange {size_t begin,end;};
struct JobWorker {threading::Thread thread;JobState *state;uint32_t index;};
struct AsyncTask {
    JobIndexedRangeFn fn;
    void *context;
    uint64_t serial;
    size_t remaining,failed;
    uint32_t next;
};
struct AsyncState {
    AsyncTask *tasks;
    uint32_t *range_tasks;
    uint32_t free_head,active;
    size_t head,count;
    uint64_t scope,next_serial;
    threading::ThreadId owner;
};
struct JobState {
    JobConfig config;
    threading::Mutex mutex;
    threading::Condition available,completed;
    JobWorker *workers;
    JobRange *queue;
    AsyncState *async;
    JobRangeFn fn;
    void *context;
    size_t next,count,remaining;
    size_t caller_ranges,worker_ranges,failed_ranges,nested_running;
    bool running,stopping;
};
namespace detail {
extern thread_local bool inside_callback;
inline JobResult result(JobStatus status,int error=0){return {status,error};}
inline void sync_or_abort(int error){threading::require_sync(error,"jobs");}
template<class Fn,class... Args> bool execute(Fn fn,void *context,JobRange range,Args... args){
    const bool previous=inside_callback;inside_callback=true;bool ok=true;
    try{fn(context,range.begin,range.end,args...);}catch(...){ok=false;}
    inside_callback=previous;return ok;
}
// Shared balanced subdivision: nonempty ranges from a validated count.
struct Partition {size_t base,extra,offset;};
inline Partition partition(size_t count,size_t ranges){return {count/ranges,count%ranges,0};}
inline JobRange next_range(Partition &p,size_t index){
    const size_t begin=p.offset;p.offset+=p.base+(index<p.extra);return {begin,p.offset};
}
inline constexpr uint32_t none=UINT32_MAX;
bool async_config_valid(const JobConfig &);
AsyncState *async_create(const JobConfig &);
void async_destroy(AsyncState *);
// Caller holds pool mutex; returns with it held after executing one range.
void async_run_one(JobState *,uint32_t worker);
}
}
