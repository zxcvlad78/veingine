#pragma once
#include "renderer.hpp"
namespace rts::client {
struct Rect {
    float x, y, w, h;
};
struct HudLayout {
    int world_height;
    float scale;
    Rect panel, map, stats, skills, prev, next;
    int columns, rows;
    float gap, header;
};
struct HudState {
    size_t page{};
    size_t armed{SIZE_MAX};
};
enum class HudHitKind { outside, blocked, map, skill, previous, next };
struct HudHit {
    HudHitKind kind;
    size_t skill{};
    glm::vec2 map_point{};
};
struct Hud;
Hud *create_hud(const char *assets);
void destroy_hud(Hud *);
HudLayout hud_layout(const Hud &, int width, int height);
HudHit hud_hit(const Hud &, const HudLayout &, const HudState &, size_t skill_count, glm::vec2 point);
glm::vec2 hud_skill_center(const HudLayout &, size_t skill, size_t page);
void hud_page(HudState &, const HudLayout &, size_t count, int direction);
void render_hud(Hud &, const HudLayout &, const HudState &, const Simulation &, const Camera &,
                const Array<uint32_t> &, uint32_t player, glm::vec2 mouse, int width, int height,
                int pixel_width, int pixel_height);
} // namespace rts::client
