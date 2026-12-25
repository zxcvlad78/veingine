#pragma once
#include "simulation/match/match_checkpoint.hpp"
#include "simulation/world/world_save_links.hpp"
#include "veingine/ecsdb/snapshot.hpp"
namespace veingine::examples::veinbash {
// Stable origin metadata, separate from actual reflected component payload.
// Authored placement/deposit ordinals only refer to the exact fingerprinted
// authored map. No local handles, saved raster cells or prefab default copies.
struct MatchWorldEntityRow {
    uint64_t id{};
    char prefab[128]{};
    uint32_t map_object{UINT32_MAX},deposit{UINT32_MAX};
    bool stamp{},occupied{};
};
extern const schema::Schema match_world_entity_schema;
// Native immutable capabilities must match authored origin before capture and after candidate restore.
bool match_world_physical_authoring(const World &,ecs::EcsEntity);
// Caller bounds output rows and ECSDB bytes, plus a terrain base-cost span.
// Unknown/unaddressed simulation state, non-flat hierarchy, unsupported legacy
// synthetic capacity or inconsistent physical raster fail closed.
bool match_world_checkpoint_capture(const MatchRuntime &,uint64_t fingerprint,MatchWorldEntityRow *,ecsdb::SnapshotEntity *,
                                   uint32_t capacity,uint32_t *count,uint64_t *issued,uint16_t *base_costs,uint32_t cells,
                                   void *wire,size_t wire_capacity,size_t *written,size_t scratch_bytes);
// Restore into private empty MatchRuntime candidate. Existing authored shell
// entities are matched by stable source/placement/roster identity. Dynamic
// entities are spawned from exact decoded ECSDB composition, not prefab
// defaults. Rebuild physical occupancy before inventory/movement/task restore.
bool match_world_checkpoint_restore(MatchRuntime &,uint64_t fingerprint,uint64_t tick,const MatchWorldEntityRow *,uint32_t count,uint64_t issued,
                                   const WorldSaveLink *,uint32_t link_count,const MatchCheckpointPlayer *,uint32_t player_count,
                                   const uint16_t *base_costs,uint32_t cells,const void *wire,size_t wire_size,size_t scratch_bytes);
}
