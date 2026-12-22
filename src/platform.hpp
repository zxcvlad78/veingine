#pragma once
#include <SDL3/SDL.h>
#include <filesystem>
#include <span>

namespace rts::client {
struct Platform {
    SDL_Window* window{};
    SDL_GLContext context{};
    explicit Platform(bool hidden);
    ~Platform();
    Platform(const Platform&)=delete;
    Platform& operator=(const Platform&)=delete;
};
void save_bmp(const std::filesystem::path&,std::span<unsigned char>,int width,int height);
}
