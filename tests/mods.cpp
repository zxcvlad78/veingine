#include "mods.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

#define CHECK(condition) do {if(!(condition))throw std::runtime_error(#condition);}while(false)
using namespace rts;
static const char* map="8 5 100\n........\n........\n........\n........\n........\n1 1 1\n2 3 1\n";
static constexpr auto script=R"(
assert(rts.api_version == 1)
assert(io==nil and os==nil and package==nil and require==nil and ffi==nil and jit==nil)
assert(debug==nil and load==nil and loadstring==nil and coroutine==nil and pcall==nil)
assert(math.random==nil and string.dump==nil)
rts.skill {
 id="test:combo",points=1,mana=5,cooldown=2,range=5,radius=0,target="enemy",
 requires={"cinder"},effects={{kind="damage",amount=22,duration=0,condition="burning"}}
}
local scout=rts.spawn{owner=1,x=0,z=3}
rts.tile(7,4,false)
rts.on_tick(function(tick)
 if tick==0 then
    assert(#rts.units()==3)
    rts.learn(1,1,"cinder")
    rts.learn(1,1,"test:combo")
    rts.cast(1,1,"cinder",3,1)
    rts.cast(1,1,"test:combo",3,1)
    rts.move(1,scout,6,3)
 end
end)
)";
static Scenario scenario(){std::istringstream input(map);return read_scenario(input);}
static CombatRules rules(const char* path){std::ifstream input(path);return read_combat_rules(input);}
int main(int argc,char** argv){
    CHECK(argc==2);
    auto a=scenario(),b=scenario();auto ar=rules(argv[1]),br=rules(argv[1]);
    LuaMods first,second;
    first.load_source("test mod",script,a,ar);second.load_source("test mod",script,b,br);
    CHECK(ar.skills.size()==9&&a.units.size()==3&&!a.grid.passable({7,4}));
    CHECK(ar.skills.back().id=="test:combo");
    Simulation s(std::move(a),std::move(ar)),copy(std::move(b),std::move(br));
    for(int tick=0;tick<10;++tick){
        first.before_tick(s);s.step();second.before_tick(copy);copy.step();
        for(std::size_t i=0;i<s.units().size();++i){
            const auto& u=s.units()[i];const auto& v=copy.units()[i];
            CHECK(u.cell==v.cell&&u.combat.health==v.combat.health&&u.combat.mana==v.combat.mana);
        }
        if(tick==0){CHECK(s.units()[0].combat.skills[8].learned);CHECK(s.units()[1].combat.health==90);}
    }
    CHECK((s.units()[2].cell==Cell{6,3}));
    auto broken=scenario();auto config=rules(argv[1]);
    const auto rejected=[&](std::string_view code){
        LuaMods mod;bool failed=false;try{mod.load_source("invalid",code,broken,config);}catch(const std::runtime_error&){failed=true;}
        CHECK(failed);CHECK(broken.units.size()==2&&config.skills.size()==8);
    };
    rejected("rts.spawn{owner=1,x=0,z=0};error('rollback')");
    rejected("rts.tile(1,1,false)");
    rejected("while true do end");
    rejected("local t=string.rep('x', 32*1024*1024)");
    rejected("rts.skill{id='bad',points=1,mana=0,cooldown=1,range=1,radius=0,target='enemy',requires={'missing'},effects={{kind='damage',amount=1,duration=0,condition='always'}}}");
    rejected("\x1bLua");
    LuaMods override;
    auto override_map=scenario();auto override_rules=rules(argv[1]);
    override.load_source("balance",R"(
      rts.rules{health=200,mana=120,points=5,armor=2,active_slots=5,regen=2}
      rts.override_skill{id="cinder",points=1,mana=3,cooldown=2,range=4,radius=0,target="enemy",
         requires={},effects={{kind="damage",amount=40,duration=0,condition="always"}}}
    )",override_map,override_rules);
    CHECK(override_rules.health==200&&override_rules.skills.size()==8&&override_rules.skills[0].mana==3&&override_rules.skills[1].prerequisites[0]==0);
    rejected(R"(rts.override_skill{id="cinder",points=1,mana=0,cooldown=1,range=3,radius=0,target="enemy",requires={"detonate"},effects={{kind="damage",amount=1,duration=0,condition="always"}}})");
    LuaMods bad_tick;bad_tick.load_source("runtime error",R"(
        rts.on_tick(function(tick)
          rts.move(1,1,7,0)
          error("discard staged commands")
        end)
    )",broken,config);
    Simulation untouched(std::move(broken),std::move(config));
    bool failed=false;try{bad_tick.before_tick(untouched);}catch(const std::runtime_error&){failed=true;}
    CHECK(failed);untouched.step();CHECK((untouched.units()[0].cell==Cell{1,1}));
    std::cout<<"LuaJIT source loading, content registration, skill synergy, deterministic tick scripts, denied APIs, resource limits and rollback passed\n";
}
