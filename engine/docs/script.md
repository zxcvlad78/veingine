# Veingine scripting (LuaJIT)

`veingine/script.hpp` is independent of the game and has no knowledge of units,
simulation ticks, graphics, or game Lua APIs. The application owns the VM and
all native callback contexts. A VM has one owner thread; callbacks may not
reenter it, destroy it, or throw C++ exceptions through Lua. Native Lua C API
functions can use `script_native_context(state)` to read their registered
pointer. Contexts must remain valid while a closure can be reached.

- Set positive allocation, source-byte and instruction limits explicitly.
- Register functions by their caller-supplied names and optional module.
  Existing names are not silently replaced.
- Load an in-memory text chunk, then invoke its named functions. Arguments and
  results use the Lua C API inside the protected frame. For callback references,
  table construction or custom data structures, use `script_protect`.
- Errors return a status and an optional caller-provided copied diagnostic.
  Syntax/bytecode rejection, budget exhaustion and allocator failure are
  separately reported. Every protected operation restores its original stack.
- The allocation cap counts successful allocations requested through LuaJIT's
  allocator, not host allocations or process RSS. Lua-created state can remain
  changed after an error; applications requiring atomicity must stage native
  commands and commit only after a successful call.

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
