#include "veingine/loop/clock.hpp"
#include "clock_counter.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace veingine::loop {
namespace {
uint64_t frequency(){
    LARGE_INTEGER value{};
    return QueryPerformanceFrequency(&value)&&value.QuadPart>0?uint64_t(value.QuadPart):0;
}
HANDLE create_timer(){
#if defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
    // Available on Windows 10 1803+, and optional at build time with older SDKs.
    HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                       TIMER_MODIFY_STATE|SYNCHRONIZE);
    if(timer)return timer;
#endif
    // The ordinary synchronization timer may oversleep but never returns
    // success early: the caller always rechecks the same monotonic clock.
    return CreateWaitableTimerW(nullptr,FALSE,nullptr);
}
}
bool loop_monotonic_now(void *,uint64_t *out){
    if(!out)return false;
    // QPC frequency is fixed at system boot. C++ static initialization is
    // thread-safe; no mutable timer state, wall-clock time or global setting.
    static const uint64_t hz=frequency();
    LARGE_INTEGER counter{};
    return hz&&QueryPerformanceCounter(&counter)&&counter.QuadPart>=0&&
           detail::counter_ns(uint64_t(counter.QuadPart),hz,out);
}
bool loop_sleep_until(void *,uint64_t absolute_ns){
    uint64_t now{};
    if(!loop_monotonic_now(nullptr,&now))return false;
    if(now>=absolute_ns)return true;
    HANDLE timer=create_timer();
    if(!timer)return false;
    // Account for timer creation without sleeping against a stale timestamp.
    bool ok=loop_monotonic_now(nullptr,&now);
    while(ok&&now<absolute_ns){
        LARGE_INTEGER due{};
        due.QuadPart=-static_cast<LONGLONG>(detail::waitable_ticks(absolute_ns-now));
        if(!SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)||
           WaitForSingleObject(timer,INFINITE)!=WAIT_OBJECT_0||
           !loop_monotonic_now(nullptr,&now)){ok=false;break;}
    }
    // An explicit lifetime per sleep, including every failure path. Do not
    // leak per-thread handles or modify global multimedia timer resolution.
    const bool closed=CloseHandle(timer)!=FALSE;
    return ok&&closed;
}
} // namespace veingine::loop
