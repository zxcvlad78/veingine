#pragma once
#include "base.hpp"

namespace rts {
enum class Target { ally, enemy, self };
enum class EffectKind { damage, heal, shield, burn, slow, cleanse };
enum class Condition { always, burning };
struct Effect {
    EffectKind kind;
    int amount, duration;
    Condition condition;
};
struct Skill {
    char id[81]{};
    int points{}, mana{}, cooldown{}, range{}, radius{};
    Target target{};
    Array<size_t> prerequisites;
    Array<Effect> effects;
};
struct CombatRules {
    int health{}, mana{}, points{}, armor{}, active_slots{}, regen{};
    Array<Skill> skills;
};
struct SkillState {
    bool learned{};
    uint64_t ready_at{};
};
struct Combatant {
    int health{}, mana{}, points{}, shield{}, burn{}, slow_period{};
    uint64_t shield_until{}, burn_until{}, slow_until{};
    Array<SkillState> skills;
};
Target target_from_name(const char *);
EffectKind effect_from_name(const char *);
Condition condition_from_name(const char *);
size_t skill_index(const CombatRules &, const char *);
void register_skill(CombatRules &, Skill &);
void replace_skill(CombatRules &, Skill &);
void free_skill(Skill &);
void free_rules(CombatRules &);
CombatRules clone_rules(const CombatRules &);
CombatRules read_combat_rules(FILE *);
Combatant make_combatant(const CombatRules &);
void free_combatant(Combatant &);
bool learn_skill(Combatant &, const CombatRules &, size_t);
bool can_cast(const Combatant &, const CombatRules &, size_t, uint64_t);
void spend_cast(Combatant &, const Skill &, size_t, uint64_t);
void apply_effect(Combatant &, const CombatRules &, const Effect &, uint64_t);
void tick_combatant(Combatant &, const CombatRules &, uint64_t);
} // namespace rts
