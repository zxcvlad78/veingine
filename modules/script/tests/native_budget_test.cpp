#include "veingine/script/native.hpp"
#include "veingine/script/reference.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
using namespace veingine::script;

static void check(bool valid, const char *description, const char *error = "") {
    if (!valid) {
        fprintf(stderr, "%s: %s\n", description, error);
        exit(1);
    }
}

struct Work {
    uint64_t accepted;
    unsigned denied;
    unsigned results;
};
static int charge(lua_State *state) {
    auto *work = static_cast<Work *>(script_native_context(state));
    const auto units = static_cast<uint64_t>(luaL_checkinteger(state, 1));
    if (!script_charge_native_work(state, units)) {
        ++work->denied;
        return luaL_error(state, "native denied");
    }
    work->accepted += units;
    return 0;
}
static void read(lua_State *, int, void *user) { ++static_cast<Work *>(user)->results; }

struct Boundary {
    uint64_t limit;
    bool first, second, third, fourth;
};
static void boundary(lua_State *state, void *user) {
    auto &b = *static_cast<Boundary *>(user);
    b.first = script_native_work_limit(state) == b.limit;
    b.second = script_charge_native_work(state, b.limit);
    b.third = !script_charge_native_work(state, 1);
    b.fourth = !script_charge_native_work(state, 0);
}
static void caught(lua_State *state, void *user) {
    auto *success = static_cast<bool *>(user);
    lua_getglobal(state, "exceed");
    const int rc = lua_pcall(state, 0, 0, 0);
    if (rc)
        lua_pop(state, 1);
    *success = rc && !script_charge_native_work(state, 0) && !script_charge_native_work(state, 1);
}

int main() {
    check(!script_charge_native_work(nullptr, 1) && script_native_work_limit(nullptr) == 0,
          "null state rejected");
    auto *foreign = luaL_newstate();
    check(foreign && !script_charge_native_work(foreign, 1) && script_native_work_limit(foreign) == 0,
          "non-VM allocator rejected");
    lua_close(foreign);
    char error[256]{};
    const uint64_t limits[] = {0, UINT64_MAX};
    for (const uint64_t limit : limits) {
        auto *vm = script_create({1 << 20, 4096, 20000, 1, SCRIPT_RESTRICTED, limit}, error, sizeof(error));
        check(vm, "boundary VM", error);
        Boundary b{limit, false, false, false, false};
        check(script_protect(vm, boundary, &b, error, sizeof(error)) == SCRIPT_BUDGET &&
                  b.first && b.second && b.third && b.fourth && strstr(error, "native work budget"),
              "exact boundary, overflow and sticky rejection", error);
        script_destroy(vm);
    }
    const ScriptPolicy policies[] = {SCRIPT_RESTRICTED, SCRIPT_TRUSTED};
    for (const auto policy : policies) {
        auto *vm = script_create({8 << 20, 4096, policy == SCRIPT_RESTRICTED ? 20000 : 0, 2, policy, 10},
                                 error, sizeof(error));
        check(vm, "metered VM", error);
        Work work{};
        check(script_register(vm, nullptr, "charge", charge, &work, error, sizeof(error)) == SCRIPT_OK,
              "register metered function", error);
        const char *source = "function exact() charge(4); charge(6) end\n"
                             "function exceed() charge(7); charge(4) end\n";
        check(script_load(vm, "budget", source, strlen(source), error, sizeof(error)) == SCRIPT_OK,
              "load metered callbacks", error);
        for (int i = 0; i < 2; ++i)
            check(script_call(vm, "exact", nullptr, 0, read, &work, error, sizeof(error)) == SCRIPT_OK,
                  "budget resets each outer call", error);
        check(work.accepted == 20 && work.denied == 0 && work.results == 2, "exact accepted work");
        bool caught_error{};
        check(script_protect(vm, caught, &caught_error, error, sizeof(error)) == SCRIPT_BUDGET && caught_error &&
                  work.accepted == 27 && work.denied == 1 && strstr(error, "native work budget"),
              "nested protected catch cannot reset or spend budget", error);
        if (policy == SCRIPT_TRUSTED) {
            const char *catcher = "function swallow() assert(not pcall(exceed)); "
                                  "assert(not pcall(charge,0)); return true end";
            check(script_load(vm, "catcher", catcher, strlen(catcher), error, sizeof(error)) == SCRIPT_OK &&
                      script_call(vm, "swallow", nullptr, 1, read, &work, error, sizeof(error)) == SCRIPT_BUDGET &&
                      work.results == 2 && work.denied == 3 && work.accepted == 34,
                  "Lua catch cannot publish a successful result", error);
            const char *rejected_asset = "assert(not pcall(exceed)); return function() end";
            ScriptRef rejected{};
            check(script_load_ref(vm, "rejected asset", rejected_asset, strlen(rejected_asset), &rejected,
                                  error, sizeof(error)) == SCRIPT_BUDGET &&
                      !rejected.generation && script_references_used(vm) == 0,
                  "caught budget during asset load cannot retain a reference", error);
        }
        ScriptRef exact{}, exceed{};
        check(script_ref_global(vm, "exact", &exact, error, sizeof(error)) == SCRIPT_OK &&
                  script_ref_global(vm, "exceed", &exceed, error, sizeof(error)) == SCRIPT_OK,
              "pin callbacks", error);
        const ScriptInvocation batch[] = {{exact, nullptr, 0, read, &work},
                                          {exceed, nullptr, 0, read, &work},
                                          {exact, nullptr, 0, read, &work}};
        const auto before = work.accepted;
        size_t completed{};
        check(script_call_refs(vm, batch, 3, &completed, error, sizeof(error)) == SCRIPT_BUDGET &&
                  completed == 1 && work.accepted == before + 17 && work.results == 3,
              "batch stops at failing callback; fresh per-callback budget", error);
        check(script_call_ref(vm, exact, nullptr, 0, read, &work, error, sizeof(error)) == SCRIPT_OK &&
                  work.accepted == before + 27 && work.results == 4,
              "VM reusable after failure", error);
        script_destroy(vm);
    }
    puts("Native work budget: default deny, UINT64_MAX, cumulative charges, sticky catch, batch and recovery passed");
}
