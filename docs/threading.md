# Native threading primitives

`veingine::threading` is an independent low-level C++20 module, without ECS,
SDL or the job scheduler. It owns native thread creation, identity, join,
exclusive non-recursive mutexes and condition variables. Jobs and AssetServer
use it while retaining their own queues, dispatch and publication policies.
PathPicker and Viewer use the same checked native Thread ownership and
release/acquire completion word; ordinary startup errors return, consuming
join errors stop before freeing worker-visible storage. Other consumers
are migrated separately; this is not a full Windows engine port.

## Ownership

- See [`thread.hpp`](../modules/threading/include/veingine/threading/thread.hpp)
  for `Thread`, `ThreadFn`, `thread_start`, `thread_join`, `current_thread`,
  `same_thread`, `yield`. Initialize a Thread with `{}`; keep the object,
  callback and context at stable addresses until a successful join. Never
  copy, move or detach an active Thread. Entry function returns without
  throwing across the native thread boundary; its opaque return value is
  ignored. Handle operations require external synchronization. Duplicate
  start, invalid join and live self-join fail. A successful join consumes
  the handle; a native join error retains it for retry. Thread identity is
  meant for live threads, not persistent identity after a thread exits.
- See [`sync.hpp`](../modules/threading/include/veingine/threading/sync.hpp)
  for Mutex and Condition. VEINGINE_THREADING_MUTEX_INITIALIZER declares
  a constinit process-lifetime mutex directly using its native initializer
  for managed hostfxr and Jolt global runtime ownership;
  never copy or reinitialize it. Initialize dynamic objects before use, acquire/release from the
  owning thread, hold the associated non-recursive mutex during a wait,
  and always recheck the caller-owned predicate after a wake. Destroy only
  when no users or waiters remain. There is no recursive, timed or shared-
  ownership lock API in this stage. Null input is rejected; caller misuse
  of native uninitialized/destroyed objects is not recoverable validation.
- [`native.hpp`](../modules/threading/include/veingine/threading/native.hpp)
  defines real platform storage types. No guessed buffer size/alignment,
  heap wrapper per mutex or per-dispatch allocation. Status is errno-style
  (POSIX code where available, mapped Windows operation errors otherwise).
  `require_sync(error, owner)` is a shared diagnosed fail-stop for an
  unrecoverable native synchronization/ownership invariant; it is not a
  substitute for returning ordinary recoverable resource-acquisition errors.
  Jobs first locks and join retry remain explicitly recoverable; consuming
  AssetServer teardown must not free live-worker resources on failed join.

- [`atomic.hpp`](../modules/threading/include/veingine/threading/atomic.hpp)
  provides naturally aligned mutable uint64_t/AtomicWord32 relaxed load,
  strong CAS and subtraction, plus 32-bit acquire load/CAS (relaxed failure)/release store and 64-bit
  acq_rel subtraction returning the new count,
  with the same expected-value update on failure. POSIX requires native
  lock-free 64-bit atomics; Windows uses InterlockedCompareExchange64
  (stronger than relaxed, including the load's same-value CAS). No heap or
  mutex added. The exact native word storage on Windows is LONG (no cast
  from a same-width unrelated C++ type); functions expose unsigned bits.
  Initialize before sharing; use only atomic operations concurrently.
  Relaxed operations do not publish unrelated data. Acquire/release word
  operations provide publication semantics; AssetServer uses them for
  cancellation, relaxed arithmetic for its payload budget. Fog scratch uses
  acquire CAS/release store. TLS uses relaxed retain and acq_rel release;
  caller must own a live reference. These operations do not create or
  authenticate object ownership by themselves.

Windows uses CRT [`_beginthreadex`](https://learn.microsoft.com/cpp/c-runtime-library/reference/beginthread-beginthreadex)
so thread return performs CRT cleanup; the owner explicitly waits and
closes the native handle. Windows can reuse a finished thread ID before a
handle is joined, so join first checks the handle's signaled state before
applying the live self-join check. Callback/context remain in the native
Thread object during creation; no heap-allocated trampoline argument.
[`SleepConditionVariableSRW`](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleepconditionvariablesrw)
uses the exclusive SRW lock and permits spurious wakes, hence the predicate
loop contract. POSIX uses actual native pthread operations; no custom spin
lock or duplicated scheduler. Linux x64 Thread is 16 bytes vs 8 bytes for
the native pthread handle, an 8-byte ownership cost per persistent worker.

## Test and use

```sh
cmake -S modules/threading -B build-thread -DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build-thread --config Release --parallel 2
ctest --test-dir build-thread -C Release --output-on-failure
```

Link `veingine::threading` from the independent project or installed SDK.
Test covers actual simultaneous workers, predicate waits, exact increments,
readiness/completion, fast-exit/reused handles, invalid/duplicate/self join.
Linux real runtime and Windows x64 MinGW cross compile are verified; native
Windows/macOS runtime still pending GitHub CI, not inferred from linking.


## Monotonic timed condition waits

condition_init_monotonic initializes a native condition for
condition_wait_for(condition, mutex, milliseconds). The caller holds the
mutex and owns the predicate and overall deadline; this function performs
one relative wait, may wake spuriously and returns ETIMEDOUT on native
expiration. UINT32_MAX is reserved, not an accepted finite duration.
Linux uses CLOCK_MONOTONIC with pthread condition attributes; Windows
uses native relative condition wait and macOS the native relative pthread
wait (those native platforms have not been runtime-tested here).
AssetServer uses a distinct completion condition and only signals it
when an owner is actually waiting.
