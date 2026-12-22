#include "test_io.hpp"
using namespace rts;
int main(int argc, char **argv) {
    CHECK(argc == 2);
    auto rules = rules_from(argv[1]);
    CHECK(rules.skills.size == 8);
    const char *map =
        "8 5 100\n........\n........\n........\n........\n........\n1 1 1\n2 3 1\n2 3 2\n1 2 2\n";
    auto a = scenario_from(map);
    auto config = clone_rules(rules);
    Simulation s = create_simulation(a, config);
    sim_learn(s, 1, 1, 1);
    sim_learn(s, 2, 1, 0); // prerequisite and wrong owner
    sim_step(s);
    CHECK(sim_units(s).data[0].combat.points == 4);
    sim_learn(s, 1, 1, 0);
    sim_learn(s, 1, 1, 1);
    sim_learn(s, 1, 4, 3);
    sim_cast(s, 1, 1, 0, {3, 1});
    sim_step(s);
    CHECK(sim_units(s).data[0].combat.points == 2);
    CHECK(sim_units(s).data[0].combat.mana == 89);
    CHECK(sim_units(s).data[1].combat.health == 109);
    CHECK(sim_units(s).data[1].combat.statuses.data[status_index(rules, "ignition")].amount == 5);
    sim_cast(s, 1, 1, 0, {3, 1}); // cooldown: must not charge
    sim_cast(s, 1, 1, 1, {3, 1});
    sim_step(s);
    CHECK(sim_units(s).data[0].combat.mana == 70);
    CHECK(sim_units(s).data[1].combat.health == 70);  // burn + direct + conditional damage
    CHECK(sim_units(s).data[2].combat.health == 107); // area, no conditional bonus without burn
    sim_learn(s, 1, 4, 4);
    sim_learn(s, 1, 4, 5);
    sim_cast(s, 1, 4, 4, {1, 1});
    sim_step(s);
    CHECK(sim_units(s).data[3].combat.points == 1);
    CHECK(sim_units(s).data[0].combat.statuses.data[status_index(rules, "warded")].amount == 45);
    sim_cast(s, 1, 4, 3, {3, 1}); // cannot heal enemies
    sim_step(s);
    CHECK(sim_units(s).data[3].combat.mana == 83);
    sim_learn(s, 1, 1, 6);
    sim_learn(s, 1, 1, 2);
    sim_step(s); // skill budget exhausted
    CHECK(sim_units(s).data[0].combat.points == 0 && !sim_units(s).data[0].combat.skills.data[2].learned);
    auto c = make_combatant(rules);
    const size_t ward = status_index(rules, "warded"), burn = status_index(rules, "ignition"),
                 slow = status_index(rules, "hindrance");
    apply_effect(c, rules, {EffectKind::damage, 60, 0}, 0);
    CHECK(c.health == 63);
    apply_effect(c, rules, {EffectKind::status, 30, 3, ward}, 0);
    apply_effect(c, rules, {EffectKind::damage, 23, 0}, 0);
    CHECK(c.health == 63 && c.statuses.data[ward].amount == 10);
    apply_effect(c, rules, {EffectKind::status, 4, 3, burn}, 0);
    apply_effect(c, rules, {EffectKind::status, 3, 3, slow}, 0);
    apply_effect(c, rules, {EffectKind::cleanse, 0, 0}, 0);
    CHECK(!status_active(c, burn, 0) && movement_interval(c, rules, 0) == 1);
    apply_effect(c, rules, {EffectKind::heal, 500, 0}, 0);
    CHECK(c.health == rules.health);
    tick_combatant(c, rules, 3);
    CHECK(!status_active(c, ward, 3));
    CHECK(learn_skill(c, rules, 0) && learn_skill(c, rules, 1) && learn_skill(c, rules, 2) &&
          learn_skill(c, rules, 3));
    CHECK(!learn_skill(c, rules, 4));
    FILE *invalid = fixture("100 10 1 0 1 0 skill bad 1 0 1 2 0 enemy 1 1 nonexistent damage 2 0 - -");
    bool rejected = false;
    try {
        (void)read_combat_rules(invalid);
    } catch (const Error &) {
        rejected = true;
    }
    CHECK(rejected);
    fclose(invalid);
    printf("8 skills, prerequisites, budget, ownership, targeting, cooldown, mana, area, burning synergy, "
           "heal, shield and cleanse passed\n");
    free_combatant(c);
    free_rules(rules);
    free_simulation(s);
}
