#include "veingine/renderer3d/particle.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace r=veingine::renderer3d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
static g::RenderError error{};
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Particle GPU: %s (%s)\n",label,error.message);exit(1);}
}
int main(){
    p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"Particle regression",64,64,3,3,0,true,false},&we),we.message);
    g::RenderTarget target{};g::Texture atlas{};
    uint8_t white[]{255,255,255,128};
    check(g::target_create(&target,64,64,true,true,g::TextureFilter::nearest,&error)&&
          g::texture_create(&atlas,1,1,g::TextureFormat::rgba8,g::TextureFilter::nearest,white,&error),"target/sprite atlas");
    auto *pass=r::particle_pass_create(2,&error);check(pass,"bounded particle pass");
    g::target_bind(&target);glViewport(0,0,64,64);glDisable(GL_FRAMEBUFFER_SRGB);
    glEnable(GL_CULL_FACE);glDisable(GL_DEPTH_TEST);glDisable(GL_BLEND);glDepthMask(GL_TRUE);
    glActiveTexture(GL_TEXTURE3);glBindTexture(GL_TEXTURE_2D,atlas.id);
    glClearColor(0,0,0,1);glClearDepth(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    const r::View3D view{{0,0,3},{0,0,0},{0,1,0},.8f,1,.1f,10};
    const r::Matrix4 vp{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    r::ParticleSprite sprites[]{
        {{0,0,.2f},1,1,0,{0,0,1,1},{0,0,1,1}}, // nearer blue first deliberately
        {{0,0,-.2f},1,1,0,{0,0,1,1},{1,0,0,1}}};
    check(r::particle_sprite_valid(sprites[0])&&r::particle_pass_draw(pass,atlas,view,vp,sprites,2,&error)&&
              r::particle_pass_submitted(pass)==2,"two sorted sprites");
    GLint active{},bound{};GLboolean depth_write{};
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound);glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_write);
    check(active==GL_TEXTURE3&&bound==GLint(atlas.id)&&depth_write&&glIsEnabled(GL_CULL_FACE)&&
              !glIsEnabled(GL_DEPTH_TEST)&&!glIsEnabled(GL_BLEND),"restore caller texture/raster/depth state");
    uint8_t rgba[4]{};
    check(g::read_rgba({32,32,1,1},rgba,sizeof(rgba),&error)&&rgba[0]>=60&&rgba[0]<=68&&
              rgba[1]==0&&rgba[2]>=124&&rgba[2]<=132&&rgba[3]==255,"correct back-to-front translucent blend");
    // Opaque scene depth hides the sprites, and particles never overwrite it.
    glClearDepth(.1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::particle_pass_draw(pass,atlas,view,vp,sprites,2,&error),"occluded sprite draw");
    float depth{};glReadPixels(32,32,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&depth);
    check(g::read_rgba({32,32,1,1},rgba,sizeof(rgba),&error)&&!rgba[0]&&!rgba[1]&&!rgba[2]&&
              fabsf(depth-.1f)<.001f,"real scene depth occludes particles, depth unchanged");
    check(r::particle_pass_draw(pass,{},view,vp,nullptr,0,&error)&&!r::particle_pass_submitted(pass),
          "zero particles draw nothing");
    sprites[0].rotation=NAN;
    check(!r::particle_sprite_valid(sprites[0])&&!r::particle_pass_draw(pass,atlas,view,vp,sprites,2,&error)&&
              !r::particle_pass_submitted(pass),"invalid sprite rejected");
    sprites[0].rotation=0;
    check(!r::particle_pass_draw(pass,atlas,view,vp,sprites,3,&error),"capacity overflow rejected");
    r::particle_pass_destroy(pass);g::texture_destroy(&atlas);g::target_destroy(&target);
    p::window_close(&window);
    puts("Bounded particle batch, sorted alpha, scene-depth occlusion, zero submission and GL restoration passed.");
}
