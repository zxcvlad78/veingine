#pragma once
#include <stddef.h>

struct lua_State;

namespace veingine {

// A restricted, single-thread-owned LuaJIT state. Native callbacks are trusted.
struct ScriptVm;
struct ScriptLimits {
    size_t memory_bytes;
    size_t source_bytes;
    int instructions_per_call;
};

enum ScriptStatus {
    SCRIPT_OK,
    SCRIPT_INVALID,
    SCRIPT_MEMORY,
    SCRIPT_SYNTAX,
    SCRIPT_RUNTIME,
    SCRIPT_BUDGET
};

// Native code runs inside a protected Lua frame with an initially empty stack.
// The callback may use the Lua C API, but must not throw or reenter the VM.
using ScriptTask = void (*)(lua_State *, void *);
using ScriptNative = int (*)(lua_State *);
using ScriptArguments = int (*)(lua_State *, void *);
using ScriptResults = void (*)(lua_State *, int, void *);

ScriptVm *script_create(ScriptLimits limits, char *error, size_t error_capacity);
void script_destroy(ScriptVm *vm);
size_t script_memory_used(const ScriptVm *vm);
size_t script_memory_peak(const ScriptVm *vm);

// All calls leave the VM stack unchanged. Errors are copied into caller storage
// (optional), and the storage is cleared on success.
ScriptStatus script_protect(ScriptVm *vm, ScriptTask task, void *user, char *error, size_t error_capacity);
ScriptStatus script_load(ScriptVm *vm, const char *name, const char *source, size_t size,
                         char *error, size_t error_capacity);
// module == nullptr installs a global. Native context is closure upvalue 1.
ScriptStatus script_register(ScriptVm *vm, const char *module, const char *name, ScriptNative native,
                             void *user, char *error, size_t error_capacity);
void *script_native_context(lua_State *state);
// Arguments pushes N values and returns N; results sees the requested number
// of results at indices 1..N. Callers must copy transient Lua data before return.
ScriptStatus script_call(ScriptVm *vm, const char *name, ScriptArguments arguments,
                         int result_count, ScriptResults results, void *user,
                         char *error, size_t error_capacity);

}
