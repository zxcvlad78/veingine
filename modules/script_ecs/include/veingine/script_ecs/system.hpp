#pragma once
#include "veingine/schedule/system.hpp"
#include "veingine/script/reference.hpp"
namespace veingine::script_ecs {
// Borrowed pinned Lua function. VM must remain live and ref must not be released
// while an instance uses it. Shared functions receive a generational Entity ID.
struct ScriptInstance {
    script::ScriptRef callback;
    schedule::Phase phase = schedule::Phase::Update;
    int32_t order{};
    bool enabled = true;
};
ecs::EcsStatus script_ecs_register(ecs::EcsWorld *, ecs::EcsComponent *);
struct ScriptSystem;
struct ScriptStats {
    uint32_t invoked, skipped;
    size_t allocated_bytes;
};
ScriptSystem *script_system_create(ecs::EcsWorld *, ecs::EcsComponent instance, script::ScriptVm *,
                                   uint32_t max_instances);
void script_system_destroy(ScriptSystem *);
ScriptStats script_system_stats(const ScriptSystem *);
// Stable (order, entity ID) snapshot, revalidate before each call. Function args:
// entity.index, entity.generation, delta seconds. No ECS data pointers cross Lua.
script::ScriptStatus script_system_run(ScriptSystem *, schedule::Phase, uint64_t delta_ns, char *error,
                                       size_t capacity);
// Compatible with schedule::SystemFn; register as owner-thread/exclusive, not parallel.
bool script_system_callback(ecs::EcsWorld *, const schedule::SystemFrame &, void *system);
const char *script_system_error(const ScriptSystem *);
} // namespace veingine::script_ecs
