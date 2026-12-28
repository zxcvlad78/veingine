#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/skinned_mesh.hpp"
#include "../../../tests/skeleton_fixture.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/scene/visibility.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace r=veingine::renderer3d;namespace a=veingine::assets;namespace e=veingine::ecs;namespace s=veingine::scene;namespace p=veingine::platform;namespace g=veingine::graphics;
static g::RenderError error{};
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Point tiles GL: %s (%s)\n",label,error.message);exit(1);}}
static uint64_t hash(const uint8_t *p,size_t n){uint64_t h=14695981039346656037ull;while(n--){h^=*p++;h*=1099511628211ull;}return h;}
static double now(){const auto frequency=SDL_GetPerformanceFrequency();check(frequency!=0,"performance clock");return double(SDL_GetPerformanceCounter())/double(frequency);}
static int cmp(const void *a,const void *b){const double x=*static_cast<const double *>(a),y=*static_cast<const double *>(b);return (x>y)-(x<y);}
int main(int argc,char **argv){
    const bool bench=argc==2&&!strcmp(argv[1],"--bench");check(argc==1||bench,"optional benchmark");
    constexpr unsigned width=256,height=256,side=8,source_count=side*side;
    p::Window window{};p::WindowError we{};check(p::window_open(&window,{"Point tile differential",width,height,3,3,0,true,false},&we),we.message);
    const r::PointTileBudget budget{16,256,source_count*256};
    r::LitProgram linear{},tiled{},disabled{},too_small{};
    check(r::lit_program_create(&linear,&error,source_count)&&r::lit_program_create_tiled(&tiled,&error,source_count,budget)&&
          r::lit_program_create(&disabled,&error)&&r::lit_program_create_tiled(&too_small,&error,source_count,{16,256,1}),"actual programs");
    r::LitProgram rejected{};check(!r::lit_program_create_tiled(&rejected,&error,UINT32_MAX,budget)&&!rejected.id,"explicit GL source cap rejected");
    GLint uniform_limit{},buffer_limit{};glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_COMPONENTS,&uniform_limit);
    glGetIntegerv(GL_MAX_TEXTURE_BUFFER_SIZE,&buffer_limit);
    check(uniform_limit>0&&buffer_limit>0&&glGetError()==GL_NO_ERROR,"actual driver capacities");
    const uint32_t beyond_uniform=uint32_t(uniform_limit)/r::point_light_floats+1;
    if(uint64_t(beyond_uniform)*2<=uint32_t(buffer_limit)){
        r::LitProgram larger{};check(!r::lit_program_create(&rejected,&error,beyond_uniform)&&
            r::lit_program_create_tiled(&larger,&error,beyond_uniform,{16,1,1}),"tile capacity independent of linear uniform cap");
        printf("actual tiled capacity %u exceeds fragment uniform-only cap %u\n",beyond_uniform,beyond_uniform-1);
        r::lit_program_destroy(&larger);
    }
    auto *server=a::asset_server_create({nullptr,8,4,4,1,128,4096,65536,256});
    r::MeshAssetSettings ms{g::BufferUsage::immutable};
    g::TextureAssetSettings ts{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    a::AssetTypeId mesh_type{},tex_type{},material_type{},palette_type{};
    check(server&&a::asset_register(server,r::mesh_file_asset_loader(&ms),&mesh_type)==a::ASSET_OK&&
          a::asset_register(server,g::texture_asset_loader(&ts),&tex_type)==a::ASSET_OK&&
          a::asset_register(server,r::pbr_material_asset_loader(),&material_type)==a::ASSET_OK&&
          a::asset_register(server,r::skin_palette_asset_loader(),&palette_type)==a::ASSET_OK,"typed loaders");
    const auto request=[&](a::AssetTypeId type,const char *name,const void *bytes,size_t size){
        a::AssetHandle h{};check(a::asset_request_memory(server,type,name,0,bytes,size,&h)==a::ASSET_OK,"asset request");
        const auto start=SDL_GetTicks();
        while(SDL_GetTicks()-start<3000){
            a::asset_pump(server,4);a::AssetInfo info{};
            check(a::asset_info(server,h,&info)==a::ASSET_OK,"asset info");
            if(!info.pending){check(info.state==a::ASSET_READY,"asset ready");return h;}SDL_Delay(1);
        }check(false,"asset timeout");return h;
    };
    const a::MeshVertex vertices[]{
        {{-2,-2,0},{.7f,.7f,.7f},{0,0,1}},{{2,-2,0},{.7f,.7f,.7f},{0,0,1}},{{2,2,0},{.7f,.7f,.7f},{0,0,1}},
        {{-2,-2,0},{.7f,.7f,.7f},{0,0,1}},{{2,2,0},{.7f,.7f,.7f},{0,0,1}},{{-2,2,0},{.7f,.7f,.7f},{0,0,1}}};
    const size_t mesh_size=a::mesh_asset_size(6,1,0,false),mat_size=r::pbr_material_asset_size();
    auto *mesh_bytes=static_cast<uint8_t *>(malloc(mesh_size));auto *mat_bytes=static_cast<uint8_t *>(malloc(mat_size));
    r::PbrMaterialAsset descriptor{};descriptor.roughness=.65f;
    check(mesh_bytes&&mat_bytes&&a::mesh_asset_encode(mesh_bytes,mesh_size,vertices,6,1,nullptr,0,false)&&
          r::pbr_material_asset_encode(mat_bytes,mat_size,descriptor),"typed asset bytes");
    const auto mesh=request(mesh_type,"scene/plane.mesh",mesh_bytes,mesh_size),material=request(material_type,"scene/pbr",mat_bytes,mat_size);
    descriptor.alpha_blend=true;
    check(r::pbr_material_asset_encode(mat_bytes,mat_size,descriptor),"typed alpha material");
    const auto alpha_material=request(material_type,"scene/alpha",mat_bytes,mat_size);
    free(mesh_bytes);free(mat_bytes);
    uint8_t bind[2*skeleton_fixture::record]{};skeleton_fixture::layout(bind);
    uint8_t rig[skeleton_fixture::two_frame_bytes]{};skeleton_fixture::two_frame_rig(rig,0,.4f);
    const auto palette=request(palette_type,"scene/point.rig",rig,sizeof(rig));
    a::SkinnedMeshVertex skin_vertices[6]{};
    for(unsigned i=0;i<6;++i){
        skin_vertices[i].vertex.vertex=vertices[i];
        skin_vertices[i].vertex.vertex.position[0]*=.4f;skin_vertices[i].vertex.vertex.position[1]*=.4f;
        skin_vertices[i].joints[0]=1;skin_vertices[i].weights[0]=1;
    }
    const size_t skin_size=a::skinned_mesh_asset_size(6,0,2,sizeof(bind));
    auto *skin_bytes=static_cast<uint8_t *>(malloc(skin_size));
    check(skin_bytes&&a::skinned_mesh_asset_encode(skin_bytes,skin_size,skin_vertices,6,nullptr,0,2,{bind,sizeof(bind)}),"typed skinned mesh");
    const auto skin_mesh=request(mesh_type,"scene/plane.skmesh",skin_bytes,skin_size);free(skin_bytes);
    auto *world=e::ecs_create({source_count+4,s::scene_component_count+r::runtime_component_count,16});
    auto *hierarchy=s::hierarchy_create(source_count+4);s::SceneComponents scene{};r::RenderComponents ids{};
    auto *scratch=r::render_create(4,server,mesh_type,tex_type,material_type,1,0,source_count,budget);
    auto *ordinary=r::render_create(4,server,mesh_type,tex_type,material_type,1,0,source_count);
    check(world&&hierarchy&&scratch&&ordinary&&s::scene_register(world,&scene)==e::ECS_OK&&r::render_register(world,scene,&ids)==e::ECS_OK,"world/scratch");
    const auto spawn=[&](e::EcsComponent component,const void *value,s::Vec3 position){
        e::EcsEntity ent{};s::Transform local{};local.translation=position;
        check(e::ecs_spawn(world,{&component,1},&ent)==e::ECS_OK&&e::ecs_set(world,ent,component,value)==e::ECS_OK&&
              e::ecs_set(world,ent,scene.local,&local)==e::ECS_OK,"spawn");return ent;
    };
    r::MeshRenderer receiver{};receiver.mesh=mesh;receiver.material=material;const auto receiver_ent=spawn(ids.mesh,&receiver,{0,0,0});
    r::Camera3D camera{1,1,.1f,20,2};const auto camera_ent=spawn(ids.camera,&camera,{0,0,3});
    r::DirectionalLight sun{{.09f,.07f,.04f},{.01f,.01f,.01f}};const auto sun_ent=spawn(ids.light,&sun,{0,0,0});
    e::EcsEntity entities[source_count]{};
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){
        const r::PointLight light{{.02f*float(x+1),.01f*float(y+1),.045f},.24f,.1f};
        entities[y*side+x]=spawn(ids.point_light,&light,{-1.f+(float(x)+.5f)*2/side,-1.f+(float(y)+.5f)*2/side,.13f});
    }
    g::RenderTarget target{};check(g::target_create(&target,width,height,true,true,g::TextureFilter::nearest,&error),"actual framebuffer");
    uint8_t base[width*height*4]{},candidate[sizeof(base)]{};
    const auto start=[&](int x,int y,int w,int h){
        g::target_bind(&target);glViewport(x,y,w,h);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glDisable(GL_DEPTH_TEST);
        glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    };
    const r::DirectionalShadow *shadow=nullptr;
    const auto frame=[&](const r::LitProgram &program,r::RenderScratch *storage,uint8_t *pixels,int x,int y,int w,int h){
        start(x,y,w,h);check(r::render_draw(storage,world,ids,camera_ent,sun_ent,program,shadow,&error),"actual draw");
        check(r::render_stats(storage).draw_calls==1&&g::read_rgba({0,0,width,height},pixels,sizeof(base),&error),"actual RGBA");
        return r::render_stats(storage);
    };
    const auto compare=[&](const char *name,int x,int y,int w,int h){
        camera.aspect=float(w)/h;check(e::ecs_set(world,camera_ent,ids.camera,&camera)==e::ECS_OK&&s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"camera/hierarchy");
        const auto old=frame(linear,ordinary,base,x,y,w,h),next=frame(tiled,scratch,candidate,x,y,w,h);
        size_t differences=0;unsigned max_diff=0;for(size_t i=0;i<sizeof(base);++i){const unsigned diff=unsigned(abs(int(base[i])-int(candidate[i])));differences+=diff!=0;if(diff>max_diff)max_diff=diff;}
        printf("%s actual RGBA differing bytes %zu max %u hash %016llx, lights %u tiles %u indices %u full %u\n",name,differences,max_diff,
               (unsigned long long)hash(candidate,sizeof(candidate)),next.point_lights,next.point_tiles,next.point_tile_indices,next.point_lights*next.point_tiles);
        check(!differences&&old.point_lights==next.point_lights&&old.point_lights_culled==next.point_lights_culled,"exact linear/tile differential");return next;
    };
    const auto spread=compare("ortho spread",0,0,width,height);
    check(spread.point_lights==source_count&&spread.point_tile_indices<spread.point_lights*spread.point_tiles/4,"bounded sparse tile list");
    compare("partial offset viewport",7,5,231,211);
    compare("negative viewport origin",-7,-5,231,211);
    // Actual depth texture occludes the directional source only.
    g::RenderTarget shadow_target{};check(g::target_create(&shadow_target,32,32,false,true,g::TextureFilter::nearest,&error),"shadow target");
    g::target_bind(&shadow_target);glDepthMask(GL_TRUE);glClearDepth(0);glClear(GL_DEPTH_BUFFER_BIT);glClearDepth(1);
    r::DirectionalShadow occluded{};occluded.target=&shadow_target;
    const float identity[]{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    memcpy(occluded.view_projection,identity,sizeof(identity));shadow=&occluded;
    compare("directional shadow independent",0,0,width,height);shadow=nullptr;g::target_destroy(&shadow_target);
    auto alpha=receiver;alpha.material=alpha_material;alpha.tint[3]=.5f;
    check(e::ecs_set(world,receiver_ent,ids.mesh,&alpha)==e::ECS_OK,"alpha receiver");
    compare("transparent PBR",0,0,width,height);
    const auto alpha_hash=hash(candidate,sizeof(candidate));
    auto posed=receiver;posed.mesh=skin_mesh;posed.has_bounds=true;posed.bounds={{-.8f,-.8f,0},{1.25f,.8f,0}};
    r::SkinRenderer skin{palette,1,1,0};
    check(e::ecs_set(world,receiver_ent,ids.mesh,&posed)==e::ECS_OK&&e::ecs_add(world,receiver_ent,ids.skin,&skin)==e::ECS_OK,"actual typed skin/rig");
    compare("skinned point PBR",0,0,width,height);
    check(hash(candidate,sizeof(candidate))!=alpha_hash,"actual deformed mesh frame differs");
    check(e::ecs_remove(world,receiver_ent,ids.skin)==e::ECS_OK&&e::ecs_set(world,receiver_ent,ids.mesh,&receiver)==e::ECS_OK,"restore rigid");
    // Actual unclamped half-float target, same linear vs tiled RGBA32F readback.
    g::RenderTarget hdr{};check(g::target_create(&hdr,width,height,g::TargetColorFormat::rgba16f,true,g::TextureFilter::nearest,&error),"HDR target");
    const r::PointLight bright{{4,1,.2f},.24f,.1f};
    check(e::ecs_set(world,entities[0],ids.point_light,&bright)==e::ECS_OK,"bright source");
    float hdr_a[4]{},hdr_b[4]{};
    const auto hdr_draw=[&](const r::LitProgram &program,r::RenderScratch *storage,float *pixel){
        g::target_bind(&hdr);glViewport(0,0,width,height);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        check(r::render_draw(storage,world,ids,camera_ent,sun_ent,program,nullptr,&error),"HDR point draw");
        glReadPixels(16,16,1,1,GL_RGBA,GL_FLOAT,pixel);check(glGetError()==GL_NO_ERROR,"actual HDR readback");
    };
    hdr_draw(linear,ordinary,hdr_a);hdr_draw(tiled,scratch,hdr_b);
    check(!memcmp(hdr_a,hdr_b,sizeof(hdr_a))&&hdr_a[0]>1,"exact unclamped HDR comparison");
    printf("HDR source sample %.6f/%.6f/%.6f exact\n",double(hdr_a[0]),double(hdr_a[1]),double(hdr_a[2]));
    const r::PointLight original{{.02f,.01f,.045f},.24f,.1f};
    check(e::ecs_set(world,entities[0],ids.point_light,&original)==e::ECS_OK,"restore authored source");g::target_destroy(&hdr);
    camera.orthographic_height=0;compare("perspective spread",0,0,width,height);
    s::Transform moved{};moved.translation={0,0,2.95f};
    check(e::ecs_set(world,entities[0],scene.local,&moved)==e::ECS_OK,"eye-plane crossing sphere");
    compare("perspective eye-plane crossing",0,0,width,height);
    // Capacity and missing-scratch failures happen before any mesh draw.
    start(0,0,width,height);check(!r::render_draw(scratch,world,ids,camera_ent,sun_ent,too_small,nullptr,&error)&&!r::render_stats(scratch).draw_calls,"index overflow before draw");
    check(!r::render_draw(ordinary,world,ids,camera_ent,sun_ent,tiled,nullptr,&error)&&!r::render_stats(ordinary).draw_calls,"missing tile storage");
    // Tiled preview with zero points never uses the previous vertex/fragment lists.
    r::View3D view{};r::DirectionalLightParams lighting{};
    check(r::render_camera_resolve(world,ids,camera_ent,&view)&&r::render_light_resolve(world,ids,sun_ent,&lighting),"resolve preview");
    const r::RenderItem item{receiver_ent,{}};
    start(0,0,width,height);check(r::render_draw_entities(scratch,world,ids,&item,1,view,lighting,tiled,&error)&&
           g::read_rgba({0,0,width,height},candidate,sizeof(candidate),&error),"explicit tiled preview");
    start(0,0,width,height);check(r::render_draw_entities(ordinary,world,ids,&item,1,view,lighting,disabled,&error)&&
           g::read_rgba({0,0,width,height},base,sizeof(base),&error)&&!memcmp(base,candidate,sizeof(base)),"preview resets point buffer state exactly");
    const auto *direct_mesh=static_cast<const r::Mesh3D *>(a::asset_get(server,mesh,mesh_type));
    r::Material3D direct_material{};check(direct_mesh&&r::render_material_resolve(server,descriptor,&direct_material),"resolve direct material");
    direct_material.pbr.alpha_blend=false;
    for(float &v:direct_material.tint)v=1;
    float packed[r::point_light_floats]{};const r::PointLightParams direct_point{{0,0,1},2,{1,0,0},.2f};
    const float eye[]{view.eye.x,view.eye.y,view.eye.z};r::Matrix4 vp{};
    check(r::point_light_pack(packed,direct_point)&&r::camera3d_matrix(&vp,view)&&
          !r::lit_draw(tiled,*direct_mesh,direct_material,lighting,nullptr,vp.values,identity,0,false,&error,eye,nullptr,0,nullptr,nullptr,false,{packed,1}),"nonempty direct tiled span rejected");
    if(bench){
        // Original spread setup with actual native renderer draw + finish.
        camera.orthographic_height=2;camera.aspect=1;moved.translation={-.875f,-.875f,.13f};
        check(e::ecs_set(world,camera_ent,ids.camera,&camera)==e::ECS_OK&&e::ecs_set(world,entities[0],scene.local,&moved)==e::ECS_OK&&s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"bench restore");
        constexpr unsigned samples=31;double a_times[samples]{},b_times[samples]{};
        const auto run=[&](bool tiles){start(0,0,width,height);glFinish();const double t=now();
            check(r::render_draw(tiles?scratch:ordinary,world,ids,camera_ent,sun_ent,tiles?tiled:linear,nullptr,&error),"bench draw");
            glFinish();return (now()-t)*1e3;};
        const auto measure=[&](const char *name){
            for(unsigned i=0;i<4;++i){run(false);run(true);}
            for(unsigned i=0;i<samples;++i){if(i%2){b_times[i]=run(true);a_times[i]=run(false);}else{a_times[i]=run(false);b_times[i]=run(true);}}
            qsort(a_times,samples,sizeof(double),cmp);qsort(b_times,samples,sizeof(double),cmp);
            const auto stats=r::render_stats(scratch);
            printf("%s software draw+finish ms linear p50 %.6f p95 %.6f tiled %.6f %.6f scratch %zu/%zu indices %u\n",
                   name,a_times[samples/2],a_times[(samples*95+99)/100-1],b_times[samples/2],b_times[(samples*95+99)/100-1],r::render_stats(ordinary).allocated_bytes,stats.allocated_bytes,stats.point_tile_indices);
        };
        measure("spread");
        const r::PointLight broad{{.01f,.01f,.01f},3,.3f};s::Transform centered{};centered.translation={0,0,1};
        for(auto ent:entities)check(e::ecs_set(world,ent,ids.point_light,&broad)==e::ECS_OK&&e::ecs_set(world,ent,scene.local,&centered)==e::ECS_OK,"dense overlap sources");
        const auto full=compare("all overlap",0,0,width,height);check(full.point_tile_indices==0,"implicit full list with no index payload");
        // Even a one-index GPU budget supports a completely implicit full list.
        frame(too_small,scratch,candidate,0,0,width,height);
        check(!memcmp(base,candidate,sizeof(base)),"full implicit lists fit one-index budget");
        measure("all overlap");
    }
    g::target_destroy(&target);r::render_destroy(scratch);r::render_destroy(ordinary);s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);
    a::asset_server_destroy(server);r::lit_program_destroy(&too_small);r::lit_program_destroy(&disabled);r::lit_program_destroy(&tiled);r::lit_program_destroy(&linear);p::window_close(&window);
}
