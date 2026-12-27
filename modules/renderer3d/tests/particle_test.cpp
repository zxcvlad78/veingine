#include "veingine/renderer3d/particle.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace r=veingine::renderer3d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
static g::RenderError error{};
static int compare_depth(const void *a,const void *b){
    const auto &x=*static_cast<const uint32_t *>(a),&y=*static_cast<const uint32_t *>(b);
    const auto dx=int((x*13)%11)-5,dy=int((y*13)%11)-5;
    if(dx<dy)return -1;
    if(dx>dy)return 1;
    return x<y?-1:x>y?1:0;
}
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
    r::particle_pass_destroy(pass);
    // Real overlapping draw with repeated depths, rotations and varying color/alpha.
    // Independent qsort key uses authored integer Z and original index; the camera
    // in this fixture is looking toward -Z, so ascending Z is back-to-front.
    constexpr uint32_t count=257;
    pass=r::particle_pass_create(count,&error);check(pass,"large bounded particle pass");
    r::ParticleSprite mixed[count]{},ordered[count]{},original[count]{};
    uint32_t order[count]{};
    for(uint32_t i=0;i<count;++i){
        const float x=float(int((i*7)%17)-8)/24,y=float(int((i*9)%13)-6)/24;
        mixed[i]={{x,y,float(int((i*13)%11)-5)/10},.25f+float(i%3)/10,.3f+float(i%5)/20,
            float(i%15)/10,{0,0,1,1},{float(i%3)/2,float(i%5)/4,float(i%7)/6,.2f+float(i%4)/10}};
        order[i]=i;
    }
    memcpy(original,mixed,sizeof(mixed));
    qsort(order,count,sizeof(uint32_t),compare_depth);
    for(uint32_t i=0;i<count;++i)ordered[i]=mixed[order[i]];
    uint8_t expected[64*64*4]{},actual[64*64*4]{};
    glClearDepth(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::particle_pass_draw(pass,atlas,view,vp,ordered,count,&error)&&
          g::read_rgba({0,0,64,64},expected,sizeof(expected),&error),"independent ordered reference draw");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::particle_pass_draw(pass,atlas,view,vp,mixed,count,&error)&&
          g::read_rgba({0,0,64,64},actual,sizeof(actual),&error)&&
          r::particle_pass_submitted(pass)==count&&!memcmp(mixed,original,sizeof(mixed)),"mixed draw leaves source unchanged");
    check(!memcmp(expected,actual,sizeof(actual)),"exact stable repeated-depth pixels");
    uint32_t changed{};for(size_t i=0;i<sizeof(actual);i+=4)changed+=actual[i]||actual[i+1]||actual[i+2];
    check(changed>0,"nonempty actual alpha fixture");
    if(const char *capture=getenv("VEINGINE_PARTICLE_CAPTURE")){
        auto *file=fopen(capture,"wb");check(file&&fwrite(actual,1,sizeof(actual),file)==sizeof(actual)&&fclose(file)==0,"write actual frame");
    }
    printf("Particle actual repeated-depth fixture: %u sprites, %u changed pixels, exact RGBA and immutable input PASS\n",count,changed);
    r::particle_pass_destroy(pass);g::texture_destroy(&atlas);g::target_destroy(&target);
    p::window_close(&window);
    puts("Bounded particle batch, sorted alpha, scene-depth occlusion, zero submission and GL restoration passed.");
}
