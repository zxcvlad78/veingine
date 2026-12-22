#include "simulation.hpp"
#include <iostream>
#include <sstream>
#include <set>
#include <stdexcept>

#define CHECK(condition) do { if (!(condition)) throw std::runtime_error(#condition); } while (false)
using namespace rts;
int main() {
    const std::string map="7 5 200\n.......\n...#...\n...#...\n...#...\n.......\n1 1 1\n1 1 2\n2 5 0\n";
    std::istringstream a(map), b(map);
    Simulation s(read_scenario(a)), copy(read_scenario(b));
    auto p=route(s.grid(),{1,2},{5,2});
    CHECK(p.size()==8);
    for (Cell c:p) CHECK(s.grid().passable(c));
    std::uint32_t ids[]={1,2,3};
    s.move(1,ids,{5,2}); copy.move(1,ids,{5,2});
    for (int i=0;i<60;++i) {
        s.step();copy.step();
        std::set<std::pair<int,int>> locations;
        for (std::size_t j=0;j<s.units().size();++j) {
            auto& u=s.units()[j];
            CHECK(u.cell==copy.units()[j].cell);
            CHECK(s.grid().passable(u.cell));
            CHECK(locations.insert({u.cell.x,u.cell.z}).second);
        }
    }
    CHECK((s.units()[0].cell==Cell{5,2}));
    CHECK((s.units()[1].cell!=s.units()[0].cell));
    CHECK(s.units()[1].cell==s.units()[1].goal);
    CHECK((s.units()[2].cell==Cell{5,0}));
    std::istringstream broken("3 2 50\n...\n.#.\n1 1 1\n");
    bool rejected=false;
    try { (void)read_scenario(broken); } catch(const std::runtime_error&) { rejected=true; }
    CHECK(rejected);
    std::cout << "deterministic movement, pathfinding, ownership, collision, map validation passed\n";
}
