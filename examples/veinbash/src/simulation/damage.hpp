#pragma once
#include "content/damage.hpp"
namespace veingine::examples::veinbash {
struct DamageImpact {double vitality{},tissue{},joint{},release_tissue{},release_joint{};};
// Optional owner-thread *staging-only* protection evaluator. Input is a
// resolved type ordinal and the positive incident amount for that type; the output
// must be in [0,incident]. It may accumulate wear in caller-owned scratch but
// must not modify live ECS/item/anatomy data. Any failure discards that plan.
using DamageTransmission=bool (*)(void *,uint32_t type,double incident,double *transmitted);
// Requires an immutable cold-validated catalog and resolved profile ordinal.
// Outputs post-protection response in three independent state dimensions,
// each bounded by the total transmitted magnitude (itself bounded by the
// single original magnitude). No allocation, no strings,
// no ECS or RNG, no publication on failure. Legacy scalar-only damage must
// use its explicit old compatibility path, never a fabricated typed profile.
bool damage_resolve(const DamageCatalog &,uint32_t profile,double magnitude,DamageImpact *out,
                    DamageTransmission transmission=nullptr,void *context=nullptr);
}
