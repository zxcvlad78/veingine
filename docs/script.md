# Veingine scripting (LuaJIT)

The `veingine::script` module is independent of the game and has no knowledge of units,
simulation ticks, graphics, or game Lua APIs. The application owns the VM and
all native callback contexts. A VM has one owner thread; callbacks may not
reenter it, destroy it, or throw C++ exceptions through Lua. Public VM and
ScriptSystem entry points enforce the creation thread (`script_is_owner`);
foreign-thread requests reject before reading mutable VM/system state, queries
return zero and destruction is a no-op. The owner must still synchronize
lifetime against all outstanding callers. Raw `lua_State*` functions are only
for trusted native callbacks on that owner thread. ScriptSystem accepts a
callback AssetServer type only when both the schema token and loader context
match the exact VM; it must outlive the loader and ScriptSystem. Native Lua C API
functions can use `script_native_context(state)` to read their registered
pointer. Contexts must remain valid while a closure can be reached.

- Set positive allocation and source-byte limits explicitly. Restricted policy
  also requires a positive instruction limit; trusted policy requires zero.
  Set a bounded reference capacity if callbacks need persistent handles (zero disables them).
- Register functions by their caller-supplied names and optional module.
  Existing names are not silently replaced.
- Load an in-memory text chunk, then invoke its named functions. Arguments and
  results use the Lua C API inside the protected frame. For callback references,
  table construction or custom data structures, use `script_protect`.
- Errors return a status and an optional caller-provided copied diagnostic.
  Syntax/bytecode rejection, budget exhaustion and allocator failure are
  separately reported. Every protected operation restores the original owner
  stack. Initialization allocates and pins the protected C dispatcher once;
  later calls reuse it with `lua_pcall`, without allocating another closure
  per invocation. A native finalizer running during `lua_close` cannot reenter,
  capture a callback, or recursively destroy that VM; keep native callback
  contexts alive until destruction returns.
- The allocation cap counts successful allocations requested through LuaJIT's
  allocator plus the bounded native reference-slot metadata; it is not process RSS. Lua-created state can remain
  changed after an error; applications requiring atomicity must stage native
  commands and commit only after a successful call.

## Contents

- [Public headers](#public-headers)
- [Stable callback lifetime and native modules](#stable-callback-lifetime-and-native-modules)
- [Policy selection](#policy-selection)
- [Restricted policy](#restricted-policy)
- [Native work budgets](#native-work-budgets)
- [Reproducible test](#reproducible-test)
  - [Callback boundary benchmark](#callback-boundary-benchmark)
  - [Stabilization measurements (current Arch checkout, single logical CPU)](#stabilization-measurements-current-arch-checkout-single-logical-cpu)

## Public headers

All symbols live in `veingine::script`. Include only the API needed:
- `veingine/script/vm.hpp`: VM creation/destruction, policy, limits, status,
  memory accounting, source loading.
- `veingine/script/native.hpp`: protected native tasks, native registration,
  argument/result bridges, named invocation and restricted-module sealing.
- `veingine/script/reference.hpp`: persistent callback handles, reference
  capture/release, invocation and ordered batches (depends on native API).

## Stable callback lifetime and native modules

This section concerns C/C++ functions registered into a Lua VM. For explicit
trusted compiled libraries that use the shared ECSDB schema directly, see
[the separate native plugin contract](ecsdb.md#explicit-trusted-shared-library-loading).

- `script_capture_ref(state, 1, &ref)` pins an arbitrary Lua function received
  by a native function, including anonymous closures; call it only within the
  protected callback/task. `script_ref_global` is the protected named variant.
  Capture has no dependence on the global name after it succeeds.
- Replace direct application-side `luaL_ref` bookkeeping with `ScriptRef`.
  Keep callbacks in explicit registration order and invoke via
  `script_call_ref`, reusing the normal argument/result bridge. The bounded
  preallocated table and O(1) free list avoid searching or growing handles on
  hot calls. Release references with `script_release_ref`; closing the VM
  frees all of them. A released handle, a handle from another VM, or a handle
  from an already destroyed VM is rejected using VM identity and slot generation.
  Identity allocation uses GCC/Clang atomic builtins on the current toolchain.
- The capture is an explicit side effect: if the outer script fails after
  capturing a reference, the owner must release it along with other staged
  commands (or destroy the failed VM). A failed call does not automatically
  roll back script state.
- `script_call_refs` runs an explicit array of invocations in order, resets
  the instruction budget for each in restricted mode, and reports the number that ran successfully
  before the first failure. Calls after the failure never execute; successful
  earlier side effects are not reverted by the generic runtime.
- For a flat native API table, register functions and publish scalar fields
  via a protected host task, then call `script_seal_module` before loading any
  source. The resulting read-only userdata supports ordinary field lookup and
  prevents assignment and `rawset`. Nested mutable tables and metatables on
  the source table are rejected. Only named scalar values and native C
  functions are accepted. Do not retain or leak the original backing table to
  scripts. Mods can rebind their own global names; sealing protects the module
  object, not global variable names. Any native function that provides mutable
  data or mutates host state still represents an explicit trusted capability.

## Policy selection

The default `SCRIPT_RESTRICTED` is the appropriate mode for gameplay and
mods that need limited capabilities. It requires a positive instruction limit
and disables JIT so count hooks cannot be bypassed by compiled traces. Existing
aggregate initializers with three or four fields remain restricted.

Example explicit full-capability VM:

```cpp
using namespace veingine::script;
ScriptLimits limits{memory_bytes, source_bytes, 0, reference_capacity, SCRIPT_TRUSTED};
ScriptVm *vm = script_create(limits, error, error_capacity);
```

`SCRIPT_TRUSTED` enables LuaJIT compilation and opens its standard libraries,
including OS, I/O, package loading, debug, coroutines, FFI through `require`,
and script-controlled JIT options. The script can execute arbitrary code with
the privileges of the engine process, including process exit, arbitrary file
access and native code loading. Use only deliberately trusted local scripts.
It is not a security or resource isolation mode. A nonzero
`instructions_per_call` in trusted mode is rejected rather than ignored:
JIT-compiled work cannot be reliably budgeted by interpreter count hooks.
The engine does not install or remove hooks for trusted calls. Trusted scripts
may manage their own hooks or JIT state, and may deliberately loop forever.
They are not suitable for deterministic lockstep without a separate contract.

Both modes use protected Lua C API calls for Lua errors, cap tracked Lua
allocations plus native reference metadata, limit source bytes passed to
`script_load`, and retain explicit callback reference limits. Trusted FFI,
native libraries, JIT machine code allocation and other external process work
are not necessarily accounted for by the Lua allocator, and may circumvent
all resource limits. A loaded trusted script also has its own dynamic loaders,
so direct host source limits are not transitive. Protected calls do not catch
native crashes, process exits, infinite loops or arbitrary foreign code.
Trusted mode does not promise read-only module sealing (debug/FFI could bypass
it), and `script_seal_module` rejects trusted VMs. The generic native reference
capture helper accepts callbacks executing on the owner state's stack, not
independent Lua coroutine states.

## Restricted policy

This policy intentionally provides a restricted VM, not an unrestricted
LuaJIT shell. A narrow allowlist of base functions and the string/table/math
libraries is available, excluding dynamic code loading, bytecode, OS/file
access, FFI, package/require, debug, coroutines, metatable/environment access,
protected error-catching inside the mod, unordered iteration and random APIs.
JIT compilation is disabled to keep count hooks effective; instruction budgets
limit interpreted Lua execution, not time spent inside native C callbacks or
library functions (including pattern matching and sorting). Native registration
is a trusted capability grant. Treat this as a runtime capability restriction,
**not an OS security boundary**: run only trusted mods unless the host adds
process isolation, wall-clock enforcement, and further adversarial testing.

Execution is synchronous and in explicit call order. The host chooses ordered
data, seeded randomness if needed, callback registration order and fixed-tick
semantics. This is not a claim of deterministic floating-point or LuaJIT behavior
across architectures or versions. Do not iterate unordered native data or expose
wall-clock/environment-dependent results to lockstep simulation.

## Native work budgets

For the restricted ECSDB runtime query adapter, see [ECSDB live queries](ecsdb.md#restricted-luajit-runtime-queries).
Native code can use `script_native_memory_used(state)` to conservatively
bound traversal of a sparse Lua container, including empty/deleted slots.
A callback using nested `lua_pcall` must release all native locks/borrows
before propagating an error via `script_rethrow_protected_error`; this
preserves the outer allocation-error status instead of reporting a generic
runtime error. The original error object must remain on the Lua stack.


Since V185, `ScriptLimits::native_work_per_call` also bounds cooperative
native work, independently from the interpreted instruction counter.
Default zero rejects **positive metered charges**, not existing unmetered
APIs. A registered native callback must choose a conservative cost and
charge **before** doing the work:

```cpp
// Inside the trusted native callback, before traversal or allocation.
if (!veingine::script::script_charge_native_work(state, estimated_units))
    return luaL_error(state, "native work budget exceeded");
```

`script_native_work_limit(state)` exposes the configured cap inside a live
owner protected frame. Charges use checked subtraction, accumulate within
that frame, and reset per outer invocation; nested `lua_pcall` cannot reset
the failure latch. Even a caught exhaustion returns `SCRIPT_BUDGET` to the
host and suppresses successful result publication. A failed asset callback
load cannot retain a newly captured reference. Earlier committed side effects
are not rolled back; stage mutations when atomicity is required.
Native work limits apply only to APIs that explicitly charge them and are
not a process sandbox, wall-clock timeout or limit on arbitrary C code.
The ECSDB runtime Lua query adapter is a separate open roadmap item.

## Reproducible test

From the repository root, build the independently configurable module:

```sh
cmake -S modules/script -B out/standalone-script -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/standalone-script -j1
ctest --test-dir out/standalone-script -N
ctest --test-dir out/standalone-script --output-on-failure
```

The module's CMake target owns its dependencies (LuaJIT, schedule, assets and
algorithm), and registers VM, native-work budget and real ECS callback asset
tests. Latest measurements are in [progress](../PROGRESS.md).

### Callback boundary benchmark

```sh
c++ -O2 -std=c++20 -Wall -Wextra -Wpedantic -Werror -Imodules/script/include \
  $(pkg-config --cflags luajit) modules/script/src/script.cpp modules/script/tests/script_test.cpp \
  $(pkg-config --libs luajit) -pthread -o /tmp/veingine_script_test
timeout 15 /tmp/veingine_script_test --benchmark
```

Both modes invoke the same pinned closure 100,000 times after 10,000 warm-up
calls. Every call protects the Lua frame, marshals one integer argument and one
result, runs a 16-iteration arithmetic loop, and contributes to a verified
checksum. The reported duration is this specific single-threaded callback
workload, including C API overhead, not a game-frame or general Lua speed claim.

### Stabilization measurements (current Arch checkout, single logical CPU)

The pre-fix close regression reproduced a trusted Lua userdata finalizer
reentering the VM during destruction. The close state now rejects it; the test
also checks that no nested native task executes and callback capture fails.
Additional regressions reject oversized reference capacities and impossible
result stack sizes, and verify that 10,000 calls of a warmed empty pinned
function leave both tracked allocation and peak unchanged.

With the same optimized compiler flags and benchmark workload, three runs on
one logical CPU gave the following medians before and after dispatcher reuse:

| Policy | Before / 100k | After / 100k | Tracked peak before → after |
|---|---:|---:|---:|
| Restricted | 24.360 ms | 20.867 ms | 5,306,682 → 26,970 bytes |
| Trusted JIT | 11.508 ms | 8.690 ms | 5,318,766 → 38,718 bytes |

These are measured callback-boundary results, not process RSS or FPS. The
wrapper and regression executable also passed AddressSanitizer and
UndefinedBehaviorSanitizer with leak detection; the system-provided LuaJIT
library itself was not rebuilt with sanitizers.
