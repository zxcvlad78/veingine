#pragma once
#include <cstdint>
#include <istream>
#include <string>
#include <vector>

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
    std::string id;
    int points, mana, cooldown, range, radius;
    Target target;
    std::vector<std::size_t> prerequisites;
    std::vector<Effect> effects;
};
struct CombatRules {
    int health{}, mana{}, points{}, armor{}, active_slots{}, regen{};
    std::vector<Skill> skills;
};
Target target_from_name(const std::string&);
EffectKind effect_from_name(const std::string&);
Condition condition_from_name(const std::string&);
void register_skill(CombatRules&,Skill);
void replace_skill(CombatRules&,Skill);
CombatRules read_combat_rules(std::istream&);
struct SkillState {bool learned{};std::uint64_t ready_at{};};
struct Combatant {
    int health{}, mana{}, points{}, shield{}, burn{}, slow_period{};
    std::uint64_t shield_until{}, burn_until{}, slow_until{};
    std::vector<SkillState> skills;
};
Combatant make_combatant(const CombatRules&);
bool learn_skill(Combatant&,const CombatRules&,std::size_t);
bool can_cast(const Combatant&,const CombatRules&,std::size_t,std::uint64_t);
void spend_cast(Combatant&,const Skill&,std::size_t,std::uint64_t);
void apply_effect(Combatant&,const CombatRules&,const Effect&,std::uint64_t);
void tick_combatant(Combatant&,const CombatRules&,std::uint64_t);
}
