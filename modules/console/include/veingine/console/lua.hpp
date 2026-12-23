#pragma once
#include "veingine/console/console.hpp"
#include "veingine/script/vm.hpp"
namespace veingine::console {
struct LuaConsole;
struct LuaConfig {
    script::ScriptLimits limits;
    size_t max_field_text_bytes;
    bool allow_local_eval; // false by default; never expose to a remote peer
};
// Owns a dedicated restricted VM with no world, filesystem or network natives.
// This is an instruction/memory-limited interpreter, not an OS sandbox.
LuaConsole *console_lua_create(LuaConfig,char *error,size_t capacity);
// Destroy the associated core Console first; it borrows callback storage.
void console_lua_destroy(LuaConsole *);
// Trusted local module loader supplies source bytes (e.g. AssetServer). Chunk
// returns a function(args) -> success boolean, optional message string. Arguments
// are exact canonical schema text (including u64; no lossy Lua double conversion).
// Descriptor metadata/schema are borrowed for both console lifetimes.
Status console_lua_register(LuaConsole *,Console *,const char *key,const char *help,const schema::Schema *,
                            uint64_t required,bool remember,const char *source,size_t length,char *error,size_t capacity);
// Explicitly local eval only. Source bytes and diagnostic bounded by config;
// console_print("text") writes to caller output during this call. No remote
// dispatch, arbitrary native/ECS mutation, FFI or system shell access.
script::ScriptStatus console_lua_eval(LuaConsole *,const char *source,size_t length,char *output,size_t capacity);
} // namespace veingine::console
