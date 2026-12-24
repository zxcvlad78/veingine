#pragma once
#include "simulation/match/match.hpp"
#include "simulation/actors/action_sample.hpp"
#include "veingine/ecsdb/snapshot.hpp"
namespace veingine::examples::veinbash::server {
// These ordinals identify immutable authored slot/resource keys in the exact
// already-matched catalog. No quantity, durability, item instance or seed.
struct ActorVisualKey {uint64_t appearance_code;ActorActionSample action;};
struct VisualEquipmentRow {uint64_t actor;uint32_t slot,resource;};
struct VisualEquipmentList {VisualEquipmentRow *rows{};uint32_t count{},capacity{};};
const schema::Schema &actor_visual_key_schema();
const schema::Schema &visual_equipment_schema();
void visual_equipment_list_destroy(VisualEquipmentList *);
ecsdb::Database *visual_equipment_catalog();
struct VisualEquipmentWriter;
VisualEquipmentWriter *visual_equipment_writer_create(uint32_t row_limit);
void visual_equipment_writer_destroy(VisualEquipmentWriter *);
// Inputs are the already authorized projected owned/visible lists, individually
// sorted by stable actor/entity identity. No second world/visibility scan.
bool visual_equipment_encode(VisualEquipmentWriter *,const MatchRuntime &,uint64_t signature,
                             const ecsdb::SnapshotEntity *owned,uint32_t own_count,
                             const ecsdb::SnapshotEntity *foreign,uint32_t foreign_count,
                             void *wire,size_t capacity,size_t *written);
bool visual_equipment_decode(ecsdb::Draft *,const void *,size_t,uint64_t signature,uint64_t tick,
                             uint32_t row_limit,VisualEquipmentList *candidate);
}
