#pragma once
#include "simulation/world/fog.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash::server {
// Wire envelope of four canonical ECSDB snapshots, a visible environment sample and one compact per-seat
// fog grid. Fog is a dense spatial field, not an ECS entity per terrain cell.
struct ProjectionEnvelope {uint32_t own_bytes,foreign_bytes,deposit_bytes,equipment_bytes,environment_bytes,columns,rows;uint64_t fog_revision;};
const schema::Schema &projection_envelope_schema();
struct FogProjection {uint32_t columns,rows;uint64_t revision;size_t bytes;};
inline constexpr size_t fog_wire_limit=64u<<10; // protocol byte ceiling, 2 bits/cell
bool fog_projection_size(uint32_t columns,uint32_t rows,size_t *cells,size_t *bytes);
bool fog_projection_encode(const uint8_t *cells,size_t count,uint8_t *wire,size_t bytes);
bool fog_projection_validate(const uint8_t *wire,size_t bytes,size_t cells);
FogCell fog_projection_at(const uint8_t *wire,size_t cells,uint32_t index);
}
