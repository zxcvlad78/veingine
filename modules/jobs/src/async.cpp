#include "internal.hpp"
#include "veingine/algorithm/identity.hpp"
#include <stdlib.h>

namespace veingine::jobs::detail {
bool async_config_valid(const JobConfig &c){
    return !c.async_task_capacity||(c.async_task_capacity<none&&
        c.async_task_capacity<=SIZE_MAX/sizeof(AsyncTask)&&c.queue_capacity<=SIZE_MAX/sizeof(uint32_t));
}
AsyncState *async_create(const JobConfig &c){
    if(!c.async_task_capacity)return nullptr;
    auto *s=static_cast<AsyncState*>(calloc(1,sizeof(AsyncState)));
    if(!s)return nullptr;
    s->tasks=static_cast<AsyncTask*>(calloc(c.async_task_capacity,sizeof(AsyncTask)));
    s->range_tasks=static_cast<uint32_t*>(malloc(c.queue_capacity*sizeof(uint32_t)));
    if(!s->tasks||!s->range_tasks){async_destroy(s);return nullptr;}
    for(uint32_t i=0;i<c.async_task_capacity;++i)s->tasks[i].next=i+1==c.async_task_capacity?none:i+1;
    return s;
}
void async_destroy(AsyncState *s){if(s){free(s->range_tasks);free(s->tasks);free(s);}}
void async_run_one(JobState *state,uint32_t worker){
    auto &s=*state->async;
    const auto range=state->queue[s.head];
    auto &task=s.tasks[s.range_tasks[s.head]];
    if(++s.head==state->config.queue_capacity)s.head=0;
    --s.count;
    const auto fn=task.fn;void *context=task.context;
    sync_or_abort(threading::mutex_unlock(&state->mutex));
    const bool ok=execute(fn,context,range,worker);
    sync_or_abort(threading::mutex_lock(&state->mutex));
    if(!ok)++task.failed;
    if(!--task.remaining)sync_or_abort(threading::condition_signal(&state->completed));
}
}
namespace veingine::jobs {
namespace {
using namespace detail;
uint64_t next_scope;
JobResult scope_lock(const JobAsyncScope &scope,JobState *&state){
    if(inside_callback)return result(job_busy);
    if(!scope.pool||!scope.pool->state||!scope.id)return result(job_invalid);
    state=scope.pool->state;
    if(const int error=threading::mutex_lock(&state->mutex))return result(job_system_error,error);
    auto *s=state->async;
    if(!s||s->scope!=scope.id){sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_invalid);}
    if(!threading::same_thread(s->owner,threading::current_thread())){
        sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_busy);
    }
    return result(job_ok);
}
}
bool job_async_limits(const JobPool *pool,JobAsyncLimits *out){
    if(!pool||!pool->state||!out||!pool->state->async||pool->state->stopping)return false;
    const auto &c=pool->state->config;*out={c.worker_count,c.async_task_capacity,c.queue_capacity};return true;
}
JobResult job_async_begin(JobPool *pool,JobAsyncScope *out){
    if(inside_callback)return result(job_busy);
    if(!pool||!pool->state||!out||out->pool||out->id)return result(job_invalid);
    auto *state=pool->state;
    if(const int error=threading::mutex_lock(&state->mutex))return result(job_system_error,error);
    if(!state->async){sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_invalid);}
    if(state->running||state->nested_running||state->stopping){sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_busy);}
    const uint64_t id=algorithm::next_identity(next_scope);
    if(!id){sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_capacity);}
    auto &s=*state->async;
    s.scope=id;s.next_serial=0;s.owner=threading::current_thread();s.head=0;
    state->running=true;*out={pool,id};
    sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_ok);
}
JobResult job_async_submit(const JobAsyncScope &scope,size_t count,size_t minimum_grain,
                           JobIndexedRangeFn fn,void *context,JobTaskHandle *out){
    if(!count||!minimum_grain||!fn||!out||out->scope||out->serial)return result(job_invalid);
    JobState *state{};const auto admitted=scope_lock(scope,state);if(admitted.status!=job_ok)return admitted;
    auto &s=*state->async;
    const size_t grain=minimum_grain>state->config.grain?minimum_grain:state->config.grain;
    size_t ranges=count/grain;if(!ranges)ranges=1;
    const size_t participants=size_t(state->config.worker_count)+1;
    if(ranges>participants)ranges=participants;
    if(s.free_head==none||ranges>state->config.queue_capacity-s.count||s.next_serial==UINT64_MAX){
        sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_capacity);
    }
    const uint32_t slot=s.free_head;auto &task=s.tasks[slot];s.free_head=task.next;
    task={fn,context,++s.next_serial,ranges,0,none};++s.active;
    auto split=partition(count,ranges);
    size_t pos=(s.head+s.count)%state->config.queue_capacity;
    for(size_t i=0;i<ranges;++i){
        state->queue[pos]=next_range(split,i);s.range_tasks[pos]=slot;
        if(++pos==state->config.queue_capacity)pos=0;
    }
    s.count+=ranges;*out={s.scope,task.serial,slot};
    sync_or_abort(threading::condition_broadcast(&state->available));
    sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_ok);
}
JobResult job_async_finish(const JobAsyncScope &scope,JobTaskHandle *handle){
    if(!handle)return result(job_invalid);
    const auto ticket=*handle;
    JobState *state{};const auto admitted=scope_lock(scope,state);if(admitted.status!=job_ok)return admitted;
    auto &s=*state->async;
    if(ticket.scope!=s.scope||!ticket.serial||ticket.slot>=state->config.async_task_capacity||s.tasks[ticket.slot].serial!=ticket.serial){
        sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_invalid);
    }
    auto &task=s.tasks[ticket.slot];
    while(task.remaining){
        if(s.count)async_run_one(state,0);
        else sync_or_abort(threading::condition_wait(&state->completed,&state->mutex));
    }
    const bool ok=!task.failed;task={};task.next=s.free_head;s.free_head=ticket.slot;--s.active;*handle={};
    sync_or_abort(threading::mutex_unlock(&state->mutex));return result(ok?job_ok:job_callback_exception);
}
JobResult job_async_end(JobAsyncScope *scope){
    if(!scope)return result(job_invalid);
    JobState *state{};const auto admitted=scope_lock(*scope,state);if(admitted.status!=job_ok)return admitted;
    auto &s=*state->async;
    if(s.active||s.count){sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_busy);}
    s.scope=0;state->running=false;*scope={};
    sync_or_abort(threading::mutex_unlock(&state->mutex));return result(job_ok);
}
}
