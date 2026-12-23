#pragma once
#include "veingine/ecs/types.hpp"
#include <stddef.h>
#include <stdint.h>

namespace veingine::examples::veinbash {
struct Content;
struct InventoryLedger;
constexpr uint32_t inventory_no_tool = UINT32_MAX;
struct ResourceAmount {
    uint32_t resource; // zero-based Content resource index
    uint64_t quantity;
};
struct InventoryCapacity {
    uint64_t units; // UINT64_MAX explicitly allows the full quantity range
    double mass_kg; // positive finite limit
};
struct InventoryConfig {
    uint32_t max_stacks, max_recipe_terms;
    size_t max_bytes;
};
struct InventoryTotals {
    uint64_t units;
    double mass_kg;
    uint32_t stacks, equipped; // equipped resource or inventory_no_tool
    InventoryCapacity capacity;
};
struct InventoryStats {
    uint32_t used_stacks, max_stacks;
    size_t allocated_bytes; // requested shared pool/scratch, ECS tracked separately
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
// outlive ledger. Creates three sparse component registrations at world setup;
// if registration fails, caller should discard the partially configured world.
// All stock changes use this API. Before removing a container entity, transfer
// its contents and detach it; direct despawn of nonempty stock violates the
// contract and is detected by inventory_integrity, never silently reclaimed.
InventoryLedger *inventory_create(ecs::EcsWorld *, const Content *, InventoryConfig);
void inventory_destroy(InventoryLedger *);
InventoryStatus inventory_attach(InventoryLedger *, ecs::EcsEntity container, ecs::EcsEntity owner,
                                 InventoryCapacity);
InventoryStatus inventory_detach(InventoryLedger *, ecs::EcsEntity container, ecs::EcsEntity owner);
// Explicit initial-world supply only. Permanently seal after bootstrap.
InventoryStatus inventory_seed(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity container,
                               ResourceAmount);
void inventory_finish_bootstrap(InventoryLedger *);
// Missing resource in a valid stock is quantity zero; invalid leaves out unchanged.
bool inventory_quantity(const InventoryLedger *, ecs::EcsEntity container, uint32_t resource, uint64_t *out);
bool inventory_totals(const InventoryLedger *, ecs::EcsEntity container, InventoryTotals *out);
// Largest incoming quantity within the exact ledger unit/mass semantics;
// does not reserve a pool slot (a transfer can atomically free one).
bool inventory_available(const InventoryLedger *, ecs::EcsEntity container, uint32_t resource, uint64_t *out);
InventoryStats inventory_stats(const InventoryLedger *);
bool inventory_integrity(const InventoryLedger *); // cold full ECS/pool audit
// Both containers must belong to this live owner. Caller handles authority,
// distance and work time. Every failed mutation leaves quantities unchanged.
InventoryStatus inventory_transfer(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity src,
                                   ecs::EcsEntity dst, ResourceAmount);
// Transfer precisely one existing resource and equip it atomically. No stock or
// equipment changes on failure, even when adding the sparse equipped component
// would exceed the ECS memory budget. Previous equipment remains held.
InventoryStatus inventory_transfer_and_equip(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity src,
                                              ecs::EcsEntity actor, uint32_t resource);
InventoryStatus inventory_equip(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity actor,
                                uint32_t resource);
InventoryStatus inventory_unequip(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity actor);
// Neutral finite stock in a deposit entity. Required tool is a real resource
// that must be equipped and still held by the actor, or inventory_no_tool.
InventoryStatus inventory_add_deposit(InventoryLedger *, ecs::EcsEntity, uint32_t resource,
                                      uint64_t remaining, uint32_t required_tool);
bool inventory_deposit_remaining(const InventoryLedger *, ecs::EcsEntity, uint64_t *out);
InventoryStatus inventory_extract(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity actor,
                                  ecs::EcsEntity deposit, uint64_t quantity);
// Explicit recipe transition after caller verifies completed processing time.
// Each list sorted strictly by resource ID; positive amounts, at least one
// input. Zero outputs atomically consume materials (e.g. completed construction). A resource may appear in both lists. Last equipped tool cannot leave
// inventory via transfer or recipe; unequip first.
InventoryStatus inventory_convert(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity container,
                                  const ResourceAmount *inputs, uint32_t input_count,
                                  const ResourceAmount *outputs, uint32_t output_count);
} // namespace veingine::examples::veinbash
