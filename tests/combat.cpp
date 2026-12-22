#include "simulation.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (false)
using namespace rts;
int main(int argc,char** argv){
    CHECK(argc==2);
    std::ifstream input(argv[1]);
    const auto rules=read_combat_rules(input);
    CHECK(rules.skills.size()==8);
    const std::string map="8 5 100\n........\n........\n........\n........\n........\n1 1 1\n2 3 1\n2 3 2\n1 2 2\n";
    std::istringstream a(map);
    Simulation s(read_scenario(a),rules);
    s.learn(1,1,1);s.learn(2,1,0); // prerequisite and wrong owner
    s.step();CHECK(s.units()[0].combat.points==4);
    s.learn(1,1,0);s.learn(1,1,1);s.learn(1,4,3);
    s.cast(1,1,0,{3,1});
    s.step();
    CHECK(s.units()[0].combat.points==2);
    CHECK(s.units()[0].combat.mana==89);
    CHECK(s.units()[1].combat.health==109);
    CHECK(s.units()[1].combat.burn==5);
    s.cast(1,1,0,{3,1}); // cooldown: must not charge
    s.cast(1,1,1,{3,1});
    s.step();
    CHECK(s.units()[0].combat.mana==70);
    CHECK(s.units()[1].combat.health==70); // burn + direct + conditional damage
    CHECK(s.units()[2].combat.health==107); // area, no conditional bonus without burn
    s.learn(1,4,4);s.learn(1,4,5);s.cast(1,4,4,{1,1});s.step();
    CHECK(s.units()[3].combat.points==1);
    CHECK(s.units()[0].combat.shield==45);
    s.cast(1,4,3,{3,1}); // cannot heal enemies
    s.step();CHECK(s.units()[3].combat.mana==83);
    s.learn(1,1,6);s.learn(1,1,2);s.step(); // skill budget exhausted
    CHECK(s.units()[0].combat.points==0&&!s.units()[0].combat.skills[2].learned);
    auto c=make_combatant(rules);
    apply_effect(c,rules,{EffectKind::damage,60,0,Condition::always},0);
    CHECK(c.health==63);
    apply_effect(c,rules,{EffectKind::shield,30,3,Condition::always},0);
    apply_effect(c,rules,{EffectKind::damage,23,0,Condition::always},0);
    CHECK(c.health==63&&c.shield==10);
    apply_effect(c,rules,{EffectKind::burn,4,3,Condition::always},0);
    apply_effect(c,rules,{EffectKind::slow,3,3,Condition::always},0);
    apply_effect(c,rules,{EffectKind::cleanse,0,0,Condition::always},0);
    CHECK(c.burn==0&&c.slow_period==0);
    apply_effect(c,rules,{EffectKind::heal,500,0,Condition::always},0);
    CHECK(c.health==rules.health);
    tick_combatant(c,rules,3);CHECK(c.shield==0);
    CHECK(learn_skill(c,rules,0)&&learn_skill(c,rules,1)&&learn_skill(c,rules,2)&&learn_skill(c,rules,3));
    CHECK(!learn_skill(c,rules,4));
    std::istringstream invalid("100 10 1 0 1 0 skill bad 1 0 1 2 0 enemy 1 1 nonexistent damage 2 0 always");
    bool rejected=false;try{(void)read_combat_rules(invalid);}catch(const std::runtime_error&){rejected=true;}CHECK(rejected);
    std::cout<<"8 skills, prerequisites, budget, ownership, targeting, cooldown, mana, area, burning synergy, heal, shield and cleanse passed\n";
}
