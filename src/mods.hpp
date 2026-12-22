#pragma once
#include "simulation.hpp"
#include <filesystem>
#include <memory>
#include <string_view>

namespace rts {
class LuaMods {
public:
    LuaMods();
    ~LuaMods();
    LuaMods(const LuaMods&)=delete;
    LuaMods& operator=(const LuaMods&)=delete;
    // Load explicitly selected source scripts; failed registration leaves content unchanged.
    void load(const std::filesystem::path&,Scenario&,CombatRules&);
    void load_source(std::string_view name,std::string_view source,Scenario&,CombatRules&);
    // Invoke deterministic tick callbacks; validated commands enter the native sim.
    void before_tick(Simulation&);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
