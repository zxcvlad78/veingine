#pragma once
#include "simulation/world/map.hpp"
#include "content/prefab.hpp"
#include "content/map_seed.hpp"
#include "veingine/assets/loader.hpp"
#include <stddef.h>
#include <float.h>
#include <stdint.h>

namespace veingine::schema {struct SchemaBundle;}
namespace veingine::examples::veinbash {

// Resource and entity definition keys remain stable across array reordering.
// Dense indices are zero-based, valid only for the lifetime of this Content.
struct StartSite {
    const char *id;
    uint32_t building; // index into buildings
    float x, z;        // world position on the centered map
};
// Authored static placement. Named prefab instances share authored Mesh and
// native capabilities. By default scale converts prefab Footprint to final
// world-space metres; a schema-validated native Footprint instance override
// can instead author measured final dimensions independently of visual scale.
// yaw is visual (axis-aligned stamp). Legacy inline records retain explicit
// final dimensions and mesh; named placements never duplicate prefab mesh.
struct MapObject {
    const char *mesh;
    float x, z, yaw, scale, width, depth;
    const char *resource{}, *required_tool{}; // optional resource source
    uint64_t quantity{}, work_ns{};
    float interact_range{};
    uint32_t prefab{UINT32_MAX}; // resolved global prefab index; sentinel legacy inline placement
    // width/depth also hold the optional named native instance override;
    // both zero means use prefab default (or passable if absent).
    float foundation_max_height_delta{};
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
    // Zero version: authored map, unchanged. Generation identity is separate
    // from source bytes and must participate in future session/save negotiation.
    uint32_t generation_version{},generation_seed{},generation_slot_cells{},generation_groundcover_first{};
    const uint8_t *biome_surface{}; // optional normalized row-major four surface weights per terrain cell
    uint8_t biome_strength{}; // authored control coverage, leaving physical slope/height blend in the residual
    const schema::SchemaBundle *schema_bundle{}; // external pinned owner outlives Content and every World
    bool physical_inventory_profile{}; // opt-in authoring policy, not a component or storage authority
    bool storage_grid_profile{}; // explicit authored grid format; older physical profile unchanged
};
inline const PrefabDefinition *map_object_prefab(const Content &c,const MapObject &o){
    return c.prefabs&&o.prefab<c.prefab_count?c.prefabs+o.prefab:nullptr;
}
inline const char *map_object_mesh(const Content &c,const MapObject &o){
    if(o.prefab==UINT32_MAX)return o.mesh;
    const auto *p=map_object_prefab(c,o);return p?prefab_mesh(*p):nullptr;
}
inline bool map_object_shape(const Content &c,const MapObject &o,Footprint *out){
    if(!out)return false;
    if(o.prefab==UINT32_MAX){*out={o.width,o.depth,o.foundation_max_height_delta};return true;}
    const auto *p=map_object_prefab(c,o);if(!p)return false;
    const auto *shape=prefab_footprint(*p);
    if(o.width!=0||o.depth!=0){
        const Footprint instance{o.width,o.depth,o.foundation_max_height_delta};
        if(!shape||!schema::schema_value_valid(footprint_schema,&instance))return false;
        *out=instance;return true;
    }
    if(!shape){*out={};return true;}
    const double width=double(shape->width)*o.scale,depth=double(shape->depth)*o.scale;
    if(!(width>0&&width<=FLT_MAX&&depth>0&&depth<=FLT_MAX))return false;
    const Footprint scaled{float(width),float(depth),shape->foundation_max_height_delta};
    if(!(scaled.width>0&&scaled.depth>0))return false;
    *out=scaled;return true;
}
struct ContentLimits {
    uint32_t max_entries; // aggregate prefabs + start sites + map objects + paths + bridges
    size_t max_host_bytes;
    size_t lua_memory_bytes;
    size_t max_source_bytes;
    int instruction_budget;
    // Optional project/mod native reflection descriptors, borrowed for every
    // loaded Content/AssetServer lease. Duplicate keys are rejected by ECSDB.
    const schema::Schema *const *additional_schemas{};uint32_t additional_schema_count{};
    // Optional immutable per-load seed and version. Passed as chunk arguments; a
    // scenario must explicitly produce matching generated terrain or fail.
    // AssetServer users must register distinct immutable configuration/cache
    // identity for different seeds, not mutate a borrowed live loader limit.
    bool has_seed_override{};uint32_t seed_override{};
    uint32_t generation_version_override{map_generation_version};
    // Typed immutable mod schema bundle; mutually exclusive with trusted
    // additional_schemas. Carries the authored custom insertion graph.
    const schema::SchemaBundle *schema_bundle{};
    bool physical_inventory_profile{}; // explicit experimental profile; legacy registry otherwise unchanged
    bool storage_grid_profile{}; // requires physical inventory profile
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
