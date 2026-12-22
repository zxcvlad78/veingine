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
    if (!out || out->handle || out->context || s.width <= 0 || s.height <= 0 || !s.title || s.gl_major < 3 ||
        s.gl_minor < 0 || (s.gl_major == 3 && s.gl_minor < 3) ||
        (s.swap_interval != -1 && s.swap_interval != 0 && s.swap_interval != 1))
        return error(e, "invalid window description");
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
        return error(e, SDL_GetError());
    if (!SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, s.gl_major) ||
        !SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, s.gl_minor) ||
        !SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE) ||
        !SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1) || !SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24)) {
        error(e, SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return false;
    }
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
    if (result != GLEW_OK && result != GLEW_ERROR_NO_GLX_DISPLAY) {
        error(e, reinterpret_cast<const char *>(glewGetErrorString(result)));
        window_close(&w);
        return false;
    }
    if (!GLEW_VERSION_3_3) {
        error(e, "OpenGL 3.3 or later required");
        window_close(&w);
        return false;
    }
    GLenum status = GL_NO_ERROR;
    while ((status = glGetError()) != GL_NO_ERROR) {
        if (status == GL_CONTEXT_LOST) {
            error(e, "OpenGL context lost during initialization");
            window_close(&w);
            return false;
        }
    }
    GLint major = 0, minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (glGetError() != GL_NO_ERROR || major < s.gl_major || (major == s.gl_major && minor < s.gl_minor)) {
        error(e, "requested OpenGL version unavailable");
        window_close(&w);
        return false;
    }
    // Some backends cannot change interval. Accept this only when the
    // actual interval can be determined and already equals the request.
    if (!SDL_GL_SetSwapInterval(s.swap_interval)) {
        int actual = 0;
        if (!SDL_GL_GetSwapInterval(&actual) || actual != s.swap_interval) {
            error(e, "requested swap interval unavailable");
            window_close(&w);
            return false;
        }
    }
    *out = w;
    return true;
}
bool window_present(const Window &w, WindowError *e) {
    if (!w.handle || !w.context || SDL_GL_GetCurrentWindow() != w.handle ||
        SDL_GL_GetCurrentContext() != w.context)
        return error(e, "window context is not current");
    return SDL_GL_SwapWindow(w.handle) || error(e, SDL_GetError());
}
bool window_sizes(const Window &w, int *width, int *height, int *pw, int *ph) {
    return w.handle && SDL_GetWindowSize(w.handle, width, height) &&
           SDL_GetWindowSizeInPixels(w.handle, pw, ph);
}
} // namespace veingine::platform
