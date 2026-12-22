#include "veingine/script.hpp"

#include <stdlib.h>
#include <string.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
#include <luajit.h>
}

namespace veingine {

struct ScriptVm {
    lua_State *state;
    ScriptLimits limits;
    size_t used;
    size_t peak;
    bool busy;
    bool budget_hit;
    ScriptStatus load_status;
};

static void write_error(char *out, size_t capacity, const char *message) {
    if (!out || !capacity) return;
    size_t count = strlen(message);
    if (count >= capacity) count = capacity - 1;
    memcpy(out, message, count);
    out[count] = 0;
}

static void *allocate(void *user, void *pointer, size_t previous, size_t size) {
    auto *vm = static_cast<ScriptVm *>(user);
    if (!pointer) previous = 0;
    if (!size) {
        free(pointer);
        vm->used -= previous;
        return nullptr;
    }
    if (size > previous && size - previous > vm->limits.memory_bytes - vm->used)
        return nullptr;
    void *result = realloc(pointer, size);
    if (result) {
        vm->used = vm->used - previous + size;
        if (vm->used > vm->peak) vm->peak = vm->used;
    }
    return result;
}

static void instruction_hook(lua_State *state, lua_Debug *) {
    void *context = nullptr;
    lua_getallocf(state, &context);
    static_cast<ScriptVm *>(context)->budget_hit = true;
    luaL_error(state, "instruction budget exceeded");
}

static void open_library(lua_State *state, const char *name, lua_CFunction open) {
    lua_pushcfunction(state, open);
    lua_pushstring(state, name);
    lua_call(state, 1, 0);
}

static void remove_field(lua_State *state, const char *table, const char *key) {
    lua_getglobal(state, table);
    lua_pushnil(state);
    lua_setfield(state, -2, key);
    lua_pop(state, 1);
}

static void initialize(lua_State *state, void *) {
    // Whitelist base functions instead of granting all current/future globals.
    open_library(state, "", luaopen_base);
    const char *const allowed[] = {
        "assert", "error", "ipairs", "rawequal", "rawget", "rawset",
        "select", "tonumber", "type", "unpack", "_VERSION"
    };
    lua_newtable(state);
    for (const char *name : allowed) {
        lua_getglobal(state, name);
        lua_setfield(state, -2, name);
    }
    lua_pushvalue(state, -1);
    lua_setfield(state, -2, "_G");
    lua_replace(state, LUA_GLOBALSINDEX);
    open_library(state, LUA_TABLIBNAME, luaopen_table);
    open_library(state, LUA_STRLIBNAME, luaopen_string);
    open_library(state, LUA_MATHLIBNAME, luaopen_math);
    remove_field(state, LUA_STRLIBNAME, "dump");
    remove_field(state, LUA_TABLIBNAME, "foreach");
    remove_field(state, LUA_MATHLIBNAME, "random");
    remove_field(state, LUA_MATHLIBNAME, "randomseed");
    // Interpreted execution ensures the instruction hook cannot be bypassed
    // through compiled loops. The restricted environment exposes no jit API.
    if (!luaJIT_setmode(state, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF))
        luaL_error(state, "cannot disable JIT");
}

struct ProtectedTask {
    ScriptTask task;
    void *user;
};

static int protected_entry(lua_State *state) {
    auto *context = static_cast<ProtectedTask *>(lua_touserdata(state, 1));
    lua_settop(state, 0);
    context->task(state, context->user);
    return 0;
}

ScriptStatus script_protect(ScriptVm *vm, ScriptTask task, void *user, char *error, size_t capacity) {
    write_error(error, capacity, "");
    if (!vm || !task || vm->busy) {
        write_error(error, capacity, "invalid or reentrant script call");
        return SCRIPT_INVALID;
    }
    auto *state = vm->state;
    const int top = lua_gettop(state);
    vm->busy = true;
    vm->budget_hit = false;
    vm->load_status = SCRIPT_OK;
    ProtectedTask context{task, user};
    lua_sethook(state, instruction_hook, LUA_MASKCOUNT, vm->limits.instructions_per_call);
    const int result = lua_cpcall(state, protected_entry, &context);
    lua_sethook(state, nullptr, 0, 0);
    ScriptStatus status = SCRIPT_OK;
    if (result) {
        const char *message = lua_type(state, -1) == LUA_TSTRING ? lua_tostring(state, -1) : "Lua error (non-string)";
        write_error(error, capacity, message);
        if (vm->budget_hit) status = SCRIPT_BUDGET;
        else if (result == LUA_ERRMEM) status = SCRIPT_MEMORY;
        else if (vm->load_status != SCRIPT_OK) status = vm->load_status;
        else status = SCRIPT_RUNTIME;
    }
    lua_settop(state, top);
    vm->busy = false;
    return status;
}

ScriptVm *script_create(ScriptLimits limits, char *error, size_t capacity) {
    write_error(error, capacity, "");
    if (!limits.memory_bytes || !limits.source_bytes || limits.instructions_per_call <= 0) {
        write_error(error, capacity, "invalid script limits");
        return nullptr;
    }
    auto *vm = static_cast<ScriptVm *>(calloc(1, sizeof(ScriptVm)));
    if (!vm) {
        write_error(error, capacity, "script state allocation failed");
        return nullptr;
    }
    vm->limits = limits;
    vm->state = lua_newstate(allocate, vm);
    if (!vm->state) {
        free(vm);
        write_error(error, capacity, "Lua state allocation failed");
        return nullptr;
    }
    if (script_protect(vm, initialize, nullptr, error, capacity) != SCRIPT_OK) {
        script_destroy(vm);
        return nullptr;
    }
    return vm;
}

void script_destroy(ScriptVm *vm) {
    if (!vm || vm->busy) return;
    lua_close(vm->state);
    free(vm);
}

size_t script_memory_used(const ScriptVm *vm) { return vm ? vm->used : 0; }
size_t script_memory_peak(const ScriptVm *vm) { return vm ? vm->peak : 0; }

struct LoadContext {
    ScriptVm *vm;
    const char *name;
    const char *source;
    size_t size;
};

static void load_source(lua_State *state, void *user) {
    auto *load = static_cast<LoadContext *>(user);
    const int status = luaL_loadbufferx(state, load->source, load->size, load->name, "t");
    if (status) {
        load->vm->load_status = status == LUA_ERRMEM ? SCRIPT_MEMORY : SCRIPT_SYNTAX;
        lua_error(state);
    }
    lua_call(state, 0, 0);
}

ScriptStatus script_load(ScriptVm *vm, const char *name, const char *source, size_t size,
                         char *error, size_t capacity) {
    if (!vm || !name || !source || size > vm->limits.source_bytes) {
        write_error(error, capacity, "invalid or oversized script source");
        return SCRIPT_INVALID;
    }
    LoadContext context{vm, name, source, size};
    return script_protect(vm, load_source, &context, error, capacity);
}

struct RegisterContext {
    const char *module;
    const char *name;
    ScriptNative native;
    void *user;
};

static void register_native(lua_State *state, void *user) {
    auto *context = static_cast<RegisterContext *>(user);
    int target = LUA_GLOBALSINDEX;
    if (context->module) {
        lua_pushstring(state, context->module);
        lua_rawget(state, LUA_GLOBALSINDEX);
        if (lua_isnil(state, -1)) {
            lua_pop(state, 1);
            lua_newtable(state);
            lua_pushstring(state, context->module);
            lua_pushvalue(state, -2);
            lua_rawset(state, LUA_GLOBALSINDEX);
        } else if (!lua_istable(state, -1)) {
            luaL_error(state, "native module name is not a table");
        }
        target = lua_gettop(state);
    }
    lua_pushstring(state, context->name);
    lua_rawget(state, target);
    if (!lua_isnil(state, -1))
        luaL_error(state, "native function name already in use");
    lua_pop(state, 1);
    lua_pushstring(state, context->name);
    lua_pushlightuserdata(state, context->user);
    lua_pushcclosure(state, context->native, 1);
    lua_rawset(state, target);
}

ScriptStatus script_register(ScriptVm *vm, const char *module, const char *name, ScriptNative native,
                             void *user, char *error, size_t capacity) {
    if (!name || !*name || !native || (module && !*module)) {
        write_error(error, capacity, "invalid native function registration");
        return SCRIPT_INVALID;
    }
    RegisterContext context{module, name, native, user};
    return script_protect(vm, register_native, &context, error, capacity);
}

void *script_native_context(lua_State *state) {
    return lua_touserdata(state, lua_upvalueindex(1));
}

struct CallContext {
    const char *name;
    ScriptArguments arguments;
    int result_count;
    ScriptResults results;
    void *user;
};

static void call_global(lua_State *state, void *user) {
    auto *call = static_cast<CallContext *>(user);
    lua_pushstring(state, call->name);
    lua_rawget(state, LUA_GLOBALSINDEX);
    if (!lua_isfunction(state, -1))
        luaL_error(state, "script global is not a function");
    int count = call->arguments ? call->arguments(state, call->user) : 0;
    if (count < 0 || count != lua_gettop(state) - 1)
        luaL_error(state, "invalid script argument count");
    if (!lua_checkstack(state, call->result_count))
        luaL_error(state, "insufficient Lua result stack");
    lua_call(state, count, call->result_count);
    if (call->results) call->results(state, call->result_count, call->user);
}

ScriptStatus script_call(ScriptVm *vm, const char *name, ScriptArguments arguments,
                         int result_count, ScriptResults results, void *user,
                         char *error, size_t capacity) {
    if (!name || !*name || result_count < 0) {
        write_error(error, capacity, "invalid script call");
        return SCRIPT_INVALID;
    }
    CallContext context{name, arguments, result_count, results, user};
    return script_protect(vm, call_global, &context, error, capacity);
}

}
