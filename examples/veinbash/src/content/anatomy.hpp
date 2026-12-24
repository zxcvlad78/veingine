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
// Crossing an explicitly authored threshold canonicalizes the region to
// zero (missing), rather than retaining a second limb-loss bit. The named
// slots are ordinary equipment physically dependent on this region.
struct AnatomyLossDef {const char *const *slots{};uint32_t count{};float threshold{};bool enabled{};};
struct AnatomyPartDef {
    const char *field;float capacity,hit_weight,attack_weight;
    const AnatomySupportDef *supports{};uint32_t support_count{};
    const AnatomySupportDef *replacements{};uint32_t replacement_count{};
    AnatomyLossDef loss{};
};
struct AnatomyLayoutDef {const char *component;const AnatomyPartDef *parts;uint32_t count;};
struct AnatomyConfig {const AnatomyLayoutDef *layouts{};uint32_t count{};size_t budget{};};
}
