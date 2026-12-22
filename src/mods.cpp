#include "mods.hpp"
#include <math.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <luajit.h>
#include <lualib.h>
}
namespace rts {
static constexpr size_t memory_limit = 16 * 1024 * 1024, source_limit = 1024 * 1024, command_limit = 4096;
static constexpr int instruction_limit = 200000, hook_interval = 1000;
enum class Op { move, learn, cast };
struct Command {
    Op op;
    uint32_t owner, unit;
    size_t skill;
    Cell target;
};
struct LuaVM {
    lua_State *state{};
    size_t used{};
    int budget{};
    Scenario *scenario{};
    CombatRules *rules{};
    const Simulation *world{};
    Array<int> callbacks;
    Array<Command> commands;
    char name[256]{};
};
static void *allocate(void *u, void *ptr, size_t old, size_t size) {
    auto &vm = *static_cast<LuaVM *>(u);
    if (!ptr)
        old = 0;
    if (!size) {
        free(ptr);
        vm.used -= min_value(vm.used, old);
        return nullptr;
    }
    if (size > old && size - old > memory_limit - vm.used)
        return nullptr;
    auto *out = realloc(ptr, size);
    if (out)
        vm.used = vm.used - min_value(vm.used, old) + size;
    return out;
}
static void hook(lua_State *l, lua_Debug *) {
    void *opaque = nullptr;
    lua_getallocf(l, &opaque);
    auto &vm = *static_cast<LuaVM *>(opaque);
    vm.budget -= hook_interval;
    if (vm.budget <= 0)
        luaL_error(l, "instruction budget exceeded");
}
static void string_at(lua_State *l, int index, char *out, size_t capacity) {
    if (lua_type(l, index) != LUA_TSTRING)
        fail("expected string");
    size_t n{};
    const char *value = lua_tolstring(l, index, &n);
    if (n >= capacity || memchr(value, 0, n))
        fail("invalid string");
    memcpy(out, value, n);
    out[n] = 0;
}
static int integer_at(lua_State *l, int index, int lo, int hi) {
    if (lua_type(l, index) != LUA_TNUMBER)
        fail("expected integer");
    double n = lua_tonumber(l, index);
    if (!isfinite(n) || n < lo || n > hi || n != floor(n))
        fail("integer out of bounds");
    return static_cast<int>(n);
}
static int absolute(lua_State *l, int index) {
    return index > 0 || index <= LUA_REGISTRYINDEX ? index : lua_gettop(l) + index + 1;
}
static void field(lua_State *l, int table, const char *key) {
    table = absolute(l, table);
    if (lua_type(l, table) != LUA_TTABLE)
        fail("expected table");
    lua_pushstring(l, key);
    lua_rawget(l, table);
}
static int int_field(lua_State *l, int i, const char *key, int lo, int hi) {
    field(l, i, key);
    int value = integer_at(l, -1, lo, hi);
    lua_pop(l, 1);
    return value;
}
static void str_field(lua_State *l, int i, const char *key, char *out, size_t capacity) {
    field(l, i, key);
    string_at(l, -1, out, capacity);
    lua_pop(l, 1);
}
static void write_int(lua_State *l, const char *key, lua_Integer n) {
    lua_pushinteger(l, n);
    lua_setfield(l, -2, key);
}
static size_t lua_status_ref(lua_State *l, int table, const char *key, const CombatRules &rules) {
    field(l, table, key);
    if (lua_type(l, -1) == LUA_TNIL) {
        lua_pop(l, 1);
        return no_status;
    }
    char id[81];
    string_at(l, -1, id, sizeof(id));
    lua_pop(l, 1);
    return status_index(rules, id);
}
static bool bool_field(lua_State *l, int table, const char *key) {
    field(l, table, key);
    if (lua_type(l, -1) != LUA_TBOOLEAN)
        fail("expected boolean for %s", key);
    bool value = lua_toboolean(l, -1);
    lua_pop(l, 1);
    return value;
}
static int lua_status(LuaVM &vm, lua_State *l) {
    if (!vm.rules)
        fail("status registration only during load");
    StatusDefinition s{};
    char text[81];
    str_field(l, 1, "id", s.id, sizeof(s.id));
    str_field(l, 1, "mechanic", text, sizeof(text));
    s.mechanic = status_mechanic(text);
    s.harmful = bool_field(l, 1, "harmful");
    s.indicator = bool_field(l, 1, "indicator");
    register_status(*vm.rules, s);
    return 0;
}
static Skill parse_lua_skill(LuaVM &vm, lua_State *l) {
    if (!vm.rules)
        fail("skill registration only during load");
    auto &r = *vm.rules;
    Skill s{};
    try {
        char text[256];
        str_field(l, 1, "id", s.id, sizeof(s.id));
        s.points = int_field(l, 1, "points", 1, 1000);
        s.mana = int_field(l, 1, "mana", 0, r.mana);
        s.cooldown = int_field(l, 1, "cooldown", 1, 1000000);
        s.range = int_field(l, 1, "range", 0, 4096);
        s.radius = int_field(l, 1, "radius", 0, 4096);
        str_field(l, 1, "target", text, sizeof(text));
        s.target = target_from_name(text);
        field(l, 1, "requires");
        if (lua_type(l, -1) != LUA_TTABLE)
            fail("requires must be an array");
        size_t count = lua_objlen(l, -1);
        if (count > 256)
            fail("too many prerequisites");
        for (size_t i = 1; i <= count; ++i) {
            lua_rawgeti(l, -1, static_cast<int>(i));
            string_at(l, -1, text, sizeof(text));
            push(s.prerequisites, skill_index(r, text));
            lua_pop(l, 1);
        }
        lua_pop(l, 1);
        field(l, 1, "effects");
        if (lua_type(l, -1) != LUA_TTABLE)
            fail("effects must be an array");
        count = lua_objlen(l, -1);
        if (!count || count > 64)
            fail("invalid effect count");
        for (size_t i = 1; i <= count; ++i) {
            lua_rawgeti(l, -1, static_cast<int>(i));
            str_field(l, -1, "kind", text, sizeof(text));
            const auto kind = effect_from_name(text);
            const int amount = int_field(l, -1, "amount", 0, 1000000),
                      duration = int_field(l, -1, "duration", 0, 1000000);
            const size_t status = lua_status_ref(l, -1, "status", r),
                         required = lua_status_ref(l, -1, "requires_status", r);
            push(s.effects, Effect{kind, amount, duration, status, required});
            lua_pop(l, 1);
        }
        lua_pop(l, 1);
    } catch (...) {
        free_skill(s);
        throw;
    }
    return s;
}
static int lua_skill(LuaVM &vm, lua_State *l) {
    auto s = parse_lua_skill(vm, l);
    try {
        register_skill(*vm.rules, s);
    } catch (...) {
        free_skill(s);
        throw;
    }
    return 0;
}
static int lua_override(LuaVM &vm, lua_State *l) {
    auto s = parse_lua_skill(vm, l);
    try {
        replace_skill(*vm.rules, s);
    } catch (...) {
        free_skill(s);
        throw;
    }
    return 0;
}
static int lua_rules(LuaVM &vm, lua_State *l) {
    if (!vm.rules)
        fail("rules only during load");
    auto &r = *vm.rules;
    r.health = int_field(l, 1, "health", 1, 1000000);
    r.mana = int_field(l, 1, "mana", 0, 1000000);
    r.points = int_field(l, 1, "points", 0, 1000);
    r.armor = int_field(l, 1, "armor", 0, 1000000);
    r.active_slots = int_field(l, 1, "active_slots", 1, 64);
    r.regen = int_field(l, 1, "regen", 0, 1000000);
    for (const auto &skill : r.skills)
        if (skill.mana > r.mana)
            fail("mana below existing skill cost");
    return 0;
}
static int lua_spawn(LuaVM &vm, lua_State *l) {
    if (!vm.scenario)
        fail("spawn only during load");
    auto &s = *vm.scenario;
    const auto owner = static_cast<uint32_t>(int_field(l, 1, "owner", 1, INT_MAX));
    Cell c{int_field(l, 1, "x", 0, s.grid.width - 1), int_field(l, 1, "z", 0, s.grid.height - 1)};
    if (s.units.size >= 65536 || !passable(s.grid, c))
        fail("invalid spawn");
    for (const auto &u : s.units)
        if (u.cell == c)
            fail("occupied spawn");
    Unit u{};
    u.id = static_cast<uint32_t>(s.units.size + 1);
    u.owner = owner;
    u.cell = u.previous = u.goal = c;
    push(s.units, u);
    lua_pushinteger(l, u.id);
    return 1;
}
static int lua_tile(LuaVM &vm, lua_State *l) {
    if (!vm.scenario)
        fail("tile only during load");
    auto &s = *vm.scenario;
    Cell c{integer_at(l, 1, 0, s.grid.width - 1), integer_at(l, 2, 0, s.grid.height - 1)};
    if (lua_type(l, 3) != LUA_TBOOLEAN)
        fail("expected walkable boolean");
    bool walkable = lua_toboolean(l, 3);
    if (!walkable)
        for (const auto &u : s.units)
            if (u.cell == c)
                fail("tile occupied");
    s.grid.solid.data[cell_index(s.grid, c)] = !walkable;
    return 0;
}
static int lua_on_tick(LuaVM &vm, lua_State *l) {
    if (!vm.scenario || lua_type(l, 1) != LUA_TFUNCTION || vm.callbacks.size >= 16)
        fail("invalid tick callback");
    lua_pushvalue(l, 1);
    push(vm.callbacks, luaL_ref(l, LUA_REGISTRYINDEX));
    return 0;
}
static int lua_units(LuaVM &vm, lua_State *l) {
    if (!vm.world)
        fail("units only during tick");
    const auto &units = sim_units(*vm.world);
    lua_createtable(l, static_cast<int>(units.size), 0);
    int i = 0;
    for (const auto &u : units) {
        lua_createtable(l, 0, 8);
        write_int(l, "id", u.id);
        write_int(l, "owner", u.owner);
        write_int(l, "x", u.cell.x);
        write_int(l, "z", u.cell.z);
        write_int(l, "health", u.combat.health);
        write_int(l, "mana", u.combat.mana);
        write_int(l, "points", u.combat.points);
        lua_pushboolean(l, sim_alive(*vm.world, u));
        lua_setfield(l, -2, "alive");
        lua_rawseti(l, -2, ++i);
    }
    return 1;
}
static Command order(LuaVM &vm, lua_State *l, Op op) {
    if (!vm.world || vm.commands.size >= command_limit)
        fail("command unavailable or limit exceeded");
    Command c{op,
              static_cast<uint32_t>(integer_at(l, 1, 1, INT_MAX)),
              static_cast<uint32_t>(integer_at(l, 2, 1, INT_MAX)),
              0,
              {}};
    if (op != Op::move) {
        char id[81];
        string_at(l, 3, id, sizeof(id));
        c.skill = skill_index(sim_rules(*vm.world), id);
    }
    if (op != Op::learn) {
        int arg = op == Op::move ? 3 : 4;
        c.target = {integer_at(l, arg, 0, sim_grid(*vm.world).width - 1),
                    integer_at(l, arg + 1, 0, sim_grid(*vm.world).height - 1)};
    }
    return c;
}
static int lua_move(LuaVM &vm, lua_State *l) {
    push(vm.commands, order(vm, l, Op::move));
    return 0;
}
static int lua_learn(LuaVM &vm, lua_State *l) {
    push(vm.commands, order(vm, l, Op::learn));
    return 0;
}
static int lua_cast(LuaVM &vm, lua_State *l) {
    push(vm.commands, order(vm, l, Op::cast));
    return 0;
}
template <int (*F)(LuaVM &, lua_State *)> static int dispatch(lua_State *l) {
    try {
        return F(*static_cast<LuaVM *>(lua_touserdata(l, lua_upvalueindex(1))), l);
    } catch (const Error &e) {
        lua_pushstring(l, e.message);
    }
    return lua_error(l);
}
static void add(LuaVM &vm, const char *key, lua_CFunction fn) {
    lua_pushlightuserdata(vm.state, &vm);
    lua_pushcclosure(vm.state, fn, 1);
    lua_setfield(vm.state, -2, key);
}
static void library(lua_State *l, const char *name, lua_CFunction f) {
    lua_pushcfunction(l, f);
    lua_pushstring(l, name);
    lua_call(l, 1, 0);
}
static void setup(LuaVM &vm, const char *name) {
    copy_string(vm.name, sizeof(vm.name), name);
    auto *l = lua_newstate(allocate, &vm);
    vm.state = l;
    if (!l)
        fail("cannot allocate LuaJIT VM");
    luaJIT_setmode(l, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF);
    library(l, "", luaopen_base);
    library(l, LUA_TABLIBNAME, luaopen_table);
    library(l, LUA_STRLIBNAME, luaopen_string);
    library(l, LUA_MATHLIBNAME, luaopen_math);
    const char *denied[] = {
        "dofile", "loadfile",  "loadstring", "load",         "require",      "module",   "collectgarbage",
        "gcinfo", "getfenv",   "setfenv",    "getmetatable", "setmetatable", "newproxy", "pcall",
        "xpcall", "coroutine", "debug",      "os",           "io",           "package",  "ffi",
        "jit",    "print",     "pairs",      "next"};
    for (auto key : denied) {
        lua_pushnil(l);
        lua_setglobal(l, key);
    }
    lua_getglobal(l, "math");
    lua_pushnil(l);
    lua_setfield(l, -2, "random");
    lua_pushnil(l);
    lua_setfield(l, -2, "randomseed");
    lua_pop(l, 1);
    lua_getglobal(l, "string");
    lua_pushnil(l);
    lua_setfield(l, -2, "dump");
    lua_pop(l, 1);
    lua_newtable(l);
    write_int(l, "api_version", 2);
    add(vm, "status", dispatch<lua_status>);
    add(vm, "skill", dispatch<lua_skill>);
    add(vm, "override_skill", dispatch<lua_override>);
    add(vm, "rules", dispatch<lua_rules>);
    add(vm, "spawn", dispatch<lua_spawn>);
    add(vm, "tile", dispatch<lua_tile>);
    add(vm, "on_tick", dispatch<lua_on_tick>);
    add(vm, "units", dispatch<lua_units>);
    add(vm, "move", dispatch<lua_move>);
    add(vm, "learn", dispatch<lua_learn>);
    add(vm, "cast", dispatch<lua_cast>);
    lua_setglobal(l, "rts");
}
static void destroy(LuaVM *vm) {
    if (!vm)
        return;
    if (vm->state)
        lua_close(vm->state);
    release(vm->callbacks);
    release(vm->commands);
    free(vm);
}
static void call(LuaVM &vm, int args) {
    auto *l = vm.state;
    vm.budget = instruction_limit;
    lua_sethook(l, hook, LUA_MASKCOUNT, hook_interval);
    const int result = lua_pcall(l, args, 0, 0);
    lua_sethook(l, nullptr, 0, 0);
    if (result) {
        const char *msg = lua_tostring(l, -1);
        fail("%s: %s", vm.name, msg ? msg : "Lua error");
    }
}
void load_mod_source(LuaMods &mods, const char *name, const char *text, size_t length, Scenario &s,
                     CombatRules &r) {
    if (mods.scripts.size >= 64 || length > source_limit)
        fail("mod/source count exceeded");
    Scenario draft{};
    CombatRules rules{};
    auto *vm = static_cast<LuaVM *>(calloc(1, sizeof(LuaVM)));
    if (!vm)
        fail("out of memory");
    try {
        draft = clone_scenario(s);
        rules = clone_rules(r);
        setup(*vm, name);
        if (luaL_loadbufferx(vm->state, text, length, vm->name, "t")) {
            const char *msg = lua_tostring(vm->state, -1);
            fail("%s", msg ? msg : "Lua compilation failed");
        }
        vm->scenario = &draft;
        vm->rules = &rules;
        call(*vm, 0);
        vm->scenario = nullptr;
        vm->rules = nullptr;
        push(mods.scripts, vm);
    } catch (...) {
        destroy(vm);
        free_scenario(draft);
        free_rules(rules);
        throw;
    }
    free_scenario(s);
    free_rules(r);
    s = draft;
    r = rules;
}
void load_mod(LuaMods &mods, const char *path, Scenario &s, CombatRules &r) {
    FILE *f = open_file(path, "rb");
    Array<char> text{};
    try {
        if (fseek(f, 0, SEEK_END))
            fail("cannot seek mod");
        const long n = ftell(f);
        if (n < 0 || static_cast<size_t>(n) > source_limit || fseek(f, 0, SEEK_SET))
            fail("invalid mod size");
        resize(text, static_cast<size_t>(n));
        if (fread(text.data, 1, text.size, f) != text.size)
            fail("cannot read mod");
        fclose(f);
        f = nullptr;
        const char *slash = strrchr(path, '/');
        load_mod_source(mods, slash ? slash + 1 : path, text.data, text.size, s, r);
    } catch (...) {
        if (f)
            fclose(f);
        release(text);
        throw;
    }
    release(text);
}
void mods_before_tick(LuaMods &mods, Simulation &world) {
    for (auto *vm : mods.scripts) {
        vm->world = &world;
        clear(vm->commands);
        try {
            for (auto ref : vm->callbacks) {
                lua_rawgeti(vm->state, LUA_REGISTRYINDEX, ref);
                lua_pushnumber(vm->state, static_cast<lua_Number>(world.tick));
                call(*vm, 1);
            }
        } catch (...) {
            vm->world = nullptr;
            clear(vm->commands);
            throw;
        }
        vm->world = nullptr;
    }
    for (auto *vm : mods.scripts)
        for (const auto &c : vm->commands)
            switch (c.op) {
            case Op::move:
                sim_move(world, c.owner, &c.unit, 1, c.target);
                break;
            case Op::learn:
                sim_learn(world, c.owner, c.unit, c.skill);
                break;
            case Op::cast:
                sim_cast(world, c.owner, c.unit, c.skill, c.target);
                break;
            }
}
void free_mods(LuaMods &mods) {
    for (auto *vm : mods.scripts)
        destroy(vm);
    release(mods.scripts);
}
} // namespace rts
