#pragma once
#include <stddef.h>
#include <stdint.h>
namespace veingine::examples::veinbash {
// Immutable authored capability key. The key stays with the prefab, never
// duplicated in each live actor. Load is actual carried kg / hard capacity kg;
// speed is dimensionless, monotone [0,1]. An authored plateau defines comfort,
// not a bypass of the inventory's actual capacity.
struct LocomotionProfileKey {char key[128];};
struct LocomotionPoint {float load,speed;};
struct LocomotionProfileDef {const char *key;const LocomotionPoint *curve;uint32_t count;};
struct LocomotionConfig {const LocomotionProfileDef *profiles{};uint32_t count{};size_t budget{};};
bool locomotion_curve_valid(const LocomotionPoint *,uint32_t);
}
