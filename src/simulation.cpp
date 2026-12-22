#include "simulation.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <queue>
#include <stdexcept>
#include <string>
#include <tuple>

namespace rts {
bool Grid::contains(Cell c) const {
    return c.x >= 0 && c.x < width && c.z >= 0 && c.z < height;
}
int Grid::index(Cell c) const { return c.z * width + c.x; }
bool Grid::passable(Cell c) const {
    return contains(c) && solid[static_cast<std::size_t>(index(c))] == 0;
}
static constexpr std::array<Cell, 4> neighbors{{{1,0},{0,1},{-1,0},{0,-1}}};
static int distance(Cell a, Cell b) { return std::abs(a.x-b.x) + std::abs(a.z-b.z); }

Scenario read_scenario(std::istream& input) {
    Scenario s;
    if (!(input >> s.grid.width >> s.grid.height >> s.tick_ms) ||
        s.grid.width < 1 || s.grid.width > 2048 || s.grid.height < 1 ||
        s.grid.height > 2048 || s.tick_ms < 1 || s.tick_ms > 1000)
        throw std::runtime_error("invalid map header");
    s.grid.solid.resize(static_cast<std::size_t>(s.grid.width*s.grid.height));
    for (int z=0; z<s.grid.height; ++z) {
        std::string row;
        if (!(input >> row) || static_cast<int>(row.size()) != s.grid.width)
            throw std::runtime_error("invalid map row");
        for (int x=0; x<s.grid.width; ++x) {
            const char c=row[static_cast<std::size_t>(x)];
            if (c!='.' && c!='#') throw std::runtime_error("invalid map tile");
            s.grid.solid[static_cast<std::size_t>(s.grid.index({x,z}))]=c=='#';
        }
    }
    std::uint32_t owner;
    Cell c;
    while (input >> owner) {
        if (!(input >> c.x >> c.z) || !s.grid.passable(c) ||
            std::any_of(s.units.begin(),s.units.end(),[&](const Unit& u){return u.cell==c;}))
            throw std::runtime_error("invalid unit placement");
        s.units.push_back({static_cast<std::uint32_t>(s.units.size()+1),owner,c,c,c,{}});
    }
    if (!input.eof()) throw std::runtime_error("invalid unit record");
    return s;
}

std::vector<Cell> route(const Grid& g, Cell start, Cell goal) {
    if (!g.passable(start)||!g.passable(goal)||start==goal) return {};
    constexpr int infinity=std::numeric_limits<int>::max();
    const auto count=g.solid.size();
    std::vector<int> costs(count,infinity), parent(count,-1);
    using Entry=std::tuple<int,int,int>; // total estimated cost, travelled cost, stable tile index
    std::priority_queue<Entry,std::vector<Entry>,std::greater<>> open;
    const int first=g.index(start), last=g.index(goal);
    costs[first]=0;
    open.emplace(distance(start,goal),0,first);
    while (!open.empty()) {
        auto [estimate,cost,i]=open.top(); open.pop(); (void)estimate;
        if (cost!=costs[i]) continue;
        if (i==last) {
            std::vector<Cell> path;
            for (int n=last;n!=first;n=parent[n]) path.push_back({n%g.width,n/g.width});
            std::reverse(path.begin(),path.end());
            return path;
        }
        const Cell at{i%g.width,i/g.width};
        for (Cell delta:neighbors) {
            const Cell next{at.x+delta.x,at.z+delta.z};
            if (!g.passable(next)) continue;
            const int j=g.index(next);
            if (cost+1>=costs[j]) continue;
            costs[j]=cost+1; parent[j]=i;
            open.emplace(cost+1+distance(next,goal),cost+1,j);
        }
    }
    return {};
}

Simulation::Simulation(Scenario scenario):scenario_(std::move(scenario)) {}
void Simulation::move(std::uint32_t owner,std::span<const std::uint32_t> ids,Cell target) {
    if (!scenario_.grid.passable(target)||ids.empty()) return;
    Order o{owner,{ids.begin(),ids.end()},target};
    std::sort(o.ids.begin(),o.ids.end());
    o.ids.erase(std::unique(o.ids.begin(),o.ids.end()),o.ids.end());
    pending_.push_back(std::move(o));
}

void Simulation::step() {
    auto& units=scenario_.units;
    const auto& g=scenario_.grid;
    for (const Order& order:pending_) {
        std::vector<Cell> reserved;
        for (auto& u:units) {
            if (u.owner!=order.owner || !std::binary_search(order.ids.begin(),order.ids.end(),u.id)) continue;
            // Expand from the requested tile in deterministic order to allocate separate destinations.
            std::queue<Cell> queue;
            std::vector<std::uint8_t> seen(g.solid.size());
            queue.push(order.target); seen[g.index(order.target)]=1;
            while (!queue.empty()) {
                const Cell candidate=queue.front(); queue.pop();
                const bool occupied=std::any_of(units.begin(),units.end(),[&](const Unit& v){
                    return v.id!=u.id && v.cell==candidate &&
                        (v.owner!=order.owner || !std::binary_search(order.ids.begin(),order.ids.end(),v.id));
                });
                if (!occupied && std::find(reserved.begin(),reserved.end(),candidate)==reserved.end()) {
                    auto path=route(g,u.cell,candidate);
                    if (u.cell==candidate || !path.empty()) {
                        u.goal=candidate;u.path=std::move(path);reserved.push_back(candidate);break;
                    }
                }
                for (Cell d:neighbors) {
                    const Cell n{candidate.x+d.x,candidate.z+d.z};
                    if (g.passable(n) && !seen[g.index(n)]) {
                        seen[g.index(n)]=1;queue.push(n);
                    }
                }
            }
        }
    }
    pending_.clear();
    std::vector<std::uint32_t> occupied(g.solid.size());
    for (auto& u:units) {
        u.previous=u.cell;
        occupied[g.index(u.cell)]=u.id;
    }
    for (auto& u:units) {
        if (u.path.empty()) continue;
        Cell next=u.path.front();
        if (occupied[g.index(next)]) {
            Grid avoidance=g;
            for (const auto& v:units)
                if (v.id!=u.id) avoidance.solid[g.index(v.cell)]=1;
            auto alternate=route(avoidance,u.cell,u.goal);
            if (alternate.empty()) continue;
            u.path=std::move(alternate);next=u.path.front();
        }
        occupied[g.index(u.cell)]=0;
        u.cell=next;occupied[g.index(next)]=u.id;
        u.path.erase(u.path.begin());
    }
    ++tick_;
}
}
