#pragma once
#include "base.hpp"
#include "client_config.hpp"
#include <SDL3/SDL.h>
namespace rts::client {
struct Platform {
    SDL_Window *window{};
    SDL_GLContext context{};
};
Platform create_platform(const ClientConfig &, bool hidden);
void destroy_platform(Platform &);
void save_bmp(const char *, unsigned char *, int width, int height);
} // namespace rts::client
