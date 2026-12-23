#pragma once
#include "veingine/script/native.hpp"

namespace veingine::script {

// All handles expire when the owning VM is destroyed. A released handle cannot
// be reused or accidentally invoke a later callback occupying the same slot.
struct ScriptRef {
    uint64_t vm_id;
    uint64_t generation;
    uint32_t slot;
};

// Capture an existing Lua function inside a protected native callback/task.
// On success the reference pins that function; output must be new storage.
// Capture may raise a Lua allocation error in the surrounding protected call.
ScriptStatus script_capture_ref(lua_State *state, int index, ScriptRef *out);
// Compile text chunk in the VM's policy, execute it and pin its returned function.
// Restricted callback assets snapshot registered globals at load time and copy
// the flat standard math/string/table libraries. Seal native modules separately
// before loading; later registrations require reloading existing callbacks.
ScriptStatus script_load_ref(ScriptVm *, const char *name, const char *source, size_t size, ScriptRef *out,
                             char *error, size_t capacity);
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

} // namespace veingine::script
