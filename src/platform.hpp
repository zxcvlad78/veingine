#pragma once
#include "base.hpp"
#include <SDL3/SDL.h>
namespace rts::client {
struct Platform {
    SDL_Window *window{};
    SDL_GLContext context{};
};
Platform create_platform(bool hidden);
void destroy_platform(Platform &);
void save_bmp(const char *, unsigned char *, int width, int height);
} // namespace rts::client
