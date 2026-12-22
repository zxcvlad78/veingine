#include "platform.hpp"
#include <GL/glew.h>
namespace rts::client {
void destroy_platform(Platform &p) {
    if (p.context)
        SDL_GL_DestroyContext(p.context);
    if (p.window)
        SDL_DestroyWindow(p.window);
    SDL_Quit();
    p = {};
}
Platform create_platform(const ClientConfig &s, bool hidden) {
    Platform p{};
    if (!SDL_Init(SDL_INIT_VIDEO))
        fail("%s", SDL_GetError());
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    p.window = SDL_CreateWindow("RTS Engine | development view", s.width, s.height,
                                SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (hidden ? SDL_WINDOW_HIDDEN : 0));
    if (!p.window) {
        destroy_platform(p);
        fail("%s", SDL_GetError());
    }
    p.context = SDL_GL_CreateContext(p.window);
    if (!p.context) {
        destroy_platform(p);
        fail("%s", SDL_GetError());
    }
    glewExperimental = GL_TRUE;
    auto result = glewInit();
    if (result != GLEW_OK && !GLEW_VERSION_3_3) {
        destroy_platform(p);
        fail("%s", glewGetErrorString(result));
    }
    while (glGetError() != GL_NO_ERROR) {
    }
    SDL_GL_SetSwapInterval(hidden ? 0 : s.vsync);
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
