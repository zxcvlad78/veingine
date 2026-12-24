#pragma once
#include <stddef.h>
#include <stdint.h>
namespace veingine::examples::veinbash {
// Each authored component contains normalized remaining regional function,
// not independent global life pools. Capacity is damage-equivalent units
// required to destroy full local function. Weights are dimensionless.
// An equipped compatible physical item may support a damaged region up to
// this effective-function floor; it never mutates biological condition.
struct AnatomySupportDef {const char *slot,*resource;float floor;};
// V1 (existing Scarred author data): crossing the tissue threshold loses
// the region. V2: connection_field is a separate normalized mechanical
// connection to the parent; tissue loss alone does not cut it. Slots are
// physically dependent attachments, not protection coverage.
struct AnatomyLossDef {
    const char *const *slots{};uint32_t count{};float threshold{};bool enabled{};
    const char *connection_field{};float connection_capacity{};
};
struct AnatomyFluidDef {const char *key{};double ul_per_tissue{};uint32_t cut_ul{};};
struct AnatomyPartDef {
    const char *field;float capacity,hit_weight,attack_weight;
    const AnatomySupportDef *supports{};uint32_t support_count{};
    const AnatomySupportDef *replacements{};uint32_t replacement_count{};
    AnatomyLossDef loss{};
    const char *parent{};bool fatal_on_detach{},fatal_on_function_loss{};
    AnatomyFluidDef fluid{};
    float locomotion_weight{}; // v2 opt-in contribution to physical gait/support
};
// Missing version is the immutable v1 authoring grammar; v2 must be
// explicit and uses separate connection fields, never old schema bytes.
struct AnatomyLayoutDef {const char *component;const AnatomyPartDef *parts;uint32_t count;uint32_t version{1};};
struct AnatomyConfig {const AnatomyLayoutDef *layouts{};uint32_t count{};size_t budget{};};
}
