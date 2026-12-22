#include "client_config.hpp"
#include <math.h>
namespace rts::client {
static void expect(FILE *f, const char *name) {
    char t[256];
    required_token(f, t);
    if (!same(t, name))
        fail("expected profile key %s, got %s", name, t);
}
static float real(FILE *f, float lo = -1e6f, float hi = 1e6f) {
    char t[256];
    required_token(f, t);
    char *end = nullptr;
    errno = 0;
    float n = strtof(t, &end);
    if (errno || end == t || *end || !isfinite(n) || n < lo || n > hi)
        fail("invalid profile number %s", t);
    return n;
}
static glm::vec3 vec3(FILE *f) {
    float x = real(f), y = real(f), z = real(f);
    return {x, y, z};
}
static glm::vec3 color(FILE *f) {
    float x = real(f, 0, 1), y = real(f, 0, 1), z = real(f, 0, 1);
    return {x, y, z};
}
static void name(FILE *f, char *out, size_t cap) {
    char t[256];
    required_token(f, t);
    copy_string(out, cap, t);
}
static void scatter(FILE *f, ScatterSettings &s) {
    name(f, s.a, sizeof(s.a));
    name(f, s.b, sizeof(s.b));
    s.density = integer(f, 1, 10000);
    s.variant = integer(f, 1, 10000);
    s.scale = real(f, .001f, 100);
    s.increment = real(f, 0, 100);
    s.steps = integer(f, 1, 1000);
}
static IndicatorSettings indicator(FILE *f) {
    IndicatorSettings s{};
    s.y = real(f, 0, 10);
    s.inner = real(f, 0, 10);
    s.outer = real(f, s.inner, 20);
    s.color = color(f);
    return s;
}
ClientConfig read_client_config(FILE *f) {
    ClientConfig c{};
    auto &v = c.visual;
    auto &t = v.terrain;
    auto &a = c.camera;
    expect(f, "map");
    name(f, c.map, sizeof(c.map));
    expect(f, "rules");
    name(f, c.rules, sizeof(c.rules));
    expect(f, "player");
    c.player = integer(f, 1, INT_MAX);
    expect(f, "window");
    c.width = integer(f, 320, 8192);
    c.height = integer(f, 240, 8192);
    c.fps = integer(f, 1, 1000);
    c.vsync = integer(f, 0, 1);
    expect(f, "window_title");
    name(f, c.window_title, sizeof(c.window_title));
    expect(f, "camera");
    a.fov = real(f, 1, 178);
    a.near_plane = real(f, .001f, 100);
    a.far_plane = real(f, a.near_plane + 1, 10000);
    a.height = real(f, .01f, 100);
    a.depth = real(f, .01f, 100);
    a.start_factor = real(f, .01f, 10);
    a.start_offset = real(f, 0, 100);
    a.min_zoom = real(f, .1f, 1000);
    a.max_zoom = real(f, a.min_zoom, 1000);
    a.zoom_step = real(f, .001f, 100);
    a.pan_speed = real(f, .001f, 100);
    expect(f, "frame_delta");
    c.max_frame_delta = real(f, .001f, 1);
    expect(f, "input_keys");
    for (auto &key : c.keys)
        name(f, key, sizeof(key));
    expect(f, "skill_keys");
    c.skill_count = integer(f, 1, 64);
    for (size_t i = 0; i < c.skill_count; ++i)
        name(f, c.skill_keys[i], sizeof(c.skill_keys[i]));
    expect(f, "modifiers");
    name(f, c.learn_modifier, sizeof(c.learn_modifier));
    name(f, c.select_modifier, sizeof(c.select_modifier));
    expect(f, "mouse");
    c.select_button = integer(f, 1, 32);
    c.order_button = integer(f, 1, 32);
    c.drag_threshold = real(f, 0, 100);
    c.click_radius = real(f, 1, 1000);
    c.pick_height = real(f, 0, 10);
    expect(f, "terrain_height");
    t.amplitude = real(f, 0, 10);
    t.x_frequency = real(f, 0, 10);
    t.z_frequency = real(f, 0, 10);
    t.detail_amplitude = real(f, 0, 10);
    t.detail_frequency = real(f, 0, 10);
    expect(f, "terrain_mesh");
    t.spacing = real(f, .1f, 10);
    t.border = real(f, 0, 100);
    t.normal_delta = real(f, .001f, 10);
    expect(f, "terrain_palette");
    t.low = color(f);
    t.high = color(f);
    t.path = color(f);
    expect(f, "terrain_variation");
    t.variation_base = real(f);
    t.variation_sine = real(f);
    t.variation_x = real(f);
    t.variation_z = real(f);
    t.variation_cos = real(f);
    t.cos_z = real(f);
    t.cos_x = real(f);
    t.path_inner = real(f, 0, 10);
    t.path_outer = real(f, t.path_inner + .001f, 10);
    t.path_strength = real(f, 0, 1);
    expect(f, "scatter_blocked");
    scatter(f, v.blocked);
    expect(f, "scatter_border");
    scatter(f, v.border);
    v.border.border = integer(f, 0, 100);
    v.border.clearance = integer(f, 0, 100);
    expect(f, "shaders");
    name(f, v.vertex_shader, sizeof(v.vertex_shader));
    name(f, v.fragment_shader, sizeof(v.fragment_shader));
    expect(f, "sun");
    v.sun = vec3(f);
    if (glm::length(v.sun) < .001f)
        fail("zero light direction");
    expect(f, "shadow");
    v.shadow_resolution = integer(f, 128, 8192);
    v.shadow_distance = real(f, 1, 10000);
    v.shadow_extent = real(f, .01f, 100);
    v.shadow_near = real(f, .001f, 1000);
    v.shadow_far = real(f, v.shadow_near + .1f, 10000);
    v.bias_min = real(f, 0, .1f);
    v.bias_slope = real(f, 0, .1f);
    expect(f, "light");
    v.ambient = real(f, 0, 4);
    v.ambient_up = real(f, 0, 4);
    v.diffuse = real(f, 0, 4);
    v.warm = color(f);
    v.cool = color(f);
    expect(f, "fog");
    v.fog_start = real(f, 0, 10000);
    v.fog_end = real(f, v.fog_start + .01f, 10000);
    v.fog_strength = real(f, 0, 1);
    v.fog_color = color(f);
    v.saturation = real(f, 0, 2);
    expect(f, "grain");
    v.texture_frequency = {real(f, 0, 1000), real(f, 0, 1000)};
    v.grain_weights = vec3(f);
    v.soil = color(f);
    v.soil_weight = real(f, 0, 1);
    v.soil_start = real(f, 0, 1);
    v.soil_end = real(f, v.soil_start + .001f, 1);
    expect(f, "selection");
    v.ring_segments = integer(f, 3, 512);
    v.selection = indicator(f);
    expect(f, "beneficial_indicator");
    v.beneficial = indicator(f);
    expect(f, "harmful_indicator");
    v.harmful = indicator(f);
    expect(f, "bars");
    v.bar_halfwidth = real(f, .001f, 10);
    v.bar_height = real(f, .001f, 10);
    v.bar_offset = real(f, 0, 1);
    v.hp_height = real(f, 0, 10);
    v.mana_height = real(f, 0, 10);
    v.bar_back = color(f);
    v.hp_color = color(f);
    v.mana_color = color(f);
    expect(f, "animation_phase");
    v.animation_phase = real(f, 0, 10);
    expect(f, "smoke");
    c.smoke_unit = integer(f, 1, INT_MAX);
    c.smoke_x = integer(f, 0, 2047);
    c.smoke_z = integer(f, 0, 2047);
    name(f, c.smoke_skill, sizeof(c.smoke_skill));
    c.smoke_frames = integer(f, 1, 10000);
    expect(f, "benchmark_warmup");
    c.benchmark_warmup = integer(f, 0, 1000);
    expect(f, "audio_profile");
    name(f, c.audio_profile, sizeof(c.audio_profile));
    char extra[256];
    if (token(f, extra))
        fail("unexpected profile entry %s", extra);
    return c;
}
} // namespace rts::client
