#include "../benchmark_util.hpp"
#include "veingine/animation/atlas_player.hpp"
#include "veingine/assets/binary.hpp"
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

namespace an=veingine::animation;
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
    uint32_t count=10000,frames=30,side=512,visible=0,texture_count=1,texture_slots=1;bool scrambled=false,mixed_pose=false,overlap=false,animated=false;const char *capture=nullptr;
    for(int i=1;i<argc;++i){
        if(!strcmp(argv[i],"--scrambled-order"))scrambled=true;
        else if(!strcmp(argv[i],"--mixed-pose"))mixed_pose=true;
        else if(!strcmp(argv[i],"--overlap"))overlap=true;
        else if(!strcmp(argv[i],"--animated"))animated=true;
        else if(!strcmp(argv[i],"--slots")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],r::max_sprite_texture_slots,&texture_slots)||!texture_slots)return 2;}
        else if(!strcmp(argv[i],"--textures")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],32,&texture_count)||!texture_count)return 2;}
        else if(!strcmp(argv[i],"--visible")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&visible)||!visible)return 2;}
        else if(!strcmp(argv[i],"--rgba")&&i+1<argc)capture=argv[++i];
        else if(!strcmp(argv[i],"--sprites")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&count))return 2;}
        else if(!strcmp(argv[i],"--frames")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&frames))return 2;}
        else if(!strcmp(argv[i],"--size")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],2048,&side))return 2;}
        else return 2;
    }
    if(!count||!frames||!side||visible>count||(animated&&texture_count!=1))return 2;
    if(!visible)visible=count;
    p::Window window{};p::WindowError we{};g::RenderError error{};
    if(!p::window_open(&window,{"ECS sprite submission benchmark",int(side),int(side),3,3,0,true,false},&we)){
        fprintf(stderr,"%s\n",we.message);return 1;
    }
    printf("GL: %s / %s\n",reinterpret_cast<const char *>(glGetString(GL_VENDOR)),
           reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
    auto *world=e::ecs_create({count+1,16,16});auto *hierarchy=s::hierarchy_create(count+1);
    auto *server=a::asset_server_create({nullptr,texture_count+3,2,2,1,128,4096,1<<20,4096});
    r::RenderScratch *scratch{};r::SpriteInstanceBatch batch{};g::RenderTarget target{};
    a::AssetTypeId texture_type{};a::AssetHandle animation{};r::AtlasBinding binding{};a::AssetHandle textures[32]{};g::TextureAssetSettings settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    auto *entities=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    auto *samples=static_cast<uint64_t *>(malloc(size_t(frames)*sizeof(uint64_t)));
    auto *animation_samples=static_cast<uint64_t *>(malloc(size_t(frames)*sizeof(uint64_t)));
    auto *complete=static_cast<uint64_t *>(malloc(size_t(frames)*sizeof(uint64_t)));
    auto *pixels=static_cast<uint8_t *>(malloc(size_t(side)*side*4));
    bool ok=false;const char *failure="allocate/register ECS and texture";
    do{
        s::SceneComponents scene{};r::RenderComponents ids{};
        if(!world||!hierarchy||!server||!entities||!samples||!complete||!animation_samples||!pixels||
           s::scene_register(world,&scene)!=e::ECS_OK||r::render_register(world,scene,&ids)!=e::ECS_OK||
           a::asset_register(server,g::texture_asset_loader(&settings),&texture_type)!=a::ASSET_OK)break;
        bool loaded=true;
        for(uint32_t t=0;t<texture_count;++t){
            // Distinct resident RGBA textures, explicit authored fixture.
            const uint8_t bytes[]{uint8_t(animated?4:1),0,0,0,1,0,0,0,
                uint8_t(texture_count==1?255:80+(t*47)%176),
                uint8_t(texture_count==1?255:80+(t*79)%176),
                uint8_t(texture_count==1?255:80+(t*107)%176),
                uint8_t(texture_count==1?255:128+(t*13)%128),
                255,80,40,255,40,255,80,255,80,40,255,255};
            char name[32]{};snprintf(name,sizeof(name),"bench/texture-%u",t);
            if(a::asset_request_memory(server,texture_type,name,0,bytes,animated?sizeof(bytes):12,&textures[t])!=a::ASSET_OK||
               !ready(server,textures[t])){loaded=false;break;}
        }
        if(!loaded)break;
        if(animated){
            uint8_t data[16+4*20]{};
            memcpy(data,"VATL",4);a::write_u32_le(data+4,1);a::write_u32_le(data+8,1);a::write_u32_le(data+12,4);
            const float durations[]{.125f,.25f,.0625f,.5625f};
            for(uint32_t f=0;f<4;++f){
                const float fields[]{durations[f],float(f)/4,0,float(f+1)/4,1};
                for(uint32_t j=0;j<5;++j)a::write_f32_le(data+16+20*f+4*j,fields[j]);
            }
            if(an::atlas_register(world,&binding.player)!=e::ECS_OK||
               a::asset_register(server,an::atlas_asset_loader(),&binding.type)!=a::ASSET_OK||
               a::asset_request_memory(server,binding.type,"bench/animation",0,data,sizeof(data),&animation)!=a::ASSET_OK||
               !ready(server,animation))break;
        }
        scratch=r::render_create(count,server,texture_type);
        if(!scratch||!r::sprite_instance_batch_create(&batch,&error,texture_slots)||
           !g::target_create(&target,int(side),int(side),true,false,g::TextureFilter::nearest,&error))break;
        e::EcsEntity camera{};
        const r::Camera2D camera_value{{0,0},1};
        if(e::ecs_spawn(world,{&ids.camera,1},&camera)!=e::ECS_OK||
            e::ecs_set(world,camera,ids.camera,&camera_value)!=e::ECS_OK)break;
        failure="bulk spawn and hierarchy";
        const uint32_t layers=overlap?4:1;
        const uint32_t width=uint32_t(ceil(sqrt(double((visible+layers-1)/layers))));const float spacing=float(side)/width;
        r::Sprite2D sprite{};sprite.size={spacing*.96f,spacing*.96f};sprite.tint[0]=.8f;sprite.tint[1]=.4f;sprite.tint[2]=.2f;
        sprite.texture=textures[0];
        if(mixed_pose){sprite.anchor={.5f,.5f};sprite.size={spacing*.7f,spacing*.7f};}
        an::AtlasPlayer player{};player.atlas=animation;
        const void *values[]{&sprite,&player};
        const e::EcsComponent components[]{ids.sprite,binding.player};
        if(e::ecs_spawn_many_values(world,{components,animated?2u:1u},values,count,entities)!=e::ECS_OK)break;
        bool positioned=true;
        for(uint32_t i=0;i<count;++i){
            const uint32_t cell=(i%visible)/layers;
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
            if(animated){
                auto *live=static_cast<an::AtlasPlayer *>(e::ecs_get(world,entities[i],binding.player));
                if(!live){positioned=false;break;}
                live->time=double(i%1024)/1024;live->rate=i%2?-1:1;
            }
            if(scrambled||texture_count>1||overlap){
                auto authored=sprite;
                authored.texture=textures[i%texture_count];
                if(overlap)authored.tint[3]=.6f;
                if(scrambled){
                // Deterministic varied painter keys and tints expose wrongly
                // permuted instance payloads in the real readback checksum.
                authored.order=int32_t((uint64_t(i)*2654435761u)%count);
                authored.tint[0]=.2f+.2f*float(i%4);
                authored.tint[1]=.15f+.15f*float((i/4)%4);
                }
                if(e::ecs_set(world,entities[i],ids.sprite,&authored)!=e::ECS_OK){positioned=false;break;}
            }
        }
        if(!positioned||s::hierarchy_update(hierarchy,world,scene)!=s::HIERARCHY_OK)break;
        failure="real ECS frame submission";
        const uint32_t expected_draws=texture_slots>=texture_count?1:(visible+texture_slots-1)/texture_slots;
        g::target_bind(&target);
        constexpr uint32_t warmup=10;
        uint32_t frame=0;
        for(;frame<frames+warmup;++frame){
            glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
            uint64_t start{},submit{},elapsed{},update_ns{};
            if(animated&&(!ex::monotonic_ns(&start)||!an::atlas_update(world,binding.player,server,binding.type,1.0/60)||
                          !ex::elapsed_ns(start,&update_ns)))break;
            if(!ex::monotonic_ns(&start)||!r::render_draw(scratch,world,ids,camera,&batch,int(side),int(side),
                {0,0,int(side),int(side)},&error,animated?&binding:nullptr)||!ex::elapsed_ns(start,&submit))break;
            g::render_finish();
            if(!ex::elapsed_ns(start,&elapsed))break;
            const auto stats=r::render_stats(scratch);
            if(stats.submitted!=visible||stats.culled!=count-visible||stats.unavailable||!stats.draw_calls||stats.atlas_lookups!=(animated?1u:0u)||
               (texture_count==1&&(stats.draw_calls!=1||stats.texture_lookups!=1))||
               (texture_slots>=texture_count&&stats.draw_calls!=1)||
               (texture_count>1&&!scrambled&&(stats.draw_calls!=expected_draws||stats.texture_lookups!=count)))break;
            if(frame>=warmup){samples[frame-warmup]=submit;complete[frame-warmup]=elapsed;animation_samples[frame-warmup]=update_ns;}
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
        qsort(animation_samples,frames,sizeof(uint64_t),ex::compare_samples<uint64_t>);
        const auto stats=r::render_stats(scratch);
        printf("ECS 2D: sprites=%u visible=%u frames=%u scrambled=%u mixed=%u textures=%u overlap=%u slots=%u draw_calls=%u texture_lookups=%u colored_pixels=%u checksum=%016llx scratch_bytes=%zu slot_gpu_capacity=%zu "
            "submit_p50_ms=%.3f p95_ms=%.3f complete_p50_ms=%.3f p95_ms=%.3f\n",
            count,visible,frames,unsigned(scrambled),unsigned(mixed_pose),texture_count,unsigned(overlap),texture_slots,stats.draw_calls,stats.texture_lookups,colored,(unsigned long long)checksum,stats.allocated_bytes,batch.slots.capacity,
            double(samples[ex::percentile_index(frames,50)])/1e6,double(samples[ex::percentile_index(frames,95)])/1e6,
            double(complete[ex::percentile_index(frames,50)])/1e6,double(complete[ex::percentile_index(frames,95)])/1e6);
        if(animated)printf("Atlas animation: update_p50_ms=%.3f p95_ms=%.3f ECS_bytes=%zu player_size=%zu payload=%zu atlas_lookups=%u\n",
            double(animation_samples[ex::percentile_index(frames,50)])/1e6,
            double(animation_samples[ex::percentile_index(frames,95)])/1e6,
            e::ecs_stats(world).allocated_bytes,sizeof(an::AtlasPlayer),a::asset_stats(server).payload_bytes,stats.atlas_lookups);
        ok=true;
    }while(false);
    if(!ok)fprintf(stderr,"ECS sprite benchmark: %s (%s)\n",failure,error.message);
    r::render_destroy(scratch);r::sprite_instance_batch_destroy(&batch);g::target_destroy(&target);
    for(auto t:textures)if(t.generation)a::asset_release(server,t);
    if(animation.generation)a::asset_release(server,animation);
    a::asset_server_destroy(server);s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);
    free(entities);free(samples);free(complete);free(animation_samples);free(pixels);p::window_close(&window);
    return ok?0:1;
}
