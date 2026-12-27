#include "../../tests/skeleton_fixture.hpp"
#include "veingine/animation/asset.hpp"
#include "veingine/renderer3d/skin_source.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/ecsdb/asset_reference.hpp"
#include "veingine/ecsdb/lua.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/scene/schema.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace a=veingine::assets;
namespace an=veingine::animation;
namespace e=veingine::ecs;
namespace db=veingine::ecsdb;
namespace sc=veingine::schema;
namespace s=veingine::scene;
namespace r=veingine::renderer3d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
namespace {
using Status=sc::AssetReferenceStatus;
constexpr int side=64;
constexpr size_t pixel_bytes=size_t(side)*side*4;
g::RenderError error{};
void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Typed skin: %s (%s)\n",label,error.message);exit(1);}
}
bool same(a::AssetHandle x,a::AssetHandle y){return x.owner==y.owner&&x.slot==y.slot&&x.generation==y.generation;}
void write_file(const char *path,const void *bytes,size_t size){
    FILE *f=fopen(path,"wb");check(f&&fwrite(bytes,1,size,f)==size&&!fclose(f),"write authored fixture");
}
void pump(a::AssetServer *server){
    const auto start=SDL_GetTicks();
    while(a::asset_stats(server).pending&&SDL_GetTicks()-start<3000){a::asset_pump(server,4);SDL_Delay(1);}
    check(!a::asset_stats(server).pending,"native rig and palette jobs completed");
}
struct Consumer{
    a::AssetServer *server{};
    a::AssetKindCatalog *cpu{},*gpu{};
    a::AssetTypeId rig_type{},palette_type{},mesh_type{},texture_type{};
    e::EcsWorld *world{};
    s::Hierarchy *hierarchy{};
    r::RenderComponents render{};
    e::EcsComponent player_id{},source_id{};
    e::EcsEntity camera{},light{},actor{};
    db::Database *database{};
    db::Draft *draft{};
    r::RenderScratch *scratch{};
    a::AssetHandle mesh{};
};
Consumer consumer(a::AssetServer *server,r::MeshAssetSettings *mesh_settings,g::TextureAssetSettings *tex_settings,bool reverse){
    Consumer c{};c.server=server;check(server,"actual disk/package server");
    if(reverse){
        check(a::asset_register(server,r::skin_palette_asset_loader(),&c.palette_type)==a::ASSET_OK&&
              a::asset_register(server,an::rig_asset_loader(),&c.rig_type)==a::ASSET_OK,"reverse native registration");
    }else{
        check(a::asset_register(server,an::rig_asset_loader(),&c.rig_type)==a::ASSET_OK&&
              a::asset_register(server,r::skin_palette_asset_loader(),&c.palette_type)==a::ASSET_OK,"native registration");
    }
    check(a::asset_register(server,r::mesh_file_asset_loader(mesh_settings),&c.mesh_type)==a::ASSET_OK&&
          a::asset_register(server,g::texture_asset_loader(tex_settings),&c.texture_type)==a::ASSET_OK,"mesh/texture loaders");
    const a::AssetKindBinding cpu{an::rig_asset_kind,c.rig_type,an::rig_asset_type_tag(),nullptr},
                              gpu{an::rig_asset_kind,c.palette_type,r::skin_palette_asset_type_tag(),nullptr};
    check(a::asset_kind_catalog_create(server,&cpu,1,sizeof(an::rig_asset_kind),&c.cpu)==a::ASSET_OK&&
          a::asset_kind_catalog_create(server,&gpu,1,sizeof(an::rig_asset_kind),&c.gpu)==a::ASSET_OK,
          "one portable kind, independent native projections");
    check(a::asset_request(server,c.mesh_type,"body.skmesh",0,&c.mesh)==a::ASSET_OK,"request real mesh from same source library");
    pump(server);
    c.world=e::ecs_create({32,24,32});c.hierarchy=s::hierarchy_create(32);
    e::EcsComponent dummy{};
    check(c.world&&c.hierarchy&&(!reverse||e::ecs_register(c.world,{0,1,e::ECS_ARCHETYPE},&dummy)==e::ECS_OK),"independent ECS IDs");
    s::SceneComponents scene{};
    check(s::scene_register(c.world,&scene)==e::ECS_OK&&r::render_register(c.world,scene,&c.render)==e::ECS_OK&&
          an::animation_register(c.world,&c.player_id)==e::ECS_OK&&
          e::ecs_register(c.world,an::rig_source_schema().storage,&c.source_id)==e::ECS_OK,"native ECS layouts");
    const db::Binding bindings[]{{&s::transform_schema(),scene.local},{&an::animation_player_schema(),c.player_id},
                                 {&an::rig_source_schema(),c.source_id}};
    c.database=db::database_create(c.world,bindings,3,4096);c.draft=db::draft_create(c.database);
    c.scratch=r::render_create(32,server,c.mesh_type,c.texture_type,{},32);
    const r::Camera3D camera{1,1,.1f,20};
    const r::DirectionalLight light{{1,1,1},{0,0,0}};
    check(c.database&&c.draft&&c.scratch&&e::ecs_spawn(c.world,{&c.render.camera,1},&c.camera)==e::ECS_OK&&
          e::ecs_set(c.world,c.camera,c.render.camera,&camera)==e::ECS_OK&&
          e::ecs_spawn(c.world,{&c.render.light,1},&c.light)==e::ECS_OK&&e::ecs_set(c.world,c.light,c.render.light,&light)==e::ECS_OK,
          "real rendering world");
    auto *camera_transform=static_cast<s::Transform *>(e::ecs_get(c.world,c.camera,scene.local));
    check(camera_transform,"camera transform");camera_transform->translation={0,0,3};
    return c;
}
void destroy(Consumer &c){
    r::render_destroy(c.scratch);db::draft_destroy(c.draft);db::database_destroy(c.database);
    s::hierarchy_destroy(c.hierarchy);e::ecs_destroy(c.world);
    a::asset_kind_catalog_destroy(c.cpu);a::asset_kind_catalog_destroy(c.gpu);a::asset_server_destroy(c.server);
}
an::AnimationPlayer *player(const Consumer &c){
    auto *v=static_cast<an::AnimationPlayer *>(e::ecs_get(c.world,c.actor,c.player_id));check(v,"native player");return v;
}
r::SkinRenderer *skin(const Consumer &c){
    auto *v=static_cast<r::SkinRenderer *>(e::ecs_get(c.world,c.actor,c.render.skin));check(v,"native skin");return v;
}
const an::RigSource &source(const Consumer &c){
    auto *v=static_cast<const an::RigSource *>(e::ecs_get_const(c.world,c.actor,c.source_id));check(v,"authored source");return *v;
}
void attach_mesh(Consumer &c){
    r::MeshRenderer mesh{};mesh.mesh=c.mesh;const r::SkinRenderer pose{};
    check(e::ecs_add(c.world,c.actor,c.render.mesh,&mesh)==e::ECS_OK&&e::ecs_add(c.world,c.actor,c.render.skin,&pose)==e::ECS_OK&&
          s::hierarchy_update(c.hierarchy,c.world,c.render.scene)==s::HIERARCHY_OK,"attach actual mesh and native derived pose");
}
void authored(Consumer &c,const char *path,uint64_t variant){
    an::RigSource next{};check(strlen(path)<sizeof(next.path),"bounded path");
    strcpy(next.path,path);next.variant=variant;
    check(e::ecs_set(c.world,c.actor,c.source_id,&next)==e::ECS_OK,"edit one source");
}
struct Pair {sc::AssetReferenceLease cpu{},gpu{};};
void request(const Consumer &c,Pair *pair){
    check(an::rig_source_request(c.cpu,source(c),c.rig_type,&pair->cpu).status==Status::ok&&
          r::skin_palette_source_request(c.gpu,source(c),c.palette_type,&pair->gpu).status==Status::ok,"same source two native requests");
}
void request_registry(const Consumer &c,Pair *pair){
    const auto *entry=sc::registry_find(c.database,an::rig_source_schema().key);
    const auto index=sc::registry_index(c.database,entry);
    check(index!=UINT32_MAX&&db::entity_asset_reference_request(c.database,c.actor,index,an::rig_source_path_field,c.cpu,
          source(c).variant,&pair->cpu,c.rig_type).status==Status::ok&&
          db::entity_asset_reference_request(c.database,c.actor,index,an::rig_source_path_field,c.gpu,
          source(c).variant,&pair->gpu,c.palette_type).status==Status::ok,"ECSDB direct resolution with two catalogs");
}
Status bind(const Consumer &c,const Pair &pair){
    return r::skin_source_bind(c.cpu,c.gpu,source(c),c.rig_type,pair.cpu,c.palette_type,pair.gpu,c.mesh,player(c),skin(c)).status;
}
void release(const Consumer &c,Pair *pair){
    check(sc::asset_reference_release(c.cpu,&pair->cpu)==a::ASSET_OK&&
          sc::asset_reference_release(c.gpu,&pair->gpu)==a::ASSET_OK,"exact typed release");
}
bool unchanged(const Consumer &c,const an::AnimationPlayer &p,const r::SkinRenderer &s){
    const auto &now=*player(c);const auto &pose=*skin(c);
    return same(now.rig,p.rig)&&now.time==p.time&&now.revision==p.revision&&now.clip==p.clip&&now.rate==p.rate&&
           now.ready==p.ready&&now.loop==p.loop&&now.playing==p.playing&&now.sample.frame0==p.sample.frame0&&
           now.sample.frame1==p.sample.frame1&&now.sample.fraction==p.sample.fraction&&same(pose.palette,s.palette)&&
           pose.frame_a==s.frame_a&&pose.frame_b==s.frame_b&&pose.mix==s.mix;
}
void capture(const char *prefix,const char *label,const uint8_t *pixels){
    if(!prefix)return;
    char path[512]{};const int n=snprintf(path,sizeof(path),"%s-%s.rgba",prefix,label);
    check(n>0&&size_t(n)<sizeof(path),"capture key");write_file(path,pixels,pixel_bytes);
}
void frame(const Consumer &c,g::RenderTarget &target,r::LitProgram &lit,int expected,uint8_t (&pixels)[pixel_bytes],
           const char *prefix,const char *label){
    const auto before=a::asset_stats(c.server);
    const auto scratch=r::render_stats(c.scratch).allocated_bytes;
    g::target_bind(&target);glViewport(0,0,side,side);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw(c.scratch,c.world,c.render,c.camera,c.light,lit,nullptr,&error)&&
          g::read_rgba({0,0,side,side},pixels,sizeof(pixels),&error)&&glGetError()==GL_NO_ERROR,"actual GPU palette framebuffer");
    const int xs[]{20,32,44};
    for(int x:xs){
        const auto *rgba=pixels+(31*side+x)*4;
        check((x==expected?rgba[0]>240:rgba[0]<5)&&rgba[1]<5&&rgba[2]<5,"actual weighted skin deformation pixel");
    }
    const auto stats=r::render_stats(c.scratch);const auto after=a::asset_stats(c.server);
    check(stats.draw_calls==1&&stats.submitted==1&&stats.triangles==1&&stats.mesh_lookups==1&&stats.palette_lookups==1&&
          stats.allocated_bytes==scratch&&before.requests==after.requests&&before.hits==after.hits&&before.metadata_bytes==after.metadata_bytes&&
          (before.pending||after.pending||before.payload_bytes==after.payload_bytes),"no path requests or render allocation growth");
    capture(prefix,label,pixels);
}
bool same_pose(const r::SkinRenderer &a,const r::SkinRenderer &b){
    return same(a.palette,b.palette)&&a.frame_a==b.frame_a&&a.frame_b==b.frame_b&&a.mix==b.mix;
}
void sample(const Consumer &c,double time,r::SkinReadPass &pass){
    auto *value=player(c);value->time=time;
    check(an::animation_read_update(&pass.rig,value,0),"native ECS player sampling");
    const auto *mesh=static_cast<const r::Mesh3D *>(a::asset_get(c.server,c.mesh,c.mesh_type));
    check(mesh&&r::skin_read_sample(&pass,*value,skin(c)->palette,mesh->skeleton,skin(c)),"shared actual pose projection");
}
void verify_glass_skin(Consumer &disk,g::RenderTarget &target,r::LitProgram &lit,uint8_t (&pixels)[pixel_bytes]){
    // Actual transparent GPU skinning must use the same animated palette but
    // must not write depth; no batching with other order-sensitive objects.
    a::AssetTypeId material_type{};a::AssetHandle glass{};
    check(a::asset_register(disk.server,r::pbr_material_asset_loader(),&material_type)==a::ASSET_OK,"glass material type");
    const auto material_size=r::pbr_material_asset_size();auto *material_bytes=malloc(material_size);
    r::PbrMaterialAsset descriptor{};descriptor.alpha_blend=true;descriptor.emissive[0]=1;
    check(material_bytes&&r::pbr_material_asset_encode(material_bytes,material_size,descriptor)&&
          a::asset_request_memory(disk.server,material_type,"glass",0,material_bytes,material_size,&glass)==a::ASSET_OK,"skinned glass descriptor");
    free(material_bytes);pump(disk.server);
    auto *glass_scratch=r::render_create(32,disk.server,disk.mesh_type,disk.texture_type,material_type,32);
    auto *glass_mesh=static_cast<r::MeshRenderer *>(e::ecs_get(disk.world,disk.actor,disk.render.mesh));
    check(glass_mesh&&glass_scratch,"skinned glass scratch");const auto original_mesh=*glass_mesh;
    auto *light_value=static_cast<r::DirectionalLight *>(e::ecs_get(disk.world,disk.light,disk.render.light));
    check(light_value,"skinned test light");const auto original_light=*light_value;
    *light_value={};glass_mesh->material=glass;glass_mesh->tint[3]=.5f;
    g::target_bind(&target);glViewport(0,0,side,side);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw(glass_scratch,disk.world,disk.render,disk.camera,disk.light,lit,nullptr,&error)&&
          g::read_rgba({0,0,side,side},pixels,sizeof(pixels),&error)&&
          r::render_stats(glass_scratch).submitted==1&&r::render_stats(glass_scratch).palette_lookups==1,"actual skinned alpha draw");
    const auto *glass_pixel=pixels+(31*side+20)*4;
    check(glass_pixel[0]>=126&&glass_pixel[0]<=129&&!glass_pixel[1]&&!glass_pixel[2]&&pixels[(31*side+44)*4]==0,
          "actual blended moving skin pixel");
    float glass_depth{};glReadPixels(20,31,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&glass_depth);
    check(glass_depth==1,"skinned transparency leaves depth unchanged");
    // Two separately sorted skinned entities share the same resident palette,
    // while singleton instance uploads preserve each pose and order.
    a::AssetHandle blue_glass{};material_bytes=malloc(material_size);
    descriptor.emissive[0]=0;descriptor.emissive[2]=1;
    check(material_bytes&&r::pbr_material_asset_encode(material_bytes,material_size,descriptor)&&
          a::asset_request_memory(disk.server,material_type,"blue-glass",0,material_bytes,material_size,&blue_glass)==a::ASSET_OK,"second skinned glass material");
    free(material_bytes);pump(disk.server);
    const auto second_pose=*skin(disk);auto second_mesh=*glass_mesh;second_mesh.material=blue_glass;
    e::EcsEntity other{};const e::EcsComponent render_types[]{disk.render.mesh,disk.render.skin};
    check(e::ecs_spawn(disk.world,{render_types,2},&other)==e::ECS_OK&&
          e::ecs_set(disk.world,other,disk.render.mesh,&second_mesh)==e::ECS_OK&&
          e::ecs_set(disk.world,other,disk.render.skin,&second_pose)==e::ECS_OK,"second skinned entity");
    s::Transform second_transform{};second_transform.translation.z=-.1f;
    check(e::ecs_set(disk.world,other,disk.render.scene.local,&second_transform)==e::ECS_OK&&
          s::hierarchy_update(disk.hierarchy,disk.world,disk.render.scene)==s::HIERARCHY_OK,"second glass behind");
    const auto read_two=[&](uint8_t red,uint8_t blue){
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        check(r::render_draw(glass_scratch,disk.world,disk.render,disk.camera,disk.light,lit,nullptr,&error)&&
              g::read_rgba({0,0,side,side},pixels,sizeof(pixels),&error),"two skinned blended draws");
        const auto stats=r::render_stats(glass_scratch);
        check(stats.submitted==2&&stats.draw_calls==2&&stats.palette_lookups==1,"shared skin palette, separate blend draws");
        const auto *color=pixels+(31*side+20)*4;
        check(abs(int(color[0])-red)<=1&&!color[1]&&abs(int(color[2])-blue)<=1,"skinned blend depth order");
    };
    read_two(128,64);second_transform.translation.z=.1f;
    check(e::ecs_set(disk.world,other,disk.render.scene.local,&second_transform)==e::ECS_OK&&
          s::hierarchy_update(disk.hierarchy,disk.world,disk.render.scene)==s::HIERARCHY_OK,"second glass in front");
    read_two(64,128);
    // Same shared material and palette, distinct animated pose and opacity;
    // compare one sorted instanced draw against the exact singleton sequence.
    second_mesh.material=glass;second_mesh.tint[3]=.25f;
    auto alternate_pose=second_pose;alternate_pose.frame_a=alternate_pose.frame_b=0;alternate_pose.mix=0;
    check(e::ecs_set(disk.world,other,disk.render.mesh,&second_mesh)==e::ECS_OK&&
          e::ecs_set(disk.world,other,disk.render.skin,&alternate_pose)==e::ECS_OK,"same-material independent pose");
    const r::View3D view{{0,0,3},{0,0,0},{0,1,0},1,1,.1f,20};
    const r::DirectionalLightParams dark_light{{0,0,1},{0,0,0},{0,0,0}};
    const r::RenderItem ordered[]{{disk.actor,{}},{other,{}}},reversed[]{{other,{}},{disk.actor,{}}};
    uint8_t separate[pixel_bytes]{};
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    for(const auto &item:ordered)check(r::render_draw_entities(glass_scratch,disk.world,disk.render,&item,1,view,dark_light,lit,&error),"single pose blend reference");
    check(g::read_rgba({0,0,side,side},separate,sizeof(separate),&error),"skin reference pixels");
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw_entities(glass_scratch,disk.world,disk.render,reversed,2,view,dark_light,lit,&error)&&
          r::render_stats(glass_scratch).submitted==2&&r::render_stats(glass_scratch).draw_calls==1&&
          r::render_stats(glass_scratch).appearance_instances==2&&g::read_rgba({0,0,side,side},pixels,sizeof(pixels),&error)&&
          !memcmp(separate,pixels,sizeof(separate)),"same material/palette preserves actual independent pose and alpha order");
    check(e::ecs_despawn(disk.world,other)==e::ECS_OK&&
          e::ecs_set(disk.world,disk.actor,disk.render.mesh,&original_mesh)==e::ECS_OK&&
          e::ecs_set(disk.world,disk.light,disk.render.light,&original_light)==e::ECS_OK&&
          s::hierarchy_update(disk.hierarchy,disk.world,disk.render.scene)==s::HIERARCHY_OK,"restore original skin scene");
    r::render_destroy(glass_scratch);
    check(a::asset_release(disk.server,glass)==a::ASSET_OK&&a::asset_release(disk.server,blue_glass)==a::ASSET_OK,"release glass materials");
}
void run(const char *prefix){
    p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"Typed skin",side,side,3,3,0,true,false},&we),we.message);
    char root[]="/tmp/vng-typed-skin-XXXXXX";check(mkdtemp(root),"fixture root");
    constexpr const char *names[]{"body.skmesh","motion.rig","swapped.rig","broken.rig","replacement.rig","content.vngpck"};
    char files[6][256]{};for(size_t i=0;i<6;++i)snprintf(files[i],sizeof(files[i]),"%s/%s",root,names[i]);
    uint8_t bind_wire[2*skeleton_fixture::record]{};skeleton_fixture::layout(bind_wire);
    const a::SkinnedMeshVertex vertices[]{
        {{{{-.18f,-.2f,0},{1,0,0},{0,0,1}},{0,0}},{0,1,0,0},{.25f,.75f,0,0}},
        {{{{.18f,-.2f,0},{1,0,0},{0,0,1}},{1,0}},{0,1,0,0},{.25f,.75f,0,0}},
        {{{{0,.2f,0},{1,0,0},{0,0,1}},{.5f,1}},{0,1,0,0},{.25f,.75f,0,0}}};
    const uint32_t indices[]{0,1,2};
    uint8_t mesh_wire[24+sizeof(bind_wire)+sizeof(vertices)+sizeof(indices)]{};
    check(a::skinned_mesh_asset_encode(mesh_wire,sizeof(mesh_wire),vertices,3,indices,3,2,{bind_wire,sizeof(bind_wire)}),"actual SKM2 mesh");
    uint8_t motion[skeleton_fixture::two_frame_bytes]{},swapped[sizeof(motion)]{},replacement[sizeof(motion)]{};
    skeleton_fixture::two_frame_rig(motion,.8f,-.8f);skeleton_fixture::two_frame_rig(swapped,.8f,-.8f,true);
    skeleton_fixture::two_frame_rig(replacement,-.8f,.8f);
    write_file(files[0],mesh_wire,sizeof(mesh_wire));write_file(files[1],motion,sizeof(motion));
    write_file(files[2],swapped,sizeof(swapped));write_file(files[3],motion,3);write_file(files[4],motion,sizeof(motion));
    const a::PackLimits limits{8,8192,192,8192,65536};
    check(a::asset_pack_write(root,files[5],names,5,limits).status==a::ASSET_OK,"immutable package");
    r::MeshAssetSettings mesh_settings{g::BufferUsage::immutable,true};
    g::TextureAssetSettings tex_settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    auto disk=consumer(a::asset_server_create({root,32,5,16,1,192,8192,1<<20,1024}),&mesh_settings,&tex_settings,false);
    auto pack=consumer(a::asset_server_create_packed({nullptr,32,4,16,1,192,8192,1<<20,1024},files[5],limits),&mesh_settings,&tex_settings,true);
    check(disk.rig_type.index!=pack.rig_type.index&&disk.player_id!=pack.player_id&&
          db::database_signature(disk.database)==db::database_signature(pack.database),"independent native IDs and shared portable schema");
    auto *lua=luaL_newstate();check(lua,"real Lua state");
    check(luaL_dostring(lua,"return {transform={},rig_source={path='motion.rig',variant=7},animation_player={clip=0,time=0,rate=1,loop=true,playing=false}}")==0&&
          db::draft_read_lua(disk.draft,lua,-1)&&db::draft_spawn(disk.draft,&disk.actor)==e::ECS_OK&&!player(disk)->rig.generation&&!player(disk)->ready,
          "Lua authored ECS data contains no native handle");
    Pair active{},remote{},candidate{};
    sc::AssetReferenceLease refused{};
    check(r::skin_palette_source_request(disk.gpu,source(disk),disk.rig_type,&refused).status==Status::type_mismatch&&
          an::rig_source_request(disk.cpu,source(disk),pack.rig_type,&refused).status==Status::type_mismatch,"wrong native type and owner");
    attach_mesh(disk);request(disk,&active);pump(disk.server);check(bind(disk,active)==Status::ok,"actual native rig/palette link");
    // Runtime renderer components are deliberately not in the portable binding.
    uint8_t wire[1024]{},again[1024]{};size_t written{},roundtrip{};
    check(db::entity_encode(disk.database,disk.actor,wire,sizeof(wire),&written)&&
          db::draft_decode(pack.draft,wire,written)&&db::draft_spawn(pack.draft,&pack.actor)==e::ECS_OK&&!player(pack)->rig.generation&&!player(pack)->ready,
          "actual ECSDB portable wire");
    attach_mesh(pack);request_registry(pack,&remote);pump(pack.server);check(bind(pack,remote)==Status::ok&&
          db::entity_encode(pack.database,pack.actor,again,sizeof(again),&roundtrip)&&written==roundtrip&&!memcmp(wire,again,written),
          "same authored wire, independent package GPU/CPU resources");
    g::RenderTarget target{};r::LitProgram lit{};
    check(g::target_create(&target,side,side,true,true,g::TextureFilter::nearest,&error)&&r::lit_program_create(&lit,&error),"native target");
    uint8_t pixels[pixel_bytes]{},reference[pixel_bytes]{};
    frame(disk,target,lit,44,reference,prefix,"disk-right");frame(pack,target,lit,44,pixels,prefix,"pack-right");
    check(!memcmp(reference,pixels,pixel_bytes),"full disk/pack frame equality");
    r::SkinReadPass read{};
    check(r::skin_read_begin(&read,disk.server,disk.rig_type,disk.palette_type),"fixed native read pass");
    sample(disk,.25,read);frame(disk,target,lit,32,pixels,prefix,"center");
    sample(disk,.5,read);frame(disk,target,lit,20,reference,prefix,"left");
    check(read.rig.lookups==1&&read.palette.lookups==1,"same actual resources resolved once for update and projection");
    verify_glass_skin(disk,target,lit,pixels);
    const auto old=*player(disk);const auto old_skin=*skin(disk);
    authored(disk,names[3],7);request(disk,&candidate);
    check(bind(disk,candidate)==Status::waiting&&unchanged(disk,old,old_skin),"pending preserves both active native components");
    frame(disk,target,lit,20,pixels,prefix,"pending");check(!memcmp(reference,pixels,pixel_bytes),"pending same pixels");
    pump(disk.server);check(bind(disk,candidate)==Status::load_failed&&unchanged(disk,old,old_skin),"malformed rig preserves pair");
    release(disk,&candidate);
    authored(disk,names[2],7);request(disk,&candidate);pump(disk.server);
    check(bind(disk,candidate)==Status::incompatible_payload&&unchanged(disk,old,old_skin),"same joint count but incompatible ordered layout");
    frame(disk,target,lit,20,pixels,prefix,"wrong-layout");check(!memcmp(reference,pixels,pixel_bytes),"rejected layout same pixels");
    release(disk,&candidate);
    // Two individually valid decodes of the same key with the same layout
    // and timing, but different matrix bytes. The old active pair is distinct.
    authored(disk,names[4],7);
    check(an::rig_source_request(disk.cpu,source(disk),disk.rig_type,&candidate.cpu).status==Status::ok,"load first revision");
    pump(disk.server);write_file(files[4],replacement,sizeof(replacement));
    check(r::skin_palette_source_request(disk.gpu,source(disk),disk.palette_type,&candidate.gpu).status==Status::ok,"load second revision");
    pump(disk.server);check(bind(disk,candidate)==Status::incompatible_payload&&unchanged(disk,old,old_skin),"same-layout mismatched source fingerprint rejected");
    frame(disk,target,lit,20,pixels,prefix,"mixed-revision");check(!memcmp(reference,pixels,pixel_bytes),"rejected mixed revision same pixels");
    release(disk,&candidate);
    authored(disk,names[4],8);request(disk,&candidate);pump(disk.server);
    auto invalid=old;invalid.clip=99;auto untouched=old_skin;
    check(r::skin_source_bind(disk.cpu,disk.gpu,source(disk),disk.rig_type,candidate.cpu,disk.palette_type,candidate.gpu,
          disk.mesh,&invalid,&untouched).status==Status::incompatible_payload&&same(invalid.rig,old.rig)&&same(untouched.palette,old_skin.palette),"invalid clip no publication");
    check(r::skin_source_bind(pack.cpu,disk.gpu,source(disk),pack.rig_type,candidate.cpu,disk.palette_type,candidate.gpu,
          disk.mesh,player(disk),skin(disk)).status==Status::type_mismatch&&unchanged(disk,old,old_skin),
          "same source from foreign CPU catalog refused");
    check(r::skin_source_bind(disk.cpu,disk.gpu,source(disk),disk.rig_type,candidate.cpu,disk.palette_type,candidate.gpu,
          candidate.gpu.handle,player(disk),skin(disk)).status==Status::type_mismatch&&unchanged(disk,old,old_skin),
          "palette is not a mesh");
    check(bind(disk,candidate)==Status::ok,"replacement pair published");
    // Independently resident rig/palette pairs, alternated in arbitrary order.
    // The animation update and subsequent projection reuse the same rig.
    const auto *mesh=static_cast<const r::Mesh3D *>(a::asset_get(disk.server,disk.mesh,disk.mesh_type));
    check(mesh,"actual resident mesh");const auto layout=mesh->skeleton;
    const an::AnimationPlayer states[]{old,*player(disk)};
    const a::AssetHandle palettes[]{active.gpu.handle,candidate.gpu.handle};
    r::SkinReadPass mixed{};
    check(r::skin_read_begin(&mixed,disk.server,disk.rig_type,disk.palette_type),"mixed read pass");
    uint32_t rng=0x9e3779b9u,changes=0,last=UINT32_MAX;
    for(uint32_t n=0;n<512;++n){
        rng=rng*1664525u+1013904223u;const auto index=(rng>>16)&1u;
        if(index!=last){++changes;last=index;}
        auto cached=states[index],plain=cached;
        cached.time=plain.time=double(rng&255)/256;
        cached.rate=plain.rate=n&1?1.f:-1.f;
        r::SkinRenderer a{},b{};
        check(an::animation_read_update(&mixed.rig,&cached,.03125)&&an::animation_player_update(&plain,disk.server,disk.rig_type,.03125)&&
              r::skin_read_sample(&mixed,cached,palettes[index],layout,&a)&&
              r::skin_renderer_sample(disk.server,disk.rig_type,plain,palettes[index],layout,&b)&&
              cached.time==plain.time&&cached.revision==plain.revision&&same_pose(a,b),"cached/uncached actual mixed samples equal");
    }
    check(mixed.rig.lookups==changes&&mixed.palette.lookups==changes,"one exact resolution per contiguous actual pair");
    r::SkinRenderer staged=old_skin;
    check(!r::skin_read_sample(&mixed,old,candidate.gpu.handle,layout,&staged)&&same_pose(staged,old_skin)&&
          !r::skin_read_sample(&mixed,old,remote.gpu.handle,layout,&staged)&&same_pose(staged,old_skin)&&
          r::skin_read_sample(&mixed,old,active.gpu.handle,layout,&staged),"mixed fingerprint/foreign native identity refusal");
    release(disk,&active);
    check(!r::skin_read_sample(&mixed,old,palettes[0],layout,&staged)&&same_pose(staged,old_skin),
          "released cached CPU/GPU pair cannot be reused");
    active=candidate;candidate={};
    frame(disk,target,lit,44,pixels,prefix,"replacement");
    frame(pack,target,lit,44,reference,prefix,"pack-immutable");check(!memcmp(reference,pixels,pixel_bytes),"replacement sample matches original expected geometry");
    constexpr unsigned count=128;Pair shared[count]{};
    const auto resident=a::asset_stats(disk.server);
    for(auto &pair:shared){request(disk,&pair);check(same(pair.cpu.handle,active.cpu.handle)&&same(pair.gpu.handle,active.gpu.handle),"shared pair");}
    a::AssetInfo ci{},gi{};
    check(a::asset_info(disk.server,active.cpu.handle,&ci)==a::ASSET_OK&&a::asset_info(disk.server,active.gpu.handle,&gi)==a::ASSET_OK&&
          ci.references==count+1&&gi.references==count+1&&a::asset_stats(disk.server).payload_bytes==resident.payload_bytes,"shared resident pair no per-player payload");
    printf("Shared pair: %zu -> %zu bytes, refs %u/%u, hot player/skin %zu/%zu B, cold source %zu B\n",
           resident.payload_bytes,a::asset_stats(disk.server).payload_bytes,ci.references,gi.references,sizeof(an::AnimationPlayer),sizeof(r::SkinRenderer),sizeof(an::RigSource));
    for(auto &pair:shared)release(disk,&pair);
    // In-place CPU reload invalidates player revision, then even after resample
    // a different source fingerprint cannot drive the old GPU projection.
    r::SkinReadPass reload{};
    check(r::skin_read_begin(&reload,disk.server,disk.rig_type,disk.palette_type)&&
          r::skin_read_sample(&reload,*player(disk),active.gpu.handle,layout,skin(disk))&&reload.rig.lookups==1&&reload.palette.lookups==1,
          "prime actual reload pass");
    const auto prior=*skin(disk);
    write_file(files[4],motion,sizeof(motion));check(a::asset_reload(disk.server,active.cpu.handle)==a::ASSET_OK,"CPU reload");
    check(r::skin_read_sample(&reload,*player(disk),active.gpu.handle,layout,skin(disk))&&same_pose(*skin(disk),prior)&&
          reload.rig.lookups==1&&reload.palette.lookups==1,"pending reload retains old ready views");
    pump(disk.server);check(!r::skin_read_sample(&reload,*player(disk),active.gpu.handle,layout,skin(disk))&&
          same_pose(*skin(disk),prior)&&reload.rig.lookups==2&&reload.palette.lookups==1&&
          !an::animation_player_rig(*player(disk),disk.server,disk.rig_type)&&
          bind(disk,active)==Status::incompatible_payload,"mixed in-place reload refuses publication");
    auto resampled=*player(disk);
    check(an::animation_read_update(&reload.rig,&resampled,0)&&
          !r::skin_read_sample(&reload,resampled,active.gpu.handle,layout,skin(disk))&&same_pose(*skin(disk),prior)&&
          reload.rig.lookups==2&&reload.palette.lookups==2,"current CPU sample still incompatible with stale GPU source");
    check(a::asset_reload(disk.server,active.gpu.handle)==a::ASSET_OK,"GPU reload");pump(disk.server);
    check(bind(disk,active)==Status::ok&&r::skin_read_sample(&reload,*player(disk),active.gpu.handle,layout,skin(disk))&&
          reload.rig.lookups==3&&reload.palette.lookups==3,"both matching revisions rebind before draw");
    frame(disk,target,lit,20,reference,prefix,"reloaded");
    // A malformed same-handle reload cannot replace either resident payload.
    write_file(files[4],motion,3);check(a::asset_reload(disk.server,active.cpu.handle)==a::ASSET_OK&&
          a::asset_reload(disk.server,active.gpu.handle)==a::ASSET_OK,"failed reload candidates");
    pump(disk.server);check(bind(disk,active)==Status::ok&&
          r::skin_read_sample(&reload,*player(disk),active.gpu.handle,layout,skin(disk))&&reload.rig.lookups==3&&reload.palette.lookups==3,
          "failed reload preserves matching old pair and cached ready views");
    frame(disk,target,lit,20,pixels,prefix,"failed-reload");
    check(!memcmp(reference,pixels,pixel_bytes),"failed reload frame unchanged");
    check(e::ecs_despawn(disk.world,disk.actor)==e::ECS_OK&&e::ecs_despawn(pack.world,pack.actor)==e::ECS_OK,"remove borrowers");
    release(disk,&active);release(pack,&remote);
    check(a::asset_release(disk.server,disk.mesh)==a::ASSET_OK&&a::asset_release(pack.server,pack.mesh)==a::ASSET_OK&&
          !a::asset_stats(disk.server).payload_bytes&&!a::asset_stats(pack.server).payload_bytes,"all resources reclaimed");
    printf("Read pass: shared 1/1, mixed %u/%u of 512, reload epochs %u/%u\n",changes,changes,reload.rig.lookups,reload.palette.lookups);
    printf("Typed skin: %s; Lua -> %zu portable bytes -> two native registries, 128 shared pairs and real framebuffer PASS\n",
           g::render_device_name(),written);
    lua_close(lua);g::target_destroy(&target);r::lit_program_destroy(&lit);destroy(disk);destroy(pack);p::window_close(&window);
    for(const auto &file:files)unlink(file);
    check(!rmdir(root),"remove fixture root");
}
}
int main(int argc,char **argv){if(argc>2)return 2;run(argc==2?argv[1]:nullptr);}
