#pragma once
#include "simulation/world/map.hpp"
#include "veingine/assets/loader.hpp"
#include <stddef.h>
#include <stdint.h>

namespace veingine::examples::veinbash {

// Resource and entity definition keys remain stable across array reordering.
// Dense indices are zero-based, valid only for the lifetime of this Content.
struct ResourceDef {
    const char *id, *name;
    float unit_mass; // kg per inventory quantity
};
struct ActorDef {
    const char *id, *name, *mesh;
    float hp, speed, radius; // hp, m/s, m
    float sight{}; // view radius, metres; zero means no vision
    float attack_damage{}, attack_reach{}; // HP per strike, gap between body radii in metres
    uint64_t attack_period_ns{},attack_impact_ns{}; // authored cycle and physical impact phase
    const char *race{}; // optional stable authored species/body profile, never a hardcoded category
    float scale_min{1},scale_max{1}; // allowed per-individual uniform body scale
};
struct BuildingDef {
    const char *id, *name, *mesh;
    float hp, width, depth; // hp and footprint dimensions in metres
    float foundation_max_height_delta{}; // permitted vertical variation, metres
    float sight{}; // finished building view radius, metres
};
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
    const ResourceDef *resources;
    uint32_t resource_count;
    const ActorDef *actors;
    uint32_t actor_count;
    const BuildingDef *buildings;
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
    uint32_t max_entries; // aggregate resources + actors + buildings + start sites + map objects + paths + bridges
    size_t max_host_bytes;
    size_t lua_memory_bytes;
    size_t max_source_bytes;
    int instruction_budget;
};

// Standalone bootstrap/test: load a restricted LuaJIT text chunk returning a version=2 content table.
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
bool content_find_resource(const Content &, const char *id, uint32_t *index);
bool content_find_actor(const Content &, const char *id, uint32_t *index);
bool content_find_building(const Content &, const char *id, uint32_t *index);
bool content_find_start(const Content &, const char *id, uint32_t *index);
} // namespace veingine::examples::veinbash
