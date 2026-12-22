#pragma once
#include "base.hpp"
#include <glm/glm.hpp>
namespace rts::client {
struct CameraSettings {
    float fov, near_plane, far_plane, height, depth, start_factor, start_offset, min_zoom, max_zoom,
        zoom_step, pan_speed;
};
struct TerrainSettings {
    float amplitude, x_frequency, z_frequency, detail_amplitude, detail_frequency;
    float spacing, border, normal_delta;
    glm::vec3 low, high, path;
    float variation_base, variation_sine, variation_x, variation_z, variation_cos, cos_z, cos_x, path_inner,
        path_outer, path_strength;
};
struct ScatterSettings {
    char a[128], b[128];
    int density, variant;
    float scale, increment;
    int steps, border, clearance;
};
struct IndicatorSettings {
    float y, inner, outer;
    glm::vec3 color;
};
struct VisualSettings {
    char vertex_shader[256], fragment_shader[256];
    TerrainSettings terrain;
    ScatterSettings blocked, border;
    glm::vec3 sun;
    int shadow_resolution;
    float shadow_distance, shadow_extent, shadow_near, shadow_far, bias_min, bias_slope;
    float ambient, ambient_up, diffuse;
    glm::vec3 warm, cool;
    float fog_start, fog_end, fog_strength;
    glm::vec3 fog_color;
    float saturation;
    glm::vec2 texture_frequency;
    glm::vec3 grain_weights, soil;
    float soil_weight, soil_start, soil_end;
    int ring_segments;
    IndicatorSettings selection, beneficial, harmful;
    float bar_halfwidth, bar_height, bar_offset, hp_height, mana_height;
    glm::vec3 bar_back, hp_color, mana_color;
    float animation_phase;
};
struct ClientConfig {
    char map[128], rules[256], window_title[128], audio_profile[256];
    uint32_t player;
    int width, height, fps;
    bool vsync;
    CameraSettings camera;
    float max_frame_delta;
    char keys[9][32];
    char skill_keys[64][32];
    char learn_modifier[32], select_modifier[32];
    size_t skill_count;
    int select_button, order_button;
    float drag_threshold, click_radius, pick_height;
    VisualSettings visual;
    uint32_t smoke_unit;
    int smoke_x, smoke_z;
    char smoke_skill[81];
    int smoke_frames, benchmark_warmup;
};
ClientConfig read_client_config(FILE *);
} // namespace rts::client
