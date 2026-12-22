#include <GL/glew.h>
#include "platform.hpp"
#include <stdexcept>
namespace rts::client {
Platform::Platform(bool smoke) {
        if(!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER,1);SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE,24);
        window=SDL_CreateWindow("RTS Engine | development view",1100,760,SDL_WINDOW_OPENGL|SDL_WINDOW_RESIZABLE|(smoke?SDL_WINDOW_HIDDEN:0));
        if(!window) { SDL_Quit();throw std::runtime_error(SDL_GetError()); }
        context=SDL_GL_CreateContext(window);
        if(!context){SDL_DestroyWindow(window);SDL_Quit();throw std::runtime_error(SDL_GetError());}
        glewExperimental=GL_TRUE;const GLenum result=glewInit();
        if(result!=GLEW_OK && !GLEW_VERSION_3_3){SDL_GL_DestroyContext(context);SDL_DestroyWindow(window);SDL_Quit();throw std::runtime_error(reinterpret_cast<const char*>(glewGetErrorString(result)));}
        while(glGetError()!=GL_NO_ERROR){}
        SDL_GL_SetSwapInterval(smoke?0:1);
    }
Platform::~Platform(){SDL_GL_DestroyContext(context);SDL_DestroyWindow(window);SDL_Quit();}
void save_bmp(const std::filesystem::path& path,std::span<unsigned char> pixels,int width,int height){
    SDL_Surface* surface=SDL_CreateSurfaceFrom(width,height,SDL_PIXELFORMAT_RGBA32,pixels.data(),width*4);
    if(!surface)throw std::runtime_error(SDL_GetError());
    const bool saved=SDL_SaveBMP(surface,path.string().c_str());SDL_DestroySurface(surface);
    if(!saved)throw std::runtime_error(SDL_GetError());
}
}
