#include "veingine/level/asset_reference.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace l=veingine::level;
namespace r=veingine::renderer3d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
namespace {
constexpr int side=128;
constexpr size_t pixels_bytes=size_t(side)*side*4;
using Status=s::AssetReferenceStatus;
g::RenderError error{};
void check(bool ok,const char *label){
    if(!ok){fprintf(stderr,"Level resource render: %s (%s)\n",label,error.message);exit(1);}
}
void write_file(const char *path,const char *data){
    FILE *f=fopen(path,"wb");
    const auto len=strlen(data);
    check(f&&fwrite(data,1,len,f)==len&&!fclose(f),"write geometry fixture");
}
void pump(a::AssetServer *server){
    const auto deadline=SDL_GetTicks()+3000;
    while(a::asset_stats(server).pending&&SDL_GetTicks()<deadline){
        a::asset_pump(server,4);SDL_Delay(1);
    }
    check(!a::asset_stats(server).pending,"native GPU finalize completed");
}
struct Consumer{
    a::AssetServer *server;
    a::AssetKindCatalog *kinds;
    a::AssetTypeId mesh,texture;
    r::RenderScratch *scratch;
};
Consumer consumer(a::AssetServer *server,r::MeshAssetSettings *mesh_settings,g::TextureAssetSettings *texture_settings){
    Consumer c{};c.server=server;
    check(server&&a::asset_register(server,r::mesh_file_asset_loader(mesh_settings),&c.mesh)==a::ASSET_OK&&
          a::asset_register(server,g::texture_asset_loader(texture_settings),&c.texture)==a::ASSET_OK,
          "actual native GPU registry");
    const a::AssetKindBinding b{a::mesh_asset_kind,c.mesh,r::mesh_asset_type_tag(),mesh_settings};
    check(a::asset_kind_catalog_create(server,&b,1,sizeof(a::mesh_asset_kind),&c.kinds)==a::ASSET_OK&&
          (c.scratch=r::render_create(1,server,c.mesh,c.texture)),"typed catalog and native renderer");
    return c;
}
void destroy(Consumer &c){
    r::render_destroy(c.scratch);a::asset_kind_catalog_destroy(c.kinds);a::asset_server_destroy(c.server);
}
void publish(l::Document *doc,l::ObjectId id,const r::RenderComponents &ids,
             const Consumer &c,const s::AssetReferenceLease &lease){
    check(l::document_asset_reference_ready(doc,id,l::document_mesh_asset_field(),c.kinds,0,lease,nullptr,c.mesh).status==Status::ok,
          "only exact current ready authored asset may publish");
    e::EcsEntity entity{};auto *world=l::document_world(doc);
    check(l::document_entity(doc,id,&entity),"current stable ID resolves");
    r::MeshRenderer mesh{};mesh.mesh=lease.handle;
    const auto result=e::ecs_has(world,entity,ids.mesh)?e::ecs_set(world,entity,ids.mesh,&mesh):
                                                     e::ecs_add(world,entity,ids.mesh,&mesh);
    check(result==e::ECS_OK,"publish derived mesh renderer without authoring");
}
void frame(l::Document *doc,l::ObjectId id,const r::RenderComponents &ids,
           const Consumer &c,const r::LitProgram &program,const g::RenderTarget &target,uint8_t *pixels){
    e::EcsEntity entity{};check(l::document_entity(doc,id,&entity),"render stable object");
    const r::RenderItem item{entity,{}};
    constexpr r::View3D view{{0,0,3},{0,0,0},{0,1,0},1,1,.1f,20};
    const r::DirectionalLightParams lighting{{0,0,1},{0,0,0},{1,1,1}};
    const auto assets_before=a::asset_stats(c.server);
    const auto scratch_before=r::render_stats(c.scratch).allocated_bytes;
    g::target_bind(&target);glViewport(0,0,side,side);glEnable(GL_DEPTH_TEST);
    glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw_entities(c.scratch,l::document_world(doc),ids,&item,1,view,lighting,program,&error)&&
          g::read_rgba({0,0,side,side},pixels,pixels_bytes,&error)&&glGetError()==GL_NO_ERROR,
          "actual renderer3d ECS draw and readback");
    const auto stats=r::render_stats(c.scratch);
    check(stats.submitted==1&&stats.draw_calls==1&&stats.triangles==1&&!stats.unavailable,
          "one real triangle draw from resident level asset");
    const auto assets_after=a::asset_stats(c.server);
    // A worker can allocate/deallocate decoding payload while this draw is
    // running. Do not equate asynchronous worker memory with draw growth.
    // On idle servers the resident payload must remain byte-identical.
    const bool idle=!assets_before.pending&&!assets_after.pending;
    if(stats.allocated_bytes!=scratch_before||assets_before.requests!=assets_after.requests||
       assets_before.hits!=assets_after.hits||assets_before.metadata_bytes!=assets_after.metadata_bytes||
       (idle&&assets_before.payload_bytes!=assets_after.payload_bytes)){
        fprintf(stderr,"draw storage check: scratch %zu/%zu requests %llu/%llu hits %llu/%llu "
                "metadata %zu/%zu payload %zu/%zu pending %u/%u\n",
                scratch_before,stats.allocated_bytes,
                (unsigned long long)assets_before.requests,(unsigned long long)assets_after.requests,
                (unsigned long long)assets_before.hits,(unsigned long long)assets_after.hits,
                assets_before.metadata_bytes,assets_after.metadata_bytes,
                assets_before.payload_bytes,assets_after.payload_bytes,assets_before.pending,assets_after.pending);
        check(false,"draw must not request assets or grow resident/scratch storage");
    }
}
void coverage(const uint8_t *pixels,uint32_t *left,uint32_t *right){
    *left=*right=0;
    for(int y=0;y<side;++y)for(int x=0;x<side;++x){
        const auto *v=pixels+(size_t(y)*side+x)*4;
        if(v[0]>128&&v[1]>128&&v[2]>128)++(x<side/2?*left:*right);
    }
}
void capture(const char *prefix,const char *suffix,const uint8_t *pixels){
    if(!prefix)return;
    char path[1024];const int n=snprintf(path,sizeof(path),"%s-%s.rgba",prefix,suffix);
    check(n>0&&size_t(n)<sizeof(path),"capture key length");
    FILE *f=fopen(path,"wb");check(f&&fwrite(pixels,1,pixels_bytes,f)==pixels_bytes&&!fclose(f),"capture actual framebuffer");
}
bool same(const uint8_t *a,const uint8_t *b){return !memcmp(a,b,pixels_bytes);}
constexpr char left_obj[]="v -1.2 -0.5 0\nv -0.2 -0.5 0\nv -0.7 0.6 0\nf 1 2 3\n";
constexpr char right_obj[]="v 0.2 -0.5 0\nv 1.2 -0.5 0\nv 0.7 0.6 0\nf 1 2 3\n";
void run(const char *prefix){
    p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"Level asset rendering",side,side,3,3,0,true,false},&we),we.message);
    char root[]="/tmp/vng-level-gpu-XXXXXX";check(mkdtemp(root),"fixture root");
    constexpr const char *names[]{"left.obj","right.obj","invalid.obj","mesh.vngpck","scene.level"};
    char files[5][256]{};
    for(size_t i=0;i<5;++i)snprintf(files[i],sizeof(files[i]),"%s/%s",root,names[i]);
    write_file(files[0],left_obj);write_file(files[1],right_obj);write_file(files[2],"malformed");
    const a::PackLimits limits{8,4096,192,4096,65536};
    check(a::asset_pack_write(root,files[3],names,3,limits).status==a::ASSET_OK,"actual immutable pack");
    r::MeshAssetSettings disk_settings{g::BufferUsage::immutable},pack_settings{g::BufferUsage::immutable};
    g::TextureAssetSettings texture_settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    auto disk=consumer(a::asset_server_create({root,16,2,8,1,192,4096,65536,1024}),&disk_settings,&texture_settings);
    auto pack=consumer(a::asset_server_create_packed({nullptr,16,2,8,1,192,4096,65536,1024},files[3],limits),&pack_settings,&texture_settings);
    auto *doc=l::document_create(4,8,0,r::runtime_component_count,8);
    l::Object object{};strcpy(object.name,"Fixture");strcpy(object.mesh,names[0]);
    l::ObjectId id{};r::RenderComponents ids{};
    check(doc&&l::document_add(doc,object,&id)&&
          r::render_register(l::document_world(doc),l::document_scene(doc),&ids)==e::ECS_OK,"authored ECS scene");
    const auto field=l::document_mesh_asset_field();
    s::AssetReferenceLease active{},candidate{},packed{};
    check(l::document_asset_reference_request(doc,id,field,disk.kinds,0,&active,disk.mesh).status==Status::ok&&
          l::document_asset_reference_request(doc,id,field,pack.kinds,0,&packed,pack.mesh).status==Status::ok,
          "native typed disk and pack GPU requests");
    pump(disk.server);pump(pack.server);
    r::LitProgram program{};g::RenderTarget target{};
    check(r::lit_program_create(&program,&error)&&g::target_create(&target,side,side,true,true,g::TextureFilter::nearest,&error),
          "real native program and target");
    uint8_t left[pixels_bytes]{},right[pixels_bytes]{},actual[pixels_bytes]{};
    uint32_t ll{},lr{},rl{},rr{};
    publish(doc,id,ids,disk,active);frame(doc,id,ids,disk,program,target,left);coverage(left,&ll,&lr);
    check(ll>200&&!lr,"actual left triangle coverage");capture(prefix,"left",left);
    publish(doc,id,ids,pack,packed);frame(doc,id,ids,pack,program,target,actual);
    check(same(left,actual),"independent packed GPU mesh identical pixels");
    publish(doc,id,ids,disk,active);
    check(s::asset_reference_release(pack.kinds,&packed)==a::ASSET_OK&&
          l::document_property_set(doc,id,field.schema,field.property,names[1])&&
          l::document_asset_reference_request(doc,id,field,disk.kinds,0,&candidate,disk.mesh).status==Status::ok&&
          l::document_asset_reference_ready(doc,id,field,disk.kinds,0,candidate).status==Status::waiting,
          "new typed candidate waiting; prior native consumer untouched");
    frame(doc,id,ids,disk,program,target,actual);check(same(left,actual),"pending replacement retains exact prior frame");
    pump(disk.server);publish(doc,id,ids,disk,candidate);
    check(s::asset_reference_release(disk.kinds,&active)==a::ASSET_OK,"release old after publication");
    active=candidate;candidate={};
    frame(doc,id,ids,disk,program,target,right);coverage(right,&rl,&rr);
    check(rr>200&&!rl&&ll==rr,"actual right triangle coverage");capture(prefix,"right",right);
    check(l::document_property_set(doc,id,field.schema,field.property,names[2])&&
          l::document_asset_reference_request(doc,id,field,disk.kinds,0,&candidate,disk.mesh).status==Status::ok,
          "bad authored candidate");
    pump(disk.server);
    check(l::document_asset_reference_ready(doc,id,field,disk.kinds,0,candidate).status==Status::load_failed&&
          s::asset_reference_release(disk.kinds,&candidate)==a::ASSET_OK,"bad decode rejects publication");
    frame(doc,id,ids,disk,program,target,actual);check(same(right,actual),"failed candidate retains exact prior frame");
    check(l::document_undo(doc)&&l::document_asset_reference_ready(doc,id,field,disk.kinds,0,active).status==Status::ok&&
          l::document_asset_reference_request(doc,id,field,pack.kinds,0,&packed,pack.mesh).status==Status::ok,
          "restored current asset and new independent package lease");
    pump(pack.server);
    const auto before=l::document_revision(doc);
    check(l::document_save(doc,files[4]),"save authored scene");
    write_file(files[1],left_obj);
    check(a::asset_reload(disk.server,active.handle)==a::ASSET_OK&&
          l::document_asset_reference_ready(doc,id,field,disk.kinds,0,active).status==Status::ok,
          "same-handle reload keeps published revision");
    frame(doc,id,ids,disk,program,target,actual);check(same(right,actual),"old GPU payload before reload finalizes");
    pump(disk.server);frame(doc,id,ids,disk,program,target,actual);
    check(same(left,actual)&&l::document_revision(doc)==before,"new native revision without authored mutation");
    capture(prefix,"reload",actual);
    publish(doc,id,ids,pack,packed);frame(doc,id,ids,pack,program,target,actual);
    check(same(right,actual),"mounted original geometry immutable");capture(prefix,"pack",actual);
    const auto generation=l::document_world_generation(doc);
    check(l::document_load(doc,files[4])&&l::document_world_generation(doc)!=generation,
          "loaded scene uses a new ECS world");
    ids={};check(r::render_register(l::document_world(doc),l::document_scene(doc),&ids)==e::ECS_OK,"rebind runtime IDs after load");
    publish(doc,id,ids,disk,active);frame(doc,id,ids,disk,program,target,actual);
    check(same(left,actual),"portable save re-resolves actual ready native mesh");
    l::document_destroy(doc);
    check(s::asset_reference_release(disk.kinds,&active)==a::ASSET_OK&&s::asset_reference_release(pack.kinds,&packed)==a::ASSET_OK&&
          !a::asset_stats(disk.server).payload_bytes&&!a::asset_stats(pack.server).payload_bytes,"native strong leases reclaimed");
    printf("Level GPU: %s, coverage L/R %u/%u -> %u/%u, disk/pack same pixels; pending/failed/reload/save all verified\n",
           g::render_device_name(),ll,lr,rl,rr);
    g::target_destroy(&target);r::lit_program_destroy(&program);destroy(disk);destroy(pack);p::window_close(&window);
    for(const auto &file:files)unlink(file);
    check(!rmdir(root),"remove fixture root");
}
}
int main(int argc,char **argv){if(argc>2)return 2;run(argc==2?argv[1]:nullptr);}
