#include "veingine/assets/binary.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
namespace a = veingine::assets;
namespace e = veingine::ecs;
// Entirely application-defined resource. AssetServer has no knowledge of Curve,
// the wire schema or its users in ECS.
struct Curve {
    const float *samples;
    uint32_t count;
};
struct CurveSample {
    a::AssetHandle curve;
    uint32_t index;
    float value;
};
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Asset demo: %s\n", label);
        exit(1);
    }
}
static a::AssetError decode(const a::AssetInput &in, a::AssetArena *arena, void *, void **out) {
    if (in.size < 4 || !in.bytes)
        return {a::ASSET_DECODE, 0};
    uint32_t n = a::read_u32_le(in.bytes);
    if (!n || (in.size - 4) % 4 || (in.size - 4) / 4 != n)
        return {a::ASSET_DECODE, 0};
    auto *curve = static_cast<Curve *>(a::asset_allocate(arena, sizeof(Curve), alignof(Curve)));
    if (!curve)
        return {a::asset_allocation_status(arena), 0};
    auto *samples = static_cast<float *>(a::asset_allocate(arena, size_t(n) * sizeof(float), alignof(float)));
    if (!samples)
        return {a::asset_allocation_status(arena), 0};
    for (uint32_t i = 0; i < n; ++i) {
        samples[i] = a::read_f32_le(in.bytes + 4 + size_t(i) * 4);
        if (!isfinite(samples[i]))
            return {a::ASSET_DECODE, 0};
    }
    *curve = {samples, n};
    *out = curve;
    return {a::ASSET_OK, 0};
}
static bool update(a::AssetServer *server, a::AssetTypeId type, e::EcsWorld *world,
                   e::EcsComponent component) {
    e::EcsQuery q{};
    if (e::ecs_query_begin(world, {&component, 1}, {}, &q) != e::ECS_OK)
        return false;
    e::EcsBatch b{};
    e::EcsStatus status{};
    while ((status = e::ecs_query_next(&q, &b)) == e::ECS_OK) {
        size_t stride{};
        auto *values = static_cast<CurveSample *>(e::ecs_batch_column(&b, component, &stride));
        if (!values || stride != sizeof(CurveSample))
            return false;
        for (uint32_t i = 0; i < b.count; ++i) {
            auto &v = values[i];
            const auto *curve = a::asset_get(server, a::TypedAssetHandle<Curve>{v.curve, type});
            if (!curve)
                continue; // not ready/stale, no fictional resource
            if (v.index >= curve->count)
                return false;
            v.value = curve->samples[v.index];
        }
    }
    return status == e::ECS_END;
}
static void wait(a::AssetServer *server, a::AssetHandle h, uint64_t revision) {
    for (unsigned i = 0; i < 2000; ++i) {
        a::asset_pump(server, 4);
        a::AssetInfo info{};
        check(a::asset_info(server, h, &info) == a::ASSET_OK, "info");
        if (!info.pending) {
            check(info.state == a::ASSET_READY && info.revision == revision, "revision");
            return;
        }
        usleep(1000);
    }
    check(false, "timeout");
}
int main() {
    auto *server = a::asset_server_create({nullptr, 16, 4, 8, 1, 128, 4096, 65536, 256});
    auto *world = e::ecs_create({32, 8, 8});
    e::EcsComponent component{};
    a::AssetTypeId type{};
    a::AssetHandle handle{};
    check(server && world &&
              a::asset_register(server, {decode, nullptr, nullptr, nullptr}, &type) == a::ASSET_OK &&
              e::ecs_register(world, {sizeof(CurveSample), alignof(CurveSample), e::ECS_ARCHETYPE},
                              &component) == e::ECS_OK,
          "create");
    uint8_t bytes[12]{};
    a::write_u32_le(bytes, 2);
    a::write_f32_le(bytes + 4, 2);
    a::write_f32_le(bytes + 8, 7);
    check(a::asset_request_memory(server, type, "curves/example", 0, bytes, sizeof(bytes), &handle) ==
              a::ASSET_OK,
          "request");
    e::EcsEntity objects[2]{};
    check(e::ecs_spawn_many(world, {&component, 1}, 2, objects) == e::ECS_OK, "entities");
    for (uint32_t i = 0; i < 2; ++i) {
        const CurveSample sample{handle, i, 0};
        check(e::ecs_set(world, objects[i], component, &sample) == e::ECS_OK, "component");
    }
    wait(server, handle, 1);
    check(update(server, type, world, component) &&
              static_cast<CurveSample *>(e::ecs_get(world, objects[1], component))->value == 7,
          "custom asset used by ECS");
    a::write_f32_le(bytes + 8, 17);
    check(a::asset_reload_memory(server, handle, bytes, sizeof(bytes)) == a::ASSET_OK, "reload");
    wait(server, handle, 2);
    check(update(server, type, world, component) &&
              static_cast<CurveSample *>(e::ecs_get(world, objects[1], component))->value == 17,
          "same ECS handles, new custom data");
    check(a::asset_release(server, handle) == a::ASSET_OK && a::asset_stats(server).payload_bytes == 0,
          "release all resource bytes");
    e::ecs_destroy(world);
    a::asset_server_destroy(server);
    puts("Custom variable-sized resource: worker decode, ECS handle, revision 2 and full cleanup passed");
}
