#include "veingine/renderer3d/particle.hpp"
#include "veingine/particles/system.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace r=veingine::renderer3d;
namespace g=veingine::graphics;
namespace platform=veingine::platform;
namespace p=veingine::particles;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static g::RenderError error{};
#define CHECK(x) do{if(!(x)){fprintf(stderr,"ECS particles GL:%d %s (%s)\n",__LINE__,#x,error.message);exit(1);}}while(0)
int main(){
    platform::Window window{};platform::WindowError we{};
    CHECK(platform::window_open(&window,{"ECS particle regression",64,64,3,3,0,true,false},&we));
    g::RenderTarget target{};g::Texture atlas{};uint8_t pixel[8*8*4]{};
    // Authored test atlas with a smooth alpha falloff; not a game asset.
    for(int y=0;y<8;++y)for(int x=0;x<8;++x){
        const int dx=2*x-7,dy=2*y-7,d=dx*dx+dy*dy;
        auto *q=pixel+4*(y*8+x);q[0]=q[1]=q[2]=255;q[3]=d>=50?0:uint8_t((50-d)*255/50);
    }
    CHECK(g::target_create(&target,64,64,true,true,g::TextureFilter::nearest,&error)&&
          g::texture_create(&atlas,8,8,g::TextureFormat::rgba8,g::TextureFilter::nearest,pixel,&error));
    auto *pass=r::particle_pass_create(8,&error);CHECK(pass);
    auto *world=e::ecs_create({16,s::scene_component_count+p::component_count,8});
    s::SceneComponents scene{};p::Components ids{};CHECK(world&&s::scene_register(world,&scene)==e::ECS_OK&&p::register_components(world,scene,&ids)==e::ECS_OK);
    auto *hierarchy=s::hierarchy_create(4);auto *system=p::create(world,scene,ids,{2,8,100000000});CHECK(hierarchy&&system);
    p::Emitter authored[]{
        {100000000,400000000,1,{.5f,0,0},{.5f,0,0},{0,0,0},{.4f,.4f,0,.2f,.1f,{0,0,1,1},{1,.35f,.04f,1},.5f,.5f},true},
        {100000000,400000000,2,{-.5f,0,0},{-.5f,0,0},{0,0,0},{.4f,.4f,0,-.2f,.1f,{0,0,1,1},{.2f,.45f,.8f,1},.5f,.5f},true}
    };
    e::EcsEntity emitters[2]{};
    for(uint32_t i=0;i<2;++i){
        s::Transform transform{};transform.translation={i?.25f:-.25f,0,0};
        const e::EcsComponent types[]{scene.local,ids.emitter};const void *values[]{&transform,&authored[i]};
        CHECK(e::ecs_spawn_many_values(world,{types,2},values,1,emitters+i)==e::ECS_OK);
    }
    CHECK(s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK&&p::tick(system)==e::ECS_OK&&p::stats(system).spawned==2);
    for(uint32_t i=0;i<2;++i){authored[i].enabled=false;CHECK(e::ecs_set(world,emitters[i],ids.emitter,authored+i)==e::ECS_OK);}
    CHECK(p::tick(system)==e::ECS_OK&&p::stats(system).live==2);
    r::ParticleSprite sprites[8]{};uint32_t count=0;
    CHECK(!r::particle_extract_sprites(world,ids,sprites,1,&count)&&!count);
    CHECK(r::particle_extract_sprites(world,ids,sprites,8,&count)&&count==2);
    const float size=float(double(.4f)+double(.1f)*.1);
    const float spin=float(double(.2f)*.1);
    r::ParticleSprite expected[]{
        {{-.2f,0,0},size,size,spin,{0,0,1,1},{1,.35f,.04f,.5f}},
        {{ .2f,0,0},size,size,-spin,{0,0,1,1},{.2f,.45f,.8f,.5f}}
    };
    CHECK(!memcmp(sprites,expected,sizeof(expected)));
    g::target_bind(&target);glViewport(0,0,64,64);glDisable(GL_FRAMEBUFFER_SRGB);
    const r::View3D view{{0,0,3},{0,0,0},{0,1,0},.8f,1,.1f,10};
    const r::Matrix4 vp{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    uint8_t expected_pixels[64*64*4]{},actual[64*64*4]{};
    glClearColor(0,0,0,1);glClearDepth(1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    CHECK(r::particle_pass_draw(pass,atlas,view,vp,expected,2,&error)&&g::read_rgba({0,0,64,64},expected_pixels,sizeof(expected_pixels),&error));
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    CHECK(r::particle_pass_draw_visible(pass,atlas,view,vp,sprites,count,&error)&&r::particle_pass_submitted(pass)==2&&
          g::read_rgba({0,0,64,64},actual,sizeof(actual),&error)&&!memcmp(expected_pixels,actual,sizeof(actual)));
    uint32_t changed=0;for(size_t i=0;i<sizeof(actual);i+=4)changed+=actual[i]||actual[i+1]||actual[i+2];CHECK(changed>0);
    if(const char *capture=getenv("VEINGINE_ECS_PARTICLE_CAPTURE")){
        auto *file=fopen(capture,"wb");CHECK(file&&fwrite(actual,1,sizeof(actual),file)==sizeof(actual)&&fclose(file)==0);
    }
    for(uint32_t i=0;i<3;++i)CHECK(p::tick(system)==e::ECS_OK);
    CHECK(!p::stats(system).live&&r::particle_extract_sprites(world,ids,nullptr,0,&count)&&!count);
    CHECK(r::particle_pass_draw_visible(pass,atlas,view,vp,nullptr,0,&error)&&!r::particle_pass_submitted(pass));
    printf("Actual ECS particle smoke/spark fixture: 2 sprites, %u changed pixels, exact RGBA independent reference, empty lifetime PASS\n",changed);
    p::destroy(system);s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);
    r::particle_pass_destroy(pass);g::texture_destroy(&atlas);g::target_destroy(&target);platform::window_close(&window);
}
