#include "client/render/selection_rings.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;namespace r=veingine::renderer3d;namespace g=veingine::graphics;namespace p=veingine::platform;
static g::RenderError error{};
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Ring cache GPU: %s (%s)\n",label,error.message);exit(1);}}
int main(){
    constexpr int size=128;
    p::Window window{};p::WindowError we{};check(p::window_open(&window,{"Ground ring cache",size,size,3,3,0,true,false},&we),we.message);
    g::RenderTarget target{};check(g::target_create(&target,size,size,true,true,g::TextureFilter::nearest,&error),"depth target");
    r::LitProgram shader{};v::SelectionRings rings{};check(r::lit_program_create(&shader,&error)&&v::selection_rings_create(&rings,&error),"lit/stream");
    uint16_t costs[16]{};for(auto &cost:costs)cost=1;
    const v::TerrainDefinition terrain{4,4,1,costs};
    r::View3D camera{{0,4,4},{0,0,0},{0,1,0},1,1,.1f,20};
    r::Matrix4 vp{};check(r::camera3d_matrix(&vp,camera),"camera");
    const float color[]{.35f,.95f,.53f},other[]{.95f,.35f,.53f};
    uint8_t first[size*size*4]{},next[size*size*4]{};
    auto frame=[&](const v::TerrainDefinition &ground,const r::Matrix4 &matrix,float x,float radius,const float *tint,bool selected,uint8_t *pixels){
        g::target_bind(&target);glViewport(0,0,size,size);glEnable(GL_DEPTH_TEST);glEnable(GL_CULL_FACE);glDisable(GL_BLEND);glDepthMask(GL_TRUE);
        glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        v::selection_rings_begin(&rings);
        if(selected)check(v::selection_rings_add(&rings,ground,matrix,size,size,x,0,radius,2.5f,tint),"request");
        check(v::selection_rings_draw(&rings,shader,matrix,&error),"depth-tested draw");
        check(g::read_rgba({0,0,size,size},pixels,size*size*4,&error),"read frame");
    };
    frame(terrain,vp,0,.7f,color,true,first);check(rings.builds==1&&rings.uploads==1&&rings.count,"initial build");
    uint32_t colored=0;for(size_t i=0;i<sizeof(first);i+=4)colored+=first[i]||first[i+1]||first[i+2];check(colored>20,"actual visible pixels");
    frame(terrain,vp,0,.7f,color,true,next);check(rings.builds==1&&rings.uploads==1&&rings.cache_hits==1&&!memcmp(first,next,sizeof(first)),"exact hit is pixel identical without upload");
    frame(terrain,vp,0,.7f,color,false,next);check(!rings.count&&rings.uploads==1,"empty selection omits old mesh");
    for(size_t i=0;i<sizeof(next);i+=4)check(!next[i]&&!next[i+1]&&!next[i+2],"no ghost ring");
    frame(terrain,vp,0,.7f,color,true,next);check(rings.cache_hits==2&&rings.uploads==1&&!memcmp(first,next,sizeof(first)),"reselection reuses only exact immutable key");
    frame(terrain,vp,.2f,.7f,color,true,next);check(rings.builds==2&&rings.uploads==2&&memcmp(first,next,sizeof(first)),"actual movement invalidates");
    frame(terrain,vp,.2f,.9f,color,true,next);check(rings.builds==3&&rings.uploads==3,"radius invalidates");
    frame(terrain,vp,.2f,.9f,other,true,next);check(rings.builds==4&&rings.uploads==4,"color invalidates");
    camera.eye.x=.1f;check(r::camera3d_matrix(&vp,camera),"changed camera");
    frame(terrain,vp,.2f,.9f,other,true,next);check(rings.builds==5&&rings.uploads==5,"camera invalidates");
    const auto another=terrain;frame(another,vp,.2f,.9f,other,true,next);check(rings.builds==6&&rings.uploads==6,"terrain lease identity invalidates");
    v::selection_rings_destroy(&rings);r::lit_program_destroy(&shader);g::target_destroy(&target);p::window_close(&window);
    printf("Ring mesh cache: %u visible pixels, exact hit/reselection pixel identical; pose, radius, color, camera and terrain invalidate PASS\n",colored);
}
