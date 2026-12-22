#include "veingine/script.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
using namespace veingine;

static void check(bool valid, const char *description, const char *error = "") {
    if (!valid) {
        fprintf(stderr, "%s: %s\n", description, error);
        exit(1);
    }
}

struct Sample {
    int calls;
    int input;
    int output;
    int second;
};

static int twice(lua_State *state) {
    auto *sample = static_cast<Sample *>(script_native_context(state));
    ++sample->calls;
    const int number = static_cast<int>(luaL_checkinteger(state, 1));
    lua_pushinteger(state, 2 * number);
    return 1;
}

static int push_arguments(lua_State *state, void *user) {
    lua_pushinteger(state, static_cast<Sample *>(user)->input);
    return 1;
}

static void read_results(lua_State *state, int count, void *user) {
    check(count == 2 && lua_gettop(state) == 2, "result count");
    auto *sample = static_cast<Sample *>(user);
    sample->output = static_cast<int>(luaL_checkinteger(state, 1));
    sample->second = static_cast<int>(luaL_checkinteger(state, 2));
}

static int invalid_arguments(lua_State *, void *) { return 1; }

static ScriptStatus load(ScriptVm *vm, const char *source, char *error, size_t capacity) {
    return script_load(vm, "test", source, strlen(source), error, capacity);
}

int main() {
    char error[512]{};
    const ScriptLimits limits{1024 * 1024, 4096, 20000};
    check(!script_create({1, 0, 0}, error, sizeof(error)), "invalid limits rejected");
    check(!script_create({1, 1, 1}, error, sizeof(error)), "initial memory limit enforced");
    for (size_t cap = 4096; cap <= 65536; cap *= 2) {
        auto *small = script_create({cap, 4096, 20000}, error, sizeof(error));
        if (small) {
            check(script_memory_peak(small) <= cap, "initialization cap");
            script_destroy(small);
        }
    }
    auto *vm = script_create(limits, error, sizeof(error));
    check(vm, "script state", error);
    Sample sample{};
    check(script_register(vm, "native", "twice", twice, &sample, error, sizeof(error)) == SCRIPT_OK,
          "register native", error);
    check(script_register(vm, "native", "twice", twice, &sample, error, sizeof(error)) != SCRIPT_OK,
          "duplicate native rejected");
    const char *source =
        "assert(os == nil and io == nil and ffi == nil and package == nil and require == nil)\n"
        "assert(debug == nil and jit == nil and coroutine == nil and pcall == nil and xpcall == nil)\n"
        "assert(load == nil and loadstring == nil and loadfile == nil and dofile == nil)\n"
        "assert(getmetatable == nil and setmetatable == nil and string.dump == nil)\n"
        "assert(math.random == nil and pairs == nil and next == nil and table.foreach == nil)\n"
        "local state = 0\n"
        "function step(n) state=state+1; return native.twice(n), state end\n"
        "function loop() while true do end end\n"
        "function failure() error('sentinel') end\n"
        "function access() return os.execute('invalid') end\n"
        "function exhaust() local a={} while true do a[#a+1]=string.rep('x',#a+1024) end end\n"
        "assert(table.concat({'a','b'})=='ab' and math.floor(1.7)==1)";
    check(load(vm, source, error, sizeof(error)) == SCRIPT_OK, "restricted source", error);

    for (int i = 1; i <= 1024; ++i) {
        sample.input = i;
        check(script_call(vm, "step", push_arguments, 2, read_results, &sample, error, sizeof(error)) == SCRIPT_OK,
              "native repeat", error);
        check(sample.output == 2 * i && sample.second == i && sample.calls == i, "ordered execution");
    }
    check(script_call(vm, "step", invalid_arguments, 0, nullptr, &sample, error, sizeof(error)) == SCRIPT_RUNTIME,
          "argument stack error", error);
    check(script_call(vm, "missing", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_RUNTIME,
          "missing global", error);
    check(script_call(vm, "failure", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_RUNTIME
          && strstr(error, "sentinel"), "protected Lua error", error);
    check(script_call(vm, "access", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_RUNTIME,
          "OS access denied", error);
    check(script_call(vm, "loop", nullptr, 0, nullptr, nullptr, error, sizeof(error)) == SCRIPT_BUDGET,
          "loop budget", error);
    check(load(vm, "while true do end", error, sizeof(error)) == SCRIPT_BUDGET, "load budget", error);
    check(load(vm, "local =", error, sizeof(error)) == SCRIPT_SYNTAX, "syntax error", error);
    const char bytecode[] = { '\x1b', 'L', 'J' };
    check(script_load(vm, "binary", bytecode, sizeof(bytecode), error, sizeof(error)) == SCRIPT_SYNTAX,
          "bytecode denied", error);
    check(script_load(vm, "oversize", "x", limits.source_bytes + 1, error, sizeof(error)) == SCRIPT_INVALID,
          "source limit", error);
    // Single Lua allocation exceeds budget before the source can exhaust instructions.
    check(load(vm, "local x=string.rep('x', 2097152)", error, sizeof(error)) == SCRIPT_MEMORY,
          "memory budget", error);
    check(script_memory_used(vm) <= limits.memory_bytes && script_memory_peak(vm) <= limits.memory_bytes,
          "allocator cap");
    sample.input = 3;
    check(script_call(vm, "step", push_arguments, 2, read_results, &sample, error, sizeof(error)) == SCRIPT_OK,
          "reuse after errors", error);
    check(sample.output == 6 && sample.second == 1025 && sample.calls == 1025 && !*error, "state recovered");
    script_destroy(vm);
    puts("Veingine LuaJIT scripting passed");
}
