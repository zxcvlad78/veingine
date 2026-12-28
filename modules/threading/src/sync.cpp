#include "veingine/threading/sync.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
namespace veingine::threading {
int condition_init_monotonic(Condition *condition){
    if(!condition)return EINVAL;
#if defined(_WIN32) || defined(__APPLE__)
    return condition_init(condition);
#else
    pthread_condattr_t attr{};
    int error=pthread_condattr_init(&attr);
    if(error)return error;
    error=pthread_condattr_setclock(&attr,CLOCK_MONOTONIC);
    if(!error)error=pthread_cond_init(condition,&attr);
    const int cleanup=pthread_condattr_destroy(&attr);
    if(!error&&cleanup){
        require_sync(pthread_cond_destroy(condition),"threading");
        return cleanup;
    }
    return error;
#endif
}
int condition_wait_for(Condition *condition,Mutex *mutex,uint32_t milliseconds){
    if(!condition||!mutex||milliseconds==UINT32_MAX)return EINVAL;
#if defined(_WIN32)
    if(SleepConditionVariableSRW(condition,mutex,milliseconds,0))return 0;
    return GetLastError()==ERROR_TIMEOUT?ETIMEDOUT:EIO;
#elif defined(__APPLE__)
    const timespec duration{static_cast<time_t>(milliseconds/1000),
        static_cast<long>(milliseconds%1000)*1000000L};
    return pthread_cond_timedwait_relative_np(condition,mutex,&duration);
#else
    timespec deadline{};
    if(clock_gettime(CLOCK_MONOTONIC,&deadline)<0)return errno;
    const long ns=deadline.tv_nsec+static_cast<long>(milliseconds%1000)*1000000L;
    const uint64_t seconds=uint64_t(deadline.tv_sec)+milliseconds/1000+uint64_t(ns/1000000000L);
    const auto native=static_cast<time_t>(seconds);
    if(native<0||uint64_t(native)!=seconds)return EOVERFLOW;
    deadline={native,ns%1000000000L};
    return pthread_cond_timedwait(condition,mutex,&deadline);
#endif
}

[[noreturn]] void synchronization_failure(int error,const char *owner){
    fprintf(stderr,"veingine %s: native synchronization invariant failed (%d)\n",owner?owner:"threading",error);
    abort();
}
} // namespace veingine::threading
