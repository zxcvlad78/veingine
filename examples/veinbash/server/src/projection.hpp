#pragma once
#include "simulation/match/match.hpp"
#include "veingine/ecsdb/snapshot.hpp"
#include "stock.hpp"
#include "projection_fog.hpp"
#include "visual_equipment.hpp"
namespace veingine::examples::veinbash::server {
// Default logical budget and immutable application frame ceiling. Larger
// logical snapshots are explicit opt-in; a frame never exceeds 256KiB.
inline constexpr uint32_t projection_limit=512,projection_deposit_limit=4096;
inline constexpr size_t projection_wire_limit=256u<<10;
struct ProjectionLimits {uint32_t entity_rows{projection_limit},logical_bytes{uint32_t(projection_wire_limit)};};
bool projection_limits_valid(ProjectionLimits);
ProjectionLimits projection_limits_min(ProjectionLimits,ProjectionLimits);
uint32_t projection_equipment_rows_limit(ProjectionLimits);
inline constexpr uint16_t projection_channel=3,projection_type=1;
struct ProjectionWriter;
struct ProjectionIndexStats {size_t allocated_bytes;uint64_t builds;uint32_t rows,occupied_cells;};
ProjectionWriter *projection_writer_create(const MatchRuntime *,ProjectionLimits={});
void projection_writer_destroy(ProjectionWriter *);
bool projection_encode(ProjectionWriter *,const MatchRuntime &,ecs::EcsEntity owner,uint64_t content_signature,
                       const uint8_t **bytes,size_t *size,ProjectionLimits={}); // borrowed until next encode
// Explicitly shared immutable transport epoch. Invalidate before any native
// mutation (even a rejected command), and before the next transport pump.
// Direct projection_encode always scans fresh. Tick/map revision changes also
// rebuild; fog is read live for every selection and never cached.
void projection_writer_invalidate(ProjectionWriter *);
bool projection_encode_batch(ProjectionWriter *,const MatchRuntime &,ecs::EcsEntity owner,uint64_t content_signature,
                             const uint8_t **bytes,size_t *size,ProjectionLimits={});
ProjectionIndexStats projection_writer_index_stats(const ProjectionWriter *);
struct EntityRenderKey {char prefab[128];uint32_t player,visibility_cell;};
const schema::Schema &entity_render_key_schema();
struct ProjectedEntity {uint64_t id;scene::Transform transform;Health health;bool has_health,owned,movable,building,finished,has_stock;EntityRenderKey render;StockSummary stock;uint64_t appearance_code;uint32_t equipment_offset,equipment_count;ActorActionSample action;float effective_speed;};
struct DepositRenderData {uint32_t deposit,resource,access_cell;uint64_t remaining;};
struct ProjectedDeposit {uint64_t id;scene::Transform transform;DepositRenderData render;};
struct Projection {
    ecsdb::Database *catalog{};
    ecsdb::Draft *draft{};
    ecsdb::Database *deposit_catalog{};ecsdb::Draft *deposit_draft{};
    ecsdb::Database *equipment_catalog{};ecsdb::Draft *equipment_draft{};
    VisualEquipmentList equipment{},equipment_candidate{};
    ProjectedEntity *current{},*candidate{};
    ProjectedDeposit *deposits{},*deposit_candidate{};
    uint8_t *fog_wire{},*fog_candidate{};FogProjection fog{};EnvironmentSample environment{};
    uint64_t content_signature{},tick{},ordinal{},processed_order{};
    ProjectionLimits limits{};
    uint32_t count{},deposit_count{},entity_capacity{},candidate_capacity{};
};
bool projection_init(Projection *,uint64_t expected_content_signature,ProjectionLimits={});
void projection_destroy(Projection *);
bool projection_apply(Projection *,const void *,size_t,uint64_t tick,uint64_t ordinal,uint64_t processed_order);
const ProjectedDeposit *projection_find_deposit(const Projection &,uint64_t id);
FogCell projection_fog_at(const Projection &,uint32_t index);
const ProjectedEntity *projection_find(const Projection &,uint64_t id);
const VisualEquipmentRow *projection_equipment_rows(const Projection &,const ProjectedEntity &,uint32_t *count);
bool projection_equipped_resource(const Projection &,const ProjectedEntity &,uint32_t slot,uint32_t *resource);
} // namespace veingine::examples::veinbash::server
