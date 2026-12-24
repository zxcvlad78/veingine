#pragma once
#include <stdint.h>
namespace veingine::examples::veinbash {
// Presentation-only authored material weights. All physical shore geometry
// comes from the existing terrain heightfield and water datum.
struct ShoreControl {
    bool enabled{};
    uint32_t soil_layer{},rock_layer{};
    float width{},height_fade{},rock_slope_min{},rock_slope_max{},edge_variation{},noise_frequency{};
};
}
