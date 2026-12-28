#pragma once
#include "veingine/threading/native.hpp"

// Native constant initializer for a process-lifetime mutex. Use directly at
// declaration (constinit Mutex x = VEINGINE_THREADING_MUTEX_INITIALIZER).
// Never copy an initialized mutex or call mutex_init on it again.
#if defined(_WIN32)
#define VEINGINE_THREADING_MUTEX_INITIALIZER SRWLOCK_INIT
#else
#define VEINGINE_THREADING_MUTEX_INITIALIZER PTHREAD_MUTEX_INITIALIZER
#endif

namespace veingine::threading {
// Non-recursive exclusive mutex and condition variable. Callers keep both
// objects at stable addresses, hold the associated lock while waiting, and
// recheck their own predicate after waking. Destroy only when no users remain.
#if defined(_WIN32)
inline int mutex_init(Mutex *m){if(!m)return EINVAL;InitializeSRWLock(m);return 0;}
inline int mutex_destroy(Mutex *m){return m?0:EINVAL;}
inline int mutex_lock(Mutex *m){if(!m)return EINVAL;AcquireSRWLockExclusive(m);return 0;}
inline int mutex_unlock(Mutex *m){if(!m)return EINVAL;ReleaseSRWLockExclusive(m);return 0;}
inline int condition_init(Condition *c){if(!c)return EINVAL;InitializeConditionVariable(c);return 0;}
inline int condition_destroy(Condition *c){return c?0:EINVAL;}
inline int condition_wait(Condition *c,Mutex *m){if(!c||!m)return EINVAL;return SleepConditionVariableSRW(c,m,INFINITE,0)?0:EIO;}
inline int condition_signal(Condition *c){if(!c)return EINVAL;WakeConditionVariable(c);return 0;}
inline int condition_broadcast(Condition *c){if(!c)return EINVAL;WakeAllConditionVariable(c);return 0;}
#else
inline int mutex_init(Mutex *m){return m?pthread_mutex_init(m,nullptr):EINVAL;}
inline int mutex_destroy(Mutex *m){return m?pthread_mutex_destroy(m):EINVAL;}
inline int mutex_lock(Mutex *m){return m?pthread_mutex_lock(m):EINVAL;}
inline int mutex_unlock(Mutex *m){return m?pthread_mutex_unlock(m):EINVAL;}
inline int condition_init(Condition *c){return c?pthread_cond_init(c,nullptr):EINVAL;}
inline int condition_destroy(Condition *c){return c?pthread_cond_destroy(c):EINVAL;}
inline int condition_wait(Condition *c,Mutex *m){return c&&m?pthread_cond_wait(c,m):EINVAL;}
inline int condition_signal(Condition *c){return c?pthread_cond_signal(c):EINVAL;}
inline int condition_broadcast(Condition *c){return c?pthread_cond_broadcast(c):EINVAL;}
#endif
// Timed conditions use the native monotonic clock where it is required by
// the backend. The wait is a single relative wait: callers own the predicate
// and overall deadline, and must handle spurious wakeups. UINT32_MAX is
// reserved for infinite native Windows waits and is not accepted here.
// Returns ETIMEDOUT on expiration; the mutex is reacquired before return.
int condition_init_monotonic(Condition *);
int condition_wait_for(Condition *,Mutex *,uint32_t milliseconds);
// Use after an invariant-protected operation when its failure leaves no
// safe synchronization or ownership state to continue with. Recoverable
// errors must instead be propagated before committing dependent work.
[[noreturn]] void synchronization_failure(int error,const char *owner);
inline void require_sync(int error,const char *owner){if(error)synchronization_failure(error,owner);}
} // namespace veingine::threading
