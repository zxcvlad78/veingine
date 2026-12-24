#pragma once
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
struct Actors;
// Cells refer to exact authored terrain geometry and restored occupancy;
// the enclosing format must verify the map fingerprint. Flow fields, local
// route handles, spatial grids and numeric terrain revisions never travel.
struct MovementCheckpointRow {
    uint64_t actor{},owner{};
    uint32_t goal{UINT32_MAX},destination{UINT32_MAX},waypoint{UINT32_MAX},detour{UINT32_MAX},steps{},state{};
    float radius{};
    bool tree{},direct{},current{},valid{};
};
extern const schema::Schema movement_checkpoint_schema;
bool movement_checkpoint_collect(const Actors *,MovementCheckpointRow *,uint32_t capacity,uint32_t *count,uint64_t *appearance_serial);
// Requires an unpublished candidate with exact live actor composition, stable
// IDs, transforms and final occupancy, but no routes or movement orders.
// Failed candidate must be discarded; no live publication.
bool movement_checkpoint_restore(Actors *,const MovementCheckpointRow *,uint32_t count,uint64_t appearance_serial,size_t scratch_bytes);
}
