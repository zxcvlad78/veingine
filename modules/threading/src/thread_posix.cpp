#include "veingine/threading/thread.hpp"
namespace veingine::threading {
int thread_start(Thread *t,ThreadFn fn,void *context){
    if(!t||!fn)return EINVAL;
    if(t->active)return EBUSY;
    pthread_t handle{};
    const int error=pthread_create(&handle,nullptr,fn,context);
    if(!error){t->handle=handle;t->active=true;}
    return error;
}
int thread_join(Thread *t){
    if(!t||!t->active)return EINVAL;
    if(same_thread(t->handle,current_thread()))return EDEADLK;
    const int error=pthread_join(t->handle,nullptr);
    if(!error)*t={};
    return error;
}
} // namespace veingine::threading
