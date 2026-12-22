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
        s.units.push_back({static_cast<std::uint32_t>(s.units.size()+1),owner,c,c,c,{},{},0});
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

Simulation::Simulation(Scenario scenario,CombatRules rules):scenario_(std::move(scenario)),rules_(std::move(rules)),occupied_(scenario_.grid.solid.size()) {
    if(rules_.health>0) for(auto& u:scenario_.units)u.combat=make_combatant(rules_);
}
void Simulation::learn(std::uint32_t owner,std::uint32_t unit,std::size_t skill) {
    skill_orders_.push_back({owner,unit,skill,{},true});
}
void Simulation::cast(std::uint32_t owner,std::uint32_t unit,std::size_t skill,Cell target) {
    skill_orders_.push_back({owner,unit,skill,target,false});
}
void Simulation::process_skills() {
    auto& units=scenario_.units;
    for(auto& u:units)tick_combatant(u.combat,rules_,tick_);
    for(const auto& order:skill_orders_) {
        auto source=std::find_if(units.begin(),units.end(),[&](const Unit& u){return u.id==order.unit&&u.owner==order.owner&&alive(u);});
        if(source==units.end()||order.skill>=rules_.skills.size())continue;
        if(order.learning){learn_skill(source->combat,rules_,order.skill);continue;}
        if(!can_cast(source->combat,rules_,order.skill,tick_))continue;
        const auto& skill=rules_.skills[order.skill];
        const Cell center=skill.target==Target::self?source->cell:order.target;
        if(!scenario_.grid.contains(center)||distance(source->cell,center)>skill.range)continue;
        const auto matches=[&](const Unit& u){
            return alive(u)&&distance(u.cell,center)<=skill.radius&&
                (skill.target==Target::self?u.id==source->id:skill.target==Target::ally?u.owner==source->owner:u.owner!=source->owner);
        };
        if(!std::any_of(units.begin(),units.end(),matches))continue;
        spend_cast(source->combat,skill,order.skill,tick_);
        for(auto& u:units)if(matches(u))for(const auto& effect:skill.effects)apply_effect(u.combat,rules_,effect,tick_);
    }
    skill_orders_.clear();
}
void Simulation::move(std::uint32_t owner,std::span<const std::uint32_t> ids,Cell target) {
    if (!scenario_.grid.passable(target)||ids.empty()) return;
    Order o{owner,{ids.begin(),ids.end()},target};
    std::sort(o.ids.begin(),o.ids.end());
    o.ids.erase(std::unique(o.ids.begin(),o.ids.end()),o.ids.end());
    pending_.push_back(std::move(o));
}

void Simulation::step() {
    if(rules_.health>0)process_skills();
    auto& units=scenario_.units;
    const auto& g=scenario_.grid;
    for (const Order& order:pending_) {
        std::vector<Cell> reserved;
        for (auto& u:units) {
            if (!alive(u)||u.owner!=order.owner || !std::binary_search(order.ids.begin(),order.ids.end(),u.id)) continue;
            // Expand from the requested tile in deterministic order to allocate separate destinations.
            std::queue<Cell> queue;
            std::vector<std::uint8_t> seen(g.solid.size());
            queue.push(order.target); seen[g.index(order.target)]=1;
            while (!queue.empty()) {
                const Cell candidate=queue.front(); queue.pop();
                const bool occupied=std::any_of(units.begin(),units.end(),[&](const Unit& v){
                    return alive(v)&&v.id!=u.id && v.cell==candidate &&
                        (v.owner!=order.owner || !std::binary_search(order.ids.begin(),order.ids.end(),v.id));
                });
                if (!occupied && std::find(reserved.begin(),reserved.end(),candidate)==reserved.end()) {
                    auto path=route(g,u.cell,candidate);
                    if (u.cell==candidate || !path.empty()) {
                        u.goal=candidate;u.path=std::move(path);u.next_path_cell=0;reserved.push_back(candidate);break;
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
    std::fill(occupied_.begin(),occupied_.end(),0);
    auto& occupied=occupied_;
    for (auto& u:units) {
        u.previous=u.cell;
        if(alive(u))occupied[g.index(u.cell)]=u.id;
    }
    for (auto& u:units) {
        if (!alive(u)||u.next_path_cell>=u.path.size()||tick_<u.move_ready) continue;
        Cell next=u.path[u.next_path_cell];
        if (occupied[g.index(next)]) {
            Grid avoidance=g;
            for (const auto& v:units)
                if (alive(v)&&v.id!=u.id) avoidance.solid[g.index(v.cell)]=1;
            auto alternate=route(avoidance,u.cell,u.goal);
            if (alternate.empty()) continue;
            u.path=std::move(alternate);u.next_path_cell=0;next=u.path.front();
        }
        occupied[g.index(u.cell)]=0;
        u.cell=next;occupied[g.index(next)]=u.id;
        ++u.next_path_cell;
        u.move_ready=tick_+static_cast<std::uint64_t>(std::max(1,u.combat.slow_period));
    }
    ++tick_;
}
}
