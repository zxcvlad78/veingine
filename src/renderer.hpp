#pragma once
#include "view.hpp"
namespace rts::client {
struct Viewport {
    int width, height, pixel_width, pixel_height, pixel_offset_y{};
};
struct SelectionBox {
    bool visible;
    glm::vec2 start, end;
};
struct Renderer;
Renderer *create_renderer(const char *assets, const char *map, const Grid &, const VisualSettings &);
void destroy_renderer(Renderer *);
void render(Renderer &, const Simulation &, const Camera &, Viewport, const Array<uint32_t> &selection,
            SelectionBox, float alpha, float time);
void sample_pixel(int x, int y, unsigned char out[4]);
Array<unsigned char> capture_frame(int width, int height);
const char *gpu_name();
void finish_render();
} // namespace rts::client
