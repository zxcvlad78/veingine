#pragma once
#include <SDL3/SDL.h>
namespace veingine::platform {
struct WindowError {
    char message[512];
};
// Owning window/context, main thread only. Do not copy.
// Destroy resources in their owning GL context before closing.
struct Window {
    SDL_Window *handle{};
    SDL_GLContext context{};
};
struct WindowDesc {
    const char *title;
    int width, height, gl_major, gl_minor, swap_interval; // GL >= 3.3; interval -1, 0 or 1.
    bool hidden, resizable;
};
// Opens a current GL context, fails without changing output if requested version
// or swap interval cannot be provided. On failure restore any previously
// current context. No implicit adaptive-vsync fallback.
bool window_open(Window *, const WindowDesc &, WindowError *);
void window_close(Window *);
// Requires this window's GL context current on the owner thread. Returns SDL
// presentation failure instead of silently reporting a frame as submitted.
bool window_present(const Window &, WindowError *error = nullptr);
bool window_sizes(const Window &, int *w, int *h, int *pw, int *ph);
} // namespace veingine::platform
