#include "client/render/weather_fx.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace r=veingine::renderer3d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
constexpr int width=128;
static g::RenderError error{};
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Weather FX: %s (%s)\n",label,error.message);exit(1);}}
static unsigned lit(const uint8_t *pixels,int x0,int x1){
    unsigned n=0;
    for(int y=0;y<width;++y)for(int x=x0;x<x1;++x){const auto *c=pixels+4*(y*width+x);n+=c[0]+c[1]+c[2]>8;}
    return n;
}
int main(){
    p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"Weather FX regression",width,width,3,3,0,true,false},&we),we.message);
    v::ClientWeatherFx fx{};g::RenderTarget target{};
    check(v::client_weather_fx_create(&fx,&error)&&g::target_create(&target,width,width,g::TargetColorFormat::rgba16f,true,g::TextureFilter::nearest,&error),"create real GL targets");
    const v::RainSettings rain{8,8,1.5f,6,-2,10,3,1.2f,.07f,.9f,{.6f,.8f,1}};
    check(v::rain_settings_valid(rain),"valid settings");
    auto bad=rain;bad.cells_per_axis=128;bad.drops_per_cell=64;check(!v::rain_settings_valid(bad),"bounded instance count");
    const r::View3D view{{0,6,9},{0,1,0},{0,1,0},1,1,.1f,40};
    r::Matrix4 vp{};check(r::camera3d_matrix(&vp,view),"camera");
    const float wind[]{1,0};
    uint8_t a[width*width*4]{},b[width*width*4]{};
    auto frame=[&](double time,float intensity,bool occlude,uint8_t *out){
        g::target_bind(&target);glViewport(0,0,width,width);glDisable(GL_BLEND);glEnable(GL_CULL_FACE);
        glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);glDepthFunc(GL_LEQUAL);
        glClearColor(0,0,0,1);glClearDepth(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        if(occlude){glEnable(GL_SCISSOR_TEST);glScissor(0,0,width/2,width);glClearDepth(0);glClear(GL_DEPTH_BUFFER_BIT);glDisable(GL_SCISSOR_TEST);}
        check(v::client_weather_fx_draw(&fx,rain,vp,view,intensity,.3f,wind,time,&error),"draw rain");
        GLint depth_func{};GLboolean mask{};glGetIntegerv(GL_DEPTH_FUNC,&depth_func);glGetBooleanv(GL_DEPTH_WRITEMASK,&mask);
        check(glIsEnabled(GL_DEPTH_TEST)&&glIsEnabled(GL_CULL_FACE)&&!glIsEnabled(GL_BLEND)&&mask&&depth_func==GL_LEQUAL,"raster state preserved");
        check(g::read_rgba({0,0,width,width},out,width*width*4,&error),"readback");
    };
    frame(.23,0,false,a);check(!lit(a,0,width)&&fx.submitted==0,"zero precipitation submits nothing");
    frame(.23,1,false,a);check(lit(a,0,width)>100&&fx.submitted==512,"real translucent streak pixels");
    frame(.23,1,false,b);check(!memcmp(a,b,sizeof(a)),"same world phase deterministic");
    frame(.41,1,false,b);check(memcmp(a,b,sizeof(a))!=0,"world phase moves streaks");
    frame(.23,1,true,b);check(!lit(b,0,width/2)&&lit(b,width/2,width)>30,"near depth occludes rain, other half visible");
    v::client_weather_fx_destroy(&fx);g::target_destroy(&target);p::window_close(&window);
    puts("Weather FX: bounded instanced streaks, deterministic movement, zero work in clear weather, real depth occlusion PASS");
}
