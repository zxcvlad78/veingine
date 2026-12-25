#pragma once
#include "veingine/ecs/types.hpp"
#include "content/economy_capabilities.hpp"
#include <stddef.h>
#include <stdint.h>

namespace veingine::examples::veinbash {
struct Content;
struct World;
struct InventoryLedger;struct Durability;
constexpr uint32_t inventory_no_item = UINT32_MAX;
constexpr uint32_t inventory_no_tool = inventory_no_item;
struct ResourceAmount {
    uint32_t resource; // zero-based Content resource index
    uint64_t quantity;
};
// Arbitrary named equipment slots authored per actor/body profile. Resource
// IDs are sorted and unique; no human-specific slot enum exists. Initial
// equipment is an actual quantity supplied only during world bootstrap.
struct InventoryEquipmentSlot {
    const char *id;
    const uint32_t *allowed;
    uint32_t allowed_count;
    uint32_t initial{inventory_no_item};
};
struct InventoryConfig {
    uint32_t max_stacks, max_recipe_terms;
    size_t max_bytes;
    uint32_t max_equipment_slots{}; // zero derives a shared pool bound from max_stacks
    uint32_t max_instances{}; // actual unique item ECS entities; zero disables instance acquisition
};
struct InventoryTotals {
    uint64_t units;
    double mass_kg;
    uint32_t stacks;
    InventoryCapacity capacity;
    uint32_t equipped_slots{}; // occupied authored slots
    uint32_t instances{}; // physically distinct item ECS entities
};
struct InventoryStats {
    uint32_t used_stacks, max_stacks;
    size_t allocated_bytes; // requested shared pool/scratch, ECS tracked separately
    uint32_t used_equipment{},max_equipment{},used_instances{},max_instances{};
};
enum InventoryStatus {
    INVENTORY_OK,
    INVENTORY_INVALID,
    INVENTORY_STALE,
    INVENTORY_OWNER,
    INVENTORY_INSUFFICIENT,
    INVENTORY_CAPACITY,
    INVENTORY_LIMIT,
    INVENTORY_TOOL,
    INVENTORY_SEALED,
    INVENTORY_NOT_EMPTY
};

// One owner-thread resource per ECS world. Immutable content and world must
// outlive ledger. Creates sparse component registrations atomically at world setup.
// Slot layouts are borrowed immutable definitions that must outlive the ledger.
// All stock changes use this API. Before removing a container entity, transfer
// its contents and detach it; direct despawn of nonempty stock violates the
// contract and is detected by inventory_integrity, never silently reclaimed.
// Reuse world Owner and InventoryCapacity descriptors; standalone ledgers
// register the same native payload. Existing authored capacity is validated,
// never copied into a second stock state. Legacy/native attachment may supply
// the component if missing; detach only removes capacity it created.
InventoryLedger *inventory_create(ecs::EcsWorld *,const Content *,InventoryConfig,ecs::EcsComponent owner=UINT32_MAX,ecs::EcsComponent capacity=UINT32_MAX,World *authority=nullptr);
void inventory_destroy(InventoryLedger *);
InventoryStatus inventory_attach(InventoryLedger *, ecs::EcsEntity container, ecs::EcsEntity owner,
                                 InventoryCapacity,const InventoryEquipmentSlot *slots=nullptr,uint32_t slot_count=0);
InventoryStatus inventory_detach(InventoryLedger *, ecs::EcsEntity container, ecs::EcsEntity owner);
// Explicit initial-world supply only. Permanently seal after bootstrap.
InventoryStatus inventory_seed(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity container,
                               ResourceAmount);
// Atomic initial provisioning of all authored slot items, including actual
// stock quantities and occupied reservations. Never grants items after seal.
InventoryStatus inventory_seed_slots(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor);
void inventory_finish_bootstrap(InventoryLedger *);
bool inventory_bootstrap_finished(const InventoryLedger *);
// Exact identity is the actual ECS item handle. Location is a native ECS
// payload; container list is just its derived dense traversal index.
struct ItemInstanceView {ecs::EcsEntity entity,container;uint32_t resource,slot;uint32_t durability,maximum;};
InventoryStatus inventory_seed_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity container,uint32_t resource,ecs::EcsEntity *out);
InventoryStatus inventory_transfer_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity item,ecs::EcsEntity destination);
// An exact unequipped item from owned stock, transferred and reserved in one
// transaction. Occupied/incompatible destination leaves the item untouched.
InventoryStatus inventory_transfer_and_equip_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity item,ecs::EcsEntity actor,uint32_t slot);
InventoryStatus inventory_equip_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity item,uint32_t slot);
InventoryStatus inventory_damage_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity item,uint32_t wear);
// Owner-thread wear staging: the exact item's condition and worn reservation
// must still equal the observed snapshot. Commit is a nonstructural write
// immediately following successful preflight, without intervening item edits.
struct InventoryWearWrite {Durability *destination{};uint32_t remaining{};InventoryLedger *ledger{};ecs::EcsEntity container{};bool worn{};};
bool inventory_preflight_wear(InventoryLedger *,ecs::EcsEntity owner,const ItemInstanceView &before,uint32_t remaining,InventoryWearWrite *);
void inventory_commit_wear(InventoryWearWrite);
bool inventory_instance_view(const InventoryLedger *,ecs::EcsEntity item,ItemInstanceView *);
bool inventory_read_instances(const InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity container,ItemInstanceView *,uint32_t capacity,uint32_t *count);
InventoryStatus inventory_loot_instance(InventoryLedger *,const World &,ecs::EcsEntity looter,ecs::EcsEntity item,ecs::EcsEntity recipient);

InventoryStatus inventory_equip_slot(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                    uint32_t slot,uint32_t resource);
InventoryStatus inventory_unequip_slot(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t slot);
// Atomically release all actually occupied matching slots without transferring
// or destroying any item. The owner-thread predicate is pure and must remain
// stable for preflight and commit (used by physical capability loss).
using InventorySlotRelease=bool (*)(void *,uint32_t slot);
InventoryStatus inventory_preflight_release_matching_slots(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,InventorySlotRelease,void *);
InventoryStatus inventory_release_matching_slots(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,InventorySlotRelease,void *);
// Valid empty slot returns inventory_no_item; incompatible/invalid slot fails.
bool inventory_slot_resource(const InventoryLedger *,ecs::EcsEntity actor,uint32_t slot,uint32_t *out);
// Valid empty/commodity slot returns a zero handle; unique worn item returns
// its exact native entity, including a physically worn broken item.
bool inventory_slot_instance(const InventoryLedger *,ecs::EcsEntity actor,uint32_t slot,ecs::EcsEntity *out);
// Occupied equipment only (commodity and unique items), no quantities or
// instance identity. Read-only owner-thread traversal; order is unspecified.
using InventoryEquippedVisitor=bool (*)(void *,uint32_t slot,uint32_t resource);
bool inventory_visit_equipped(const InventoryLedger *,ecs::EcsEntity actor,InventoryEquippedVisitor,void *);
bool inventory_equipped_quantity(const InventoryLedger *,ecs::EcsEntity actor,uint32_t resource,uint64_t *out);
// Read-only authored slot layout and suitability. UI can choose explicitly,
// or select first empty compatible slot (then first occupied compatible).
bool inventory_has_equipped(const InventoryLedger *,ecs::EcsEntity actor,uint32_t resource);
bool inventory_equipment_layout(const InventoryLedger *,ecs::EcsEntity actor,const InventoryEquipmentSlot **slots,uint32_t *count);
bool inventory_slot_accepts(const InventoryLedger *,ecs::EcsEntity actor,uint32_t slot,uint32_t resource);
bool inventory_choose_slot(const InventoryLedger *,ecs::EcsEntity actor,uint32_t resource,uint32_t *slot);

// Missing resource in a valid stock is quantity zero; invalid leaves out unchanged.
bool inventory_quantity(const InventoryLedger *, ecs::EcsEntity container, uint32_t resource, uint64_t *out);
bool inventory_has_container(const InventoryLedger *,ecs::EcsEntity);
// Owner-scoped runtime revision. UINT64_MAX means exhausted; callers must
// disable optimistic gestures rather than reuse an old semantic token.
bool inventory_read_revision(const InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity container,uint64_t *out);
// Only explicitly public authored cargo resources; select the largest actual
// unreserved mass (stable resource ordinal on ties). No stock is copied or
// modified and no quantity, item identity, or private resource is returned.
bool inventory_visual_cargo(const InventoryLedger *,ecs::EcsEntity,uint32_t *resource);
bool inventory_totals(const InventoryLedger *, ecs::EcsEntity container, InventoryTotals *out);
// Owner-scoped, bounded read of actual nonempty stacks in ascending resource order.
// A successful call fills exactly totals.stacks rows and computes totals in the
// same validated pass; no allocation. On failure totals is unchanged and scratch
// rows are unspecified (never use them until success).
bool inventory_read_stacks(const InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity container,
                           ResourceAmount *rows,uint32_t row_capacity,InventoryTotals *totals);
// Largest incoming quantity within the exact ledger unit/mass semantics;
// does not reserve a pool slot (a transfer can atomically free one).
bool inventory_available(const InventoryLedger *, ecs::EcsEntity container, uint32_t resource, uint64_t *out);
InventoryStats inventory_stats(const InventoryLedger *);
bool inventory_integrity(const InventoryLedger *); // cold full ECS/pool audit
// Both containers must belong to this live owner. Caller handles authority,
// distance and work time. Every failed mutation leaves quantities unchanged.
InventoryStatus inventory_transfer(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity src,
                                   ecs::EcsEntity dst, ResourceAmount);
// Authorized match loot: transfer unreserved stock, or exactly one item
// from a named occupied corpse slot. Source is verified as a retained dead
// body in this same world. Recipient is owned by looter. No automatic equip.
InventoryStatus inventory_loot_corpse(InventoryLedger *,const World &,ecs::EcsEntity looter,
                                      ecs::EcsEntity corpse,ecs::EcsEntity recipient,
                                      ResourceAmount,uint32_t source_slot=UINT32_MAX);
// Transfer one actual resource into an explicit compatible slot atomically.
InventoryStatus inventory_transfer_and_equip_slot(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity src,
                                                   ecs::EcsEntity actor,uint32_t slot,uint32_t resource);
// Neutral finite stock in a deposit entity. Required tool is a real resource
// that must be equipped and still held by the actor, or inventory_no_tool.
InventoryStatus inventory_add_deposit(InventoryLedger *, ecs::EcsEntity, uint32_t resource,
                                      uint64_t remaining, uint32_t required_tool);
bool inventory_deposit_remaining(const InventoryLedger *, ecs::EcsEntity, uint64_t *out);
InventoryStatus inventory_extract(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity actor,
                                  ecs::EcsEntity deposit, uint64_t quantity);
// Explicit recipe transition after caller verifies completed processing time.
// Each list sorted strictly by resource ID; positive amounts, at least one
// input. Zero outputs atomically consume materials (e.g. completed construction). A resource may appear in both lists. Reserved equipment cannot leave
// inventory via transfer or recipe; unequip first.
InventoryStatus inventory_convert(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity container,
                                  const ResourceAmount *inputs, uint32_t input_count,
                                  const ResourceAmount *outputs, uint32_t output_count);
} // namespace veingine::examples::veinbash
