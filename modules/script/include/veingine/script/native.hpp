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
// In a restricted VM, seal a flat table of scalars/native functions before source.
// The resulting userdata supports field reads, not edits (including rawset).
ScriptStatus script_seal_module(ScriptVm *vm, const char *module, char *error, size_t error_capacity);
// Arguments pushes N values and returns N; results sees the requested number
// of results at indices 1..N. Callers must copy transient Lua data before return.
ScriptStatus script_call(ScriptVm *vm, const char *name, ScriptArguments arguments, int result_count,
                         ScriptResults results, void *user, char *error, size_t error_capacity);

} // namespace veingine::script
