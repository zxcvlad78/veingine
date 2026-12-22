# Veingine scripting (LuaJIT)

`veingine/script.hpp` is independent of the game and has no knowledge of units,
simulation ticks, graphics, or game Lua APIs. The application owns the VM and
all native callback contexts. A VM has one owner thread; callbacks may not
reenter it, destroy it, or throw C++ exceptions through Lua. Native Lua C API
functions can use `script_native_context(state)` to read their registered
pointer. Contexts must remain valid while a closure can be reached.

- Set positive allocation, source-byte and instruction limits explicitly.
  Set a bounded reference capacity if callbacks need persistent handles (zero disables them).
- Register functions by their caller-supplied names and optional module.
  Existing names are not silently replaced.
- Load an in-memory text chunk, then invoke its named functions. Arguments and
  results use the Lua C API inside the protected frame. For callback references,
  table construction or custom data structures, use `script_protect`.
- Errors return a status and an optional caller-provided copied diagnostic.
  Syntax/bytecode rejection, budget exhaustion and allocator failure are
  separately reported. Every protected operation restores its original stack.
- The allocation cap counts successful allocations requested through LuaJIT's
  allocator plus the bounded native reference-slot metadata; it is not process RSS. Lua-created state can remain
  changed after an error; applications requiring atomicity must stage native
  commands and commit only after a successful call.

## Stable callback lifetime and native modules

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
  the instruction budget for each, and reports the number that ran successfully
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

## Restricted policy

This implementation intentionally provides a restricted VM, not an unrestricted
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

## Reproducible test

From repository root:

```sh
c++ -std=c++20 -Wall -Wextra -Wpedantic -Werror -Iengine/include \
  $(pkg-config --cflags luajit) engine/src/script.cpp engine/tests/script_test.cpp \
  $(pkg-config --libs luajit) -o /tmp/veingine_script_test
timeout 15 /tmp/veingine_script_test
```

LuaJIT C API: https://luajit.org/ext_c_api.html ; Lua 5.1 API:
https://www.lua.org/manual/5.1/manual.html .
