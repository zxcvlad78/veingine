#pragma once
#include "simulation/world/checkpoint_support.hpp"
#include "veingine/schema/schema.hpp"
namespace veingine::examples::veinbash {
struct World;
struct InventoryLedger;
// Canonical durable rows: container, commodity stack, commodity reservation,
// existing unique item location, deposit. Resource/slot/tool keys are authored
// strings. Item durability and owner/capacity/composition belong to ECSDB,
// not a duplicate ledger snapshot. Candidate must already restore them,
// attach its actual empty containers/layouts and initial authored deposits,
// and create unique entities with stable IDs but without location indexes.
struct InventoryCheckpointRow {
    uint64_t subject{},item{},quantity{};
    uint32_t kind{};
    char resource[128]{},slot[128]{},required_tool[128]{};
    uint64_t stack_identity{};uint32_t x{},y{};bool rotated{};
};
extern const schema::Schema inventory_checkpoint_schema;
extern const schema::Schema physical_inventory_checkpoint_schema;
extern const schema::Schema grid_inventory_checkpoint_schema;
// Candidate-only attach of ownerless unique authored storage, independently
// of untrusted inventory rows. No bootstrap grants.
bool inventory_checkpoint_attach_bag(InventoryLedger *,const World &,ecs::EcsEntity);
uint64_t inventory_checkpoint_revision_floor(const InventoryLedger *);
bool inventory_checkpoint_set_revision_floor(InventoryLedger *,uint64_t);
// Sorted canonical output, count=0 on failure; caller owns bounded storage.
// Requires a sealed authoritative ledger and exact authored source fingerprint
// maintained by the enclosing save format.
bool inventory_checkpoint_collect(const InventoryLedger *,const World &,InventoryCheckpointRow *,uint32_t capacity,uint32_t *count);
// Only unpublished candidate. All malformed rows, memberships, bounds,
// capacity and reservations are checked BEFORE ledger mutation. Allocation
// failure during index reconstruction may leave candidate partially rebuilt:
// discard entire candidate on ANY failure. No live-world publication.
// Scratch bytes cap is explicit; native handles/indices never serialized.
bool inventory_checkpoint_restore(InventoryLedger *,const World &,const InventoryCheckpointRow *,uint32_t count,size_t max_scratch_bytes);
bool inventory_checkpoint_claim(const InventoryLedger *,CheckpointComponents);
}
