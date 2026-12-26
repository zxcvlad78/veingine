#pragma once
#include "veingine/script/vm.hpp"

struct lua_State;

namespace veingine::script {

// Native code runs inside a protected Lua frame with an initially empty stack.
// The callback may use the Lua C API, but must not throw or reenter the VM.
using ScriptTask = void (*)(lua_State *, void *);
using ScriptNative = int (*)(lua_State *);
using ScriptArguments = int (*)(lua_State *, void *);
using ScriptResults = void (*)(lua_State *, int, void *);

// All calls leave the VM stack unchanged. Errors are copied into caller storage
// (optional), and the storage is cleared on success.
ScriptStatus script_protect(ScriptVm *vm, ScriptTask task, void *user, char *error, size_t error_capacity);

// module == nullptr installs a global. Native context is closure upvalue 1.
ScriptStatus script_register(ScriptVm *vm, const char *module, const char *name, ScriptNative native,
                             void *user, char *error, size_t error_capacity);
void *script_native_context(lua_State *state);
// Owner VM, active protected frame only. Charge before doing native work,
// including traversal/allocation. A failed charge must stop the operation.
// Exhaustion is sticky across nested lua_pcall and cannot be reset by Lua;
// the outer host call returns SCRIPT_BUDGET even if Lua catches the error.
// Zero limit denies positive charges; this is cooperative host accounting,
// not a CPU timer or automatic sandbox for arbitrary native code.
uint64_t script_native_work_limit(lua_State *state);
// Bound traversal of potentially sparse Lua containers by live VM allocation.
size_t script_native_memory_used(lua_State *state);
bool script_charge_native_work(lua_State *state, uint64_t units);
// Re-raise an error from a nested Lua protected call, with the original error
// object still on top. Call only AFTER releasing all native locks/borrows.
// Preserves native Lua allocation-error status at the outer protected call.
int script_rethrow_protected_error(lua_State *state,int status);
// In a restricted VM, seal a flat table of scalars/native functions before source.
// The resulting userdata supports field reads, not edits (including rawset).
ScriptStatus script_seal_module(ScriptVm *vm, const char *module, char *error, size_t error_capacity);
// Arguments pushes N values and returns N; results sees the requested number
// of results at indices 1..N. Callers must copy transient Lua data before return.
ScriptStatus script_call(ScriptVm *vm, const char *name, ScriptArguments arguments, int result_count,
                         ScriptResults results, void *user, char *error, size_t error_capacity);

} // namespace veingine::script
