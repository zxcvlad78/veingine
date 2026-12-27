#include "../benchmark_util.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/shadow.hpp"
#include "visibility_probe.hpp"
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
    uint32_t count=4096,frames=30,side=512,material_count=0,cache_entries=0,variant_count=1,visible_count=0,cascade_count=1;
    uint32_t material_run=1,depth_layers=1,depth_overlap=1;bool run_explicit=false,depth_explicit=false,overlap_explicit=false;
    const char *capture=nullptr;bool uniform=false,legacy_texture=false,cache_explicit=false,shadow_mode=false,depth_capture=false,visible_explicit=false,mixed_pose=false,profile_culling=false,alpha_blend=false;
    for(int i=1;i<argc;++i){
        if(!strcmp(argv[i],"--uniform"))uniform=true;
        else if(!strcmp(argv[i],"--alpha-blend"))alpha_blend=true;
        else if(!strcmp(argv[i],"--legacy-texture"))legacy_texture=true;
        else if(!strcmp(argv[i],"--shadow"))shadow_mode=true;
        else if(!strcmp(argv[i],"--cascades")&&i+1<argc&&cascade_count==1){
            if(!ex::bounded_decimal(argv[++i],r::max_shadow_cascades,&cascade_count)||cascade_count<2)return 2;
        }
        else if(!strcmp(argv[i],"--mixed-pose"))mixed_pose=true;
        else if(!strcmp(argv[i],"--profile-culling"))profile_culling=true;
        else if(!strcmp(argv[i],"--visible")&&i+1<argc&&!visible_explicit){
            if(!ex::bounded_decimal(argv[++i],100000,&visible_count))return 2;
            visible_explicit=true;
        }
        else if(!strcmp(argv[i],"--variants")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&variant_count))return 2;}
        else if(!strcmp(argv[i],"--depth-overlap")&&i+1<argc&&!overlap_explicit){if(!ex::bounded_decimal(argv[++i],100000,&depth_overlap)||depth_overlap<2)return 2;overlap_explicit=true;}
        else if(!strcmp(argv[i],"--depth-layers")&&i+1<argc&&!depth_explicit){if(!ex::bounded_decimal(argv[++i],100000,&depth_layers)||depth_layers<2)return 2;depth_explicit=true;}
        else if(!strcmp(argv[i],"--material-run")&&i+1<argc&&!run_explicit){if(!ex::bounded_decimal(argv[++i],100000,&material_run)||!material_run)return 2;run_explicit=true;}
        else if(!strcmp(argv[i],"--materials")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&material_count))return 2;}
        else if(!strcmp(argv[i],"--cache-entries")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&cache_entries))return 2;cache_explicit=true;}
        else if((!strcmp(argv[i],"--rgba")||!strcmp(argv[i],"--depth"))&&i+1<argc&&!capture){depth_capture=!strcmp(argv[i],"--depth");capture=argv[++i];}
        else if(!strcmp(argv[i],"--instances")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],100000,&count))return 2;}
        else if(!strcmp(argv[i],"--frames")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],1000,&frames))return 2;}
        else if(!strcmp(argv[i],"--size")&&i+1<argc){if(!ex::bounded_decimal(argv[++i],2048,&side))return 2;}
        else return 2;
    }
    if(!visible_explicit)visible_count=count;
    if(!visible_count||visible_count>count||variant_count>visible_count||material_count>visible_count)return 2;
    if((capture&&depth_capture!=shadow_mode)||!count||!frames||!side||!variant_count||variant_count>count||
       (variant_count>1&&material_count)||material_count>count||(material_count&&(legacy_texture||shadow_mode))||
       (cache_explicit&&!material_count)||(profile_culling&&material_count)||(alpha_blend&&!material_count)||(depth_explicit&&(!alpha_blend||mixed_pose||depth_layers>visible_count||material_count!=1))||(overlap_explicit&&(!depth_explicit||depth_overlap>visible_count))||(run_explicit&&(!alpha_blend||mixed_pose||uint64_t(material_run)*material_count>visible_count))||
       (cascade_count>1&&(!shadow_mode||profile_culling||visible_count<cascade_count)))return 2;
    if(!cache_explicit)cache_entries=material_count;
    p::Window window{};p::WindowError we{};g::RenderError error{};
    if(!p::window_open(&window,{"ECS 3D appearance benchmark",int(side),int(side),3,3,0,true,false},&we)){
        fprintf(stderr,"%s\n",we.message);return 1;
    }
    auto *world=e::ecs_create({count+2,16,16});auto *hierarchy=s::hierarchy_create(count+2);
    auto *server=a::asset_server_create({nullptr,material_count+2*variant_count+8,4,2,1,128,4096,1<<20,4096});
    r::RenderScratch *scratch{};r::ShadowPass *shadow{};r::LitProgram program{};g::RenderTarget target{};
    a::AssetTypeId mesh_type{},texture_type{},srgb_type{},material_type{};a::AssetHandle maps[3]{};
    auto *meshes=static_cast<a::AssetHandle *>(calloc(variant_count,sizeof(a::AssetHandle)));
    auto *textures=legacy_texture?static_cast<a::AssetHandle *>(calloc(variant_count,sizeof(a::AssetHandle))):nullptr;
    auto *materials=material_count?static_cast<a::AssetHandle *>(calloc(material_count,sizeof(a::AssetHandle))):nullptr;
    g::TextureAssetSettings texture_settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    g::TextureAssetSettings srgb_settings{g::TextureFormat::srgb8_alpha8,g::TextureFilter::nearest};
    r::MeshAssetSettings mesh_settings{g::BufferUsage::immutable};
    auto *entities=static_cast<e::EcsEntity *>(malloc(size_t(count)*sizeof(e::EcsEntity)));
    auto *samples=static_cast<uint64_t *>(malloc(size_t(frames)*sizeof(uint64_t)));
    auto *complete=static_cast<uint64_t *>(malloc(size_t(frames)*sizeof(uint64_t)));
    const size_t image_bytes=size_t(side)*side*4*cascade_count;
    auto *pixels=static_cast<uint8_t *>(malloc(image_bytes));
    bool ok=false;const char *failure="allocate/register ECS and mesh";
    do{
        s::SceneComponents scene{};r::RenderComponents ids{};
        if(!world||!hierarchy||!server||!meshes||(legacy_texture&&!textures)||!entities||!samples||!complete||!pixels||(material_count&&!materials)||
           s::scene_register(world,&scene)!=e::ECS_OK||r::render_register(world,scene,&ids)!=e::ECS_OK||
           a::asset_register(server,r::mesh_asset_loader(&mesh_settings),&mesh_type)!=a::ASSET_OK||
           a::asset_register(server,g::texture_asset_loader(&texture_settings),&texture_type)!=a::ASSET_OK)break;
        r::TexturedVertex3D verts[]{{{{-.5f,-.5f,0},{1,1,1},{0,0,1}},{0,0}},
            {{{.5f,-.5f,0},{1,1,1},{0,0,1}},{1,0}},{{{0,.5f,0},{1,1,1},{0,0,1}},{.5f,1}}};
        uint8_t wire[16+sizeof(verts)]{};
        uint32_t loaded=0;
        for(;loaded<variant_count;++loaded){
            verts[2].vertex.position[0]=.15f*float(loaded)/variant_count;
            if(!a::mesh_asset_encode(wire,sizeof(wire),verts,3,1,nullptr,0,true)||
               a::asset_request_memory(server,mesh_type,"bench/triangle",loaded,wire,sizeof(wire),&meshes[loaded])!=a::ASSET_OK||!ready(server,meshes[loaded]))break;
            if(legacy_texture){
                const uint8_t rgba[]{1,0,0,0,1,0,0,0,uint8_t(100+loaded%155),170,130,255};
                if(a::asset_request_memory(server,texture_type,"bench/legacy",loaded,rgba,sizeof(rgba),&textures[loaded])!=a::ASSET_OK||!ready(server,textures[loaded]))break;
            }
        }
        if(loaded!=variant_count)break;
        failure="real shared material dependencies";
        if(material_count){
            if(a::asset_register(server,g::texture_asset_loader(&srgb_settings),&srgb_type)!=a::ASSET_OK||
               a::asset_register(server,r::pbr_material_asset_loader(),&material_type)!=a::ASSET_OK)break;
            const uint8_t albedo[]{1,0,0,0,1,0,0,0,210,170,130,uint8_t(alpha_blend?128:255)};
            if(a::asset_request_memory(server,srgb_type,"bench/albedo",0,albedo,sizeof(albedo),&maps[0])!=a::ASSET_OK||!ready(server,maps[0]))break;
            const uint8_t orm[]{1,0,0,0,1,0,0,0,255,140,30,255};
            const uint8_t normal[]{1,0,0,0,1,0,0,0,128,128,255,255};
            if(a::asset_request_memory(server,texture_type,"bench/orm",0,orm,sizeof(orm),&maps[1])!=a::ASSET_OK||!ready(server,maps[1])||
               a::asset_request_memory(server,texture_type,"bench/normal",0,normal,sizeof(normal),&maps[2])!=a::ASSET_OK||!ready(server,maps[2]))break;
            const auto bytes=r::pbr_material_asset_size();auto *material_wire=malloc(bytes);
            if(!material_wire)break;
            uint32_t i=0;
            for(;i<material_count;++i){
                r::PbrMaterialAsset descriptor{};descriptor.albedo=maps[0];descriptor.orm=maps[1];descriptor.normal=maps[2];
                descriptor.alpha_blend=alpha_blend;
                descriptor.roughness=.25f+.5f*float(i)/float(material_count);descriptor.metallic=float(i)/float(material_count);
                char key[64];const int n=snprintf(key,sizeof(key),"bench/material/%u",i);
                if(n<0||size_t(n)>=sizeof(key)||!r::pbr_material_asset_encode(material_wire,bytes,descriptor)||
                   a::asset_request_memory(server,material_type,key,0,material_wire,bytes,&materials[i])!=a::ASSET_OK||!ready(server,materials[i]))break;
            }
            free(material_wire);if(i!=material_count)break;
        }
        if(shadow_mode){
            shadow=r::shadow_create(count,int(side),server,mesh_type,texture_type,&error,material_type,0,cache_entries,cascade_count);
            if(!shadow)break;
        }else{
            scratch=r::render_create(count,server,mesh_type,texture_type,material_type,0,cache_entries);
            if(!scratch||!r::lit_program_create(&program,&error)||
               !g::target_create(&target,int(side),int(side),true,true,g::TextureFilter::nearest,&error))break;
        }
        e::EcsEntity camera{},sun{};
        const r::Camera3D camera_value{1,1,.1f,20};
        const r::DirectionalLight light{{0,0,0},{1,1,1}};
        const r::View3D view{{0,0,3},{0,0,2},{0,1,0},camera_value.vertical_fov,camera_value.aspect,
            camera_value.near_plane,camera_value.far_plane};
        // Explicit diagnostic fixture: uniformly spaced camera slices and a
        // small light-facing caster extrusion, not a game shadow policy.
        r::CascadeShadowView cascade_view{};
        cascade_view.count=cascade_count;cascade_view.caster_extension=2;
        cascade_view.margin=.25f;cascade_view.bias=.001f;cascade_view.stabilize=true;
        const float span=(view.far_plane-view.near_plane)/cascade_count;
        for(uint32_t i=0;i<cascade_count;++i)
            cascade_view.far_depth[i]=i+1==cascade_count?view.far_plane:view.near_plane+span*(i+1);
        if(!spawn(world,scene,ids.camera,&camera_value,{0,0,3},&camera)||
           !spawn(world,scene,ids.light,&light,{0,0,0},&sun))break;
        failure="bulk spawn and hierarchy";
        const uint32_t projected_cells=(visible_count+depth_overlap-1)/depth_overlap;
        const uint32_t width=uint32_t(ceil(sqrt(double(projected_cells))));const float spacing=2.8f/width;
        r::MeshRenderer appearance{};appearance.mesh=meshes[0];
        const void *values[]{&appearance};
        if(e::ecs_spawn_many_values(world,{&ids.mesh,1},values,count,entities)!=e::ECS_OK)break;
        bool positioned=true;
        for(uint32_t i=0;i<count;++i){
            s::Transform transform{};
            const uint32_t cell=i%visible_count;
            const uint32_t projected_cell=cell/depth_overlap;
            transform.translation={(float(projected_cell%width)+.5f)*spacing-1.4f,(float(projected_cell/width)+.5f)*spacing-1.4f,0};
            transform.scale={spacing*.9f,spacing*.9f,1};
            // Diagnostic depth distribution: retain projected grid footprint
            // so the workload changes sorting pressure, not drawn pixel area.
            if(depth_explicit){
                uint32_t hash=cell;hash^=hash>>16;hash*=0x7feb352du;hash^=hash>>15;hash*=0x846ca68bu;hash^=hash>>16;
                const float depth=1.5f+6.f*float(hash%depth_layers)/float(depth_layers-1);
                const float scale=depth/3.f;
                transform.translation.x*=scale;transform.translation.y*=scale;
                transform.translation.z=view.eye.z-depth;
                transform.scale.x*=scale;transform.scale.y*=scale;
            }
            if(mixed_pose&&i%3){
                const float half_angle=.2f+float(i%7)*.07f;
                transform.rotation={i%3==1?sinf(half_angle):0,0,i%3==2?sinf(half_angle):0,cosf(half_angle)};
                transform.scale={spacing*.62f,spacing*.75f,1};
            }
            if(cascade_count>1){
                const float depth=view.near_plane+span*(float(cell%cascade_count)+.5f);
                const float scale=depth/3;
                transform.translation.x*=scale;transform.translation.y*=scale;
                transform.translation.z=view.eye.z-depth;
                transform.scale.x*=scale;transform.scale.y*=scale;
            }
            // A fixed camera sees the first authored grid. All other real
            // meshes occupy grids well beyond distinct clip planes.
            if(i>=visible_count){
                const float outside=cascade_count>1?view.far_plane*5:8;
                switch(i%6){
                    case 0:transform.translation.x-=outside;break;
                    case 1:transform.translation.x+=outside;break;
                    case 2:transform.translation.y-=outside;break;
                    case 3:transform.translation.y+=outside;break;
                    case 4:transform.translation.z=cascade_count>1?outside:10;break;
                    case 5:transform.translation.z=cascade_count>1?-outside:-30;break;
                }
            }
            auto authored=appearance;authored.mesh=meshes[i%variant_count];
            if(material_count)authored.material=materials[(i/material_run)%material_count];
            else if(legacy_texture)authored.albedo=textures[i%variant_count];
            if(alpha_blend)authored.tint[3]=.5f;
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
        printf("GL: %s / %s\n",reinterpret_cast<const char *>(glGetString(GL_VENDOR)),reinterpret_cast<const char *>(glGetString(GL_RENDERER)));
        if(!shadow_mode){g::target_bind(&target);glViewport(0,0,int(side),int(side));glEnable(GL_DEPTH_TEST);}
        const r::ShadowView shadow_view{{0,0,0},3,3,4,.001f,true};
        const uint32_t groups=material_count?material_count:variant_count;
        // The equal-depth authored grid is extracted in spawn order. For the
        // explicit run fixture, only adjacent equal keys may be grouped.
        const uint32_t run_length=groups==1?visible_count:material_run;
        const uint32_t expected_draws=alpha_blend?(visible_count+run_length-1)/run_length:groups;
        const uint32_t varying_count=shadow_mode||uniform?0u:alpha_blend?
            (run_length<=1?0u:visible_count-uint32_t(visible_count%run_length==1)):
            visible_count/groups>=2?visible_count:2*(visible_count%groups);
        const bool verify_draw_groups=!alpha_blend||!mixed_pose||groups==1;
        constexpr uint32_t warmup=5;
        uint32_t frame=0;
        for(;frame<frames+warmup;++frame){
            if(!shadow_mode){glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);}
            uint64_t start{},submit{},elapsed{};
            if(!ex::monotonic_ns(&start))break;
            const bool drawn=shadow_mode?(cascade_count>1?r::shadow_draw_cascades(shadow,world,ids,sun,view,cascade_view,&error):
                r::shadow_draw(shadow,world,ids,sun,shadow_view,&error)):
                r::render_draw(scratch,world,ids,camera,sun,program,nullptr,&error);
            if(!drawn||!ex::elapsed_ns(start,&submit))break;
            g::render_finish();
            if(!ex::elapsed_ns(start,&elapsed))break;
            const auto stats=shadow_mode?r::shadow_stats(shadow):r::render_stats(scratch);
            if(cascade_count>1){
                if(stats.submitted<visible_count||stats.submitted>visible_count*cascade_count||
                   stats.culled+stats.submitted!=count*cascade_count||stats.unavailable||stats.triangles!=stats.submitted||
                   !stats.draw_calls||stats.draw_calls>groups*cascade_count||stats.appearance_instances||
                   stats.mesh_lookups!=(variant_count==1?1u:count))break;
            }else if(stats.submitted!=visible_count||stats.culled!=count-visible_count||stats.unavailable||stats.triangles!=visible_count||
               (verify_draw_groups&&(stats.draw_calls!=expected_draws||stats.appearance_instances!=varying_count))||
               stats.mesh_lookups!=(variant_count==1?1u:count)||
               (legacy_texture&&stats.albedo_lookups!=(variant_count==1?1u:shadow_mode?visible_count:count))||
               (material_count&&cache_entries>=material_count&&(stats.material_lookups!=material_count||
                  stats.material_resolutions!=material_count||stats.material_dependency_lookups!=uint64_t(material_count)*3)))break;
            if(frame>=warmup){samples[frame-warmup]=submit;complete[frame-warmup]=elapsed;}
        }
        if(frame!=frames+warmup)break;
        failure="actual readback";
        uint32_t colored=0;
        if(shadow_mode){
            static_assert(sizeof(float)==4);
            const auto *done=r::shadow_result(shadow);
            if(!done)break;
            g::target_bind(done->target);
            if(done->target->width!=int(side*cascade_count)||done->target->height!=int(side)||
               (cascade_count>1&&(!done->cascades||done->cascades->count!=cascade_count)))break;
            glReadPixels(0,0,int(side*cascade_count),int(side),GL_DEPTH_COMPONENT,GL_FLOAT,pixels);
            if(glGetError()!=GL_NO_ERROR)break;
            uint32_t covered[r::max_shadow_cascades]{};
            for(size_t i=0;i<image_bytes;i+=sizeof(float)){
                float depth{};memcpy(&depth,pixels+i,sizeof(depth));
                if(!isfinite(depth)||depth<0||depth>1){colored=0;break;}
                if(depth<1){++colored;++covered[(i/sizeof(float)/side)%cascade_count];}
            }
            if(cascade_count>1){
                printf("Atlas %u tiles %ux%u: unique scene candidates=%u, tile submissions=%u, covered pixels",
                    cascade_count,side*cascade_count,side,visible_count,r::shadow_stats(shadow).submitted);
                for(uint32_t i=0;i<cascade_count;++i){printf(" %u",covered[i]);if(!covered[i])colored=0;}
                puts("");
            }
        }else{
            if(!g::read_rgba({0,0,int(side),int(side)},pixels,image_bytes,&error))break;
            for(size_t i=0;i<image_bytes;i+=4)if(pixels[i]||pixels[i+1]||pixels[i+2])++colored;
        }
        if(!colored)break;
        if(capture){
            FILE *file=fopen(capture,"wb");if(!file)break;
            const size_t written=fwrite(pixels,1,image_bytes,file);
            if(fclose(file)||written!=image_bytes)break;
        }
        qsort(samples,frames,sizeof(uint64_t),ex::compare_samples<uint64_t>);
        qsort(complete,frames,sizeof(uint64_t),ex::compare_samples<uint64_t>);
        const auto stats=shadow_mode?r::shadow_stats(shadow):r::render_stats(scratch);
        printf("ECS 3D: shadow=%u instances=%u visible=%u culled=%u mixed_pose=%u frames=%u uniform=%u materials=%u cache_entries=%u variants=%u legacy_texture=%u alpha_blend=%u material_run=%u depth_layers=%u depth_overlap=%u draws=%u appearance_instances=%u appearance_bytes=%llu covered_pixels=%u scratch_bytes=%zu "
            "mesh_lookups=%llu albedo_lookups=%llu material_lookups=%llu palette_lookups=%llu material_resolutions=%llu material_dependency_lookups=%llu "
            "submit_p50_ms=%.3f p95_ms=%.3f complete_p50_ms=%.3f p95_ms=%.3f\n",
            unsigned(shadow_mode),count,stats.submitted,stats.culled,unsigned(mixed_pose),frames,unsigned(uniform),material_count,cache_entries,variant_count,unsigned(legacy_texture),unsigned(alpha_blend),material_run,depth_layers,depth_overlap,stats.draw_calls,stats.appearance_instances,(unsigned long long)stats.appearance_bytes,colored,stats.allocated_bytes,
            (unsigned long long)stats.mesh_lookups,(unsigned long long)stats.albedo_lookups,(unsigned long long)stats.material_lookups,
            (unsigned long long)stats.palette_lookups,(unsigned long long)stats.material_resolutions,(unsigned long long)stats.material_dependency_lookups,
            double(samples[ex::percentile_index(frames,50)])/1e6,double(samples[ex::percentile_index(frames,95)])/1e6,
            double(complete[ex::percentile_index(frames,50)])/1e6,double(complete[ex::percentile_index(frames,95)])/1e6);
        failure="isolated matrix/visibility CPU profile";
        if(profile_culling){
            r::Matrix4 vp{};
            if(!(shadow_mode?r::shadow_view_projection(&vp,{0,0,1},shadow_view,int(side)):r::camera3d_matrix(&vp,view))||
               !profile_visibility(world,scene,ids,server,mesh_type,vp,entities,count,visible_count,frames,samples,complete))break;
        }
        ok=true;
    }while(false);
    if(!ok)fprintf(stderr,"ECS 3D benchmark: %s (%s)\n",failure,error.message);
    r::render_destroy(scratch);r::shadow_destroy(shadow);r::lit_program_destroy(&program);g::target_destroy(&target);
    for(uint32_t i=0;materials&&i<material_count;++i)if(materials[i].generation)a::asset_release(server,materials[i]);
    for(auto h:maps)if(h.generation)a::asset_release(server,h);
    for(uint32_t i=0;i<variant_count;++i){
        if(meshes&&meshes[i].generation)a::asset_release(server,meshes[i]);
        if(textures&&textures[i].generation)a::asset_release(server,textures[i]);
    }
    free(meshes);free(textures);
    free(materials);
    a::asset_server_destroy(server);s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);
    free(entities);free(samples);free(complete);free(pixels);p::window_close(&window);
    return ok?0:1;
}
