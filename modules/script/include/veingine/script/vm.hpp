#pragma once
#include <stddef.h>
#include <stdint.h>

namespace veingine::script {

// A single-thread-owned LuaJIT state. Restricted policy is the default.
// VM must be destroyed by its creating thread, while that thread is alive.
// Wrong-thread status calls return SCRIPT_INVALID; destroy is a no-op and
// statistics return zero. Caller still synchronizes VM lifetime.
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
    // Aggregate units explicitly charged by native APIs during one protected
    // call. Zero disallows positive charges; existing unmetered APIs are
    // unchanged. The host chooses each API's conservative cost model.
    uint64_t native_work_per_call = 0;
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

ScriptVm *script_create(ScriptLimits limits, char *error, size_t error_capacity);
void script_destroy(ScriptVm *vm);
bool script_is_owner(const ScriptVm *vm);
bool script_is_restricted(const ScriptVm *vm);
size_t script_memory_used(const ScriptVm *vm);
size_t script_memory_peak(const ScriptVm *vm);

// Load a text chunk from caller-supplied bytes; errors are copied into optional storage.
ScriptStatus script_load(ScriptVm *vm, const char *name, const char *source, size_t size, char *error,
                         size_t error_capacity);

} // namespace veingine::script
