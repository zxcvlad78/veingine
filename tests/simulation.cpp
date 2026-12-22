#include "test_io.hpp"
using namespace rts;
int main() {
    const char *map = "7 5 200\n.......\n...#...\n...#...\n...#...\n.......\n1 1 1\n1 1 2\n2 5 0\n";
    auto a = scenario_from(map), b = scenario_from(map);
    Simulation s = create_simulation(a), copy = create_simulation(b);
    auto p = route(sim_grid(s), {1, 2}, {5, 2});
    CHECK(p.size == 8);
    for (Cell c : p)
        CHECK(passable(sim_grid(s), c));
    release(p);
    uint32_t ids[] = {1, 2, 3};
    sim_move(s, 1, ids, 3, {5, 2});
    sim_move(copy, 1, ids, 3, {5, 2});
    for (int i = 0; i < 60; ++i) {
        sim_step(s);
        sim_step(copy);
        const auto &units = sim_units(s);
        for (size_t j = 0; j < units.size; ++j) {
            const auto &u = units.data[j];
            CHECK(u.cell == sim_units(copy).data[j].cell);
            CHECK(passable(sim_grid(s), u.cell));
            for (size_t k = 0; k < j; ++k)
                CHECK(units.data[k].cell != u.cell);
        }
    }
    CHECK((sim_units(s).data[0].cell == Cell{5, 2}));
    CHECK(sim_units(s).data[1].cell != sim_units(s).data[0].cell);
    CHECK(sim_units(s).data[1].cell == sim_units(s).data[1].goal);
    CHECK((sim_units(s).data[2].cell == Cell{5, 0}));
    bool rejected = false;
    try {
        auto bad = scenario_from("3 2 50\n...\n.#.\n1 1 1\n");
        free_scenario(bad);
    } catch (const Error &) {
        rejected = true;
    }
    CHECK(rejected);
    free_simulation(s);
    free_simulation(copy);
    puts("deterministic movement, pathfinding, ownership, collision, map validation passed");
}
