#include "../benchmark_util.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/asset.hpp"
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
namespace r=veingine::renderer3d;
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
bool spawn(e::EcsWorld *w,const s::SceneComponents &scene,e::EcsComponent component,const void *value,
           s::Vec3 at,e::EcsEntity *out){
    if(e::ecs_spawn(w,{&component,1},out)!=e::ECS_OK||e::ecs_set(w,*out,component,value)!=e::ECS_OK)return false;
    s::Transform transform{};transform.translation=at;
    return e::ecs_set(w,*out,scene.local,&transform)==e::ECS_OK;
}
}
int main(int argc,char **argv){
    uint32_t count=4096,frames=30,side=512;const char *capture=nullptr;bool uniform=false;
    for(int i=1;i<argc;++i){
        if(!strcmp(argv[i],"--uniform"))uniform=true;
        else if(!strcmp(argv[i],"--rgba")&&i+1<argc)capture=argv[++i];
        else if(!strcmp(argv[i],"--instances")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&count))return 2;}
        else if(!strcmp(argv[i],"--frames")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&frames))return 2;}
        else if(!strcmp(argv[i],"--size")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],2048,&side))return 2;}
        else return 2;
    }
    if(!count||!frames||!side)return 2;
    p::Window window{};p::WindowError we{};g::RenderError error{};
    if(!p::window_open(&window,{"ECS 3D appearance benchmark",int(side),int(side),3,3,0,true,false},&we)){
        fprintf(stderr,"%s\n",we.message);return 1;
    }
    auto *world=e::ecs_create({count+2,16,16});auto *hierarchy=s::hierarchy_create(count+2);
    auto *server=a::asset_server_create({nullptr,4,2,2,1,128,4096,1<<20,4096});
    r::RenderScratch *scratch{};r::LitProgram program{};g::RenderTarget target{};
    a::AssetTypeId mesh_type{},texture_type{};a::AssetHandle mesh{};
    g::TextureAssetSettings texture_settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    r::MeshAssetSettings mesh_settings{g::BufferUsage::immutable};
    auto *entities=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    auto *samples=static_cast<uint64_t *>(malloc(size_t(frames)*sizeof(uint64_t)));
    auto *complete=static_cast<uint64_t *>(malloc(size_t(frames)*sizeof(uint64_t)));
    auto *pixels=static_cast<uint8_t *>(malloc(size_t(side)*side*4));
    bool ok=false;const char *failure="allocate/register ECS and mesh";
    do{
        s::SceneComponents scene{};r::RenderComponents ids{};
        if(!world||!hierarchy||!server||!entities||!samples||!complete||!pixels||
           s::scene_register(world,&scene)!=e::ECS_OK||r::render_register(world,scene,&ids)!=e::ECS_OK||
           a::asset_register(server,r::mesh_asset_loader(&mesh_settings),&mesh_type)!=a::ASSET_OK||
           a::asset_register(server,g::texture_asset_loader(&texture_settings),&texture_type)!=a::ASSET_OK)break;
        const r::Vertex3D verts[]{{{-.5f,-.5f,0},{1,1,1},{0,0,1}},{{.5f,-.5f,0},{1,1,1},{0,0,1}},{{0,.5f,0},{1,1,1},{0,0,1}}};
        uint8_t wire[16+sizeof(verts)]{};
        if(!a::mesh_asset_encode(wire,sizeof(wire),verts,3,1,nullptr,0,false)||
           a::asset_request_memory(server,mesh_type,"bench/triangle",0,wire,sizeof(wire),&mesh)!=a::ASSET_OK||!ready(server,mesh))break;
        scratch=r::render_create(count,server,mesh_type,texture_type);
        if(!scratch||!r::lit_program_create(&program,&error)||
           !g::target_create(&target,int(side),int(side),true,true,g::TextureFilter::nearest,&error))break;
        e::EcsEntity camera{},sun{};
        const r::Camera3D camera_value{1,1,.1f,20};
        const r::DirectionalLight light{{0,0,0},{1,1,1}};
        if(!spawn(world,scene,ids.camera,&camera_value,{0,0,3},&camera)||
           !spawn(world,scene,ids.light,&light,{0,0,0},&sun))break;
        failure="bulk spawn and hierarchy";
        const uint32_t width=uint32_t(ceil(sqrt(double(count))));const float spacing=2.8f/width;
        r::MeshRenderer appearance{};appearance.mesh=mesh;
        const void *values[]{&appearance};
        if(e::ecs_spawn_many_values(world,{&ids.mesh,1},values,count,entities)!=e::ECS_OK)break;
        bool positioned=true;
        for(uint32_t i=0;i<count;++i){
            s::Transform transform{};transform.translation={(float(i%width)+.5f)*spacing-1.4f,(float(i/width)+.5f)*spacing-1.4f,0};
            transform.scale={spacing*.9f,spacing*.9f,1};
            auto authored=appearance;
            // Unique normalized RGB factors; avoid all-black to verify coverage.
            if(!uniform){
                authored.tint[0]=.2f+.8f*float(i&255u)/255.f;
                authored.tint[1]=.2f+.8f*float((i>>8)&255u)/255.f;
                authored.tint[2]=.2f+.8f*float((i>>16)&255u)/255.f;
            }
            if(e::ecs_set(world,entities[i],scene.local,&transform)!=e::ECS_OK||
               e::ecs_set(world,entities[i],ids.mesh,&authored)!=e::ECS_OK){positioned=false;break;}
        }
        if(!positioned||s::hierarchy_update(hierarchy,world,scene)!=s::HIERARCHY_OK)break;
        failure="real ECS frame submission";
        g::target_bind(&target);glViewport(0,0,int(side),int(side));glEnable(GL_DEPTH_TEST);
        constexpr uint32_t warmup=5;
        uint32_t frame=0;
        for(;frame<frames+warmup;++frame){
            glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
            uint64_t start{},submit{},elapsed{};
            if(!ex::monotonic_ns(&start)||!r::render_draw(scratch,world,ids,camera,sun,program,nullptr,&error)||
               !ex::elapsed_ns(start,&submit))break;
            g::render_finish();
            if(!ex::elapsed_ns(start,&elapsed))break;
            const auto stats=r::render_stats(scratch);
            if(stats.submitted!=count||stats.culled||stats.unavailable||stats.triangles!=count||stats.draw_calls!=1||
               stats.appearance_instances!=(uniform||count==1?0u:count))break;
            if(frame>=warmup){samples[frame-warmup]=submit;complete[frame-warmup]=elapsed;}
        }
        if(frame!=frames+warmup)break;
        failure="actual readback";
        if(!g::read_rgba({0,0,int(side),int(side)},pixels,size_t(side)*side*4,&error))break;
        uint32_t colored=0;
        for(size_t i=0;i<size_t(side)*side*4;i+=4)if(pixels[i]||pixels[i+1]||pixels[i+2])++colored;
        if(!colored)break;
        if(capture){
            FILE *file=fopen(capture,"wb");if(!file)break;
            const size_t size=size_t(side)*side*4;const size_t written=fwrite(pixels,1,size,file);
            if(fclose(file)||written!=size)break;
        }
        qsort(samples,frames,sizeof(uint64_t),ex::compare_samples<uint64_t>);
        qsort(complete,frames,sizeof(uint64_t),ex::compare_samples<uint64_t>);
        const auto stats=r::render_stats(scratch);
        printf("ECS 3D: instances=%u frames=%u uniform=%u draws=%u appearance_instances=%u appearance_bytes=%llu colored_pixels=%u scratch_bytes=%zu "
            "submit_p50_ms=%.3f p95_ms=%.3f complete_p50_ms=%.3f p95_ms=%.3f\n",
            count,frames,unsigned(uniform),stats.draw_calls,stats.appearance_instances,(unsigned long long)stats.appearance_bytes,colored,stats.allocated_bytes,
            double(samples[ex::percentile_index(frames,50)])/1e6,double(samples[ex::percentile_index(frames,95)])/1e6,
            double(complete[ex::percentile_index(frames,50)])/1e6,double(complete[ex::percentile_index(frames,95)])/1e6);
        ok=true;
    }while(false);
    if(!ok)fprintf(stderr,"ECS 3D benchmark: %s (%s)\n",failure,error.message);
    r::render_destroy(scratch);r::lit_program_destroy(&program);g::target_destroy(&target);
    if(mesh.generation)a::asset_release(server,mesh);
    a::asset_server_destroy(server);s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);
    free(entities);free(samples);free(complete);free(pixels);p::window_close(&window);
    return ok?0:1;
}
