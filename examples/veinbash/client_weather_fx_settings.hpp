#pragma once
#include <stdint.h>
#include <math.h>
namespace veingine::examples::veinbash {
// Visual precipitation parameters, authored separately from weather state.
// Distances metres, speeds metres/s, colour linear radiance. The cell volume
// stays anchored to world XZ instead of screen space. Bound total vertices for
// low-end GPUs, even with arbitrary authored Lua configuration.
struct RainSettings {
    uint32_t cells_per_axis{},drops_per_cell{};
    float cell_metres{},height_metres{},base_y_offset{},fall_speed{},wind_speed{},length{},width{},opacity{},colour[3]{};
};
inline bool rain_settings_valid(const RainSettings &s){
    const auto range=[](float x,float a,float b){return isfinite(x)&&x>=a&&x<=b;};
    if(s.cells_per_axis<2||s.cells_per_axis>128||s.drops_per_cell<1||s.drops_per_cell>64)return false;
    const uint64_t count=uint64_t(s.cells_per_axis)*s.cells_per_axis*s.drops_per_cell;
    return count<=16384&&
        range(s.cell_metres,.25f,16)&&range(s.height_metres,1,128)&&range(s.base_y_offset,-128,0)&&
        range(s.fall_speed,1,80)&&range(s.wind_speed,0,80)&&range(s.length,.01f,4)&&range(s.width,.002f,.2f)&&
        s.width<=s.length&&s.length<=s.height_metres&&range(s.opacity,0,1)&&range(s.colour[0],0,16)&&
        range(s.colour[1],0,16)&&range(s.colour[2],0,16);
}
} // namespace veingine::examples::veinbash
