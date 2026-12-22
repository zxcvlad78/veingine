#include "combat.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace rts {
namespace {
template<class T> void read_checked(std::istream& in,T& value) {
    if(!(in>>value))throw std::runtime_error("invalid combat resource");
}
void bounded(int value,int min,int max) {
    if(value<min||value>max)throw std::runtime_error("combat resource value out of bounds");
}
Target parse_target(const std::string& value){
    if(value=="ally")return Target::ally;
    if(value=="enemy")return Target::enemy;
    if(value=="self")return Target::self;
    throw std::runtime_error("invalid target");
}
EffectKind parse_effect(const std::string& value) {
    if(value=="damage")return EffectKind::damage;
    if(value=="heal")return EffectKind::heal;
    if(value=="shield")return EffectKind::shield;
    if(value=="burn")return EffectKind::burn;
    if(value=="slow")return EffectKind::slow;
    if(value=="cleanse")return EffectKind::cleanse;
    throw std::runtime_error("invalid effect");
}
void damage(Combatant& c,int amount,int armor) {
    amount=std::max(0,amount-armor);
    const int absorbed=std::min(amount,c.shield);
    c.shield-=absorbed;
    c.health=std::max(0,c.health-(amount-absorbed));
}
}
CombatRules read_combat_rules(std::istream& in) {
    CombatRules rules;
    read_checked(in,rules.health);read_checked(in,rules.mana);read_checked(in,rules.points);
    read_checked(in,rules.armor);read_checked(in,rules.active_slots);read_checked(in,rules.regen);
    bounded(rules.health,1,1000000);bounded(rules.mana,0,1000000);bounded(rules.points,0,1000);
    bounded(rules.armor,0,1000000);bounded(rules.active_slots,1,64);bounded(rules.regen,0,1000000);
    std::unordered_map<std::string,std::size_t> ids;
    std::string marker;
    while(in>>marker) {
        if(marker!="skill")throw std::runtime_error("expected skill");
        Skill s;std::string target;int prerequisite_count,effect_count;
        read_checked(in,s.id);read_checked(in,s.points);read_checked(in,s.mana);read_checked(in,s.cooldown);
        read_checked(in,s.range);read_checked(in,s.radius);read_checked(in,target);
        read_checked(in,prerequisite_count);read_checked(in,effect_count);
        if(ids.contains(s.id)||rules.skills.size()>=256)throw std::runtime_error("duplicate or excessive skills");
        bounded(s.points,1,1000);bounded(s.mana,0,rules.mana);bounded(s.cooldown,1,1000000);
        bounded(s.range,0,4096);bounded(s.radius,0,4096);bounded(prerequisite_count,0,256);bounded(effect_count,1,64);
        s.target=parse_target(target);
        for(int i=0;i<prerequisite_count;++i) {
            std::string id;read_checked(in,id);
            if(!ids.contains(id))throw std::runtime_error("prerequisite must precede skill");
            s.prerequisites.push_back(ids.at(id));
        }
        for(int i=0;i<effect_count;++i){
            std::string kind,condition;int amount,duration;
            read_checked(in,kind);read_checked(in,amount);read_checked(in,duration);read_checked(in,condition);
            bounded(amount,0,1000000);bounded(duration,0,1000000);
            if(condition!="always"&&condition!="burning")throw std::runtime_error("invalid effect condition");
            const auto operation=parse_effect(kind);
            if((operation==EffectKind::burn||operation==EffectKind::shield||operation==EffectKind::slow)&&duration==0)
                throw std::runtime_error("temporary effect requires duration");
            if(operation==EffectKind::slow && amount<2)throw std::runtime_error("slow period must exceed one tick");
            s.effects.push_back({operation,amount,duration,condition=="always"?Condition::always:Condition::burning});
        }
        ids.emplace(s.id,rules.skills.size());rules.skills.push_back(std::move(s));
    }
    if(!in.eof())throw std::runtime_error("invalid combat file");
    return rules;
}
Combatant make_combatant(const CombatRules& rules) {
    Combatant c;c.health=rules.health;c.mana=rules.mana;c.points=rules.points;c.skills.resize(rules.skills.size());return c;
}
bool learn_skill(Combatant& c,const CombatRules& r,std::size_t i) {
    if(c.health<=0||i>=r.skills.size()||c.skills[i].learned||c.points<r.skills[i].points) return false;
    const auto count=std::count_if(c.skills.begin(),c.skills.end(),[](auto s){return s.learned;});
    if(count>=r.active_slots) return false;
    for(auto prerequisite:r.skills[i].prerequisites) if(!c.skills[prerequisite].learned)return false;
    c.points-=r.skills[i].points;c.skills[i].learned=true;return true;
}
bool can_cast(const Combatant& c,const CombatRules& r,std::size_t i,std::uint64_t tick) {
    return c.health>0&&i<r.skills.size()&&c.skills[i].learned&&c.skills[i].ready_at<=tick&&c.mana>=r.skills[i].mana;
}
void spend_cast(Combatant& c,const Skill& s,std::size_t i,std::uint64_t tick) {
    c.mana-=s.mana;c.skills[i].ready_at=tick+static_cast<std::uint64_t>(s.cooldown);
}
void apply_effect(Combatant& c,const CombatRules& r,const Effect& e,std::uint64_t tick) {
    if(c.health<=0||(e.condition==Condition::burning && (c.burn_until<=tick||c.burn==0)))return;
    const auto end=tick+static_cast<std::uint64_t>(e.duration);
    switch(e.kind) {
    case EffectKind::damage: damage(c,e.amount,r.armor);break;
    case EffectKind::heal: c.health=std::min(r.health,c.health+e.amount);break;
    case EffectKind::shield:
        if(c.shield_until<=tick||e.amount>c.shield){c.shield=e.amount;c.shield_until=end;}
        else if(e.amount==c.shield)c.shield_until=std::max(c.shield_until,end);
        break;
    case EffectKind::burn:
        if(c.burn_until<=tick||e.amount>c.burn){c.burn=e.amount;c.burn_until=end+1;}
        else if(e.amount==c.burn)c.burn_until=std::max(c.burn_until,end+1);
        break;
    case EffectKind::slow:
        if(c.slow_until<=tick||e.amount>c.slow_period){c.slow_period=e.amount;c.slow_until=end;}
        else if(e.amount==c.slow_period)c.slow_until=std::max(c.slow_until,end);
        break;
    case EffectKind::cleanse: c.burn=0;c.burn_until=0;c.slow_period=0;c.slow_until=0;break;
    }
}
void tick_combatant(Combatant& c,const CombatRules& r,std::uint64_t tick) {
    if(c.health<=0)return;
    c.mana=std::min(r.mana,c.mana+r.regen);
    if(c.shield_until<=tick)c.shield=0;
    if(c.burn_until<=tick)c.burn=0;
    else if(c.burn>0)damage(c,c.burn,0);
    if(c.slow_until<=tick)c.slow_period=0;
}
}
