#include "veingine/renderer2d/instances.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
namespace r=veingine::renderer2d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
static g::RenderError error{};
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Renderer2D raster: %s (%s)\n",label,error.message);exit(1);}}
int main(){
    p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"2D raster regression",64,64,3,3,0,true,false},&we),we.message);
    g::RenderTarget target{};g::Texture texture{};r::SpriteInstanceBatch batch{};
    const uint8_t white[]{255,255,255,255};
    check(g::target_create(&target,64,64,true,false,g::TextureFilter::nearest,&error)&&
          g::texture_create(&texture,1,1,g::TextureFormat::rgba8,g::TextureFilter::nearest,white,&error)&&
          r::sprite_instance_batch_create(&batch,&error),"create real GL targets");
    g::target_bind(&target);glViewport(0,0,64,64);glClearColor(0,0,1,1);glClear(GL_COLOR_BUFFER_BIT);
    // Reproduce incompatible raster/sampling state from a prior pass.
    glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);glPolygonMode(GL_FRONT_AND_BACK,GL_LINE);
    glEnable(GL_STENCIL_TEST);glStencilFunc(GL_NEVER,0,~0u);glEnable(GL_RASTERIZER_DISCARD);
    glEnable(GL_COLOR_LOGIC_OP);glLogicOp(GL_CLEAR);glEnable(GL_CULL_FACE);
    GLuint sampler{};glGenSamplers(1,&sampler);glBindSampler(0,sampler);
    const r::SpriteInstance sprite{{0,0},{32,0},{0,32},{0,0},{1,1},{1,0,0,.5f}};
    check(r::sprite_instance_batch_draw(&batch,texture.id,&sprite,1,64,64,{0,0,64,64},r::BlendMode::alpha,&error),"draw sprite");
    uint8_t pixel[4]{};check(g::read_rgba({16,48,1,1},pixel,4,&error)&&pixel[0]>=126&&pixel[0]<=129&&pixel[2]>=126&&pixel[2]<=129&&pixel[3]==255,"blended interior visible");
    check(g::read_rgba({48,16,1,1},pixel,4,&error)&&pixel[0]==0&&pixel[2]==255,"outside sprite unchanged");
    GLint bound{},polygon[2]{};GLboolean mask[4]{};
    glGetIntegerv(GL_SAMPLER_BINDING,&bound);glGetIntegerv(GL_POLYGON_MODE,polygon);glGetBooleanv(GL_COLOR_WRITEMASK,mask);
    check(!bound&&polygon[0]==GL_FILL&&mask[0]&&mask[1]&&mask[2]&&mask[3]&&!glIsEnabled(GL_STENCIL_TEST)&&
          !glIsEnabled(GL_RASTERIZER_DISCARD)&&!glIsEnabled(GL_COLOR_LOGIC_OP)&&!glIsEnabled(GL_BLEND),"shared 2D state contract");
    glDeleteSamplers(1,&sampler);r::sprite_instance_batch_destroy(&batch);g::texture_destroy(&texture);g::target_destroy(&target);p::window_close(&window);
    puts("Renderer2D actual sprite pixels after incompatible prior pass state PASS");
}
