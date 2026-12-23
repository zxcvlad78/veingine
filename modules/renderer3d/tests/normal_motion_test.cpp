#include "veingine/renderer3d/material.hpp"
#include "veingine/graphics/device.hpp"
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
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Normal motion GPU: %s (%s)\n",label,error.message);exit(1);}
}
constexpr int width=64;
static unsigned difference(const uint8_t *a,const uint8_t *b){
    unsigned sum=0;for(size_t i=0;i<width*width*4;++i)sum+=unsigned(abs(int(a[i])-int(b[i])));return sum;
}
int main(){
    p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"Normal flow regression",width,width,3,3,0,true,false},&we),we.message);
    g::RenderTarget target{};check(g::target_create(&target,width,width,true,false,g::TextureFilter::nearest,&error),"target");
    r::LitProgram shader{};r::Mesh3D mesh{};g::Texture normal{};
    check(r::lit_program_create(&shader,&error)&&r::mesh_create(&mesh,&error),"lit/mesh");
    const r::TexturedVertex3D verts[]{
        {{{-.9f,-.9f,0},{1,1,1},{0,0,1}},{0,0}},{{{.9f,-.9f,0},{1,1,1},{0,0,1}},{1,0}},
        {{{.9f,.9f,0},{1,1,1},{0,0,1}},{1,1}},{{{-.9f,-.9f,0},{1,1,1},{0,0,1}},{0,0}},
        {{{.9f,.9f,0},{1,1,1},{0,0,1}},{1,1}},{{{-.9f,.9f,0},{1,1,1},{0,0,1}},{0,1}}
    };
    check(r::mesh_upload_textured(&mesh,verts,6,1,nullptr,0,g::BufferUsage::immutable,&error),"textured plane");
    const uint8_t normal_pixels[]{128,128,255,255,230,128,205,255,26,128,205,255,128,128,255,255};
    check(g::texture_create(&normal,4,1,g::TextureFormat::rgba8,g::TextureFilter::nearest,normal_pixels,&error),"periodic normals");
    r::Material3D m{};for(auto &v:m.tint)v=1;m.pbr.enabled=true;m.pbr.roughness=.45f;m.normal=&normal;
    const float identity[]{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},camera[]{0,0,3};
    r::DirectionalLightParams light{{.8f,0,.6f},{1,1,1},{.01f,.01f,.01f}};
    uint8_t a[width*width*4]{},b[width*width*4]{};
    auto frame=[&](double time,uint8_t *out){
        g::target_bind(&target);glViewport(0,0,width,width);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);
        glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
        check(r::lit_draw(shader,mesh,m,light,nullptr,identity,identity,0,false,&error,camera,nullptr,time),"lit surface");
        check(g::read_rgba({0,0,width,width},out,width*width*4,&error),"read pixels");
    };
    frame(0,a);frame(.5,b);check(!difference(a,b),"static default unaffected by time");
    m.normal_motion={1,2,{1,0},{-.5f,0},.25f};
    frame(0,a);frame(.5,b);const auto moved=difference(a,b);
    check(moved>2000,"animated periodic normal changes real lit pixels");
    m.normal_motion={1,1,{1,0},{1,0},.5f};
    frame(0,a);frame(10,b);check(!difference(a,b),"wrapped phase repeats at integral cycle");
    m.normal_motion={};m.normal=nullptr;m.tint[0]=m.tint[1]=m.tint[2]=.04f;
    light.color[0]=light.color[1]=light.color[2]=0;light.environment.hemisphere=true;
    for(float &v:light.environment.sky)v=.8f;for(float &v:light.environment.ground)v=.15f;
    m.pbr.environment_specular=0;frame(0,a);
    m.pbr.environment_specular=1;frame(0,b);check(difference(a,b)>1000,"authored reflected hemisphere adds real indirect specular");
    // Tessellate at the anchored height: the entire lower half stays fixed,
    // while the upper half genuinely moves in clip space with the same mesh.
    r::TexturedVertex3D bend_verts[12]{};
    for(unsigned half=0;half<2;++half)for(unsigned i=0;i<6;++i){
        auto &v=bend_verts[half*6+i];v=verts[i];
        v.vertex.position[1]=verts[i].vertex.position[1]*.5f+(half?.45f:-.45f);
    }
    r::mesh_destroy(&mesh);
    check(r::mesh_create(&mesh,&error)&&r::mesh_upload_textured(&mesh,bend_verts,12,1,nullptr,0,
        g::BufferUsage::immutable,&error),"anchored bend geometry");
    m.bend={.45f,0,.9f,.04f,1,{1,0}};
    frame(.25,a);frame(.75,b);
    unsigned lower=0,upper=0;
    for(unsigned i=0;i<width*width*4;++i){
        const unsigned delta=unsigned(abs(int(a[i])-int(b[i])));
        if(i/(width*4)<width/2)lower+=delta;else upper+=delta;
    }
    check(!lower&&upper>1000,"rooted lower half remains pixel-identical and flexible silhouette moves");
    frame(1.25,b);check(!difference(a,b),"wrapped vertex bend repeats at integral cycle");
    r::PbrMaterialAsset descriptor{};
    descriptor.normal={1,0,1};descriptor.normal_motion={1,2,{1,0},{-.5f,0},.25f};descriptor.environment_specular=.7f;
    const size_t size=r::pbr_material_asset_size();auto *bytes=static_cast<uint8_t *>(malloc(size));
    descriptor.bend=m.bend;
    check(bytes&&r::pbr_material_asset_encode(bytes,size,descriptor),"motion descriptor format");
    descriptor.bend.direction[0]=0;
    check(!r::pbr_material_asset_encode(bytes,size,descriptor),"zero wind direction rejected");
    descriptor.bend=m.bend;
    descriptor.normal={};check(!r::pbr_material_asset_encode(bytes,size,descriptor),"normal map required");
    descriptor.normal={1,0,1};descriptor.normal_motion.scale_b=0;check(!r::pbr_material_asset_encode(bytes,size,descriptor),"invalid repeat scale rejected");
    free(bytes);
    printf("Normal flow readback difference %u; bend upper difference %u, anchored lower %u; period/default/reflection PASS\n",moved,upper,lower);
    g::texture_destroy(&normal);r::mesh_destroy(&mesh);r::lit_program_destroy(&shader);g::target_destroy(&target);p::window_close(&window);
}
