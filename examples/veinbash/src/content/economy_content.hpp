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
struct EconomySlotDef {
    const char *id;
    const char *const *items;
    uint32_t item_count;
    const char *initial;
};
struct ActorEconomyDef {
    const char *actor;
    uint64_t capacity_units;
    double capacity_kg;
    const char *equipped_tool;
    const EconomySlotDef *slots{};uint32_t slot_count{};
};
struct BuildingEconomyDef {
    const char *building;
    uint64_t capacity_units;
    double capacity_kg;
    float access_x, access_z, interact_range;
    uint64_t construction_ns{};
    const EconomyQuantityDef *construction_inputs{};
    uint32_t construction_input_count{};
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
    const ToolDef *tools;
    uint32_t tool_count;
    const ActorEconomyDef *actors;
    uint32_t actor_count;
    const BuildingEconomyDef *buildings;
    uint32_t building_count;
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

// Dense Content resource/actor/building indices, not hashed IDs.
// UINT32_MAX means no tool. Capacity in units and kilograms; times in nanoseconds.
struct EconomyTool {
    uint32_t resource;
};
struct EconomyActor {
    uint64_t capacity_units;
    double capacity_kg;
    uint32_t equipped_tool;
    const InventoryEquipmentSlot *slots{};uint32_t slot_count{};
};
struct EconomyBuilding {
    uint64_t capacity_units;
    double capacity_kg;
    float access_x, access_z, interact_range;
    uint64_t construction_ns{};
    const ResourceAmount *construction_inputs{};
    uint32_t construction_input_count{};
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
    const EconomyActor *actors;
    uint32_t actor_count;
    const EconomyBuilding *buildings;
    uint32_t building_count;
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
} // namespace veingine::examples::veinbash
