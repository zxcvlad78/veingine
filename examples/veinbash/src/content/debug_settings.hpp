#pragma once
#include <stdint.h>
namespace veingine::examples::veinbash {
enum DebugMetric : uint32_t {
    DEBUG_FRAME,DEBUG_CPU,DEBUG_COLOR,DEBUG_SHADOW,DEBUG_UI,DEBUG_SIM,DEBUG_ECS,
    DEBUG_ASSETS,DEBUG_JOBS,DEBUG_NETWORK,DEBUG_GPU,DEBUG_METRIC_COUNT
};
struct DebugSettings {
    bool enabled{};
    char title[64],close[32],help[160],unavailable[64],local_match[64];
    char labels[DEBUG_METRIC_COUNT][64];
    uint32_t width_percent,max_width,margin,padding,gap,row_height,font_size,border_width,refresh_ms;
};
}
