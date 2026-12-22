#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/loop/core.hpp"
#include "veingine/schedule/schedule.hpp"
#include "veingine/script_ecs/system.hpp"
extern "C" {
#include <lua.h>
}
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::ecs;
using namespace veingine::script;
using namespace veingine::script_ecs;
using namespace veingine::schedule;
using namespace veingine::loop;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Script ECS: %s\n", label);
        exit(1);
    }
}
struct Context {
    EcsWorld *world;
    EcsComponent value;
    EcsEntity remove;
    uint32_t called;
};
static int tick(lua_State *l) {
    auto &c = *static_cast<Context *>(script_native_context(l));
    EcsEntity e{uint32_t(lua_tonumber(l, 1)), uint32_t(lua_tonumber(l, 2))};
    auto *value = static_cast<double *>(ecs_get(c.world, e, c.value));
    if (!value)
        return 0;
    *value += lua_tonumber(l, 3);
    ++c.called;
    if (c.remove.generation) {
        ecs_despawn(c.world, c.remove);
        c.remove = {};
    }
    return 0;
}
int main() {
    auto *w = ecs_create({8, 8, 8});
    EcsComponent instance{}, value{};
    check(w && script_ecs_register(w, &instance) == ECS_OK &&
              ecs_register(w, {sizeof(double), alignof(double), ECS_ARCHETYPE}, &value) == ECS_OK,
          "components");
    char error[256]{};
    auto *vm = script_create({1 << 20, 4096, 10000, 8, SCRIPT_RESTRICTED}, error, sizeof(error));
    check(vm, error);
    Context c{w, value, {}, 0};
    check(script_register(vm, nullptr, "native_tick", tick, &c, error, sizeof(error)) == SCRIPT_OK, error);
    const char *code = "function step(i,g,dt) native_tick(i,g,dt) end";
    check(script_load(vm, "test", code, strlen(code), error, sizeof(error)) == SCRIPT_OK, error);
    ScriptRef ref{};
    check(script_ref_global(vm, "step", &ref, error, sizeof(error)) == SCRIPT_OK, error);
    const EcsComponent types[]{instance, value};
    EcsEntity e[2]{};
    check(ecs_spawn_many(w, {types, 2}, 2, e) == ECS_OK, "entities");
    ScriptInstance in{ref, Phase::Fixed, 0, true};
    check(ecs_set(w, e[0], instance, &in) == ECS_OK && ecs_set(w, e[1], instance, &in) == ECS_OK,
          "script data");
    c.remove = e[1];
    auto *system = script_system_create(w, instance, vm, 8);
    auto *schedule = schedule_create(w, nullptr, {1, 0, 0});
    SystemId id{};
    check(system && schedule &&
              schedule_add(schedule, {Phase::Fixed, script_system_callback, system, nullptr, 0, false, 0},
                           &id) == SCHEDULE_OK &&
              schedule_compile(schedule) == SCHEDULE_OK,
          "schedule");
    LoopState loop{};
    check(loop_init(&loop, {1000000000, 2000000000, 2, 0}, 0) == LOOP_OK &&
              loop_frame(&loop, 1000000000, schedule_callbacks(schedule)) == LOOP_OK,
          script_system_error(system));
    check(c.called == 1 && !ecs_alive(w, e[1]) && *static_cast<double *>(ecs_get(w, e[0], value)) == 1 &&
              script_system_stats(system).skipped == 1,
          "Lua updates ECS and despawn safely skips stale entity");
    in.enabled = false;
    check(ecs_set(w, e[0], instance, &in) == ECS_OK &&
              loop_frame(&loop, 2000000000, schedule_callbacks(schedule)) == LOOP_OK && c.called == 1,
          "disabled");
    schedule_destroy(schedule);
    script_system_destroy(system);
    check(script_release_ref(vm, ref, error, sizeof(error)) == SCRIPT_OK, error);
    script_destroy(vm);
    ecs_destroy(w);
    puts("ECS LuaJIT script system passed");
}
