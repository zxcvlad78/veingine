#include "combat.hpp"
namespace rts {
Target target_from_name(const char *s) {
    if (same(s, "ally"))
        return Target::ally;
    if (same(s, "enemy"))
        return Target::enemy;
    if (same(s, "self"))
        return Target::self;
    fail("invalid target: %s", s);
}
EffectKind effect_from_name(const char *s) {
    if (same(s, "damage"))
        return EffectKind::damage;
    if (same(s, "heal"))
        return EffectKind::heal;
    if (same(s, "shield"))
        return EffectKind::shield;
    if (same(s, "burn"))
        return EffectKind::burn;
    if (same(s, "slow"))
        return EffectKind::slow;
    if (same(s, "cleanse"))
        return EffectKind::cleanse;
    fail("invalid effect: %s", s);
}
Condition condition_from_name(const char *s) {
    if (same(s, "always"))
        return Condition::always;
    if (same(s, "burning"))
        return Condition::burning;
    fail("invalid condition: %s", s);
}
size_t skill_index(const CombatRules &r, const char *id) {
    for (size_t i = 0; i < r.skills.size; ++i)
        if (same(r.skills.data[i].id, id))
            return i;
    fail("unknown skill: %s", id);
}
static void bounded(int n, int lo, int hi) {
    if (n < lo || n > hi)
        fail("combat value out of bounds");
}
static void validate_skill(const CombatRules &r, const Skill &s, size_t index) {
    const char *valid = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_:.";
    if (!s.id[0] || strspn(s.id, valid) != strlen(s.id) || (index == r.skills.size && r.skills.size >= 256))
        fail("invalid skill id");
    for (size_t i = 0; i < r.skills.size; ++i)
        if (i != index && same(r.skills.data[i].id, s.id))
            fail("duplicate skill id");
    bounded(s.points, 1, 1000);
    bounded(s.mana, 0, r.mana);
    bounded(s.cooldown, 1, 1000000);
    bounded(s.range, 0, 4096);
    bounded(s.radius, 0, 4096);
    if (!s.effects.size || s.effects.size > 64 || s.prerequisites.size > 256)
        fail("invalid skill lists");
    for (size_t i : s.prerequisites)
        if (i >= index)
            fail("prerequisite must precede skill");
    for (const auto &e : s.effects) {
        bounded(e.amount, 0, 1000000);
        bounded(e.duration, 0, 1000000);
        if ((e.kind == EffectKind::burn || e.kind == EffectKind::shield || e.kind == EffectKind::slow) &&
            !e.duration)
            fail("temporary effect requires duration");
        if (e.kind == EffectKind::slow && e.amount < 2)
            fail("slow period must exceed one tick");
    }
}
void register_skill(CombatRules &r, Skill &s) {
    validate_skill(r, s, r.skills.size);
    push(r.skills, s);
    s = {};
}
void replace_skill(CombatRules &r, Skill &s) {
    const size_t index = skill_index(r, s.id);
    validate_skill(r, s, index);
    free_skill(r.skills.data[index]);
    r.skills.data[index] = s;
    s = {};
}
void free_skill(Skill &s) {
    release(s.prerequisites);
    release(s.effects);
    s = {};
}
void free_rules(CombatRules &r) {
    for (auto &s : r.skills)
        free_skill(s);
    release(r.skills);
    r = {};
}
CombatRules clone_rules(const CombatRules &r) {
    CombatRules out = r;
    out.skills = {};
    try {
        for (const auto &s : r.skills) {
            Skill copy = s;
            copy.prerequisites = {};
            copy.effects = {};
            try {
                copy.prerequisites = copy_array(s.prerequisites);
                copy.effects = copy_array(s.effects);
                push(out.skills, copy);
            } catch (...) {
                free_skill(copy);
                throw;
            }
        }
    } catch (...) {
        free_rules(out);
        throw;
    }
    return out;
}
CombatRules read_combat_rules(FILE *f) {
    CombatRules r{};
    Skill s{};
    try {
        r.health = integer(f, 1, 1000000);
        r.mana = integer(f, 0, 1000000);
        r.points = integer(f, 0, 1000);
        r.armor = integer(f, 0, 1000000);
        r.active_slots = integer(f, 1, 64);
        r.regen = integer(f, 0, 1000000);
        char t[256];
        while (token(f, t)) {
            if (!same(t, "skill"))
                fail("expected skill");
            required_token(f, t);
            copy_string(s.id, sizeof(s.id), t);
            s.points = integer(f, 1, 1000);
            s.mana = integer(f, 0, r.mana);
            s.cooldown = integer(f, 1, 1000000);
            s.range = integer(f, 0, 4096);
            s.radius = integer(f, 0, 4096);
            required_token(f, t);
            s.target = target_from_name(t);
            const int prerequisites = integer(f, 0, 256), effects = integer(f, 1, 64);
            for (int i = 0; i < prerequisites; ++i) {
                required_token(f, t);
                push(s.prerequisites, skill_index(r, t));
            }
            for (int i = 0; i < effects; ++i) {
                required_token(f, t);
                const auto kind = effect_from_name(t);
                const int amount = integer(f, 0, 1000000), duration = integer(f, 0, 1000000);
                required_token(f, t);
                push(s.effects, Effect{kind, amount, duration, condition_from_name(t)});
            }
            register_skill(r, s);
        }
    } catch (...) {
        free_skill(s);
        free_rules(r);
        throw;
    }
    return r;
}
Combatant make_combatant(const CombatRules &r) {
    Combatant c{};
    c.health = r.health;
    c.mana = r.mana;
    c.points = r.points;
    resize(c.skills, r.skills.size);
    return c;
}
void free_combatant(Combatant &c) {
    release(c.skills);
    c = {};
}
bool learn_skill(Combatant &c, const CombatRules &r, size_t i) {
    if (c.health <= 0 || i >= r.skills.size || c.skills.data[i].learned || c.points < r.skills.data[i].points)
        return false;
    int count = 0;
    for (const auto &s : c.skills)
        count += s.learned;
    if (count >= r.active_slots)
        return false;
    for (size_t p : r.skills.data[i].prerequisites)
        if (!c.skills.data[p].learned)
            return false;
    c.points -= r.skills.data[i].points;
    c.skills.data[i].learned = true;
    return true;
}
bool can_cast(const Combatant &c, const CombatRules &r, size_t i, uint64_t tick) {
    return c.health > 0 && i < r.skills.size && c.skills.data[i].learned &&
           c.skills.data[i].ready_at <= tick && c.mana >= r.skills.data[i].mana;
}
void spend_cast(Combatant &c, const Skill &s, size_t i, uint64_t tick) {
    c.mana -= s.mana;
    c.skills.data[i].ready_at = tick + static_cast<uint64_t>(s.cooldown);
}
static void damage(Combatant &c, int amount, int armor) {
    amount = max_value(0, amount - armor);
    const int absorbed = min_value(amount, c.shield);
    c.shield -= absorbed;
    c.health = max_value(0, c.health - amount + absorbed);
}
void apply_effect(Combatant &c, const CombatRules &r, const Effect &e, uint64_t tick) {
    if (c.health <= 0 || (e.condition == Condition::burning && (c.burn_until <= tick || !c.burn)))
        return;
    const auto end = tick + static_cast<uint64_t>(e.duration);
    switch (e.kind) {
    case EffectKind::damage:
        damage(c, e.amount, r.armor);
        break;
    case EffectKind::heal:
        c.health = min_value(r.health, c.health + e.amount);
        break;
    case EffectKind::shield:
        if (c.shield_until <= tick || e.amount > c.shield) {
            c.shield = e.amount;
            c.shield_until = end;
        } else if (e.amount == c.shield)
            c.shield_until = max_value(c.shield_until, end);
        break;
    case EffectKind::burn:
        if (c.burn_until <= tick || e.amount > c.burn) {
            c.burn = e.amount;
            c.burn_until = end + 1;
        } else if (e.amount == c.burn)
            c.burn_until = max_value(c.burn_until, end + 1);
        break;
    case EffectKind::slow:
        if (c.slow_until <= tick || e.amount > c.slow_period) {
            c.slow_period = e.amount;
            c.slow_until = end;
        } else if (e.amount == c.slow_period)
            c.slow_until = max_value(c.slow_until, end);
        break;
    case EffectKind::cleanse:
        c.burn = 0;
        c.burn_until = 0;
        c.slow_period = 0;
        c.slow_until = 0;
        break;
    }
}
void tick_combatant(Combatant &c, const CombatRules &r, uint64_t tick) {
    if (c.health <= 0)
        return;
    c.mana = min_value(r.mana, c.mana + r.regen);
    if (c.shield_until <= tick)
        c.shield = 0;
    if (c.burn_until <= tick)
        c.burn = 0;
    else if (c.burn > 0)
        damage(c, c.burn, 0);
    if (c.slow_until <= tick)
        c.slow_period = 0;
}
} // namespace rts
