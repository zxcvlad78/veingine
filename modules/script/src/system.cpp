#include "veingine/script/system.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/script/asset.hpp"
extern "C" {
#include <lua.h>
}
#include <stdio.h>
#include <stdlib.h>
namespace veingine::script {
ecs::EcsStatus script_register_component(ecs::EcsWorld *w, ecs::EcsComponent *id) {
    return ecs::ecs_register(w, {sizeof(ScriptInstance), alignof(ScriptInstance), ecs::ECS_ARCHETYPE}, id);
}
struct Entry {
    ecs::EcsEntity entity;
    assets::AssetHandle ref;
    int32_t order;
};
struct ScriptSystem {
    ecs::EcsWorld *world;
    script::ScriptVm *vm;
    const assets::AssetServer *assets;
    assets::AssetTypeId callback_type;
    ecs::EcsComponent instance;
    uint32_t max, invoked, skipped;
    Entry *entries;
    bool running;
    char error[512];
};
ScriptSystem *script_system_create(ecs::EcsWorld *w, ecs::EcsComponent id, script::ScriptVm *vm, uint32_t max,
                                   const assets::AssetServer *server, assets::AssetTypeId callback_type) {
    if (!w || !script_is_owner(vm) || !server ||
        !assets::asset_type_matches_context(server, callback_type, callback_asset_loader(vm).type_tag, vm) ||
        !max ||
        !ecs::ecs_component_matches(w, id,
                                    {sizeof(ScriptInstance), alignof(ScriptInstance), ecs::ECS_ARCHETYPE}) ||
        size_t(max) > (SIZE_MAX - sizeof(ScriptSystem)) / sizeof(Entry))
        return nullptr;
    auto *s = static_cast<ScriptSystem *>(calloc(1, sizeof(ScriptSystem)));
    if (!s)
        return nullptr;
    s->world = w;
    s->vm = vm;
    s->assets = server;
    s->callback_type = callback_type;
    s->instance = id;
    s->max = max;
    s->entries = static_cast<Entry *>(malloc(size_t(max) * sizeof(Entry)));
    if (!s->entries) {
        free(s);
        return nullptr;
    }
    return s;
}
void script_system_destroy(ScriptSystem *s) {
    if (s && script_is_owner(s->vm) && !s->running) {
        free(s->entries);
        free(s);
    }
}
ScriptStats script_system_stats(const ScriptSystem *s) {
    return s && script_is_owner(s->vm)
               ? ScriptStats{s->invoked, s->skipped, sizeof(ScriptSystem) + s->max * sizeof(Entry)}
               : ScriptStats{};
}
static bool less(const Entry &a, const Entry &b) {
    return a.order != b.order ? a.order < b.order : a.entity.index < b.entity.index;
}
static void sort(Entry *a, uint32_t n) {
    bool sorted = true;
    for (uint32_t i = 1; i < n; ++i)
        if (less(a[i], a[i - 1])) {
            sorted = false;
            break;
        }
    if (sorted)
        return;
    auto sift = [&](uint32_t root, uint32_t count) {
        while (root < count / 2) {
            uint32_t child = root * 2 + 1;
            if (child + 1 < count && less(a[child], a[child + 1]))
                ++child;
            if (!less(a[root], a[child]))
                break;
            Entry t = a[root];
            a[root] = a[child];
            a[child] = t;
            root = child;
        }
    };
    for (uint32_t i = n / 2; i; --i)
        sift(i - 1, n);
    for (uint32_t i = n; i > 1; --i) {
        Entry t = a[0];
        a[0] = a[i - 1];
        a[i - 1] = t;
        sift(0, i - 1);
    }
}
struct Args {
    ecs::EcsEntity entity;
    uint64_t delta;
};
static int arguments(lua_State *lua, void *opaque) {
    const auto &a = *static_cast<const Args *>(opaque);
    lua_pushnumber(lua, a.entity.index);
    lua_pushnumber(lua, a.entity.generation);
    lua_pushnumber(lua, double(a.delta) / 1e9);
    return 3;
}
static bool same(assets::AssetHandle a, assets::AssetHandle b) {
    return a.owner == b.owner && a.generation == b.generation && a.slot == b.slot;
}
static script::ScriptStatus invalid(char *error, size_t capacity, const char *reason) {
    if (error && capacity)
        snprintf(error, capacity, "%s", reason);
    return script::SCRIPT_INVALID;
}
script::ScriptStatus script_system_run(ScriptSystem *s, schedule::Phase phase, uint64_t delta, char *error,
                                       size_t capacity) {
    if (!s || !script_is_owner(s->vm) || s->running || phase > schedule::Phase::Render)
        return invalid(error, capacity, "invalid or reentrant script ECS system");
    s->invoked = s->skipped = 0;
    ecs::EcsQuery q{};
    if (ecs::ecs_query_begin(s->world, {&s->instance, 1}, {}, &q) != ecs::ECS_OK)
        return invalid(error, capacity, "script ECS query failed");
    uint32_t n = 0;
    ecs::EcsBatch b{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&q, &b)) == ecs::ECS_OK) {
        size_t stride{};
        const auto *v = static_cast<const ScriptInstance *>(ecs::ecs_batch_column(&b, s->instance, &stride));
        if (!v || stride != sizeof(ScriptInstance))
            return invalid(error, capacity, "invalid script ECS column");
        for (uint32_t i = 0; i < b.count; ++i) {
            if (!v[i].enabled || v[i].phase != phase)
                continue;
            if (n == s->max)
                return invalid(error, capacity, "script instance limit");
            s->entries[n++] = {b.entities[i], v[i].callback, v[i].order};
        }
    }
    if (status != ecs::ECS_END)
        return invalid(error, capacity, "stale script ECS query");
    sort(s->entries, n);
    s->running = true;
    script::ScriptStatus result = script::SCRIPT_OK;
    for (uint32_t i = 0; i < n; ++i) {
        const auto e = s->entries[i];
        const auto *v =
            static_cast<const ScriptInstance *>(ecs::ecs_get_const(s->world, e.entity, s->instance));
        if (!v || !v->enabled || v->phase != phase || !same(v->callback, e.ref)) {
            ++s->skipped;
            continue;
        }
        // No borrowed ECS pointers retained during callback; native API may structurally mutate.
        const auto *ref =
            static_cast<const script::ScriptRef *>(assets::asset_get(s->assets, e.ref, s->callback_type));
        if (!ref) {
            ++s->skipped;
            continue;
        }
        const auto callback = *ref;
        Args a{e.entity, delta};
        result = script::script_call_ref(s->vm, callback, arguments, 0, nullptr, &a, error, capacity);
        if (result != script::SCRIPT_OK)
            break;
        ++s->invoked;
    }
    s->running = false;
    if (result == script::SCRIPT_OK && error && capacity)
        error[0] = 0;
    return result;
}
bool script_system_callback(ecs::EcsWorld *world, const schedule::SystemFrame &frame, void *opaque) {
    auto *s = static_cast<ScriptSystem *>(opaque);
    if (!s || !script_is_owner(s->vm) || world != s->world || frame.phase > schedule::Phase::Render ||
        (frame.phase == schedule::Phase::Fixed ? !frame.tick : !frame.frame))
        return false;
    const uint64_t delta =
        frame.phase == schedule::Phase::Fixed ? frame.tick->step_ns : frame.frame->delta_ns;
    return script_system_run(s, frame.phase, delta, s->error, sizeof(s->error)) == script::SCRIPT_OK;
}
const char *script_system_error(const ScriptSystem *s) {
    return s && script_is_owner(s->vm) ? s->error : "invalid script system";
}
} // namespace veingine::script
