#include "veingine/threading/thread.hpp"
#include "veingine/threading/sync.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace t=veingine::threading;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"threading: %s\n",label);exit(1);}}
struct Shared {t::Mutex mutex;t::Condition change;unsigned ready,done,total;bool go; t::ThreadId owner;};
struct Worker {Shared *shared;t::Thread thread;bool self_join_rejected;};
static void *run(void *opaque){
    auto &w=*static_cast<Worker *>(opaque);auto &s=*w.shared;
    check(!t::same_thread(t::current_thread(),s.owner),"worker is distinct");
    check(!t::mutex_lock(&s.mutex),"lock worker");++s.ready;
    check(!t::condition_broadcast(&s.change),"publish readiness");
    while(!s.go)check(!t::condition_wait(&s.change,&s.mutex),"wait shared predicate");
    w.self_join_rejected=t::thread_join(&w.thread)==EDEADLK;
    check(!t::mutex_unlock(&s.mutex),"release worker");
    for(unsigned i=0;i<10000;++i){check(!t::mutex_lock(&s.mutex),"lock increment");++s.total;check(!t::mutex_unlock(&s.mutex),"unlock increment");}
    check(!t::mutex_lock(&s.mutex),"lock completion");++s.done;
    check(!t::condition_signal(&s.change)&&!t::mutex_unlock(&s.mutex),"publish completion");return nullptr;
}
static void *fast_exit(void *opaque){++*static_cast<unsigned *>(opaque);return nullptr;}
static void fast_lifecycle(){
    // The target may return before thread_start publishes its handle to the
    // caller. Joining a terminated worker must still consume the native handle.
    t::Thread thread{};unsigned completed=0;
    for(unsigned i=0;i<100;++i){
        check(!t::thread_start(&thread,fast_exit,&completed),"fast start");
        t::yield();check(!t::thread_join(&thread)&&!thread.active,"fast join");
    }
    check(completed==100,"reusable handle exact completed work");
}
constinit t::Mutex process_mutex=VEINGINE_THREADING_MUTEX_INITIALIZER;
static void *static_increment(void *opaque){
    auto &counter=*static_cast<uint32_t *>(opaque);
    for(uint32_t i=0;i<10000;++i){
        check(!t::mutex_lock(&process_mutex),"static lock");
        ++counter;
        check(!t::mutex_unlock(&process_mutex),"static unlock");
    }
    return nullptr;
}
static void static_lifecycle(){
    uint32_t counter=0;t::Thread worker{};
    check(!t::thread_start(&worker,static_increment,&counter),"static worker");
    static_increment(&counter);
    check(!t::thread_join(&worker)&&counter==20000,"exact static mutex increments");
}
int main(){
    static_lifecycle();
    fast_lifecycle();
    constexpr unsigned count=2;
    check(t::thread_start(nullptr,run,nullptr)==EINVAL&&t::thread_join(nullptr)==EINVAL,"invalid handle");
    for(unsigned repeat=0;repeat<20;++repeat){
        Shared s{};s.owner=t::current_thread();Worker workers[count]{};
        check(!t::mutex_init(&s.mutex)&&!t::condition_init(&s.change),"init sync");
        check(!t::mutex_lock(&s.mutex),"owner lock");
        for(auto &w:workers){w.shared=&s;check(t::thread_join(&w.thread)==EINVAL,"empty join");check(!t::thread_start(&w.thread,run,&w),"start worker");check(t::thread_start(&w.thread,run,&w)==EBUSY,"no overwrite of active handle");}
        while(s.ready<count)check(!t::condition_wait(&s.change,&s.mutex),"wait all readiness");
        s.go=true;check(!t::condition_broadcast(&s.change),"release all workers");
        while(s.done<count)check(!t::condition_wait(&s.change,&s.mutex),"wait completions");
        check(s.total==count*10000&&!t::mutex_unlock(&s.mutex),"serialized exact increment");
        for(auto &w:workers){check(!t::thread_join(&w.thread)&&w.self_join_rejected&&!w.thread.active,"join once and reject self");check(t::thread_join(&w.thread)==EINVAL,"double join rejected");}
        check(!t::condition_destroy(&s.change)&&!t::mutex_destroy(&s.mutex),"destroy sync");
    }
    puts("Threading native ownership, wakeup, contention and exact join PASS");
}
