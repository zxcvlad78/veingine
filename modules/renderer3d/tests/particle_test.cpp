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
// Query actual driver state, not the implementation's shadow state.
enum class BlendApi {shared,core,arb};
static BlendApi blend_api(){
    GLint major{};glGetIntegerv(GL_MAJOR_VERSION,&major);
    if(major>=4&&glBlendEquationSeparatei&&glBlendFuncSeparatei)return BlendApi::core;
    if(glBlendEquationSeparateiARB&&glBlendFuncSeparateiARB&&glewGetExtension("GL_ARB_draw_buffers_blend"))return BlendApi::arb;
    return BlendApi::shared;
}
struct BlendSample {GLint values[6];GLboolean enabled;};
static BlendSample blend_sample(BlendApi api,uint32_t index){
    BlendSample result{};
    const GLenum names[]{GL_BLEND_SRC_RGB,GL_BLEND_DST_RGB,GL_BLEND_SRC_ALPHA,GL_BLEND_DST_ALPHA,GL_BLEND_EQUATION_RGB,GL_BLEND_EQUATION_ALPHA};
    for(size_t i=0;i<6;++i){if(api==BlendApi::shared)glGetIntegerv(names[i],&result.values[i]);else glGetIntegeri_v(names[i],index,&result.values[i]);}
    result.enabled=glIsEnabledi(GL_BLEND,index);return result;
}
static bool same_blend(const BlendSample &a,const BlendSample &b){
    return a.enabled==b.enabled&&!memcmp(a.values,b.values,sizeof(a.values));
}
static void different_blend(BlendApi api){
    glBlendEquationSeparate(GL_FUNC_SUBTRACT,GL_FUNC_ADD);
    glBlendFuncSeparate(GL_ONE,GL_ZERO,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA);
    glDisablei(GL_BLEND,0);glEnablei(GL_BLEND,1);
    if(api==BlendApi::core){
        glBlendEquationSeparatei(1,GL_FUNC_REVERSE_SUBTRACT,GL_MAX);
        glBlendFuncSeparatei(1,GL_ZERO,GL_ONE,GL_ONE,GL_ZERO);
    }else if(api==BlendApi::arb){
        glBlendEquationSeparateiARB(1,GL_FUNC_REVERSE_SUBTRACT,GL_MAX);
        glBlendFuncSeparateiARB(1,GL_ZERO,GL_ONE,GL_ONE,GL_ZERO);
    }
}
static void test_indexed_blend(r::ParticlePass *pass,const g::Texture &atlas,const r::View3D &view,const r::Matrix4 &vp,
                               const r::ParticleSprite *sprites,const g::RenderTarget &target){
    GLint buffers{};glGetIntegerv(GL_MAX_DRAW_BUFFERS,&buffers);check(buffers>=2,"two actual native draw-buffer states");
    const auto api=blend_api();const char *profile=api==BlendApi::core?"core":api==BlendApi::arb?"ARB":"shared";
    printf("Particle actual GL %s blend profile: %s\n",glGetString(GL_VERSION),profile);
    if(const char *required=getenv("VEINGINE_EXPECT_BLEND_API"))check(!strcmp(profile,required),"actual advertised profile");
    different_blend(api);
    const auto a=blend_sample(api,0),b=blend_sample(api,1);
    check(a.enabled!=b.enabled&&(api==BlendApi::shared||memcmp(a.values,b.values,sizeof(a.values))),"distinct native state before draw");
    check(glGetError()==GL_NO_ERROR,"valid indexed fixture");
    glClearColor(0,0,0,.25f);glClearDepth(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::particle_pass_draw(pass,atlas,view,vp,sprites,2,&error),"actual draw with separate blend state");
    check(same_blend(a,blend_sample(api,0)),"restore draw buffer zero");
    check(same_blend(b,blend_sample(api,1)),"preserve other draw-buffer blend state");
    uint8_t rgba[4]{};check(g::read_rgba({32,32,1,1},rgba,sizeof(rgba),&error)&&rgba[0]>=60&&rgba[0]<=68&&
        rgba[2]>=124&&rgba[2]<=132&&rgba[3]>=63&&rgba[3]<=64,"preserve nonopaque destination alpha");
    glEnablei(GL_BLEND,0);glDisablei(GL_BLEND,1);
    glEnable(GL_DEPTH_TEST);glDepthFunc(GL_GEQUAL);glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);
    const auto c=blend_sample(api,0),d=blend_sample(api,1);
    check(r::particle_pass_draw(pass,atlas,view,vp,sprites,2,&error)&&
          same_blend(c,blend_sample(api,0))&&same_blend(d,blend_sample(api,1)),"inverse indexed enable state preserved");
    // Force a real GL submission error after the state capture, not an input rejection.
    GLuint incomplete{};glGenFramebuffers(1,&incomplete);glBindFramebuffer(GL_FRAMEBUFFER,incomplete);
    check(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE,"incomplete framebuffer fixture");
    check(!r::particle_pass_draw(pass,atlas,view,vp,sprites,2,&error)&&!r::particle_pass_submitted(pass),"actual draw error");
    check(same_blend(c,blend_sample(api,0))&&same_blend(d,blend_sample(api,1)),"blend state restored after actual GL error");
    GLint depth_function{};GLboolean depth_write{};glGetIntegerv(GL_DEPTH_FUNC,&depth_function);glGetBooleanv(GL_DEPTH_WRITEMASK,&depth_write);
    check(glIsEnabled(GL_DEPTH_TEST)&&depth_function==GL_GEQUAL&&!depth_write&&!glIsEnabled(GL_CULL_FACE),"depth and culling state restored after actual error");
    check(strstr(error.message,"particle draw")!=nullptr,"original GL draw failure retained");
    check(glGetError()==GL_NO_ERROR,"draw error consumed and restore clean");
    g::target_bind(&target);glDeleteFramebuffers(1,&incomplete);
    glDisablei(GL_BLEND,0);glDisablei(GL_BLEND,1);glDisable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);glDepthMask(GL_TRUE);glEnable(GL_CULL_FACE);
    glBlendEquationSeparate(GL_FUNC_ADD,GL_FUNC_ADD);
    glBlendFuncSeparate(GL_ONE,GL_ZERO,GL_ONE,GL_ZERO);glClearColor(0,0,0,1);
    puts("Particle indexed blend, nonopaque destination alpha and actual draw failure PASS");
}
static void cull_pixels(r::ParticlePass *pass,const g::Texture &atlas,const r::View3D &view,const r::Matrix4 &vp){
    r::ParticleSprite rows[]{
        {{0,0,0},1,1,.4f,{0,0,1,1},{1,0,0,.7f}},
        {{100,0,0},.1f,.1f,0,{0,0,1,1},{1,1,0,1}},
        {{.2f,0,0},1,1,.4f,{0,0,1,1},{0,1,0,0}},
        {{0,0,0},1,1,.4f,{0,0,1,1},{0,0,1,.7f}},
        {{-100,0,0},.1f,.1f,0,{0,0,1,1},{1,0,1,1}},
        {{1.1f,0,0},1,1,.7f,{0,0,1,1},{1,1,1,.7f}},
        {{0,-100,0},.1f,.1f,0,{0,0,1,1},{1,1,0,1}},
        {{0,0,100},.1f,.1f,0,{0,0,1,1},{1,1,0,1}},
        {{0,0,-100},.4f,.4f,0,{0,0,1,1},{0,1,0,.7f}},
        {{0,0,-.2f},1,1,.1f,{0,0,1,1},{1,1,0,.3f}}
    };
    constexpr uint32_t count=sizeof(rows)/sizeof(rows[0]);
    uint8_t expected[64*64*4]{},actual[64*64*4]{};
    glClearDepth(1);glClearColor(.1f,.2f,.3f,.4f);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::particle_pass_draw(pass,atlas,view,vp,rows,count,&error)&&
          g::read_rgba({0,0,64,64},expected,sizeof(expected),&error),"legacy visibility reference");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::particle_pass_draw_visible(pass,atlas,view,vp,rows,count,&error)&&
          r::particle_pass_submitted(pass)>0&&r::particle_pass_submitted(pass)<=count-4&&
          g::read_rgba({0,0,64,64},actual,sizeof(actual),&error),"actual compact visible draw");
    check(!memcmp(expected,actual,sizeof(actual)),"culled pixels exactly match legacy draw");
    rows[1].rotation=NAN;
    check(!r::particle_pass_draw_visible(pass,atlas,view,vp,rows,count,&error)&&
          !r::particle_pass_submitted(pass),"invalid offscreen sprite rejected");
    rows[1].rotation=0;
    for(auto &row:rows)row.color[3]=0;
    GLint framebuffer{};glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&framebuffer);
    GLuint incomplete{};glGenFramebuffers(1,&incomplete);glBindFramebuffer(GL_DRAW_FRAMEBUFFER,incomplete);
    check(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE,"incomplete target fixture");
    check(r::particle_pass_draw_visible(pass,atlas,view,vp,rows,count,&error)&&
          !r::particle_pass_submitted(pass)&&glGetError()==GL_NO_ERROR,"no GL submission for zero retained sprites");
    GLint current{};glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&current);
    check(current==GLint(incomplete),"no framebuffer state mutation");
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,GLuint(framebuffer));glDeleteFramebuffers(1,&incomplete);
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
    test_indexed_blend(pass,atlas,view,vp,sprites,target);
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
    cull_pixels(pass,atlas,view,vp);
    glEnable(GL_DEPTH_CLAMP);
    cull_pixels(pass,atlas,view,vp);
    check(glIsEnabled(GL_DEPTH_CLAMP),"caller depth clamp state preserved");
    glDisable(GL_DEPTH_CLAMP);
    r::Matrix4 native_vp{};check(r::camera3d_matrix(&native_vp,view),"perspective VP");
    cull_pixels(pass,atlas,view,native_vp);
    auto ortho=view;ortho.orthographic_height=2;
    check(r::camera3d_matrix(&native_vp,ortho),"orthographic VP");
    cull_pixels(pass,atlas,ortho,native_vp);
    puts("Particle visible compaction: exact RGBA identity/perspective/orthographic PASS");
    r::particle_pass_destroy(pass);g::texture_destroy(&atlas);g::target_destroy(&target);
    p::window_close(&window);
    puts("Bounded particle batch, sorted alpha, scene-depth occlusion, zero submission and GL restoration passed.");
}
