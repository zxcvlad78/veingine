#include "veingine/animation/atlas_player.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/renderer2d/system.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

namespace an=veingine::animation;
namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace r=veingine::renderer2d;
namespace g=veingine::graphics;
namespace s=veingine::scene;
namespace p=veingine::platform;
static g::RenderError error{};
#define CHECK(x) do{if(!(x)){fprintf(stderr,"%s:%d: %s (%s)\n",__FILE__,__LINE__,#x,error.message);return 1;}}while(0)
static bool wait(a::AssetServer *server){
    const auto start=SDL_GetTicks();
    do{a::asset_pump(server,4);if(!a::asset_stats(server).pending)return true;SDL_Delay(1);}
    while(SDL_GetTicks()-start<3000);return false;
}
int main(int argc,char **argv){
    constexpr int side=64;
    p::Window window{};p::WindowError we{};
    CHECK(p::window_open(&window,{"Atlas raster",side,side,3,3,0,true,false},&we));
    g::RenderTarget target{};r::SpriteInstanceBatch batch{};
    CHECK(g::target_create(&target,side,side,true,false,g::TextureFilter::nearest,&error)&&
          r::sprite_instance_batch_create(&batch,&error,4));
    auto *world=e::ecs_create({16,16,16});
    auto *hierarchy=s::hierarchy_create(16);
    auto *server=a::asset_server_create({nullptr,8,2,4,1,128,4096,1<<20,4096});
    s::SceneComponents scene{};r::RenderComponents ids{};r::AtlasBinding binding{};
    a::AssetTypeId textures{};
    g::TextureAssetSettings settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    CHECK(world&&hierarchy&&server&&s::scene_register(world,&scene)==e::ECS_OK&&
          r::render_register(world,scene,&ids)==e::ECS_OK&&
          an::atlas_register(world,&binding.player)==e::ECS_OK&&
          a::asset_register(server,g::texture_asset_loader(&settings),&textures)==a::ASSET_OK&&
          a::asset_register(server,an::atlas_asset_loader(),&binding.type)==a::ASSET_OK);
    // Four actual texels: red, green, blue, gold. UV intervals are authored,
    // intentionally nonuniform temporal order: blue, red, green.
    uint8_t rgba[]{4,0,0,0,1,0,0,0,255,0,0,255,0,255,0,255,0,0,255,255,255,180,0,255};
    uint8_t atlas[12+4+3*20]{};
    memcpy(atlas,"VATL",4);a::write_u32_le(atlas+4,1);a::write_u32_le(atlas+8,1);a::write_u32_le(atlas+12,3);
    const float frames[3][5]{{.125f,.5f,0,.75f,1},{.375f,0,0,.25f,1},{.5f,.25f,0,.5f,1}};
    for(uint32_t f=0;f<3;++f)for(uint32_t j=0;j<5;++j)a::write_f32_le(atlas+16+f*20+j*4,frames[f][j]);
    a::AssetHandle tex{},clip{};
    CHECK(a::asset_request_memory(server,textures,"atlas-image",0,rgba,sizeof(rgba),&tex)==a::ASSET_OK&&
          a::asset_request_memory(server,binding.type,"animation",0,atlas,sizeof(atlas),&clip)==a::ASSET_OK&&wait(server));
    auto *scratch=r::render_create(16,server,textures);CHECK(scratch);
    const r::Camera2D camera_value{{0,0},1};
    e::EcsEntity camera{},animated{},plain{};
    CHECK(e::ecs_spawn(world,{&ids.camera,1},&camera)==e::ECS_OK&&e::ecs_set(world,camera,ids.camera,&camera_value)==e::ECS_OK&&
          e::ecs_spawn(world,{&ids.sprite,1},&animated)==e::ECS_OK&&e::ecs_spawn(world,{&ids.sprite,1},&plain)==e::ECS_OK);
    // Both sprites authored gold. Animated UV overlay must not mutate
    // transform, tint, order, texture or original UV for either entity.
    r::Sprite2D sprite{};sprite.size={24,24};sprite.texture=tex;sprite.uv_min={.75f,0};sprite.uv_max={1,1};
    sprite.blend=r::BlendMode::opaque;
    s::Transform tr{};tr.translation={4,4,0};
    CHECK(e::ecs_set(world,animated,ids.sprite,&sprite)==e::ECS_OK&&e::ecs_set(world,animated,scene.local,&tr)==e::ECS_OK);
    tr.translation={36,4,0};
    CHECK(e::ecs_set(world,plain,ids.sprite,&sprite)==e::ECS_OK&&e::ecs_set(world,plain,scene.local,&tr)==e::ECS_OK);
    an::AtlasPlayer player{};player.atlas=clip;
    CHECK(e::ecs_add(world,animated,binding.player,&player)==e::ECS_OK&&s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK);
    const g::Viewport view{0,0,side,side};
    const uint8_t colors[][4]{{255,0,0,255},{0,255,0,255},{0,0,255,255},{255,180,0,255},{0,0,0,255}};
    auto draw=[&](uint32_t color,bool enabled,bool available,const char *label){
        g::target_bind(&target);glViewport(0,0,side,side);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
        if(!r::render_draw(scratch,world,ids,camera,&batch,side,side,view,&error,enabled?&binding:nullptr))return false;
        uint8_t pixels[side*side*4]{};
        if(!g::read_rgba(view,pixels,sizeof(pixels),&error))return false;
        // Exact entire framebuffer against independent expected rectangles;
        // GL readback bottom-up and scene 2D coordinates top-down.
        for(int y=0;y<side;++y)for(int x=0;x<side;++x){
            const int sy=side-1-y;
            uint32_t expected=4;
            if(sy>=4&&sy<28){if(x>=4&&x<28)expected=color;else if(x>=36&&x<60)expected=3;}
            if(memcmp(pixels+(y*side+x)*4,colors[expected],4)){
                fprintf(stderr,"%s pixel mismatch %d,%d expected %u\n",label,x,y,expected);return false;
            }
        }
        const auto stats=r::render_stats(scratch);
        const auto *sampled=static_cast<const an::AtlasPlayer *>(e::ecs_get_const(world,animated,binding.player));
        const uint32_t expected_lookups=enabled&&sampled&&sampled->revision?1u:0u;
        const auto *actual=static_cast<const r::Sprite2D *>(e::ecs_get_const(world,animated,ids.sprite));
        if(!actual||memcmp(actual,&sprite,sizeof(sprite))||stats.submitted!=(available?2u:1u)||
           stats.unavailable!=(available?0u:1u)||stats.draw_calls!=1||stats.atlas_lookups!=expected_lookups)return false;
        if(argc>1){
            char path[512]{};
            const int n=snprintf(path,sizeof(path),"%s/%s.rgba",argv[1],label);
            if(n<0||size_t(n)>=sizeof(path))return false;
            FILE *file=fopen(path,"wb");if(!file)return false;
            const size_t written=fwrite(pixels,1,sizeof(pixels),file);
            if(fclose(file)||written!=sizeof(pixels))return false;
        }
        return true;
    };
    r::AtlasBinding invalid_binding{binding.player,textures};
    CHECK(!r::render_draw(scratch,world,ids,camera,&batch,side,side,view,&error,&invalid_binding));
    CHECK(draw(3,false,true,"plain")&&draw(4,true,false,"not-ready"));
    CHECK(an::atlas_update(world,binding.player,server,binding.type,0)&&draw(2,true,true,"blue"));
    CHECK(an::atlas_update(world,binding.player,server,binding.type,.125)&&draw(0,true,true,"red"));
    CHECK(an::atlas_update(world,binding.player,server,binding.type,.375)&&draw(1,true,true,"green"));
    CHECK(an::atlas_update(world,binding.player,server,binding.type,.5)&&draw(2,true,true,"wrap"));
    auto *live=static_cast<an::AtlasPlayer *>(e::ecs_get(world,animated,binding.player));CHECK(live);
    live->rate=-1;
    CHECK(an::atlas_update(world,binding.player,server,binding.type,.25)&&draw(1,true,true,"reverse"));
    live->playing=false;
    CHECK(an::atlas_update(world,binding.player,server,binding.type,1)&&draw(1,true,true,"paused"));
    live->loop=false;live->time=99;
    CHECK(an::atlas_update(world,binding.player,server,binding.type,0)&&draw(1,true,true,"nonloop-end"));
    CHECK(a::asset_reload_memory(server,clip,atlas,3)==a::ASSET_OK&&wait(server)&&draw(1,true,true,"failed-reload"));
    a::write_f32_le(atlas+16+2*20+4,.75f);a::write_f32_le(atlas+16+2*20+12,1);
    CHECK(a::asset_reload_memory(server,clip,atlas,sizeof(atlas))==a::ASSET_OK&&wait(server)&&draw(4,true,false,"published-stale"));
    CHECK(an::atlas_update(world,binding.player,server,binding.type,0)&&draw(3,true,true,"new-revision"));
    CHECK(a::asset_release(server,clip)==a::ASSET_OK&&draw(4,true,false,"released"));
    CHECK(e::ecs_remove(world,animated,binding.player)==e::ECS_OK&&draw(3,true,true,"removed"));
    CHECK(a::asset_release(server,tex)==a::ASSET_OK);
    r::render_destroy(scratch);a::asset_server_destroy(server);s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);
    r::sprite_instance_batch_destroy(&batch);g::target_destroy(&target);p::window_close(&window);
    puts("Actual OpenGL atlas animation: 14 independent full color framebuffer comparisons PASS");
}
