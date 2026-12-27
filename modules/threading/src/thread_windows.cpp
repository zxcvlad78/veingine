#include "veingine/threading/thread.hpp"
#include <process.h>
namespace veingine::threading {
namespace {
unsigned __stdcall entry(void *opaque){
    auto *t=static_cast<Thread *>(opaque);
    t->fn(t->context);
    return 0;
}
}
int thread_start(Thread *t,ThreadFn fn,void *context){
    if(!t||!fn)return EINVAL;
    if(t->active)return EBUSY;
    t->fn=fn;t->context=context;
    unsigned id{};
    const uintptr_t handle=_beginthreadex(nullptr,0,entry,t,0,&id);
    if(!handle){const int error=errno;*t={};return error?error:EAGAIN;}
    t->handle=reinterpret_cast<HANDLE>(handle);t->id=id;t->active=true;
    return 0;
}
int thread_join(Thread *t){
    if(!t||!t->active)return EINVAL;
    // A terminated Windows thread's ID may be recycled before its handle
    // is joined. Inspect the handle first instead of treating a reused ID
    // as a live self-join. The caller's own ID cannot change during this call.
    const DWORD state=WaitForSingleObject(t->handle,0);
    if(state==WAIT_TIMEOUT){
        if(same_thread(t->id,current_thread()))return EDEADLK;
        if(WaitForSingleObject(t->handle,INFINITE)!=WAIT_OBJECT_0)return EIO;
    }else if(state!=WAIT_OBJECT_0)return EIO;
    if(!CloseHandle(t->handle))return EIO;
    *t={};return 0;
}
} // namespace veingine::threading
