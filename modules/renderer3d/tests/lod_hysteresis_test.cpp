#include "veingine/assets/mesh.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/lod.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <GL/glew.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace r=veingine::renderer3d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
static g::RenderError error{};
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"LOD hysteresis GL: %s (%s)\n",label,error.message);exit(1);}
}
static bool same(a::AssetHandle x,a::AssetHandle y){return x.owner==y.owner&&x.slot==y.slot&&x.generation==y.generation;}
static a::AssetHandle mesh(a::AssetServer *server,a::AssetTypeId type,const char *key,
                          const a::MeshVertex *verts,size_t count){
    const size_t size=a::mesh_asset_size(count,1,0,false);
    auto *bytes=static_cast<uint8_t *>(malloc(size));a::AssetHandle h{};
    check(size&&bytes&&a::mesh_asset_encode(bytes,size,verts,count,1,nullptr,0,false)&&
        a::asset_request_memory(server,type,key,0,bytes,size,&h)==a::ASSET_OK,"actual typed mesh");
    free(bytes);
    const auto deadline=SDL_GetTicks()+3000;
    while(SDL_GetTicks()<deadline){
        a::asset_pump(server,4);a::AssetInfo info{};
        check(a::asset_info(server,h,&info)==a::ASSET_OK,"mesh info");
        if(!info.pending){check(info.state==a::ASSET_READY,"native GPU mesh ready");return h;}
        SDL_Delay(1);
    }
    check(false,"native mesh deadline");return {};
}
static void global(e::EcsWorld *w,const s::SceneComponents &scene,e::EcsEntity ent,float z){
    s::Transform transform{};transform.translation.z=z;
    s::GlobalTransform value{};check(s::transform_matrix(transform,&value.matrix)&&
        e::ecs_set(w,ent,scene.global,&value)==e::ECS_OK,"actual ECS camera/mesh transform");
}
static constexpr unsigned extent=64;
struct Fixture {
    e::EcsWorld *world{};
    r::RenderComponents ids{};
    e::EcsComponent lod{};
    e::EcsEntity camera{},entity{};
    a::AssetServer *server{};
    a::AssetTypeId mesh_type{};
    r::RenderScratch *scratch{};
    r::LitProgram lit{};
    g::RenderTarget target{};
};
static void draw(Fixture &f,float distance,a::AssetHandle override_mesh,uint8_t *rgba,uint64_t triangles){
    constexpr float right_angle=1.57079632679f;
    const r::View3D view{{0,0,distance},{0,0,distance-1},{0,1,0},right_angle,1,.1f,50};
    const r::DirectionalLightParams ambient{{0,0,1},{0,0,0},{1,1,1}};
    const r::RenderItem item{f.entity,override_mesh};
    g::target_bind(&f.target);glViewport(0,0,extent,extent);glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw_entities(f.scratch,f.world,f.ids,&item,1,view,ambient,f.lit,&error)&&
        r::render_stats(f.scratch).draw_calls==1&&r::render_stats(f.scratch).triangles==triangles&&
        g::read_rgba({0,0,extent,extent},rgba,extent*extent*4,&error),"actual selected triangles/framebuffer");
}
static void capture(const char *prefix,unsigned step,const uint8_t *rgba){
    if(!prefix)return;
    char path[512]{};
    const int size=snprintf(path,sizeof(path),"%s-step-%02u.rgba",prefix,step);
    check(size>0&&size_t(size)<sizeof(path),"capture name");
    FILE *file=fopen(path,"wb");check(file,"open capture");
    const auto written=fwrite(rgba,1,extent*extent*4,file);
    const int closed=fclose(file);
    check(written==extent*extent*4&&!closed,"write actual frame");
}
int main(int argc,char **argv){
    check(argc==1||argc==2,"optional capture prefix");
    const char *prefix=argc==2?argv[1]:nullptr;
    p::Window window{};p::WindowError we{};Fixture f{};
    check(p::window_open(&window,{"LOD hysteresis test",extent,extent,3,3,0,true,false},&we),we.message);
    check(g::target_create(&f.target,extent,extent,true,true,g::TextureFilter::nearest,&error)&&
        r::lit_program_create(&f.lit,&error),"actual render resources");
    f.server=a::asset_server_create({nullptr,6,2,4,1,128,4096,65536,256});
    r::MeshAssetSettings mesh_settings{g::BufferUsage::immutable};
    g::TextureAssetSettings tex_settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    a::AssetTypeId tex_type{};
    check(f.server&&a::asset_register(f.server,r::mesh_asset_loader(&mesh_settings),&f.mesh_type)==a::ASSET_OK&&
        a::asset_register(f.server,g::texture_asset_loader(&tex_settings),&tex_type)==a::ASSET_OK,"actual loaders");
    const a::MeshVertex high[]{
        {{-1,-1,0},{1,0,0},{0,0,1}},{{1,-1,0},{1,0,0},{0,0,1}},{{0,0,0},{1,0,0},{0,0,1}},
        {{1,-1,0},{1,0,0},{0,0,1}},{{1,1,0},{1,0,0},{0,0,1}},{{0,0,0},{1,0,0},{0,0,1}},
        {{1,1,0},{1,0,0},{0,0,1}},{{-1,1,0},{1,0,0},{0,0,1}},{{0,0,0},{1,0,0},{0,0,1}},
        {{-1,1,0},{1,0,0},{0,0,1}},{{-1,-1,0},{1,0,0},{0,0,1}},{{0,0,0},{1,0,0},{0,0,1}}};
    const a::MeshVertex mid[]{
        {{-1,-1,0},{0,1,0},{0,0,1}},{{1,-1,0},{0,1,0},{0,0,1}},{{1,1,0},{0,1,0},{0,0,1}},
        {{-1,-1,0},{0,1,0},{0,0,1}},{{1,1,0},{0,1,0},{0,0,1}},{{-1,1,0},{0,1,0},{0,0,1}}};
    const a::MeshVertex low[]{
        {{-1,-1,0},{0,0,1},{0,0,1}},{{1,-1,0},{0,0,1},{0,0,1}},{{0,1,0},{0,0,1},{0,0,1}}};
    const r::MeshLodLevel levels[]{{mesh(f.server,f.mesh_type,"test/high",high,12),32},
        {mesh(f.server,f.mesh_type,"test/mid",mid,6),16},{mesh(f.server,f.mesh_type,"test/low",low,3),0}};
    const uint64_t counts[]{4,2,1};
    const r::MeshLodSet set{levels,3,{{-1,-1,0},{1,1,0}},.25f};
    check(r::lod_validate(f.server,f.mesh_type,set),"actual hysteresis set");
    f.scratch=r::render_create(4,f.server,f.mesh_type,tex_type);f.world=e::ecs_create({4,16,8});
    s::SceneComponents scene{};
    check(f.scratch&&f.world&&s::scene_register(f.world,&scene)==e::ECS_OK&&
        r::render_register(f.world,scene,&f.ids)==e::ECS_OK&&r::lod_register(f.world,f.ids,&f.lod)==e::ECS_OK,
        "actual ECS modules");
    constexpr r::Camera3D camera{1.57079632679f,1,.1f,50};
    check(e::ecs_spawn(f.world,{&f.ids.camera,1},&f.camera)==e::ECS_OK&&
        e::ecs_set(f.world,f.camera,f.ids.camera,&camera)==e::ECS_OK&&
        e::ecs_spawn(f.world,{&f.lod,1},&f.entity)==e::ECS_OK,"camera and LOD entity");
    global(f.world,scene,f.entity,0);
    size_t offsets[1]{};uint64_t triangles[3]{};
    r::PreparedLodSets prepared{};
    check(r::lod_prepare(f.server,f.mesh_type,&set,1,offsets,triangles,3,&prepared),"prepared LOD policy");
    struct Step{float d;uint32_t expected;};
    const Step steps[]{{1.5f,0},{2.1f,0},{1.9f,0},{2.1f,0},{3.f,1},{1.9f,1},{2.1f,1},{1.5f,0},{6.f,2},{4.1f,2},{3.9f,2},{3.f,1},{.9f,0}};
    uint32_t previous=UINT32_MAX,changed=0;
    const auto before=e::ecs_stats(f.world).allocated_bytes;
    for(unsigned i=0;i<sizeof(steps)/sizeof(steps[0]);++i){
        const auto step=steps[i];global(f.world,scene,f.camera,step.d);
        r::LodStats stats{};
        check((i&1?r::lod_update_prepared(f.world,f.ids,f.lod,prepared,f.server,f.camera,extent,&stats):
                    r::lod_update(f.world,f.ids,f.lod,&set,1,f.server,f.mesh_type,f.camera,extent,&stats))&&
            stats.entities==1&&stats.selected_triangles==counts[step.expected]&&
            stats.changed==(previous!=step.expected),"actual hysteretic LOD selection/statistics");
        changed+=stats.changed;previous=step.expected;
        const auto *selected=static_cast<const r::MeshRenderer *>(e::ecs_get_const(f.world,f.entity,f.ids.mesh));
        check(selected&&same(selected->mesh,levels[step.expected].mesh),"renderer's actual selected handle");
        uint8_t actual[extent*extent*4]{},reference[extent*extent*4]{};
        draw(f,step.d,{},actual,counts[step.expected]);
        draw(f,step.d,levels[step.expected].mesh,reference,counts[step.expected]);
        check(!memcmp(actual,reference,sizeof(actual)),"frame equal to independent selected mesh reference");
        unsigned covered=0;for(size_t px=0;px<sizeof(actual);px+=4)covered+=actual[px]||actual[px+1]||actual[px+2];
        check(covered>0,"visible rendered geometry");
        capture(prefix,i,actual);
    }
    check(e::ecs_stats(f.world).allocated_bytes==before,"no additional ECS memory");
    // Camera near plane forces finest even if previous mesh was coarse.
    global(f.world,scene,f.camera,6.f);
    check(r::lod_update_prepared(f.world,f.ids,f.lod,prepared,f.server,f.camera,extent),"coarse selection");
    global(f.world,scene,f.camera,.05f);
    r::LodStats near{};
    check(r::lod_update_prepared(f.world,f.ids,f.lod,prepared,f.server,f.camera,extent,&near)&&near.selected_triangles==4&&near.changed==1,
          "near plane chooses finest immediately");
    const float invalid_values[]{-1.f,1.f,NAN};
    for(float invalid_value:invalid_values){
        auto bad=set;bad.hysteresis=invalid_value;
        r::PreparedLodSets failed{};
        check(!r::lod_validate(f.server,f.mesh_type,bad)&&
            !r::lod_prepare(f.server,f.mesh_type,&bad,1,offsets,triangles,3,&failed)&&!failed.revision&&
            !r::lod_update(f.world,f.ids,f.lod,&bad,1,f.server,f.mesh_type,f.camera,extent),
            "invalid hysteresis rejected");
        const auto *selected=static_cast<const r::MeshRenderer *>(e::ecs_get_const(f.world,f.entity,f.ids.mesh));
        check(selected&&same(selected->mesh,levels[0].mesh),"invalid shared policy preserves renderer");
    }
    // Equal handles in two authored levels: choose the retained index
    // closest to the target, not a stale first occurrence.
    const r::MeshLodLevel repeated[]{{levels[0].mesh,32},{levels[1].mesh,24},
        {levels[1].mesh,16},{levels[2].mesh,0}};
    const r::MeshLodSet duplicate{repeated,4,set.bounds,.25f};
    check(r::lod_validate(f.server,f.mesh_type,duplicate),"duplicate mesh handles are legal");
    auto *current=static_cast<r::MeshRenderer *>(e::ecs_get(f.world,f.entity,f.ids.mesh));
    check(current,"actual retained renderer");current->mesh=levels[1].mesh;
    global(f.world,scene,f.camera,4.5f);
    r::LodStats repeated_stats{};
    check(r::lod_update(f.world,f.ids,f.lod,&duplicate,1,f.server,f.mesh_type,f.camera,extent,&repeated_stats)&&
          repeated_stats.changed==0&&repeated_stats.selected_triangles==2,"closest repeated retained level");
    global(f.world,scene,f.camera,6.f);
    check(r::lod_update(f.world,f.ids,f.lod,&duplicate,1,f.server,f.mesh_type,f.camera,extent,&repeated_stats)&&
          repeated_stats.changed==1&&repeated_stats.selected_triangles==1,"genuine downgrade of repeated handle");
    // Resolve and draw directly from the actual ECS camera, not an external
    // projection override. Camera translation is not orthographic zoom.
    e::EcsEntity light{};
    const r::DirectionalLight light_value{{0,0,0},{1,1,1}};
    check(e::ecs_spawn(f.world,{&f.ids.light,1},&light)==e::ECS_OK&&
          e::ecs_set(f.world,light,f.ids.light,&light_value)==e::ECS_OK,"orthographic ECS light");
    global(f.world,scene,light,0);
    check(r::lod_prepare(f.server,f.mesh_type,&set,1,offsets,triangles,3,&prepared),"reprepare original shared policy");
    struct OrthoStep{float distance,height;unsigned expected;};
    const OrthoStep ortho_steps[]{{2,3,0},{8,3,0},{8,7,1},{8,12,2}};
    uint8_t previous_image[extent*extent*4]{};
    for(unsigned i=0;i<sizeof(ortho_steps)/sizeof(*ortho_steps);++i){
        const auto step=ortho_steps[i];
        auto c=camera;c.orthographic_height=step.height;c.vertical_fov=0;
        check(e::ecs_set(f.world,f.camera,f.ids.camera,&c)==e::ECS_OK,"set actual ortho camera component");
        global(f.world,scene,f.camera,step.distance);
        r::LodStats stats{};
        check(r::lod_update_prepared(f.world,f.ids,f.lod,prepared,f.server,f.camera,extent,&stats)&&
              stats.selected_triangles==counts[step.expected],"orthographic ECS LOD selection");
        uint8_t actual[extent*extent*4]{},reference[extent*extent*4]{};
        g::target_bind(&f.target);glViewport(0,0,extent,extent);glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        check(r::render_draw(f.scratch,f.world,f.ids,f.camera,light,f.lit,nullptr,&error)&&
              r::render_stats(f.scratch).triangles==counts[step.expected]&&
              g::read_rgba({0,0,extent,extent},actual,sizeof(actual),&error),"actual ortho ECS renderer");
        const r::View3D view{{0,0,step.distance},{0,0,step.distance-1},{0,1,0},0,1,.1f,50,step.height};
        const r::DirectionalLightParams ambient{{0,0,1},{0,0,0},{1,1,1}};
        const r::RenderItem item{f.entity,levels[step.expected].mesh};
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        check(r::render_draw_entities(f.scratch,f.world,f.ids,&item,1,view,ambient,f.lit,&error)&&
              g::read_rgba({0,0,extent,extent},reference,sizeof(reference),&error)&&
              !memcmp(actual,reference,sizeof(actual)),"orthographic ECS draw exact vs explicit selected mesh");
        if(i==1)check(!memcmp(actual,previous_image,sizeof(actual)),"distance alone preserves projected silhouette");
        memcpy(previous_image,actual,sizeof(actual));
        capture(prefix,13+i,actual);
    }
    auto invalid_camera=camera;invalid_camera.orthographic_height=-1;
    check(e::ecs_set(f.world,f.camera,f.ids.camera,&invalid_camera)==e::ECS_OK&&
          !r::lod_update_prepared(f.world,f.ids,f.lod,prepared,f.server,f.camera,extent)&&
          !r::render_draw(f.scratch,f.world,f.ids,f.camera,light,f.lit,nullptr,&error),
          "invalid orthographic camera rejects LOD and draw");
    r::render_destroy(f.scratch);e::ecs_destroy(f.world);
    for(const auto &level:levels)check(a::asset_release(f.server,level.mesh)==a::ASSET_OK,"release mesh");
    check(a::asset_server_destroy(f.server)==a::ASSET_OK,"server lifetime");
    r::lit_program_destroy(&f.lit);g::target_destroy(&f.target);p::window_close(&window);
    printf("LOD hysteresis: actual 17 frames plus near plane, %u changed; exact reference frames PASS\n",changed);
}
