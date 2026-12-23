#pragma once
#include "simulation/world/map.hpp"
#include "content/prefab.hpp"
#include "veingine/assets/loader.hpp"
#include <stddef.h>
#include <stdint.h>

namespace veingine::examples::veinbash {

// Resource and entity definition keys remain stable across array reordering.
// Dense indices are zero-based, valid only for the lifetime of this Content.
struct StartSite {
    const char *id;
    uint32_t building; // index into buildings
    float x, z;        // world position on the centered map
};
// Authored static world object. Uniform visual scale and yaw in radians.
// width/depth are final world-space axis-aligned footprint metres, not scaled
// again by the renderer. Both zero means a passable decoration; otherwise both
// are strictly positive. Authored order remains stable for presentation.
struct MapObject {
    const char *mesh;
    float x, z, yaw, scale, width, depth;
    const char *resource{}, *required_tool{}; // optional resource source
    uint64_t quantity{}, work_ns{};
    float interact_range{};
};
// Full-width capsule around an authored segment, clipped at map bounds.
// Cost is a positive upper bound: paths never increase/reopen blocked cells.
struct MapPath {
    float x0, z0, x1, z1, width;
    uint16_t cost;
};
struct Content {
    const PrefabDefinition *prefabs;uint32_t prefab_count;
    const PrefabComponent *prefab_components;const void *prefab_values;
    const PrefabDefinition *const *resources;
    uint32_t resource_count;
    const PrefabDefinition *const *actors;
    uint32_t actor_count;
    const PrefabDefinition *const *buildings;
    uint32_t building_count;
    const StartSite *starts;
    uint32_t start_count;
    float map_width, map_depth; // derived from terrain dimensions
    TerrainDefinition terrain;
    const char *strings;    // single pool owns all definition strings
    size_t allocated_bytes; // persistent requested array and string bytes
    const MapObject *objects{};
    uint32_t object_count{};
    const MapPath *paths{};
    uint32_t path_count{};
};
struct ContentLimits {
    uint32_t max_entries; // aggregate prefabs + start sites + map objects + paths + bridges
    size_t max_host_bytes;
    size_t lua_memory_bytes;
    size_t max_source_bytes;
    int instruction_budget;
    // Optional project/mod native reflection descriptors, borrowed for every
    // loaded Content/AssetServer lease. Duplicate keys are rejected by ECSDB.
    const schema::Schema *const *additional_schemas{};uint32_t additional_schema_count{};
};

// Standalone bootstrap/test: load a restricted LuaJIT text chunk returning a version=3 component prefab table.
// On failure the previously initialized Content remains unchanged. Initialize
// output with {} or use a previously returned value; free with content_destroy.
bool content_load(Content *, const char *source, size_t size, const ContentLimits &, char *error,
                  size_t error_capacity);
// For standalone heap-owned Content only. AssetServer resources are borrowed
// through handles and reclaimed by the server, not this function.
void content_destroy(Content *);
// Runtime loader for .lua. Limits are borrowed immutable and must outlive
// the server. All resident definition arrays/strings are arena-owned.
assets::AssetLoader content_asset_loader(const ContentLimits *);
const void *content_asset_type_tag();
// Binary search over sorted, immutable definition arrays; output is unchanged
// when the supplied stable key is absent.
bool content_find_prefab(const Content &, const char *id, uint32_t *index);
bool content_find_resource(const Content &, const char *id, uint32_t *index);
bool content_find_actor(const Content &, const char *id, uint32_t *index);
bool content_find_building(const Content &, const char *id, uint32_t *index);
bool content_find_start(const Content &, const char *id, uint32_t *index);
} // namespace veingine::examples::veinbash
