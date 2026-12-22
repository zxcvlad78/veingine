#pragma once
#include <SDL3/SDL.h>
namespace veingine::platform {
struct WindowError {
    char message[512];
};
struct Window {
    SDL_Window *handle{};
    SDL_GLContext context{};
};
struct WindowDesc {
    const char *title;
    int width, height, gl_major, gl_minor, swap_interval;
    bool hidden, resizable;
};
bool window_open(Window *, const WindowDesc &, WindowError *);
void window_close(Window *);
void window_present(const Window &);
bool window_sizes(const Window &, int *w, int *h, int *pw, int *ph);
} // namespace veingine::platform
