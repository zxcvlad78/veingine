#include "mods.hpp"
#include "test_io.hpp"
using namespace rts;
static const char *map = "8 5 100\n........\n........\n........\n........\n........\n1 1 1\n2 3 1\n";
static constexpr auto script = R"(
assert(rts.api_version == 2)
assert(io==nil and os==nil and package==nil and require==nil and ffi==nil and jit==nil)
assert(debug==nil and load==nil and loadstring==nil and coroutine==nil and pcall==nil)
assert(math.random==nil and string.dump==nil)
rts.status {id="test:bleeding",mechanic="periodic_damage",harmful=true,indicator=true}
rts.skill {
 id="test:combo",points=1,mana=5,cooldown=2,range=5,radius=0,target="enemy",
 requires={"cinder"},effects={{kind="damage",amount=22,duration=0,requires_status="ignition"},{kind="status",status="test:bleeding",amount=2,duration=3}}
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
static Scenario scenario() { return scenario_from(map); }
static CombatRules rules(const char *path) { return rules_from(path); }
int main(int argc, char **argv) {
    CHECK(argc == 2);
    auto a = scenario(), b = scenario();
    auto ar = rules(argv[1]), br = rules(argv[1]);
    LuaMods first{}, second{};
    load_mod_source(first, "test mod", script, strlen(script), a, ar);
    load_mod_source(second, "test mod", script, strlen(script), b, br);
    CHECK(ar.statuses.size == 4 && ar.skills.size == 9 && a.units.size == 3 && !passable(a.grid, {7, 4}));
    CHECK(same(ar.skills.data[ar.skills.size - 1].id, "test:combo"));
    Simulation s = create_simulation(a, ar), copy = create_simulation(b, br);
    for (int tick = 0; tick < 10; ++tick) {
        mods_before_tick(first, s);
        sim_step(s);
        mods_before_tick(second, copy);
        sim_step(copy);
        for (size_t i = 0; i < sim_units(s).size; ++i) {
            const auto &u = sim_units(s).data[i];
            const auto &v = sim_units(copy).data[i];
            CHECK(u.cell == v.cell && u.combat.health == v.combat.health && u.combat.mana == v.combat.mana);
        }
        if (tick == 0) {
            CHECK(sim_units(s).data[0].combat.skills.data[8].learned);
            CHECK(sim_units(s).data[1].combat.health == 90);
            CHECK(status_active(sim_units(s).data[1].combat, status_index(sim_rules(s), "test:bleeding"), 0));
        }
    }
    CHECK((sim_units(s).data[2].cell == Cell{6, 3}));
    auto broken = scenario();
    auto config = rules(argv[1]);
    const auto rejected = [&](const char *code) {
        LuaMods mod{};
        bool failed = false;
        try {
            load_mod_source(mod, "invalid", code, strlen(code), broken, config);
        } catch (const Error &) {
            failed = true;
        }
        CHECK(failed);
        CHECK(broken.units.size == 2 && config.skills.size == 8 && config.statuses.size == 3);
        free_mods(mod);
    };
    rejected("rts.spawn{owner=1,x=0,z=0};error('rollback')");
    rejected("rts.tile(1,1,false)");
    rejected("rts.spawn = nil");
    rejected("rawset(rts, 'spawn', nil)");
    rejected("for i=1,17 do rts.on_tick(function() end) end");
    rejected("while true do end");
    rejected("local t=string.rep('x', 32*1024*1024)");
    rejected("rts.skill{id='bad',points=1,mana=0,cooldown=1,range=1,radius=0,target='enemy',requires={'"
             "missing'},effects={{kind='damage',amount=1,duration=0,condition='always'}}}");
    rejected("\x1bLua");
    LuaMods override{};
    auto override_map = scenario();
    auto override_rules = rules(argv[1]);
    const char *balance = R"(
      rts.rules{health=200,mana=120,points=5,armor=2,active_slots=5,regen=2}
      rts.override_skill{id="cinder",points=1,mana=3,cooldown=2,range=4,radius=0,target="enemy",
         requires={},effects={{kind="damage",amount=40,duration=0}}}
    )";
    load_mod_source(override, "balance", balance, strlen(balance), override_map, override_rules);
    CHECK(override_rules.health == 200 && override_rules.skills.size == 8 &&
          override_rules.skills.data[0].mana == 3 &&
          override_rules.skills.data[1].prerequisites.data[0] == 0);
    rejected(
        R"(rts.override_skill{id="cinder",points=1,mana=0,cooldown=1,range=3,radius=0,target="enemy",requires={"detonate"},effects={{kind="damage",amount=1,duration=0}}})");
    LuaMods bad_tick{};
    const char *bad = R"(
        rts.on_tick(function(tick)
          rts.move(1,1,7,0)
          error("discard staged commands")
        end)
    )";
    load_mod_source(bad_tick, "runtime error", bad, strlen(bad), broken, config);
    Simulation untouched = create_simulation(broken, config);
    bool failed = false;
    try {
        mods_before_tick(bad_tick, untouched);
    } catch (const Error &) {
        failed = true;
    }
    CHECK(failed);
    sim_step(untouched);
    CHECK((sim_units(untouched).data[0].cell == Cell{1, 1}));
    puts("LuaJIT source loading, content registration, skill synergy, deterministic tick scripts, denied "
         "APIs, resource limits and rollback passed");
    free_mods(first);
    free_mods(second);
    free_mods(override);
    free_mods(bad_tick);
    free_scenario(override_map);
    free_rules(override_rules);
    free_simulation(s);
    free_simulation(copy);
    free_simulation(untouched);
}
