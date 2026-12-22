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
    if (same(s, "status"))
        return EffectKind::status;
    if (same(s, "cleanse"))
        return EffectKind::cleanse;
    fail("invalid effect: %s", s);
}
StatusMechanic status_mechanic(const char *s) {
    if (same(s, "absorb_damage"))
        return StatusMechanic::absorb_damage;
    if (same(s, "periodic_damage"))
        return StatusMechanic::periodic_damage;
    if (same(s, "movement_interval"))
        return StatusMechanic::movement_interval;
    fail("unknown status mechanic: %s", s);
}
size_t status_index(const CombatRules &r, const char *id) {
    if (same(id, "-"))
        return no_status;
    for (size_t i = 0; i < r.statuses.size; ++i)
        if (same(r.statuses.data[i].id, id))
            return i;
    fail("unknown status: %s", id);
}
void register_status(CombatRules &r, const StatusDefinition &status) {
    const char *valid = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_:.";
    if (!status.id[0] || strspn(status.id, valid) != strlen(status.id) || r.statuses.size >= 256)
        fail("invalid status id");
    for (const auto &item : r.statuses)
        if (same(item.id, status.id))
            fail("duplicate status id");
    push(r.statuses, status);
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
        if (e.requires_status != no_status && e.requires_status >= r.statuses.size)
            fail("invalid condition status");
        if (e.kind == EffectKind::status) {
            if (e.status >= r.statuses.size || !e.duration || !e.amount)
                fail("status effect missing definition, duration or strength");
            if (r.statuses.data[e.status].mechanic == StatusMechanic::movement_interval && e.amount < 2)
                fail("movement interval must exceed one tick");
        } else if (e.status != no_status || e.duration != 0)
            fail("unexpected status or duration on immediate effect");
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
    release(r.statuses);
    r = {};
}
CombatRules clone_rules(const CombatRules &r) {
    CombatRules out = r;
    out.skills = {};
    out.statuses = {};
    try {
        out.statuses = copy_array(r.statuses);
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
            if (same(t, "status")) {
                StatusDefinition def{};
                required_token(f, t);
                copy_string(def.id, sizeof(def.id), t);
                required_token(f, t);
                def.mechanic = status_mechanic(t);
                def.harmful = integer(f, 0, 1);
                def.indicator = integer(f, 0, 1);
                register_status(r, def);
                continue;
            }
            if (!same(t, "skill"))
                fail("expected skill or status");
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
                const size_t status = status_index(r, t);
                required_token(f, t);
                push(s.effects, Effect{kind, amount, duration, status, status_index(r, t)});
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
    try {
        resize(c.skills, r.skills.size);
        resize(c.statuses, r.statuses.size);
    } catch (...) {
        free_combatant(c);
        throw;
    }
    return c;
}
void free_combatant(Combatant &c) {
    release(c.skills);
    release(c.statuses);
    c = {};
}
bool can_learn_skill(const Combatant &c, const CombatRules &r, size_t i) {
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
    return true;
}
bool learn_skill(Combatant &c, const CombatRules &r, size_t i) {
    if (!can_learn_skill(c, r, i))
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
bool status_active(const Combatant &c, size_t i, uint64_t tick) {
    return i < c.statuses.size && c.statuses.data[i].amount > 0 && c.statuses.data[i].until > tick;
}
int movement_interval(const Combatant &c, const CombatRules &r, uint64_t tick) {
    int interval = 1;
    for (size_t i = 0; i < r.statuses.size; ++i)
        if (r.statuses.data[i].mechanic == StatusMechanic::movement_interval && status_active(c, i, tick))
            interval = max_value(interval, c.statuses.data[i].amount);
    return interval;
}
static void damage(Combatant &c, const CombatRules &r, int amount, int armor, uint64_t tick) {
    amount = max_value(0, amount - armor);
    for (size_t i = 0; i < r.statuses.size && amount > 0; ++i) {
        if (r.statuses.data[i].mechanic != StatusMechanic::absorb_damage || !status_active(c, i, tick))
            continue;
        auto &state = c.statuses.data[i];
        const int absorbed = min_value(amount, state.amount);
        amount -= absorbed;
        state.amount -= absorbed;
    }
    c.health = max_value(0, c.health - amount);
}
void apply_effect(Combatant &c, const CombatRules &r, const Effect &e, uint64_t tick) {
    if (c.health <= 0 || (e.requires_status != no_status && !status_active(c, e.requires_status, tick)))
        return;
    switch (e.kind) {
    case EffectKind::damage:
        damage(c, r, e.amount, r.armor, tick);
        break;
    case EffectKind::heal:
        c.health = min_value(r.health, c.health + e.amount);
        break;
    case EffectKind::status: {
        auto &value = c.statuses.data[e.status];
        const uint64_t end = tick + static_cast<uint64_t>(e.duration) +
                             (r.statuses.data[e.status].mechanic == StatusMechanic::periodic_damage ? 1 : 0);
        if (!status_active(c, e.status, tick) || e.amount > value.amount)
            value = {e.amount, end};
        else if (e.amount == value.amount)
            value.until = max_value(value.until, end);
        break;
    }
    case EffectKind::cleanse:
        for (size_t i = 0; i < r.statuses.size; ++i)
            if (r.statuses.data[i].harmful)
                c.statuses.data[i] = {};
        break;
    }
}
void tick_combatant(Combatant &c, const CombatRules &r, uint64_t tick) {
    if (c.health <= 0)
        return;
    c.mana = min_value(r.mana, c.mana + r.regen);
    for (size_t i = 0; i < c.statuses.size; ++i)
        if (!status_active(c, i, tick))
            c.statuses.data[i] = {};
    for (size_t i = 0; i < r.statuses.size && c.health > 0; ++i)
        if (r.statuses.data[i].mechanic == StatusMechanic::periodic_damage && status_active(c, i, tick))
            damage(c, r, c.statuses.data[i].amount, 0, tick);
}
} // namespace rts
