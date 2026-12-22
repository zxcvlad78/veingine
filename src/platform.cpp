#include "platform.hpp"
namespace rts::client {
void destroy_platform(Platform &p) { veingine::window_close(&p); }
Platform create_platform(const ClientConfig &s, bool hidden) {
    Platform p{};
    veingine::RenderError e{};
    veingine::WindowDesc desc{s.window_title, s.width, s.height, 3, 3, hidden ? 0 : s.vsync, hidden, true};
    if (!veingine::window_open(&p, desc, &e))
        fail("%s", e.message);
    return p;
}
void save_bmp(const char *path, unsigned char *pixels, int width, int height) {
    SDL_Surface *surface = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, pixels, width * 4);
    if (!surface)
        fail("%s", SDL_GetError());
    const bool saved = SDL_SaveBMP(surface, path);
    SDL_DestroySurface(surface);
    if (!saved)
        fail("%s", SDL_GetError());
}
} // namespace rts::client
