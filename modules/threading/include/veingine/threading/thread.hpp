#pragma once
#include "veingine/threading/native.hpp"

namespace veingine::threading {
using ThreadFn=void *(*)(void *);
#if defined(_WIN32)
struct Thread {HANDLE handle;ThreadFn fn;void *context;ThreadId id;bool active;};
inline ThreadId current_thread(){return GetCurrentThreadId();}
inline bool same_thread(ThreadId a,ThreadId b){return a==b;}
inline void yield(){if(!SwitchToThread())Sleep(0);}
#else
struct Thread {pthread_t handle;bool active;};
inline ThreadId current_thread(){return pthread_self();}
inline bool same_thread(ThreadId a,ThreadId b){return pthread_equal(a,b)!=0;}
inline void yield(){sched_yield();}
#endif
// Explicit handle lifecycle; initialize Thread with {} and keep its address
// stable until successful join. No copying, detached thread or return-value
// ownership. Entry functions must not throw across the native thread boundary.
// Calls manipulating one handle are externally synchronized; self-join denied.
// Native thread IDs are valid for comparisons while the threads are alive.
int thread_start(Thread *,ThreadFn,void *context);
int thread_join(Thread *);
} // namespace veingine::threading
