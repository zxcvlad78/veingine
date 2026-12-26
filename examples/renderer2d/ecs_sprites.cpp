#include "../benchmark_util.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/renderer2d/system.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include <SDL3/SDL.h>
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace ex=veingine::examples;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
namespace r=veingine::renderer2d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
namespace {
bool ready(a::AssetServer *server,a::AssetHandle h){
    const auto deadline=SDL_GetTicks()+2000;
    while(SDL_GetTicks()<deadline){
        a::asset_pump(server,4);a::AssetInfo info{};
        if(a::asset_info(server,h,&info)!=a::ASSET_OK)return false;
        if(!info.pending)return info.state==a::ASSET_READY;
        SDL_Delay(1);
    }
    return false;
}
}
int main(int argc,char **argv){
    uint32_t count=10000,frames=30,side=512,visible=0;bool scrambled=false,mixed_pose=false;const char *capture=nullptr;
    for(int i=1;i<argc;++i){
        if(!strcmp(argv[i],"--scrambled-order"))scrambled=true;
        else if(!strcmp(argv[i],"--mixed-pose"))mixed_pose=true;
        else if(!strcmp(argv[i],"--visible")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&visible)||!visible)return 2;}
        else if(!strcmp(argv[i],"--rgba")&&i+1<argc)capture=argv[++i];
        else if(!strcmp(argv[i],"--sprites")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&count))return 2;}
        else if(!strcmp(argv[i],"--frames")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&frames))return 2;}
        else if(!strcmp(argv[i],"--size")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],2048,&side))return 2;}
        else return 2;
    }
    if(!count||!frames||!side||visible>count)return 2;
    if(!visible)visible=count;
    p::Window window{};p::WindowError we{};g::RenderError error{};
    if(!p::window_open(&window,{"ECS sprite submission benchmark",int(side),int(side),3,3,0,true,false},&we)){
        fprintf(stderr,"%s\n",we.message);return 1;
    }
    auto *world=e::ecs_create({count+1,16,16});auto *hierarchy=s::hierarchy_create(count+1);
    auto *server=a::asset_server_create({nullptr,4,2,2,1,128,4096,1<<20,4096});
    r::RenderScratch *scratch{};r::SpriteInstanceBatch batch{};g::RenderTarget target{};
    a::AssetTypeId texture_type{};a::AssetHandle texture{};g::TextureAssetSettings settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    auto *entities=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    auto *samples=static_cast<uint64_t *>(malloc(size_t(frames)*sizeof(uint64_t)));
    auto *complete=static_cast<uint64_t *>(malloc(size_t(frames)*sizeof(uint64_t)));
    auto *pixels=static_cast<uint8_t *>(malloc(size_t(side)*side*4));
    bool ok=false;const char *failure="allocate/register ECS and texture";
    do{
        s::SceneComponents scene{};r::RenderComponents ids{};
        if(!world||!hierarchy||!server||!entities||!samples||!complete||!pixels||
           s::scene_register(world,&scene)!=e::ECS_OK||r::render_register(world,scene,&ids)!=e::ECS_OK||
           a::asset_register(server,g::texture_asset_loader(&settings),&texture_type)!=a::ASSET_OK)break;
        const uint8_t white[]{1,0,0,0,1,0,0,0,255,255,255,255};
        if(a::asset_request_memory(server,texture_type,"bench/white",0,white,sizeof(white),&texture)!=a::ASSET_OK||!ready(server,texture))break;
        scratch=r::render_create(count,server,texture_type);
        if(!scratch||!r::sprite_instance_batch_create(&batch,&error)||
           !g::target_create(&target,int(side),int(side),true,false,g::TextureFilter::nearest,&error))break;
        e::EcsEntity camera{};
        const r::Camera2D camera_value{{0,0},1};
        if(e::ecs_spawn(world,{&ids.camera,1},&camera)!=e::ECS_OK||
            e::ecs_set(world,camera,ids.camera,&camera_value)!=e::ECS_OK)break;
        failure="bulk spawn and hierarchy";
        const uint32_t width=uint32_t(ceil(sqrt(double(visible))));const float spacing=float(side)/width;
        r::Sprite2D sprite{};sprite.size={spacing*.96f,spacing*.96f};sprite.tint[0]=.8f;sprite.tint[1]=.4f;sprite.tint[2]=.2f;
        sprite.texture=texture;
        if(mixed_pose){sprite.anchor={.5f,.5f};sprite.size={spacing*.7f,spacing*.7f};}
        const void *values[]{&sprite};
        if(e::ecs_spawn_many_values(world,{&ids.sprite,1},values,count,entities)!=e::ECS_OK)break;
        bool positioned=true;
        for(uint32_t i=0;i<count;++i){
            const uint32_t cell=i%visible;
            s::Transform transform{};
            transform.translation={float(cell%width)*spacing,float(cell/width)*spacing,0};
            if(i>=visible)transform.translation.x+=float(side)*2;
            if(mixed_pose){
                // Centered, reflected, nonuniformly scaled and rotated
                // finite sprites fit their assigned visible/offscreen cells.
                transform.translation.x+=spacing*.5f;transform.translation.y+=spacing*.5f;
                const float angle=float(i%17)*.13f;
                transform.rotation={0,0,sinf(angle*.5f),cosf(angle*.5f)};
                transform.scale={i%2?-.7f:.8f,i%3?.8f:-.6f,1};
            }
            if(e::ecs_set(world,entities[i],scene.local,&transform)!=e::ECS_OK){positioned=false;break;}
            if(scrambled){
                auto authored=sprite;
                // Deterministic varied painter keys and tints expose wrongly
                // permuted instance payloads in the real readback checksum.
                authored.order=int32_t((uint64_t(i)*2654435761u)%count);
                authored.tint[0]=.2f+.2f*float(i%4);
                authored.tint[1]=.15f+.15f*float((i/4)%4);
                if(e::ecs_set(world,entities[i],ids.sprite,&authored)!=e::ECS_OK){positioned=false;break;}
            }
        }
        if(!positioned||s::hierarchy_update(hierarchy,world,scene)!=s::HIERARCHY_OK)break;
        failure="real ECS frame submission";
        g::target_bind(&target);
        constexpr uint32_t warmup=10;
        uint32_t frame=0;
        for(;frame<frames+warmup;++frame){
            glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
            uint64_t start{},submit{},elapsed{};
            if(!ex::monotonic_ns(&start)||!r::render_draw(scratch,world,ids,camera,&batch,int(side),int(side),
                {0,0,int(side),int(side)},&error)||!ex::elapsed_ns(start,&submit))break;
            g::render_finish();
            if(!ex::elapsed_ns(start,&elapsed))break;
            const auto stats=r::render_stats(scratch);
            if(stats.submitted!=visible||stats.culled!=count-visible||stats.unavailable||stats.draw_calls!=1||stats.texture_lookups!=1)break;
            if(frame>=warmup){samples[frame-warmup]=submit;complete[frame-warmup]=elapsed;}
        }
        if(frame!=frames+warmup)break;
        failure="actual readback";
        if(!g::read_rgba({0,0,int(side),int(side)},pixels,size_t(side)*side*4,&error))break;
        uint64_t checksum=14695981039346656037ull;uint32_t colored=0;
        for(size_t i=0;i<size_t(side)*side*4;i+=4){
            if(pixels[i]||pixels[i+1]||pixels[i+2])++colored;
            for(unsigned channel=0;channel<4;++channel){checksum^=pixels[i+channel];checksum*=1099511628211ull;}
        }
        if(!colored)break;
        if(capture){
            failure="save RGBA readback";
            FILE *file=fopen(capture,"wb");if(!file)break;
            const size_t expected=size_t(side)*side*4;
            const size_t written=fwrite(pixels,1,expected,file);
            const int closed=fclose(file);
            if(written!=expected||closed)break;
        }
        qsort(samples,frames,sizeof(uint64_t),ex::compare_samples<uint64_t>);
        qsort(complete,frames,sizeof(uint64_t),ex::compare_samples<uint64_t>);
        const auto stats=r::render_stats(scratch);
        printf("ECS 2D: sprites=%u visible=%u frames=%u scrambled=%u mixed=%u draw_calls=%u texture_lookups=%u colored_pixels=%u checksum=%016llx scratch_bytes=%zu "
            "submit_p50_ms=%.3f p95_ms=%.3f complete_p50_ms=%.3f p95_ms=%.3f\n",
            count,visible,frames,unsigned(scrambled),unsigned(mixed_pose),stats.draw_calls,stats.texture_lookups,colored,(unsigned long long)checksum,stats.allocated_bytes,
            double(samples[ex::percentile_index(frames,50)])/1e6,double(samples[ex::percentile_index(frames,95)])/1e6,
            double(complete[ex::percentile_index(frames,50)])/1e6,double(complete[ex::percentile_index(frames,95)])/1e6);
        ok=true;
    }while(false);
    if(!ok)fprintf(stderr,"ECS sprite benchmark: %s (%s)\n",failure,error.message);
    r::render_destroy(scratch);r::sprite_instance_batch_destroy(&batch);g::target_destroy(&target);
    if(texture.generation)a::asset_release(server,texture);
    a::asset_server_destroy(server);s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);
    free(entities);free(samples);free(complete);free(pixels);p::window_close(&window);
    return ok?0:1;
}
