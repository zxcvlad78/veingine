#pragma once
#include "base.hpp"

namespace rts {
enum class Target { ally, enemy, self };
enum class EffectKind { damage, heal, status, cleanse };
enum class StatusMechanic { absorb_damage, periodic_damage, movement_interval };
inline constexpr size_t no_status = SIZE_MAX;
struct StatusDefinition {
    char id[81]{};
    StatusMechanic mechanic{};
    bool harmful{}, indicator{};
};
struct StatusState {
    int amount{};
    uint64_t until{};
};
struct Effect {
    EffectKind kind;
    int amount, duration;
    size_t status{no_status}, requires_status{no_status};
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
    Array<StatusDefinition> statuses;
};
struct SkillState {
    bool learned{};
    uint64_t ready_at{};
};
struct Combatant {
    int health{}, mana{}, points{};
    Array<StatusState> statuses;
    Array<SkillState> skills;
};
Target target_from_name(const char *);
EffectKind effect_from_name(const char *);
StatusMechanic status_mechanic(const char *);
size_t status_index(const CombatRules &, const char *);
void register_status(CombatRules &, const StatusDefinition &);
bool status_active(const Combatant &, size_t, uint64_t tick);
int movement_interval(const Combatant &, const CombatRules &, uint64_t tick);
size_t skill_index(const CombatRules &, const char *);
void register_skill(CombatRules &, Skill &);
void replace_skill(CombatRules &, Skill &);
void free_skill(Skill &);
void free_rules(CombatRules &);
CombatRules clone_rules(const CombatRules &);
CombatRules read_combat_rules(FILE *);
Combatant make_combatant(const CombatRules &);
void free_combatant(Combatant &);
bool can_learn_skill(const Combatant &, const CombatRules &, size_t);
bool learn_skill(Combatant &, const CombatRules &, size_t);
bool can_cast(const Combatant &, const CombatRules &, size_t, uint64_t);
void spend_cast(Combatant &, const Skill &, size_t, uint64_t);
void apply_effect(Combatant &, const CombatRules &, const Effect &, uint64_t);
void tick_combatant(Combatant &, const CombatRules &, uint64_t);
} // namespace rts
