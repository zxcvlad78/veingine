#pragma once
#include "veingine/ecs/types.hpp"
#include "content/economy_capabilities.hpp"
#include "simulation/economy/inventory_grid.hpp"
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
struct GripCapacity {uint64_t units;double mass_kg;};
inline bool grip_capacity_valid(const GripCapacity &v){return v.units>0&&isfinite(v.mass_kg)&&v.mass_kg>0;}
struct InventoryWorkSupport {
    uint32_t resource;const uint32_t *slots;uint32_t slot_count;
    uint32_t output_slot{inventory_no_item};float release_forward_metres{},release_lateral_metres{},release_yaw{};uint64_t pickup_ns{},pickup_recovery_ns{};
};
inline bool inventory_work_contact_valid(const InventoryWorkSupport &v){
    if(v.output_slot==inventory_no_item)return !v.release_forward_metres&&!v.release_lateral_metres&&!v.release_yaw&&!v.pickup_ns&&!v.pickup_recovery_ns;
    return v.slot_count&&isfinite(v.release_forward_metres)&&isfinite(v.release_lateral_metres)&&(v.release_forward_metres||v.release_lateral_metres)&&isfinite(v.release_yaw)&&v.pickup_ns&&v.pickup_recovery_ns<=UINT64_MAX-v.pickup_ns;
}
struct InventoryEquipmentSlot {
    const char *id;
    const uint32_t *allowed;
    uint32_t allowed_count;
    uint32_t initial{inventory_no_item};
    const GripCapacity *grip{}; // actual commodity grip policy, not loose storage
    const InventoryWorkSupport *work{};uint32_t work_count{}; // immutable explicit tool-use policy
};
struct InventoryEndpoint {ecs::EcsEntity container{};uint32_t slot{inventory_no_item};};
struct InventoryCarrier {InventoryEndpoint endpoint{};uint32_t mount_slot{inventory_no_item};};
struct InventoryConfig {
    uint32_t max_stacks, max_recipe_terms;
    size_t max_bytes;
    uint32_t max_equipment_slots{}; // zero derives a shared pool bound from max_stacks
    uint32_t max_instances{}; // actual unique item ECS entities; zero disables instance acquisition
    uint32_t max_ground_stacks{}; // ground entities + reserved detachable grips; zero disables commodity drops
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
    uint32_t used_equipment{},max_equipment{},used_instances{},max_instances{},used_ground_stacks{},max_ground_stacks{},reserved_grip_ground{};
};
// Grid stack identity is stable within the running ledger, independent of
// the reusable pool index. Quantity exists exclusively in the native Stack.
struct InventoryGridEntryView {uint64_t identity;ResourceAmount amount;StoragePlacement placement;bool instance{};uint32_t durability{},maximum{};};
struct InventoryGridGesture {uint64_t body_revision,bag_revision;};
struct InventoryGridTransferGesture {uint64_t body_revision,source_revision,destination_revision;};
enum class InventoryGridMode:uint8_t {commit,preview};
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

// Opt-in actual mounted-grid commodity pilot. The only mutations are exact
// same-body grip<->bag, bag<->bag and reposition/merge. No pooled write fallback.
bool inventory_grid_layout(const InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity bag,StorageGrid *out);
bool inventory_grid_read(const InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity bag,InventoryGridEntryView *rows,uint32_t capacity,uint32_t *count);
InventoryStatus inventory_grid_stow(InventoryLedger *,ecs::EcsEntity owner,InventoryEndpoint grip,ecs::EcsEntity bag,InventoryGridGesture,ResourceAmount,StoragePlacement,uint64_t merge_stack=0,InventoryGridMode mode=InventoryGridMode::commit);
InventoryStatus inventory_grid_take(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity bag,uint64_t stack,InventoryEndpoint grip,InventoryGridGesture,uint64_t quantity,InventoryGridMode mode=InventoryGridMode::commit);
InventoryStatus inventory_grid_reposition(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity bag,uint64_t stack,uint64_t bag_revision,StoragePlacement,InventoryGridMode mode=InventoryGridMode::commit);
// Direct mounted bag-to-bag handling: stable full stack/item identity, exact
// revisions on both containers and body, real compatible empty handling grip.
InventoryStatus inventory_grid_transfer(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity source,ecs::EcsEntity destination,InventoryEndpoint empty_grip,InventoryGridTransferGesture,uint64_t stack,uint64_t quantity,StoragePlacement,uint64_t merge_stack=0,InventoryGridMode mode=InventoryGridMode::commit);
InventoryStatus inventory_grid_transfer_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity source,ecs::EcsEntity destination,InventoryEndpoint empty_grip,InventoryGridTransferGesture,ecs::EcsEntity item,StoragePlacement,InventoryGridMode mode=InventoryGridMode::commit);


// Direct physical handling between a real grid and ground requires a
// compatible empty authored grip. No intermediate stock is fabricated.
InventoryStatus inventory_grid_drop_stack(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity bag,uint64_t stack,InventoryEndpoint empty_grip,InventoryGridGesture,uint64_t quantity,float x,float z,ecs::EcsEntity *out,InventoryGridMode mode=InventoryGridMode::commit);
InventoryStatus inventory_grid_pickup_stack(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity ground,uint64_t ground_revision,ecs::EcsEntity bag,InventoryEndpoint empty_grip,InventoryGridGesture,uint64_t quantity,StoragePlacement,uint64_t merge_stack=0,InventoryGridMode mode=InventoryGridMode::commit);

// Exact actual unique non-container item moves between authored body sockets
// and actual grid placement. Capacity-bearing items never become nested.
InventoryStatus inventory_grid_drop_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity bag,ecs::EcsEntity item,InventoryEndpoint empty_grip,InventoryGridGesture,float x,float z,InventoryGridMode mode=InventoryGridMode::commit);
InventoryStatus inventory_grid_pickup_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity item,uint64_t ground_revision,ecs::EcsEntity bag,InventoryEndpoint empty_grip,InventoryGridGesture,StoragePlacement,InventoryGridMode mode=InventoryGridMode::commit);
InventoryStatus inventory_grid_stow_instance(InventoryLedger *,ecs::EcsEntity owner,InventoryEndpoint source,ecs::EcsEntity bag,InventoryGridGesture,ecs::EcsEntity item,StoragePlacement,InventoryGridMode mode=InventoryGridMode::commit);
InventoryStatus inventory_grid_take_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity bag,ecs::EcsEntity item,InventoryEndpoint destination,InventoryGridGesture,InventoryGridMode mode=InventoryGridMode::commit);
InventoryStatus inventory_grid_reposition_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity bag,ecs::EcsEntity item,uint64_t bag_revision,StoragePlacement,InventoryGridMode mode=InventoryGridMode::commit);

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
// Experimental authority-only physical profile. A slot-only entity has no
// InventoryCapacity component and no loose stock; unique items occupy
// explicitly authored empty slots. Match/save/network integration not enabled.
InventoryStatus inventory_attach_slots(InventoryLedger *,ecs::EcsEntity,ecs::EcsEntity,
                                      const InventoryEquipmentSlot *,uint32_t);
InventoryStatus inventory_detach(InventoryLedger *, ecs::EcsEntity container, ecs::EcsEntity owner);
// Explicit initial-world supply only. Permanently seal after bootstrap.
InventoryStatus inventory_seed(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity container,
                               ResourceAmount);
// Atomic initial provisioning of all authored slot items, including actual
// stock quantities and occupied reservations. Never grants items after seal.
InventoryStatus inventory_seed_slots(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor);
// Reserve bounded cold staging for the largest authored unique recipe batch.
// The reserve survives bootstrap sealing; no recipe-time heap growth is needed.
bool inventory_reserve_unique_outputs(InventoryLedger *,uint32_t count);
void inventory_finish_bootstrap(InventoryLedger *);
bool inventory_bootstrap_finished(const InventoryLedger *);
// Exact identity is the actual ECS item handle. Location is a native ECS
// payload; container list is just its derived dense traversal index.
struct ItemInstanceView {ecs::EcsEntity entity,container;uint32_t resource,slot;uint32_t durability,maximum;};
// Ownerless actual world item. Position is a read-only projection of its
// live scene Transform; revision is the exact ground-location ABA token.
struct GroundItemView {ItemInstanceView item{};float x{},y{},z{};double mass_kg{};uint64_t revision{};};
bool inventory_ground_view(const InventoryLedger *,ecs::EcsEntity item,GroundItemView *);
InventoryStatus inventory_drop_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,
        ecs::EcsEntity item,uint32_t source_slot,uint64_t source_revision,float x,float z);
InventoryStatus inventory_pickup_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,
        ecs::EcsEntity item,uint32_t destination_slot,uint64_t ground_revision,uint64_t destination_revision);
// One actual ownerless commodity entity with canonical quantity; its
// resource origin is the immutable PrefabRef, not a second resource field.
struct GroundStackView {ecs::EcsEntity entity{};ResourceAmount amount{};float x{},y{},z{};double mass_kg{};uint64_t revision{};};
bool inventory_ground_stack_view(const InventoryLedger *,ecs::EcsEntity,GroundStackView *);
// Read-only ECS traversal key, not the private GroundLocation layout.
// Only query canonical ground entities; do not mutate this component.
ecs::EcsComponent inventory_ground_component(const InventoryLedger *);
bool inventory_ground_revision(const InventoryLedger *,ecs::EcsEntity,uint64_t *);
using GroundContactVisible=bool (*)(void *,ecs::EcsEntity owner,float x,float z);
// Trusted native completed-work contact primitive; caller validates source access,
// timing and occupancy release. Not a player command or script binding.
InventoryStatus inventory_extract_ground_contact(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,
        ecs::EcsEntity source,ecs::EcsEntity exact_tool,InventoryEndpoint,uint64_t quantity,uint64_t expected_remaining,uint64_t actor_revision,
        float reach,GroundContactVisible,void *,GroundStackView *);

InventoryStatus inventory_drop_stack(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity worker,InventoryEndpoint source,
        ResourceAmount,uint64_t source_revision,float x,float z,ecs::EcsEntity *out,bool commit=true);
InventoryStatus inventory_pickup_stack(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity worker,ecs::EcsEntity ground,
        InventoryEndpoint destination,uint64_t quantity,uint64_t ground_revision,uint64_t destination_revision,bool commit=true);
InventoryStatus inventory_seed_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity container,uint32_t resource,ecs::EcsEntity *out);
// Seed one actual capacity-bearing unique item into an existing warehouse.
// Its own commodity ledger remains attached to its exact entity. Cannot
// nest unique items; only an equipped bag on a slot-only entity accepts edits.
InventoryStatus inventory_seed_container_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity container,uint32_t resource,ecs::EcsEntity *out);
InventoryStatus inventory_transfer_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity item,ecs::EcsEntity destination);
// An exact unequipped item from owned stock, transferred and reserved in one
// transaction. Occupied/incompatible destination leaves the item untouched.
InventoryStatus inventory_transfer_and_equip_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity item,ecs::EcsEntity actor,uint32_t slot);
// Move a worn unique item directly to real storage or another exact slot.
// Source and destination semantic revisions prevent replay/ABA; destination
// slot UINT32_MAX means genuine capacitated storage, never loose body stock.
// Exact source and destination revisions, including an unmounted source.
// Preview runs the same native capacity/link preflight without mutation.
InventoryStatus inventory_move_instance_exact(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity item,
        ecs::EcsEntity source,uint32_t source_slot,uint64_t source_revision,ecs::EcsEntity destination,uint32_t destination_slot,uint64_t destination_revision,bool commit=true);
InventoryStatus inventory_move_equipped_instance(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity item,
        ecs::EcsEntity source,uint32_t slot,uint64_t source_revision,ecs::EcsEntity destination,uint32_t destination_slot,uint64_t destination_revision);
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
// Physical corpse custody: direct exact worn item or held commodity into an
// actual recipient slot. Match owns range/visibility and busy-state policy.
InventoryStatus inventory_loot_instance_exact(InventoryLedger *,const World &,ecs::EcsEntity looter,ecs::EcsEntity item,
        InventoryEndpoint source,uint64_t source_revision,InventoryEndpoint destination,uint64_t destination_revision,bool commit=true);
InventoryStatus inventory_loot_grip_exact(InventoryLedger *,const World &,ecs::EcsEntity looter,InventoryEndpoint source,
        uint64_t source_revision,InventoryEndpoint destination,uint64_t destination_revision,ResourceAmount,bool commit=true);
InventoryStatus inventory_loot_instance(InventoryLedger *,const World &,ecs::EcsEntity looter,ecs::EcsEntity item,ecs::EcsEntity recipient);

InventoryStatus inventory_equip_slot(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                    uint32_t slot,uint32_t resource);
InventoryStatus inventory_unequip_slot(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t slot);
// Atomically release all actually occupied matching slots without transferring
// or destroying any item. The owner-thread predicate is pure and must remain
// stable for preflight and commit (used by physical capability loss).
// Cold, owner-thread preparation of true detachable custody. Reserve actual
// ground (and unique held) prefab signatures, and a single bounded release
// workspace derived from the authored maximum dependent slots. No entities.
bool inventory_reserve_ground_resource(InventoryLedger *,uint32_t resource);
bool inventory_reserve_release_workspace(InventoryLedger *,uint32_t slots);
using InventorySlotRelease=bool (*)(void *,uint32_t slot);
InventoryStatus inventory_preflight_release_matching_slots(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,InventorySlotRelease,void *);
InventoryStatus inventory_release_matching_slots(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,InventorySlotRelease,void *);
// One physical support-loss transaction per owner thread. Stage all ground
// storage privately; abort on any failed preflight. Commit may only follow
// unchanged source revision and publishes real ground identities/contents.
// An empty loss succeeds without staging. Abort retains pending handles if
// a structure lock temporarily prevents rollback; retry after unlocking.
// staged is true exactly when this invocation owns a pending transaction,
// including an error whose private rollback must be retried.
InventoryStatus inventory_stage_physical_release(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,InventorySlotRelease,void *,bool *staged=nullptr);
InventoryStatus inventory_commit_physical_release(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor);
bool inventory_abort_physical_release(InventoryLedger *);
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
// Physical direct extraction is only enabled for explicitly zero-support work.
bool inventory_tool_usable(const InventoryLedger *,ecs::EcsEntity actor,uint32_t resource,bool direct_transfer_only=false);
struct InventoryGroundWork {ecs::EcsEntity tool{};uint32_t primary_slot{inventory_no_item};const InventoryWorkSupport *policy{};};
bool inventory_ground_work_find(const InventoryLedger *,ecs::EcsEntity actor,uint32_t tool_resource,uint32_t output_resource,bool allow_loaded,InventoryGroundWork *);
bool inventory_ground_work_bound(const InventoryLedger *,ecs::EcsEntity actor,ecs::EcsEntity exact_tool,uint32_t primary_slot,uint32_t tool_resource,uint32_t output_resource,bool allow_loaded,InventoryGroundWork *);

bool inventory_deposit_tool_usable(const InventoryLedger *,ecs::EcsEntity actor,ecs::EcsEntity deposit);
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
// Exact physical endpoint (stock or authored grip). Quantity excludes
// legacy reservations but includes actual commodity held in the named grip.
bool inventory_endpoint_quantity(const InventoryLedger *,InventoryEndpoint,uint32_t,uint64_t *);
bool inventory_endpoint_available(const InventoryLedger *,InventoryEndpoint,uint32_t,uint64_t *);
bool inventory_choose_carrier(const InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,uint32_t resource,bool existing_first,InventoryCarrier *);
bool inventory_carrier_valid(const InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity actor,InventoryCarrier);
InventoryStatus inventory_transfer_endpoint(InventoryLedger *,ecs::EcsEntity owner,InventoryEndpoint source,InventoryEndpoint destination,ResourceAmount);
InventoryStatus inventory_extract_to_endpoint(InventoryLedger *,ecs::EcsEntity owner,ecs::EcsEntity worker,ecs::EcsEntity deposit,InventoryEndpoint,uint64_t quantity);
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
// inventory via transfer or recipe; unequip first. In the opted-in physical
// profile, actual passive unique outputs (including empty containers) can be
// staged atomically at a completed owned building; unique inputs remain
// unsupported. Structural output completion must run outside ECS query locks.
InventoryStatus inventory_convert(InventoryLedger *, ecs::EcsEntity owner, ecs::EcsEntity container,
                                  const ResourceAmount *inputs, uint32_t input_count,
                                  const ResourceAmount *outputs, uint32_t output_count);
} // namespace veingine::examples::veinbash
