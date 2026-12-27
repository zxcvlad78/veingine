#include "veingine/script/native.hpp"
#include "veingine/algorithm/identity.hpp"
#include "veingine/script/reference.hpp"
#include "veingine/script/vm.hpp"

#include <limits.h>
#include "veingine/threading/thread.hpp"
#include <stdlib.h>
#include <string.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <luajit.h>
#include <lualib.h>
}

namespace veingine::script {

struct ReferenceSlot {
    uint64_t generation;
    uint32_t next;
    bool active;
};

static char references_key;
// Allocate a non-repeating process-local VM identity even across independent
// owner threads. A recycled malloc address must never revive an old handle.
static uint64_t next_vm_id;
static constexpr uint32_t no_slot = UINT32_MAX;

enum BudgetFailure : uint8_t { BUDGET_NONE, BUDGET_INSTRUCTIONS, BUDGET_NATIVE_WORK };

struct ScriptVm {
    lua_State *state;
    threading::ThreadId owner;
    uint64_t id;
    ScriptLimits limits;
    size_t used;
    size_t peak;
    bool busy;
    bool closing;
    bool loaded;
    bool dispatcher_ready;
    int dispatcher_ref;
    ScriptTask active_task;
    void *active_user;
    BudgetFailure budget_failure;
    uint64_t native_work_remaining;
    ScriptStatus load_status;
    ReferenceSlot *references;
    uint32_t free_slot;
    uint32_t active_references;
};

bool script_is_owner(const ScriptVm *vm) { return vm && threading::same_thread(vm->owner, threading::current_thread()); }
bool script_is_restricted(const ScriptVm *vm) { return script_is_owner(vm)&&vm->limits.policy==SCRIPT_RESTRICTED; }

static void write_error(char *out, size_t capacity, const char *message) {
    if (!out || !capacity)
        return;
    size_t count = strlen(message);
    if (count >= capacity)
        count = capacity - 1;
    memcpy(out, message, count);
    out[count] = 0;
}

static void *allocate(void *user, void *pointer, size_t previous, size_t size) {
    auto *vm = static_cast<ScriptVm *>(user);
    if (!pointer)
        previous = 0;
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
        if (vm->used > vm->peak)
            vm->peak = vm->used;
    }
    return result;
}

// Inspect only a native callback's live state, never a borrowed state on
// another thread. Verify the allocator before interpreting its context.
static ScriptVm *active_vm(lua_State *state) {
    if (!state)
        return nullptr;
    void *context = nullptr;
    if (lua_getallocf(state, &context) != allocate || !context)
        return nullptr;
    auto *vm = static_cast<ScriptVm *>(context);
    return script_is_owner(vm) && vm->busy && !vm->closing && vm->state == state ? vm : nullptr;
}

uint64_t script_native_work_limit(lua_State *state) {
    const auto *vm = active_vm(state);
    return vm ? vm->limits.native_work_per_call : 0;
}

size_t script_native_memory_used(lua_State *state) {
    const auto *vm = active_vm(state);
    return vm ? vm->used : 0;
}

bool script_charge_native_work(lua_State *state, uint64_t units) {
    auto *vm = active_vm(state);
    if (!vm || vm->budget_failure != BUDGET_NONE)
        return false;
    if (units > vm->native_work_remaining) {
        vm->budget_failure = BUDGET_NATIVE_WORK;
        return false;
    }
    vm->native_work_remaining -= units;
    return true;
}

int script_rethrow_protected_error(lua_State *state,int status) {
    auto *vm=active_vm(state);
    if(vm&&status==LUA_ERRMEM)vm->load_status=SCRIPT_MEMORY;
    return lua_error(state);
}

static void instruction_hook(lua_State *state, lua_Debug *) {
    void *context = nullptr;
    lua_getallocf(state, &context);
    static_cast<ScriptVm *>(context)->budget_failure = BUDGET_INSTRUCTIONS;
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

static void reference_table(lua_State *state) {
    lua_pushlightuserdata(state, &references_key);
    lua_rawget(state, LUA_REGISTRYINDEX);
}

static void initialize_environment(lua_State *state, void *user) {
    auto *vm = static_cast<ScriptVm *>(user);
    if (vm->limits.max_references) {
        lua_pushlightuserdata(state, &references_key);
        lua_createtable(state, static_cast<int>(vm->limits.max_references), 0);
        lua_rawset(state, LUA_REGISTRYINDEX);
    }
    if (vm->limits.policy == SCRIPT_TRUSTED) {
        luaL_openlibs(state);
        if (!luaJIT_setmode(state, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_ON))
            luaL_error(state, "cannot enable JIT");
        return;
    }
    // Whitelist base functions instead of granting all current/future globals.
    open_library(state, "", luaopen_base);
    const char *const allowed[] = {"assert", "error",    "ipairs", "rawequal", "rawget",  "rawset",
                                   "select", "tonumber", "type",   "unpack",   "_VERSION"};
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

static int protected_entry(lua_State *state) {
    void *context = nullptr;
    lua_getallocf(state, &context);
    auto *vm = static_cast<ScriptVm *>(context);
    lua_settop(state, 0);
    vm->active_task(state, vm->active_user);
    return 0;
}

static void release_bootstrap_ref(lua_State *state, void *user) {
    auto *vm = static_cast<ScriptVm *>(user);
    luaL_unref(state, LUA_REGISTRYINDEX, vm->dispatcher_ref);
    vm->dispatcher_ref = LUA_NOREF;
}

static void initialize(lua_State *state, void *user) {
    auto *vm = static_cast<ScriptVm *>(user);
    initialize_environment(state, user);
    // Construct the reusable C dispatcher inside the protected initial call.
    lua_pushcfunction(state, protected_entry);
    vm->dispatcher_ref = luaL_ref(state, LUA_REGISTRYINDEX);
}

ScriptStatus script_protect(ScriptVm *vm, ScriptTask task, void *user, char *error, size_t capacity) {
    write_error(error, capacity, "");
    if (!script_is_owner(vm) || !task || vm->busy) {
        write_error(error, capacity, "invalid, non-owner or reentrant script call");
        return SCRIPT_INVALID;
    }
    auto *state = vm->state;
    const int top = lua_gettop(state);
    vm->busy = true;
    vm->budget_failure = BUDGET_NONE;
    vm->native_work_remaining = vm->limits.native_work_per_call;
    vm->load_status = SCRIPT_OK;
    vm->active_task = task;
    vm->active_user = user;
    const bool restricted = vm->limits.policy == SCRIPT_RESTRICTED;
    if (restricted)
        lua_sethook(state, instruction_hook, LUA_MASKCOUNT, vm->limits.instructions_per_call);
    // The owner stack permanently pins one dispatcher, and this outer frame
    // has at least Lua's initial stack capacity. Copying that existing value
    // does not allocate or run code outside the protected call. Bootstrap is
    // the only lua_cpcall (which otherwise allocates a C closure each time).
    int result;
    if (vm->dispatcher_ready) {
        lua_pushvalue(state, 1);
        result = lua_pcall(state, 0, 0, 0);
    } else {
        result = lua_cpcall(state, protected_entry, nullptr);
    }
    if (restricted)
        lua_sethook(state, nullptr, 0, 0);
    ScriptStatus status = SCRIPT_OK;
    if (vm->budget_failure != BUDGET_NONE) {
        write_error(error, capacity, vm->budget_failure == BUDGET_INSTRUCTIONS
                                         ? "instruction budget exceeded"
                                         : "native work budget exceeded");
        status = SCRIPT_BUDGET;
    } else if (result) {
        const char *message =
            lua_type(state, -1) == LUA_TSTRING ? lua_tostring(state, -1) : "Lua error (non-string)";
        write_error(error, capacity, message);
        if (result == LUA_ERRMEM)
            status = SCRIPT_MEMORY;
        else if (vm->load_status != SCRIPT_OK)
            status = vm->load_status;
        else
            status = SCRIPT_RUNTIME;
    }
    lua_settop(state, top);
    vm->active_task = nullptr;
    vm->active_user = nullptr;
    vm->busy = false;
    return status;
}

ScriptVm *script_create(ScriptLimits limits, char *error, size_t capacity) {
    write_error(error, capacity, "");
    if (!limits.memory_bytes || !limits.source_bytes ||
        (limits.policy != SCRIPT_RESTRICTED && limits.policy != SCRIPT_TRUSTED) ||
        (limits.policy == SCRIPT_RESTRICTED && limits.instructions_per_call <= 0) ||
        (limits.policy == SCRIPT_TRUSTED && limits.instructions_per_call != 0) ||
        limits.max_references >= static_cast<uint32_t>(INT_MAX) ||
        limits.max_references > limits.memory_bytes / sizeof(ReferenceSlot)) {
        write_error(error, capacity, "invalid script limits");
        return nullptr;
    }
    auto *vm = static_cast<ScriptVm *>(calloc(1, sizeof(ScriptVm)));
    if (!vm) {
        write_error(error, capacity, "script state allocation failed");
        return nullptr;
    }
    vm->owner = threading::current_thread();
    vm->id = algorithm::next_identity(next_vm_id);
    if (!vm->id) {
        free(vm);
        write_error(error, capacity, "script state identity exhausted");
        return nullptr;
    }
    vm->limits = limits;
    vm->free_slot = no_slot;
    if (limits.max_references) {
        vm->references = static_cast<ReferenceSlot *>(calloc(limits.max_references, sizeof(ReferenceSlot)));
        if (!vm->references) {
            free(vm);
            write_error(error, capacity, "script reference allocation failed");
            return nullptr;
        }
        // Account for host-owned slot metadata in the same configured cap.
        vm->used = vm->peak = static_cast<size_t>(limits.max_references) * sizeof(ReferenceSlot);
        vm->free_slot = 0;
        for (uint32_t i = 0; i < limits.max_references; ++i) {
            vm->references[i].generation = 1;
            vm->references[i].next = i + 1 < limits.max_references ? i + 1 : no_slot;
        }
    }
    vm->state = lua_newstate(allocate, vm);
    if (!vm->state) {
        free(vm->references);
        free(vm);
        write_error(error, capacity, "Lua state allocation failed");
        return nullptr;
    }
    if (script_protect(vm, initialize, vm, error, capacity) != SCRIPT_OK) {
        script_destroy(vm);
        return nullptr;
    }
    // Fetch the already allocated dispatcher into the permanent owner stack
    // while no script is running. It stays reachable even amid Lua GC.
    lua_rawgeti(vm->state, LUA_REGISTRYINDEX, vm->dispatcher_ref);
    vm->dispatcher_ready = true;
    if (script_protect(vm, release_bootstrap_ref, vm, error, capacity) != SCRIPT_OK) {
        script_destroy(vm);
        return nullptr;
    }
    return vm;
}

void script_destroy(ScriptVm *vm) {
    if (!script_is_owner(vm) || vm->busy)
        return;
    // A trusted userdata __gc callback may execute while lua_close runs.
    // Block recursive deletion, callback registration, and protected reentry.
    vm->closing = true;
    vm->busy = true;
    lua_close(vm->state);
    free(vm->references);
    free(vm);
}

size_t script_memory_used(const ScriptVm *vm) { return script_is_owner(vm) ? vm->used : 0; }
size_t script_memory_peak(const ScriptVm *vm) { return script_is_owner(vm) ? vm->peak : 0; }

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

ScriptStatus script_load(ScriptVm *vm, const char *name, const char *source, size_t size, char *error,
                         size_t capacity) {
    if (!script_is_owner(vm) || !name || !source || size > vm->limits.source_bytes) {
        write_error(error, capacity, "invalid or oversized script source");
        return SCRIPT_INVALID;
    }
    if (!vm->busy)
        vm->loaded = true;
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

static int read_only(lua_State *state) { return luaL_error(state, "read-only module"); }

static void seal_module(lua_State *state, void *user) {
    const char *module = *static_cast<const char **>(user);
    lua_pushstring(state, module);
    lua_rawget(state, LUA_GLOBALSINDEX);
    if (!lua_istable(state, -1) || lua_getmetatable(state, -1))
        luaL_error(state, "module must be a plain table");
    // Prevent transitive access to mutable tables/userdata through the proxy.
    lua_pushnil(state);
    while (lua_next(state, -2)) {
        const int type = lua_type(state, -1);
        if (lua_type(state, -2) != LUA_TSTRING || (type != LUA_TNUMBER && type != LUA_TSTRING &&
                                                   type != LUA_TBOOLEAN && !lua_iscfunction(state, -1)))
            luaL_error(state, "module fields must be named scalars or native functions");
        lua_pop(state, 1);
    }
    lua_newuserdata(state, 0);
    lua_newtable(state);
    lua_pushvalue(state, -3);
    lua_setfield(state, -2, "__index");
    lua_pushcfunction(state, read_only);
    lua_setfield(state, -2, "__newindex");
    lua_pushboolean(state, 0);
    lua_setfield(state, -2, "__metatable");
    lua_setmetatable(state, -2);
    lua_pushstring(state, module);
    lua_pushvalue(state, -2);
    lua_rawset(state, LUA_GLOBALSINDEX);
}

ScriptStatus script_seal_module(ScriptVm *vm, const char *module, char *error, size_t capacity) {
    if (!script_is_owner(vm) || vm->limits.policy != SCRIPT_RESTRICTED || vm->loaded || !module || !*module) {
        write_error(error, capacity, "module must be sealed in a restricted VM before source execution");
        return SCRIPT_INVALID;
    }
    return script_protect(vm, seal_module, &module, error, capacity);
}

void *script_native_context(lua_State *state) { return lua_touserdata(state, lua_upvalueindex(1)); }

static bool valid_ref(const ScriptVm *vm, ScriptRef ref) {
    if (!script_is_owner(vm) || ref.vm_id != vm->id || ref.slot >= vm->limits.max_references)
        return false;
    const auto *slot = &vm->references[ref.slot];
    return slot->active && slot->generation == ref.generation;
}

uint32_t script_references_used(const ScriptVm *vm) {
    return script_is_owner(vm) ? vm->active_references : 0;
}

ScriptStatus script_capture_ref(lua_State *state, int index, ScriptRef *out) {
    if (!state || !out)
        return SCRIPT_INVALID;
    *out = {};
    auto *vm = active_vm(state);
    if (!vm)
        return SCRIPT_INVALID;
    const int top = lua_gettop(state);
    if (!index || index > top || index < -top || !lua_isfunction(state, index))
        return SCRIPT_INVALID;
    if (vm->free_slot == no_slot)
        return SCRIPT_REFERENCE_LIMIT;
    // Push function before table lookup so relative stack indices stay valid.
    const uint32_t slot = vm->free_slot;
    luaL_checkstack(state, 3, "callback reference");
    lua_pushvalue(state, index);
    reference_table(state);
    lua_insert(state, -2);
    lua_rawseti(state, -2, static_cast<int>(slot + 1));
    lua_pop(state, 1);
    // Mutate the free list only after publication succeeds.
    auto *entry = &vm->references[slot];
    vm->free_slot = entry->next;
    entry->active = true;
    ++vm->active_references;
    *out = {vm->id, entry->generation, slot};
    return SCRIPT_OK;
}

struct LoadRefContext {
    ScriptVm *vm;
    const char *name, *source;
    size_t size;
    ScriptRef reference;
    ScriptStatus status;
};
// Copy flat table entries within a protected load. Restricted callback
// environments snapshot globals instead of using a fallback __index: setting
// a copied library's global to nil must not expose the original shared table.
static void copy_table(lua_State *state, int source, int destination) {
    lua_pushnil(state);
    while (lua_next(state, source)) {
        lua_pushvalue(state, -2);
        lua_pushvalue(state, -2);
        lua_rawset(state, destination);
        lua_pop(state, 1);
    }
}
static void copy_library(lua_State *state, int environment, const char *name) {
    lua_pushstring(state, name);
    lua_rawget(state, LUA_GLOBALSINDEX);
    if (!lua_istable(state, -1)) {
        lua_pop(state, 1);
        return;
    }
    const int source = lua_gettop(state);
    lua_newtable(state);
    copy_table(state, source, lua_gettop(state));
    lua_setfield(state, environment, name);
    lua_pop(state, 1);
}
static void load_ref(lua_State *state, void *opaque) {
    auto &c = *static_cast<LoadRefContext *>(opaque);
    const int rc = luaL_loadbufferx(state, c.source, c.size, c.name, "t");
    if (rc) {
        c.vm->load_status = rc == LUA_ERRMEM ? SCRIPT_MEMORY : SCRIPT_SYNTAX;
        lua_error(state);
    }
    // Each callback asset has its own namespace. Restricted assets see the
    // registered globals at load time and their own standard library tables.
    // Trusted assets retain the dynamic global fallback and full Lua powers.
    lua_newtable(state);
    const int environment = lua_gettop(state);
    if (c.vm->limits.policy == SCRIPT_RESTRICTED) {
        lua_pushvalue(state, LUA_GLOBALSINDEX);
        copy_table(state, lua_gettop(state), environment);
        lua_pop(state, 1);
        copy_library(state, environment, LUA_TABLIBNAME);
        copy_library(state, environment, LUA_STRLIBNAME);
        copy_library(state, environment, LUA_MATHLIBNAME);
    } else {
        lua_newtable(state);
        lua_pushvalue(state, LUA_GLOBALSINDEX);
        lua_setfield(state, -2, "__index");
        lua_setmetatable(state, environment);
    }
    lua_pushvalue(state, environment);
    lua_setfield(state, environment, "_G");
    lua_setfenv(state, -2);
    lua_call(state, 0, 1);
    c.status = script_capture_ref(state, -1, &c.reference);
}
ScriptStatus script_load_ref(ScriptVm *vm, const char *name, const char *source, size_t size, ScriptRef *out,
                             char *error, size_t capacity) {
    if (!script_is_owner(vm) || !name || !source || !out || size > vm->limits.source_bytes || vm->busy) {
        write_error(error, capacity, "invalid or oversized script callback source");
        return SCRIPT_INVALID;
    }
    *out = {};
    vm->loaded = true;
    LoadRefContext context{vm, name, source, size, {}, SCRIPT_INVALID};
    auto result = script_protect(vm, load_ref, &context, error, capacity);
    if (result != SCRIPT_OK) {
        // A caught budget error can leave the outer protected call successful
        // enough to pin a reference before the budget latch is reported.
        if (context.reference.generation)
            script_release_ref(vm, context.reference, nullptr, 0);
        return result;
    }
    if (context.status != SCRIPT_OK) {
        write_error(error, capacity,
                    context.status == SCRIPT_REFERENCE_LIMIT ? "script reference limit exceeded"
                                                             : "chunk must return a function");
        return context.status;
    }
    *out = context.reference;
    return SCRIPT_OK;
}
struct RefContext {
    const char *name;
    ScriptRef reference;
    ScriptStatus status;
};

static void capture_global(lua_State *state, void *user) {
    auto *context = static_cast<RefContext *>(user);
    lua_pushstring(state, context->name);
    lua_rawget(state, LUA_GLOBALSINDEX);
    context->status = script_capture_ref(state, -1, &context->reference);
}

ScriptStatus script_ref_global(ScriptVm *vm, const char *name, ScriptRef *out, char *error, size_t capacity) {
    if (!out || !name || !*name) {
        write_error(error, capacity, "invalid reference request");
        return SCRIPT_INVALID;
    }
    *out = {};
    RefContext context{name, {}, SCRIPT_INVALID};
    const ScriptStatus status = script_protect(vm, capture_global, &context, error, capacity);
    if (status != SCRIPT_OK)
        return status;
    if (context.status != SCRIPT_OK) {
        write_error(error, capacity,
                    context.status == SCRIPT_REFERENCE_LIMIT ? "script reference limit exceeded"
                                                             : "global is not a function");
        return context.status;
    }
    *out = context.reference;
    return SCRIPT_OK;
}

struct ReleaseContext {
    ScriptVm *vm;
    ScriptRef reference;
};

static void clear_reference(lua_State *state, void *user) {
    auto *context = static_cast<ReleaseContext *>(user);
    const auto *ref = &context->reference;
    reference_table(state);
    lua_pushnil(state);
    lua_rawseti(state, -2, static_cast<int>(ref->slot + 1));
    lua_pop(state, 1);
    auto *vm = context->vm;
    auto *slot = &vm->references[ref->slot];
    slot->active = false;
    --vm->active_references;
    // A generation must never wrap onto a previously issued handle.
    if (slot->generation != UINT64_MAX) {
        ++slot->generation;
        slot->next = vm->free_slot;
        vm->free_slot = ref->slot;
    }
}

ScriptStatus script_release_ref(ScriptVm *vm, ScriptRef ref, char *error, size_t capacity) {
    if (!valid_ref(vm, ref)) {
        write_error(error, capacity, "invalid or expired script reference");
        return SCRIPT_INVALID;
    }
    ReleaseContext context{vm, ref};
    return script_protect(vm, clear_reference, &context, error, capacity);
}

struct CallContext {
    const ScriptVm *vm;
    const char *name;
    ScriptRef reference;
    ScriptArguments arguments;
    int result_count;
    ScriptResults results;
    void *user;
};

static void invoke_callback(lua_State *state, void *user) {
    auto *call = static_cast<CallContext *>(user);
    if (call->name) {
        lua_pushstring(state, call->name);
        lua_rawget(state, LUA_GLOBALSINDEX);
    } else {
        reference_table(state);
        lua_rawgeti(state, -1, static_cast<int>(call->reference.slot + 1));
        lua_remove(state, -2);
    }
    if (!lua_isfunction(state, -1))
        luaL_error(state, "script global is not a function");
    int count = call->arguments ? call->arguments(state, call->user) : 0;
    if (count < 0 || count != lua_gettop(state) - 1)
        luaL_error(state, "invalid script argument count");
    if (!lua_checkstack(state, call->result_count))
        luaL_error(state, "insufficient Lua result stack");
    lua_call(state, count, call->result_count);
    if (call->results && call->vm->budget_failure == BUDGET_NONE)
        call->results(state, call->result_count, call->user);
}

ScriptStatus script_call(ScriptVm *vm, const char *name, ScriptArguments arguments, int result_count,
                         ScriptResults results, void *user, char *error, size_t capacity) {
    if (!name || !*name || result_count < 0) {
        write_error(error, capacity, "invalid script call");
        return SCRIPT_INVALID;
    }
    CallContext context{vm, name, {}, arguments, result_count, results, user};
    return script_protect(vm, invoke_callback, &context, error, capacity);
}

ScriptStatus script_call_ref(ScriptVm *vm, ScriptRef ref, ScriptArguments arguments, int result_count,
                             ScriptResults results, void *user, char *error, size_t capacity) {
    if (!valid_ref(vm, ref) || result_count < 0) {
        write_error(error, capacity, "invalid or expired script reference");
        return SCRIPT_INVALID;
    }
    CallContext context{vm, nullptr, ref, arguments, result_count, results, user};
    return script_protect(vm, invoke_callback, &context, error, capacity);
}

ScriptStatus script_call_refs(ScriptVm *vm, const ScriptInvocation *calls, size_t count, size_t *completed,
                              char *error, size_t capacity) {
    if (completed)
        *completed = 0;
    write_error(error, capacity, "");
    if (!script_is_owner(vm) || vm->busy || (count && !calls)) {
        write_error(error, capacity, "invalid or reentrant script batch");
        return SCRIPT_INVALID;
    }
    for (size_t i = 0; i < count; ++i) {
        const auto *call = &calls[i];
        const ScriptStatus status = script_call_ref(vm, call->reference, call->arguments, call->result_count,
                                                    call->results, call->user, error, capacity);
        if (status != SCRIPT_OK)
            return status;
        if (completed)
            *completed = i + 1;
    }
    return SCRIPT_OK;
}

} // namespace veingine::script
