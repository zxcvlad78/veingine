#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
namespace veingine::platform {

static bool error(WindowError *e, const char *text) {
    if (e)
        snprintf(e->message, sizeof(e->message), "%s", text);
    return false;
}
void window_close(Window *w) {
    if (!w)
        return;
    if (w->context)
        SDL_GL_DestroyContext(w->context);
    if (w->handle)
        SDL_DestroyWindow(w->handle);
    if (w->handle || w->context)
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    *w = {};
}
bool window_open(Window *out, const WindowDesc &s, WindowError *e) {
    if (!out || out->handle || s.width <= 0 || s.height <= 0 || !s.title || s.gl_major < 1)
        return error(e, "invalid window description");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        return error(e, SDL_GetError());
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, s.gl_major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, s.gl_minor);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    Window w{};
    w.handle = SDL_CreateWindow(s.title, s.width, s.height,
                                SDL_WINDOW_OPENGL | (s.hidden ? SDL_WINDOW_HIDDEN : 0) |
                                    (s.resizable ? SDL_WINDOW_RESIZABLE : 0));
    if (!w.handle) {
        error(e, SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return false;
    }
    w.context = SDL_GL_CreateContext(w.handle);
    if (!w.context) {
        error(e, SDL_GetError());
        window_close(&w);
        return false;
    }
    glewExperimental = GL_TRUE;
    auto result = glewInit();
    if (result != GLEW_OK && !GLEW_VERSION_3_3) {
        error(e, reinterpret_cast<const char *>(glewGetErrorString(result)));
        window_close(&w);
        return false;
    }
    while (glGetError() != GL_NO_ERROR) {
    }
    SDL_GL_SetSwapInterval(s.swap_interval);
    *out = w;
    return true;
}
void window_present(const Window &w) {
    if (w.handle)
        SDL_GL_SwapWindow(w.handle);
}
bool window_sizes(const Window &w, int *width, int *height, int *pw, int *ph) {
    return w.handle && SDL_GetWindowSize(w.handle, width, height) &&
           SDL_GetWindowSizeInPixels(w.handle, pw, ph);
}
} // namespace veingine::platform
