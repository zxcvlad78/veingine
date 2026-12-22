#pragma once
#include <stddef.h>
#include <stdint.h>

struct lua_State;

namespace veingine {

// A single-thread-owned LuaJIT state. Restricted policy is the default.
struct ScriptVm;
enum ScriptPolicy { SCRIPT_RESTRICTED, SCRIPT_TRUSTED };
struct ScriptLimits {
    size_t memory_bytes;
    size_t source_bytes;
    int instructions_per_call;
    uint32_t max_references = 0;
    // Restricted requires positive instruction budget; trusted requires zero.
    // Trusted has all standard LuaJIT capabilities and no instruction budget.
    ScriptPolicy policy = SCRIPT_RESTRICTED;
};

enum ScriptStatus {
    SCRIPT_OK,
    SCRIPT_INVALID,
    SCRIPT_MEMORY,
    SCRIPT_SYNTAX,
    SCRIPT_RUNTIME,
    SCRIPT_BUDGET,
    SCRIPT_REFERENCE_LIMIT
};

// All handles expire when the owning VM is destroyed. A released handle cannot
// be reused or accidentally invoke a later callback occupying the same slot.
struct ScriptRef {
    uint64_t vm_id;
    uint64_t generation;
    uint32_t slot;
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
ScriptStatus script_load(ScriptVm *vm, const char *name, const char *source, size_t size, char *error,
                         size_t error_capacity);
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

// Capture an existing Lua function inside a protected native callback/task.
// On success the reference pins that function; output must be new storage.
// Capture may raise a Lua allocation error in the surrounding protected call.
ScriptStatus script_capture_ref(lua_State *state, int index, ScriptRef *out);
ScriptStatus script_ref_global(ScriptVm *vm, const char *name, ScriptRef *out, char *error,
                               size_t error_capacity);
ScriptStatus script_release_ref(ScriptVm *vm, ScriptRef reference, char *error, size_t error_capacity);
ScriptStatus script_call_ref(ScriptVm *vm, ScriptRef reference, ScriptArguments arguments, int result_count,
                             ScriptResults results, void *user, char *error, size_t error_capacity);
uint32_t script_references_used(const ScriptVm *vm);

struct ScriptInvocation {
    ScriptRef reference;
    ScriptArguments arguments;
    int result_count;
    ScriptResults results;
    void *user;
};
// Invoke explicit caller order; each restricted callback receives a fresh budget.
// Stop at first error; completed reports preceding successful calls.
ScriptStatus script_call_refs(ScriptVm *vm, const ScriptInvocation *calls, size_t count, size_t *completed,
                              char *error, size_t error_capacity);

} // namespace veingine
