#include "simulation.hpp"
namespace rts {
bool contains_cell(const Grid &g, Cell c) { return c.x >= 0 && c.x < g.width && c.z >= 0 && c.z < g.height; }
int cell_index(const Grid &g, Cell c) { return c.z * g.width + c.x; }
bool passable(const Grid &g, Cell c) { return contains_cell(g, c) && !g.solid.data[cell_index(g, c)]; }
static const Cell neighbors[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
static int distance(Cell a, Cell b) { return abs(a.x - b.x) + abs(a.z - b.z); }
void free_scenario(Scenario &s) {
    for (auto &u : s.units) {
        release(u.path);
        free_combatant(u.combat);
    }
    release(s.units);
    release(s.grid.solid);
    s = {};
}
Scenario clone_scenario(const Scenario &s) {
    Scenario out{};
    out.tick_ms = s.tick_ms;
    out.grid.width = s.grid.width;
    out.grid.height = s.grid.height;
    try {
        out.grid.solid = copy_array(s.grid.solid);
        for (const auto &u : s.units) {
            Unit c = u;
            c.path = {};
            c.combat.skills = {};
            c.combat.statuses = {};
            try {
                c.path = copy_array(u.path);
                c.combat.skills = copy_array(u.combat.skills);
                c.combat.statuses = copy_array(u.combat.statuses);
                push(out.units, c);
            } catch (...) {
                release(c.path);
                free_combatant(c.combat);
                throw;
            }
        }
    } catch (...) {
        free_scenario(out);
        throw;
    }
    return out;
}
Scenario read_scenario(FILE *f) {
    Scenario s{};
    try {
        s.grid.width = integer(f, 1, 2048);
        s.grid.height = integer(f, 1, 2048);
        s.tick_ms = static_cast<unsigned>(integer(f, 1, 1000));
        resize(s.grid.solid, static_cast<size_t>(s.grid.width * s.grid.height));
        int newline = fgetc(f);
        while (newline == ' ' || newline == '\t' || newline == '\r')
            newline = fgetc(f);
        if (newline != '\n')
            fail("invalid map header");
        char row[2051];
        for (int z = 0; z < s.grid.height; ++z) {
            if (!fgets(row, sizeof(row), f))
                fail("missing map row");
            size_t length = strcspn(row, "\r\n");
            if (length != static_cast<size_t>(s.grid.width))
                fail("invalid map row width");
            for (int x = 0; x < s.grid.width; ++x) {
                char c = row[x];
                if (c != '#' && c != '.')
                    fail("invalid map tile");
                s.grid.solid.data[cell_index(s.grid, {x, z})] = c == '#';
            }
        }
        char t[256];
        while (token(f, t)) {
            const auto owner = static_cast<uint32_t>(number(t, 1, INT_MAX));
            const Cell c{integer(f, 0, s.grid.width - 1), integer(f, 0, s.grid.height - 1)};
            if (!passable(s.grid, c) || s.units.size >= 65536)
                fail("invalid unit placement");
            for (const auto &u : s.units)
                if (u.cell == c)
                    fail("duplicate unit placement");
            Unit u{};
            u.id = static_cast<uint32_t>(s.units.size + 1);
            u.owner = owner;
            u.cell = u.previous = u.goal = c;
            push(s.units, u);
        }
    } catch (...) {
        free_scenario(s);
        throw;
    }
    return s;
}
struct SearchNode {
    int estimate, cost, index;
};
static bool less(SearchNode a, SearchNode b) {
    if (a.estimate != b.estimate)
        return a.estimate < b.estimate;
    if (a.cost != b.cost)
        return a.cost < b.cost;
    return a.index < b.index;
}
static void heap_push(Array<SearchNode> &h, SearchNode n) {
    push(h, n);
    size_t i = h.size - 1;
    while (i) {
        size_t p = (i - 1) / 2;
        if (!less(h.data[i], h.data[p]))
            break;
        swap_value(h.data[i], h.data[p]);
        i = p;
    }
}
static SearchNode heap_pop(Array<SearchNode> &h) {
    SearchNode out = h.data[0];
    h.data[0] = h.data[--h.size];
    size_t i = 0;
    for (;;) {
        size_t a = i * 2 + 1, b = a + 1;
        if (a >= h.size)
            break;
        size_t j = b < h.size && less(h.data[b], h.data[a]) ? b : a;
        if (!less(h.data[j], h.data[i]))
            break;
        swap_value(h.data[j], h.data[i]);
        i = j;
    }
    return out;
}
Array<Cell> route(const Grid &g, Cell start, Cell goal) {
    Array<Cell> result{};
    if (!passable(g, start) || !passable(g, goal) || start == goal)
        return result;
    Array<int> costs{}, parent{};
    Array<SearchNode> heap{};
    try {
        resize(costs, g.solid.size);
        resize(parent, g.solid.size);
        for (size_t i = 0; i < costs.size; ++i) {
            costs.data[i] = INT_MAX;
            parent.data[i] = -1;
        }
        const int first = cell_index(g, start), last = cell_index(g, goal);
        costs.data[first] = 0;
        heap_push(heap, {distance(start, goal), 0, first});
        while (heap.size) {
            const auto n = heap_pop(heap);
            if (n.cost != costs.data[n.index])
                continue;
            if (n.index == last) {
                for (int i = last; i != first; i = parent.data[i])
                    push(result, Cell{i % g.width, i / g.width});
                for (size_t i = 0; i < result.size / 2; ++i)
                    swap_value(result.data[i], result.data[result.size - 1 - i]);
                break;
            }
            const Cell at{n.index % g.width, n.index / g.width};
            for (Cell d : neighbors) {
                const Cell c{at.x + d.x, at.z + d.z};
                if (!passable(g, c))
                    continue;
                int i = cell_index(g, c);
                if (n.cost + 1 >= costs.data[i])
                    continue;
                costs.data[i] = n.cost + 1;
                parent.data[i] = n.index;
                heap_push(heap, {n.cost + 1 + distance(c, goal), n.cost + 1, i});
            }
        }
    } catch (...) {
        release(costs);
        release(parent);
        release(heap);
        release(result);
        throw;
    }
    release(costs);
    release(parent);
    release(heap);
    return result;
}
Simulation create_simulation(Scenario &scenario, CombatRules &rules) {
    Simulation s{};
    s.scenario = scenario;
    scenario = {};
    s.rules = rules;
    rules = {};
    try {
        resize(s.occupied, s.scenario.grid.solid.size);
        if (s.rules.health)
            for (auto &u : s.scenario.units)
                u.combat = make_combatant(s.rules);
    } catch (...) {
        free_simulation(s);
        throw;
    }
    return s;
}
Simulation create_simulation(Scenario &scenario) {
    CombatRules r{};
    return create_simulation(scenario, r);
}
void free_simulation(Simulation &s) {
    for (auto &o : s.pending)
        release(o.ids);
    release(s.pending);
    release(s.skill_orders);
    release(s.occupied);
    free_scenario(s.scenario);
    free_rules(s.rules);
    s = {};
}
static int compare_id(const void *a, const void *b) {
    auto x = *static_cast<const uint32_t *>(a), y = *static_cast<const uint32_t *>(b);
    return (x > y) - (x < y);
}
static bool selected_id(const Array<uint32_t> &ids, uint32_t id) {
    size_t lo = 0, hi = ids.size;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (ids.data[mid] < id)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < ids.size && ids.data[lo] == id;
}
void sim_move(Simulation &s, uint32_t owner, const uint32_t *ids, size_t count, Cell target) {
    if (!passable(s.scenario.grid, target) || !count)
        return;
    MoveOrder o{owner, {}, target};
    try {
        resize(o.ids, count);
        memcpy(o.ids.data, ids, count * sizeof(uint32_t));
        qsort(o.ids.data, o.ids.size, sizeof(uint32_t), compare_id);
        size_t unique = 0;
        for (size_t i = 0; i < count; ++i)
            if (!unique || o.ids.data[unique - 1] != o.ids.data[i])
                o.ids.data[unique++] = o.ids.data[i];
        o.ids.size = unique;
        push(s.pending, o);
    } catch (...) {
        release(o.ids);
        throw;
    }
}
void sim_learn(Simulation &s, uint32_t owner, uint32_t unit, size_t skill) {
    push(s.skill_orders, SkillOrder{owner, unit, skill, {}, true});
}
void sim_cast(Simulation &s, uint32_t owner, uint32_t unit, size_t skill, Cell target) {
    push(s.skill_orders, SkillOrder{owner, unit, skill, target, false});
}
static bool matches(const Simulation &s, const Unit &source, const Unit &target, const Skill &skill,
                    Cell center) {
    return sim_alive(s, target) && distance(target.cell, center) <= skill.radius &&
           (skill.target == Target::self   ? target.id == source.id
            : skill.target == Target::ally ? target.owner == source.owner
                                           : target.owner != source.owner);
}
static void process_skills(Simulation &s) {
    auto &units = s.scenario.units;
    for (auto &u : units)
        tick_combatant(u.combat, s.rules, s.tick);
    for (const auto &o : s.skill_orders) {
        Unit *source = nullptr;
        for (auto &u : units)
            if (u.id == o.unit && u.owner == o.owner && sim_alive(s, u)) {
                source = &u;
                break;
            }
        if (!source || o.skill >= s.rules.skills.size)
            continue;
        if (o.learning) {
            learn_skill(source->combat, s.rules, o.skill);
            continue;
        }
        if (!can_cast(source->combat, s.rules, o.skill, s.tick))
            continue;
        const auto &skill = s.rules.skills.data[o.skill];
        Cell center = skill.target == Target::self ? source->cell : o.target;
        if (!contains_cell(s.scenario.grid, center) || distance(source->cell, center) > skill.range)
            continue;
        bool any = false;
        for (const auto &u : units)
            if (matches(s, *source, u, skill, center)) {
                any = true;
                break;
            }
        if (!any)
            continue;
        spend_cast(source->combat, skill, o.skill, s.tick);
        for (auto &u : units)
            if (matches(s, *source, u, skill, center))
                for (const auto &e : skill.effects)
                    apply_effect(u.combat, s.rules, e, s.tick);
    }
    clear(s.skill_orders);
}
static void assign_moves(Simulation &s) {
    auto &units = s.scenario.units;
    const auto &g = s.scenario.grid;
    for (const auto &order : s.pending) {
        Array<Cell> reserved{};
        Array<Cell> queue{};
        Array<uint8_t> seen{};
        resize(seen, g.solid.size);
        for (auto &u : units) {
            if (!sim_alive(s, u) || u.owner != order.owner || !selected_id(order.ids, u.id))
                continue;
            clear(queue);
            memset(seen.data, 0, seen.size);
            push(queue, order.target);
            seen.data[cell_index(g, order.target)] = 1;
            for (size_t k = 0; k < queue.size; ++k) {
                const Cell c = queue.data[k];
                bool occupied = false;
                for (const auto &v : units)
                    if (sim_alive(s, v) && v.id != u.id && v.cell == c &&
                        (v.owner != order.owner || !selected_id(order.ids, v.id))) {
                        occupied = true;
                        break;
                    }
                if (!occupied && !contains(reserved, c)) {
                    auto path = route(g, u.cell, c);
                    if (u.cell == c || path.size) {
                        release(u.path);
                        u.path = path;
                        u.goal = c;
                        u.next_path_cell = 0;
                        push(reserved, c);
                        break;
                    }
                    release(path);
                }
                for (Cell d : neighbors) {
                    Cell n{c.x + d.x, c.z + d.z};
                    if (passable(g, n) && !seen.data[cell_index(g, n)]) {
                        seen.data[cell_index(g, n)] = 1;
                        push(queue, n);
                    }
                }
            }
        }
        release(reserved);
        release(queue);
        release(seen);
    }
    for (auto &o : s.pending)
        release(o.ids);
    clear(s.pending);
}
void sim_step(Simulation &s) {
    if (s.rules.health)
        process_skills(s);
    assign_moves(s);
    auto &units = s.scenario.units;
    const auto &g = s.scenario.grid;
    memset(s.occupied.data, 0, s.occupied.size * sizeof(uint32_t));
    for (auto &u : units) {
        u.previous = u.cell;
        if (sim_alive(s, u))
            s.occupied.data[cell_index(g, u.cell)] = u.id;
    }
    for (auto &u : units) {
        if (!sim_alive(s, u) || u.next_path_cell >= u.path.size || s.tick < u.move_ready)
            continue;
        Cell next = u.path.data[u.next_path_cell];
        if (s.occupied.data[cell_index(g, next)]) {
            Grid avoidance = g;
            avoidance.solid = copy_array(g.solid);
            for (const auto &v : units)
                if (sim_alive(s, v) && v.id != u.id)
                    avoidance.solid.data[cell_index(g, v.cell)] = 1;
            auto alternate = route(avoidance, u.cell, u.goal);
            release(avoidance.solid);
            if (!alternate.size) {
                release(alternate);
                continue;
            }
            release(u.path);
            u.path = alternate;
            u.next_path_cell = 0;
            next = u.path.data[0];
        }
        s.occupied.data[cell_index(g, u.cell)] = 0;
        u.cell = next;
        s.occupied.data[cell_index(g, next)] = u.id;
        ++u.next_path_cell;
        u.move_ready = s.tick + static_cast<uint64_t>(movement_interval(u.combat, s.rules, s.tick));
    }
    ++s.tick;
}
} // namespace rts
