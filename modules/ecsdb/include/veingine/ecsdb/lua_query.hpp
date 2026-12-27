#pragma once
#include "veingine/ecsdb/database.hpp"
#include "veingine/script/reference.hpp"

namespace veingine::ecsdb {
// Synchronous read-only runtime query for a restricted owner-thread VM.
// All scratch is VM-owned and counted against both limits. No native world
// or component pointer crosses into Lua. Both db and VM must outlive the
// unrevoked binding, and the world must remain exclusive to its owner.
struct LuaQueryLimits {uint32_t batch_rows,max_rows;size_t max_scratch_bytes;};
struct LuaQueryBinding {script::ScriptRef revoke{};size_t allocated_bytes{};};
// Installs a native closure in a previously unused global. The closure
// capability is immutable; Lua may change its own environment variable.
// Bind before loading callback assets; an existing callback environment is
// unchanged. One private ScriptRef is reserved for host revocation.
// out must be zero-initialized; never release its private ref directly.
// Lua: count,stopped = query(required,excluded,projection,visitor)
// Filters are plain dense arrays of schema keys (nil means empty).
// Projection is one required schema key or nil. Visitor(count,entity,field)
// returns nil/true to continue, false to stop. entity(i) -> index,generation;
// field(i,key) -> number, boolean or string (i64/u64 exact decimal strings).
// Accessors expire after each batch, including exceptions; identities are
// world-local read-only values. No callback/borrow escapes. If query fails
// after earlier callbacks, Lua-local side effects are not rolled back; ECS
// values/structure remain read-only. Work is metered conservatively.
script::ScriptStatus lua_query_bind(script::ScriptVm *,const char *name,const Database *,
    LuaQueryLimits,LuaQueryBinding *out,char *error,size_t capacity);
// Explicit host-scoped projected query. Every grant allows presence filters;
// its reflected field keys authorize projection unless all_fields is set.
// Empty list with all_fields=false means filter only. The scope component must
// be granted and explicitly included in every required filter. Host owns
// membership; never expose this as automatic network authorization.
struct LuaQueryGrant {const char *component;const char *const *fields;uint32_t field_count;bool all_fields;};
struct LuaQueryScope {
    const LuaQueryGrant *grants;uint32_t grant_count;const char *required_scope;
    uint32_t max_columns,max_fields;
};
// Same query callback/lifetime, but projection is nil or a map
// {component=true (whole), component={"field",...}}. field(row,component,key).
// Actual batch size shrinks to fit the fixed cap. The allocated_bytes output
// describes the initial VM-owned metadata/scratch; adaptive wire scratch is
// separately bounded by the same max_scratch_bytes for reachable scratch.
// Unreachable old wire userdata remains VM-accounted until collection.
script::ScriptStatus lua_query_bind_scoped(script::ScriptVm *,const char *name,const Database *,
    LuaQueryLimits,const LuaQueryScope &,LuaQueryBinding *out,char *error,size_t capacity);
// Revoke before destroying the registry/world. Removes its own unchanged global
// so the owner can bind a new registry at the same name. Captured Lua closures now
// reject use; their bounded userdata may remain live until Lua collects them.
// A failed host call must be retried before destroying the borrowed db.
script::ScriptStatus lua_query_revoke(script::ScriptVm *,LuaQueryBinding *,char *error,size_t capacity);
} // namespace veingine::ecsdb
