#pragma once
#include <errno.h>
#include <stdint.h>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define VEINGINE_THREADING_UNDEFINE_LEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define VEINGINE_THREADING_UNDEFINE_NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef VEINGINE_THREADING_UNDEFINE_LEAN
#undef WIN32_LEAN_AND_MEAN
#undef VEINGINE_THREADING_UNDEFINE_LEAN
#endif
#ifdef VEINGINE_THREADING_UNDEFINE_NOMINMAX
#undef NOMINMAX
#undef VEINGINE_THREADING_UNDEFINE_NOMINMAX
#endif
#else
#include <pthread.h>
#include <sched.h>
#endif

namespace veingine::threading {
// Platform storage is native-sized and naturally aligned; no guessed opaque
// byte buffers or ABI-size constants. Keep native objects at stable addresses.
#if defined(_WIN32)
using ThreadId=DWORD;
using Mutex=SRWLOCK;
using Condition=CONDITION_VARIABLE;
#else
using ThreadId=pthread_t;
using Mutex=pthread_mutex_t;
using Condition=pthread_cond_t;
#endif
} // namespace veingine::threading
