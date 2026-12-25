#pragma once
#include "veingine/ecsdb/database.hpp"
struct lua_State;
namespace veingine::ecsdb {
// Reads a plain Lua table {component_key={field_key=value,...}, tag={}}.
// Defaults are supplied by the same native schema. Rejects unknown fields,
// coercions, embedded NUL, and inexact Lua integers; uint64 text is supported.
// Run inside a protected Lua frame; draft is reset on invalid input.
bool draft_read_lua(Draft *, lua_State *, int table,DraftDiagnostic *diagnostic=nullptr);
} // namespace veingine::ecsdb
