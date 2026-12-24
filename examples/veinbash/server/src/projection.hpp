#pragma once
#include "simulation/match/match.hpp"
#include "veingine/ecsdb/snapshot.hpp"
#include "stock.hpp"
#include "projection_fog.hpp"
#include "visual_equipment.hpp"
namespace veingine::examples::veinbash::server {
// One local diagnostic frame. Fail closed if count or byte limit exceeded.
inline constexpr uint32_t projection_limit=512,projection_deposit_limit=4096;
inline constexpr size_t projection_wire_limit=256u<<10;
// Equipment rows are bounded by minimum wire identity+payload size, not a
// per-actor slot enum. The actual frame budget remains authoritative.
inline constexpr uint32_t projection_equipment_limit=uint32_t(projection_wire_limit/(sizeof(uint64_t)+sizeof(VisualEquipmentRow)));
inline constexpr uint16_t projection_channel=3,projection_type=1;
struct ProjectionWriter;
ProjectionWriter *projection_writer_create(const MatchRuntime *);
void projection_writer_destroy(ProjectionWriter *);
bool projection_encode(ProjectionWriter *,const MatchRuntime &,ecs::EcsEntity owner,uint64_t content_signature,
                       const uint8_t **bytes,size_t *size); // borrowed until next encode
struct EntityRenderKey {char prefab[128];uint32_t player,visibility_cell;};
const schema::Schema &entity_render_key_schema();
struct ProjectedEntity {uint64_t id;scene::Transform transform;Health health;bool has_health,owned,movable,building,finished,has_stock;EntityRenderKey render;StockSummary stock;uint64_t appearance_code;uint32_t equipment_offset,equipment_count;};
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
    uint32_t count{},deposit_count{};
};
bool projection_init(Projection *,uint64_t expected_content_signature);
void projection_destroy(Projection *);
bool projection_apply(Projection *,const void *,size_t,uint64_t tick,uint64_t ordinal,uint64_t processed_order);
const ProjectedDeposit *projection_find_deposit(const Projection &,uint64_t id);
FogCell projection_fog_at(const Projection &,uint32_t index);
const ProjectedEntity *projection_find(const Projection &,uint64_t id);
const VisualEquipmentRow *projection_equipment_rows(const Projection &,const ProjectedEntity &,uint32_t *count);
bool projection_equipped_resource(const Projection &,const ProjectedEntity &,uint32_t slot,uint32_t *resource);
} // namespace veingine::examples::veinbash::server
