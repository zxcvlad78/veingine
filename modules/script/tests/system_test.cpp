#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/loop/core.hpp"
#include "veingine/schedule/schedule.hpp"
#include "veingine/script/asset.hpp"
#include "veingine/script/system.hpp"
#include <unistd.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::ecs;
using namespace veingine::script;
using namespace veingine::schedule;
using namespace veingine::loop;
namespace assets = veingine::assets;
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
static int meter(lua_State *l) {
    if (!script_charge_native_work(l, static_cast<uint64_t>(luaL_checkinteger(l, 1))))
        return luaL_error(l, "meter refused");
    return 0;
}
static void reload_ready(assets::AssetServer *server, assets::AssetHandle ref, const char *code,
                         uint64_t revision) {
    check(assets::asset_reload_memory(server, ref, code, strlen(code)) == assets::ASSET_OK, "callback reload");
    for (unsigned i = 0; i < 2000; ++i) {
        assets::asset_pump(server, 4);
        assets::AssetInfo info{};
        check(assets::asset_info(server, ref, &info) == assets::ASSET_OK, "info");
        if (!info.pending) {
            check(info.revision == revision && info.error.status == assets::ASSET_OK, "reload revision");
            return;
        }
        usleep(1000);
    }
    check(false, "reload timeout");
}
int main() {
    auto *w = ecs_create({8, 8, 8});
    EcsComponent instance{}, value{};
    check(w && script_register_component(w, &instance) == ECS_OK &&
              ecs_register(w, {sizeof(double), alignof(double), ECS_ARCHETYPE}, &value) == ECS_OK,
          "components");
    char error[256]{};
    auto *vm = script_create({1 << 20, 4096, 10000, 8, SCRIPT_RESTRICTED, 8}, error, sizeof(error));
    check(vm, error);
    Context c{w, value, {}, 0};
    check(script_register(vm, nullptr, "native_tick", tick, &c, error, sizeof(error)) == SCRIPT_OK, error);
    check(script_register(vm, nullptr, "native_meter", meter, nullptr, error, sizeof(error)) == SCRIPT_OK, error);
    auto *server = assets::asset_server_create({nullptr, 8, 2, 4, 1, 128, 4096, 65536, 256});
    assets::AssetTypeId type{};
    assets::AssetHandle ref{};
    const char *code = "step_size=1; return function(i,g,dt) "
        "assert(string.sub('abc',2)=='bc' and table.concat({'a','b'})=='ab'); "
        "native_meter(4); native_meter(4); native_tick(i,g,dt*math.floor(step_size)) end";
    check(server && assets::asset_register(server, callback_asset_loader(vm), &type) == assets::ASSET_OK &&
              assets::asset_request_memory(server, type, "test/step.lua", 0, code, strlen(code), &ref) ==
                  assets::ASSET_OK,
          "callback asset");
    for (unsigned i = 0; i < 2000 && !assets::asset_get(server, ref, type); ++i) {
        assets::asset_pump(server, 4);
        usleep(1000);
    }
    check(assets::asset_get(server, ref, type) && script_references_used(vm) == 1, "pinned callback");
    const EcsComponent types[]{instance, value};
    EcsEntity e[2]{};
    check(ecs_spawn_many(w, {types, 2}, 2, e) == ECS_OK, "entities");
    ScriptInstance in{ref, Phase::Fixed, 0, true};
    check(ecs_set(w, e[0], instance, &in) == ECS_OK && ecs_set(w, e[1], instance, &in) == ECS_OK,
          "script data");
    c.remove = e[1];
    EcsComponent fake_instance{};
    check(ecs_register(w, {sizeof(ScriptInstance) - 1, alignof(ScriptInstance), ECS_ARCHETYPE},
                       &fake_instance) == ECS_OK &&
              !script_system_create(w, fake_instance, vm, 8, server, type) &&
              !script_system_create(w, value, vm, 8, server, type),
          "same-stride but wrong-sized script component is rejected");
    assets::AssetTypeId wrong_type{};
    auto wrong_loader = callback_asset_loader(vm);
    wrong_loader.type_tag = nullptr;
    check(assets::asset_register(server, wrong_loader, &wrong_type) == assets::ASSET_OK &&
              !script_system_create(w, instance, vm, 8, server, wrong_type),
          "reject incompatible resident asset type");
    auto *other_vm = script_create({1 << 20, 4096, 10000, 8, SCRIPT_RESTRICTED}, error, sizeof(error));
    check(other_vm && assets::asset_type_matches(server, type, callback_asset_loader(other_vm).type_tag) &&
              !assets::asset_type_matches_context(server, type, callback_asset_loader(other_vm).type_tag,
                                                  other_vm) &&
              !script_system_create(w, instance, other_vm, 8, server, type),
          "identical callback payload schema does not authorize another VM");
    script_destroy(other_vm);
    auto *system = script_system_create(w, instance, vm, 8, server, type);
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
    const char *bad = "step_size=999; math.floor=function() return 999 end; "
                      "math=nil; if math then math.floor=function() return 999 end end; "
                      "rawset(string,'sub',nil); rawset(table,'concat',nil); return 123";
    check(assets::asset_reload_memory(server, ref, bad, strlen(bad)) == assets::ASSET_OK,
          "invalid callback reload");
    bool failed = false;
    for (unsigned i = 0; i < 2000; ++i) {
        assets::asset_pump(server, 4);
        assets::AssetInfo info{};
        check(assets::asset_info(server, ref, &info) == assets::ASSET_OK, "info");
        if (!info.pending) {
            failed = info.state == assets::ASSET_READY && info.revision == 1 &&
                     info.error.status == assets::ASSET_FINALIZE;
            break;
        }
        usleep(1000);
    }
    check(failed && script_references_used(vm) == 1, "failed reload keeps old callback");
    const char *probe = "assert(math.floor(1.8)==1 and string.sub('abc',2)=='bc' "
                        "and table.concat({'a','b'})=='ab')";
    check(script_load(vm, "shared library probe", probe, strlen(probe), error, sizeof(error)) == SCRIPT_OK,
          "failed reload cannot fall back to and poison shared global libraries");
    in.enabled = true;
    check(ecs_set(w, e[0], instance, &in) == ECS_OK &&
              loop_frame(&loop, 3000000000, schedule_callbacks(schedule)) == LOOP_OK && c.called == 2 &&
              *static_cast<double *>(ecs_get(w, e[0], value)) == 2,
          "failed reload did not change previous callback globals or standard libraries");

    const char *replacement = "return function(i,g,dt) native_meter(8); native_tick(i,g,dt*2) end";
    reload_ready(server, ref, replacement, 2);
    in.enabled = true;
    check(ecs_set(w, e[0], instance, &in) == ECS_OK &&
              loop_frame(&loop, 4000000000, schedule_callbacks(schedule)) == LOOP_OK && c.called == 3 &&
              *static_cast<double *>(ecs_get(w, e[0], value)) == 4 && script_references_used(vm) == 1,
          "reload changes ECS callback with same handle");
    // The SystemFrame contract makes tick valid only for Fixed. A non-Fixed
    // caller may leave a non-null inactive field, which must not select delta.
    in.phase = Phase::Update;
    check(ecs_set(w, e[0], instance, &in) == ECS_OK, "switch to frame update");
    const LoopTick inactive_tick{0, 9000000000, 0};
    LoopFrame active_frame{};
    active_frame.delta_ns = 500000000;
    check(script_system_callback(w, {Phase::Update, &inactive_tick, &active_frame, nullptr}, system) &&
              c.called == 4 && *static_cast<double *>(ecs_get(w, e[0], value)) == 5,
          "update uses frame delta, not inactive tick");
    const char *over_budget = "return function(i,g,dt) native_meter(5); native_meter(4); native_tick(i,g,dt) end";
    reload_ready(server, ref, over_budget, 3);
    check(!script_system_callback(w, {Phase::Update, &inactive_tick, &active_frame, nullptr}, system) &&
              strstr(script_system_error(system), "native work budget") &&
              script_system_stats(system).invoked == 0 && c.called == 4 &&
              *static_cast<double *>(ecs_get(w, e[0], value)) == 5,
          "asset callback over native budget stops before mutation");
    reload_ready(server, ref, replacement, 4);
    check(script_system_callback(w, {Phase::Update, &inactive_tick, &active_frame, nullptr}, system) &&
              script_system_stats(system).invoked == 1 && c.called == 5 &&
              *static_cast<double *>(ecs_get(w, e[0], value)) == 6 && script_references_used(vm) == 1,
          "reload recovers and executes under fresh budget");
    schedule_destroy(schedule);
    script_system_destroy(system);
    check(assets::asset_release(server, ref) == assets::ASSET_OK && script_references_used(vm) == 0,
          "asset release unpins callback");
    assets::asset_server_destroy(server);
    script_destroy(vm);
    ecs_destroy(w);
    puts("ECS LuaJIT script system passed");
}
