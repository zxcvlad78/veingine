#pragma once
#include "content/content.hpp"
#include "simulation/economy/inventory.hpp"

namespace veingine::examples::veinbash {

// Authored keys are immutable arena-owned strings; resolve against the exact
// Content revision before creating authoritative simulation state.
struct EconomyQuantityDef {
    const char *resource;
    uint64_t quantity;
};
struct ToolDef {
    const char *resource;
};
struct EconomyWorkSupportDef {
    const char *resource;const char *const *slots;uint32_t slot_count;
    const char *output_slot{};float release_forward_metres{},release_lateral_metres{},release_yaw{};uint64_t pickup_ns{},pickup_recovery_ns{};
};
struct EconomySlotDef {
    const char *id;
    const char *const *items;
    uint32_t item_count;
    const char *initial;
    GripCapacity grip{};
    const EconomyWorkSupportDef *work{};uint32_t work_count{};
};
// v1 quantities are normalized into these same native types on decode.
// v2 obtains capacity/access only from prefab components; absent is legal.
struct InventoryLayoutDef {
    const char *prefab;
    InventoryCapacity legacy_capacity{};
    const EconomySlotDef *slots{};uint32_t slot_count{};
};
struct ConstructionPlanDef {
    const char *prefab;
    InventoryCapacity legacy_capacity{};
    InteractionAccess legacy_access{};
    uint64_t construction_ns{};
    const EconomyQuantityDef *construction_inputs{};
    uint32_t construction_input_count{};
    InteractionAccess work_access{}; // optional local physical work point, distinct from delivery access
};
struct DepositDef {
    const char *id, *resource, *required_tool;
    uint64_t quantity, work_ns; // duration per unit
    float x, z, interact_range;
};
struct RecipeDef {
    const char *id, *building;
    uint64_t duration_ns;
    const EconomyQuantityDef *inputs, *outputs;
    uint32_t input_count, output_count;
};
struct RecruitmentDef {
    const char *id, *building, *actor;
    uint64_t duration_ns;
    const EconomyQuantityDef *inputs;
    uint32_t input_count;
};
struct EconomyContent {
    uint32_t version;
    const ToolDef *tools; // v1 migration only, never runtime classification
    uint32_t tool_count;
    const InventoryLayoutDef *layouts;
    uint32_t layout_count;
    const ConstructionPlanDef *plans;
    uint32_t plan_count;
    const DepositDef *deposits;
    uint32_t deposit_count;
    const RecipeDef *recipes;
    uint32_t recipe_count;
    size_t allocated_bytes;
    const RecruitmentDef *recruitments{};
    uint32_t recruitment_count{};
    uint64_t blocked_retry_ns{}; // permitted continuous blocked movement time; zero pauses immediately
    uint64_t handling_ns{}; // physical loading/unloading dwell per carried batch; zero for instant-transfer scenarios
};
assets::AssetLoader economy_content_asset_loader(const ContentLimits *);
const void *economy_content_type_tag();
const InventoryLayoutDef *economy_inventory_layout(const EconomyContent &,const char *prefab);

// Dense Content resource/actor/building indices, not hashed IDs.
// UINT32_MAX means no tool. Capacity in units and kilograms; times in nanoseconds.
struct EconomyTool {
    uint32_t resource;
};
// One immutable resolved record per actual prefab, including arbitrary
// mixed compositions. Capacity/access point at one native authored payload
// (or v1 normalized payload) rather than a copied numerical state. Layout and
// construction data exist once; catalog projections below are borrowed pointers.
struct EconomyPrefab {
    const InventoryCapacity *capacity{};
    const InteractionAccess *access{};
    const InventoryEquipmentSlot *slots{};uint32_t slot_count{};
    uint64_t construction_ns{};
    const ResourceAmount *construction_inputs{};
    uint32_t construction_input_count{};
    const InteractionAccess *work_access{}; // borrowed authored plan; absent uses existing interaction access
};
struct EconomyDeposit {
    uint32_t resource, required_tool;
    uint64_t quantity, work_ns;
    float x, z, interact_range;
    uint32_t object_index{UINT32_MAX}; // actual map object; legacy free-standing deposit uses sentinel
};
struct EconomyRecipe {
    uint32_t building;
    uint64_t duration_ns;
    const ResourceAmount *inputs, *outputs;
    uint32_t input_count, output_count;
};
struct EconomyRecruitment {
    uint32_t building, actor;
    uint64_t duration_ns;
    const ResourceAmount *inputs;
    uint32_t input_count;
};
struct EconomyDefinitions {
    const EconomyContent *source;
    const Content *content;
    const EconomyTool *tools;
    uint32_t tool_count;
    const EconomyPrefab *prefabs;uint32_t prefab_count;
    const EconomyPrefab *const *actors;uint32_t actor_count;
    const EconomyPrefab *const *buildings;uint32_t building_count;
    const EconomyDeposit *deposits;
    uint32_t deposit_count;
    const EconomyRecipe *recipes;
    uint32_t recipe_count;
    size_t allocated_bytes;
    const EconomyRecruitment *recruitments{};
    uint32_t recruitment_count{};
    uint64_t blocked_retry_ns{}; // permitted continuous blocked movement time; zero pauses immediately
    uint64_t handling_ns{}; // physical loading/unloading dwell per carried batch; zero for instant-transfer scenarios
};
// Borrow both original assets without mutation while resolved data is in use.
// Initialize output with {}. On failure it is unchanged. Caller owns resolved arrays.
bool economy_resolve(const EconomyContent &, const Content &, EconomyDefinitions *, size_t max_bytes,
                     char *error, size_t error_capacity);
void economy_definitions_destroy(EconomyDefinitions *);
const EconomyPrefab *economy_prefab(const EconomyDefinitions &,const PrefabDefinition *);
// Cold validation and count of actual unique recipe outputs.
bool economy_recipe_unique_outputs(const Content &,const EconomyRecipe &,uint32_t *);
const char *economy_recipe_key(const EconomyDefinitions &,uint32_t);
bool economy_recipe_index(const EconomyDefinitions &,const char *,uint32_t *);
const char *economy_recruitment_key(const EconomyDefinitions &,uint32_t);
bool economy_recruitment_index(const EconomyDefinitions &,const char *,uint32_t *);
} // namespace veingine::examples::veinbash
