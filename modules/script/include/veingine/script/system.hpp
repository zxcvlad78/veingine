#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/schedule/system.hpp"
#include "veingine/script/reference.hpp"
namespace veingine::script {
// Borrowed asset handle to a pinned Lua function. Shared functions receive a
// generational Entity ID. Owner must retain asset until references are no longer used.
struct ScriptInstance {
    assets::AssetHandle callback;
    schedule::Phase phase = schedule::Phase::Update;
    int32_t order{};
    bool enabled = true;
};
ecs::EcsStatus script_register_component(ecs::EcsWorld *, ecs::EcsComponent *);
struct ScriptSystem;
struct ScriptStats {
    uint32_t invoked, skipped;
    size_t allocated_bytes;
};
// World, VM and server must outlive the system; callback_type must be
// registered with callback_asset_loader for this VM.
ScriptSystem *script_system_create(ecs::EcsWorld *, ecs::EcsComponent instance, script::ScriptVm *,
                                   uint32_t max_instances, const assets::AssetServer *,
                                   assets::AssetTypeId callback_type);
void script_system_destroy(ScriptSystem *);
ScriptStats script_system_stats(const ScriptSystem *);
// Stable (order, entity ID) snapshot, revalidate before each call. Function args:
// entity.index, entity.generation, delta seconds. No ECS data pointers cross Lua.
script::ScriptStatus script_system_run(ScriptSystem *, schedule::Phase, uint64_t delta_ns, char *error,
                                       size_t capacity);
// Compatible with schedule::SystemFn; register as owner-thread/exclusive, not parallel.
bool script_system_callback(ecs::EcsWorld *, const schedule::SystemFrame &, void *system);
const char *script_system_error(const ScriptSystem *);
} // namespace veingine::script
