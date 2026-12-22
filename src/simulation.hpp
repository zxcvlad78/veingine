#pragma once
#include "combat.hpp"
namespace rts {
struct Cell {
    int x{}, z{};
};
inline bool operator==(Cell a, Cell b) { return a.x == b.x && a.z == b.z; }
struct Unit {
    uint32_t id{}, owner{};
    Cell cell{}, previous{}, goal{};
    Array<Cell> path;
    Combatant combat;
    uint64_t move_ready{};
    size_t next_path_cell{};
};
struct Grid {
    int width{}, height{};
    Array<uint8_t> solid;
};
struct Scenario {
    Grid grid;
    Array<Unit> units;
    unsigned tick_ms{};
};
bool contains_cell(const Grid &, Cell);
bool passable(const Grid &, Cell);
int cell_index(const Grid &, Cell);
Scenario read_scenario(FILE *);
Scenario clone_scenario(const Scenario &);
void free_scenario(Scenario &);
Array<Cell> route(const Grid &, Cell start, Cell goal);
struct MoveOrder {
    uint32_t owner;
    Array<uint32_t> ids;
    Cell target;
};
struct SkillOrder {
    uint32_t owner, unit;
    size_t skill;
    Cell target;
    bool learning;
};
struct Simulation {
    Scenario scenario;
    CombatRules rules;
    Array<MoveOrder> pending;
    Array<SkillOrder> skill_orders;
    Array<uint32_t> occupied;
    uint64_t tick{};
};
Simulation create_simulation(Scenario &, CombatRules &);
Simulation create_simulation(Scenario &);
void free_simulation(Simulation &);
void sim_move(Simulation &, uint32_t owner, const uint32_t *ids, size_t count, Cell);
void sim_learn(Simulation &, uint32_t owner, uint32_t unit, size_t skill);
void sim_cast(Simulation &, uint32_t owner, uint32_t unit, size_t skill, Cell target);
void sim_step(Simulation &);
inline const Grid &sim_grid(const Simulation &s) { return s.scenario.grid; }
inline const Array<Unit> &sim_units(const Simulation &s) { return s.scenario.units; }
inline const CombatRules &sim_rules(const Simulation &s) { return s.rules; }
inline bool sim_alive(const Simulation &s, const Unit &u) { return !s.rules.health || u.combat.health > 0; }
} // namespace rts
