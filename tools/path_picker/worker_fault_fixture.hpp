#pragma once
#if defined(VEINGINE_TEST_WORKER_FAULTS)
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
// Only these test executables link with --wrap; no fault hooks in production.
namespace worker_fault {
inline bool fail_start{},fail_join{};
template<typename Fn> bool aborts(Fn fn){
    const pid_t child=fork();
    if(child<0)return false;
    if(child==0){const rlimit limit{0,0};setrlimit(RLIMIT_CORE,&limit);fn();_exit(91);}
    int status{};pid_t result;do{result=waitpid(child,&status,0);}while(result<0&&errno==EINTR);
    return result==child&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGABRT;
}
}
extern "C" int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
extern "C" int __real_pthread_join(pthread_t,void **);
extern "C" int __wrap_pthread_create(pthread_t *thread,const pthread_attr_t *attr,void *(*fn)(void *),void *context){
    return worker_fault::fail_start?EAGAIN:__real_pthread_create(thread,attr,fn,context);
}
extern "C" int __wrap_pthread_join(pthread_t thread,void **result){
    return worker_fault::fail_join?EIO:__real_pthread_join(thread,result);
}
#endif
