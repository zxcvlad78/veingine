#pragma once
#include <cstdint>
#include <istream>
#include <span>
#include <vector>

namespace rts {
struct Cell {
    int x{}, z{};
    bool operator==(const Cell&) const = default;
};
struct Unit {
    std::uint32_t id{};
    std::uint32_t owner{};
    Cell cell{}, previous{}, goal{};
    std::vector<Cell> path;
};
struct Grid {
    int width{}, height{};
    std::vector<std::uint8_t> solid;
    bool contains(Cell c) const;
    bool passable(Cell c) const;
    int index(Cell c) const;
};
struct Scenario {
    Grid grid;
    std::vector<Unit> units;
    unsigned tick_ms{};
};
Scenario read_scenario(std::istream&);
std::vector<Cell> route(const Grid&, Cell start, Cell goal);
class Simulation {
public:
    explicit Simulation(Scenario scenario);
    void move(std::uint32_t owner, std::span<const std::uint32_t> ids, Cell target);
    void step();
    const Grid& grid() const { return scenario_.grid; }
    const std::vector<Unit>& units() const { return scenario_.units; }
    unsigned tick_ms() const { return scenario_.tick_ms; }
    std::uint64_t tick() const { return tick_; }
private:
    struct Order { std::uint32_t owner; std::vector<std::uint32_t> ids; Cell target; };
    Scenario scenario_;
    std::vector<Order> pending_;
    std::uint64_t tick_{};
};
}
