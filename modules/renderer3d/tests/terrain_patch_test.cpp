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
    if(!valid){fprintf(stderr,"Terrain patch GPU: %s (%s)\n",label,error.message);exit(1);}
}
constexpr int width=64,tex_size=16,layers=4,channels=4;
constexpr size_t frame_bytes=width*width*channels,array_bytes=tex_size*tex_size*layers*channels;
static unsigned difference(const uint8_t *a,const uint8_t *b,size_t n){
    unsigned sum=0;for(size_t i=0;i<n;++i)sum+=unsigned(abs(int(a[i])-int(b[i])));return sum;
}
static unsigned periodic_difference(const uint8_t *a){
    unsigned sum=0;const unsigned period_px=16;
    for(unsigned y=2;y<width-2;++y)for(unsigned x=2;x<width-period_px-2;++x)
        sum+=difference(a+(y*width+x)*4,a+(y*width+x+period_px)*4,3);
    return sum;
}
int main(){
    p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"Terrain patch regression",width,width,3,3,0,true,false},&we),we.message);
    g::RenderTarget target{};r::LitProgram shader{};r::Mesh3D mesh{};
    check(g::target_create(&target,width,width,true,false,g::TextureFilter::nearest,&error)&&
        r::lit_program_create(&shader,&error)&&r::mesh_create(&mesh,&error),"render resources");
    const r::Vertex3D verts[]{
        {{-8,0,-8},{1,1,1},{0,1,0}},{{-8,0,8},{1,1,1},{0,1,0}},{{8,0,8},{1,1,1},{0,1,0}},
        {{-8,0,-8},{1,1,1},{0,1,0}},{{8,0,8},{1,1,1},{0,1,0}},{{8,0,-8},{1,1,1},{0,1,0}}
    };
    check(r::mesh_upload(&mesh,verts,6,1,nullptr,0,g::BufferUsage::immutable,&error),"terrain plane");
    uint8_t albedo_pixels[array_bytes]{},orm_pixels[array_bytes]{},normal_pixels[array_bytes]{};
    constexpr double tau=6.283185307179586;
    for(int l=0;l<layers;++l)for(int y=0;y<tex_size;++y)for(int x=0;x<tex_size;++x){
        const unsigned k=unsigned((l*tex_size*tex_size+y*tex_size+x)*4);
        const double a=tau*x/tex_size,b=tau*y/tex_size;
        albedo_pixels[k]=uint8_t(lround(128+62*sin(a)+31*cos(b)));
        albedo_pixels[k+1]=uint8_t(lround(128+64*cos(a+b)));
        albedo_pixels[k+2]=uint8_t(lround(128+64*sin(b)));albedo_pixels[k+3]=255;
        orm_pixels[k]=255;orm_pixels[k+1]=220;orm_pixels[k+2]=0;orm_pixels[k+3]=127;
        normal_pixels[k]=normal_pixels[k+1]=128;normal_pixels[k+2]=normal_pixels[k+3]=255;
    }
    g::TextureArray albedo{},orm{},normal{};
    const auto filter=g::TextureFilter::trilinear;
    check(g::texture_array_create(&albedo,tex_size,tex_size,layers,g::TextureFormat::srgb8_alpha8,filter,
          albedo_pixels,sizeof(albedo_pixels),&error)&&
          g::texture_array_create(&orm,tex_size,tex_size,layers,g::TextureFormat::rgba8,filter,orm_pixels,sizeof(orm_pixels),&error)&&
          g::texture_array_create(&normal,tex_size,tex_size,layers,g::TextureFormat::rgba8,filter,normal_pixels,sizeof(normal_pixels),&error),
          "material arrays");
    r::Material3D m{};for(auto &v:m.tint)v=1;m.pbr.enabled=true;m.pbr.roughness=1;
    auto &b=m.layer_blend;b.enabled=true;b.relief_strength=0;
    for(unsigned i=0;i<4;++i){b.layers[i].weight=i?0.f:1.f;b.layers[i].uv_scale=.25f;}
    m.layer_albedo=&albedo;m.layer_orm=&orm;m.layer_normal=&normal;
    const float identity[]{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},camera[]{0,5,0};
    r::DirectionalLightParams light{{0,1,0},{0,0,0},{1,1,1}};
    uint8_t original[frame_bytes]{},a[frame_bytes]{},z[frame_bytes]{};
    auto frame=[&](uint8_t *out,float shift=0,double seconds=0){
        const float view[]{.125f,0,0,0,0,0,-1,0,0,.125f,0,0,shift,0,0,1};
        g::target_bind(&target);glViewport(0,0,width,width);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);
        glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
        check(r::lit_draw(shader,mesh,m,light,nullptr,view,identity,0,false,&error,camera,nullptr,seconds),"layered terrain draw");
        check(g::read_rgba({0,0,width,width},out,frame_bytes,&error),"read terrain pixels");
    };
    frame(original);const auto standard_repeat=periodic_difference(original);
    check(standard_repeat<128,"ordinary texture repeats exactly every four metres");
    b.patch_metres=4;b.patch_overlap=1;b.patch_seed=21731;b.patch_mask=1;
    frame(a);const auto randomized_repeat=periodic_difference(a);
    check(randomized_repeat>standard_repeat+10000&&difference(a,original,frame_bytes)>10000,
          "same underlying texture no longer repeats between identical world periods");
    frame(z,0,100);check(!difference(a,z,frame_bytes),"seed and world coordinates stable across time");
    // Active layer is bit 0; enabling patch on another layer must reproduce original.
    b.patch_mask=2;frame(z);check(!difference(z,original,frame_bytes),"per-layer opt-out exactly legacy");
    b.patch_mask=1;b.patch_seed=21732;frame(z);check(difference(a,z,frame_bytes)>10000,"seed changes patch transforms");
    b.patch_seed=21731;
    // Pixel (32,32) maps to world (+.125,+.125) with unshifted projection.
    // Sample ±.00008m either side of the x=0 patch boundary; same camera,
    // underlying texels and gradients, only the neighboring cell ID changes.
    frame(a,.125f*.125f-.00001f);frame(z,.125f*.125f+.00001f);
    const auto seam_delta=difference(a+(32*width+32)*4,z+(32*width+32)*4,3);
    check(seam_delta<=3,"continuous overlapped edge even when selecting different cells");
    // Constant albedo and a strongly directional +U tangent normal. Known
    // seed quarters at cells (0,0) and (-1,0) are 0 and 2, respectively.
    // Inverse normal rotation must point one normal toward and one away from
    // the same world +X light; otherwise both cells shade alike.
    for(unsigned k=0;k<array_bytes;k+=4){
        albedo_pixels[k]=albedo_pixels[k+1]=albedo_pixels[k+2]=220;
        normal_pixels[k]=204;normal_pixels[k+1]=128;normal_pixels[k+2]=230;
    }
    g::texture_array_destroy(&albedo);g::texture_array_destroy(&normal);
    check(g::texture_array_create(&albedo,tex_size,tex_size,layers,g::TextureFormat::srgb8_alpha8,filter,
           albedo_pixels,sizeof(albedo_pixels),&error)&&
          g::texture_array_create(&normal,tex_size,tex_size,layers,g::TextureFormat::rgba8,filter,
           normal_pixels,sizeof(normal_pixels),&error),"directional material arrays");
    light.direction[0]=.8f;light.direction[1]=.6f;
    for(unsigned i=0;i<3;++i){light.color[i]=3;light.ambient[i]=.02f;}
    frame(a);const auto toward=a[(40*width+40)*4],away=a[(40*width+24)*4];
    check(int(toward)-int(away)>30,"quarter-turn rotates tangent normal into correct world direction");
    r::PbrMaterialAsset asset{};asset.layer_blend=b;
    asset.layer_albedo={1,0,1};asset.layer_orm={1,1,1};asset.layer_normal={1,2,1};
    const auto size=r::pbr_material_asset_size();auto *bytes=malloc(size);
    check(bytes&&r::pbr_material_asset_encode(bytes,size,asset),"patch descriptor encoding");
    asset.layer_blend.patch_mask=16;check(!r::pbr_material_asset_encode(bytes,size,asset),"invalid patch mask rejected");
    asset.layer_blend=b;asset.layer_blend.patch_overlap=2;
    check(!r::pbr_material_asset_encode(bytes,size,asset),"overlap cannot occupy entire patch");
    asset.layer_blend=b;asset.layer_blend.world_uv=false;
    check(!r::pbr_material_asset_encode(bytes,size,asset),"patch world projection required");
    free(bytes);
    printf("Terrain patch GPU: repeated diff %u -> %u, seam delta %u, rotated tangent brightness %u vs %u; deterministic and per-layer opt-out PASS\n",
           standard_repeat,randomized_repeat,seam_delta,toward,away);
    g::texture_array_destroy(&albedo);g::texture_array_destroy(&orm);g::texture_array_destroy(&normal);
    r::mesh_destroy(&mesh);r::lit_program_destroy(&shader);g::target_destroy(&target);p::window_close(&window);
}
