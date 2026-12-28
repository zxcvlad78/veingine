#include "veingine/renderer3d/components.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/scene/visibility.hpp"
#include <GL/glew.h>
#include "veingine/renderer3d/point_light_schema.hpp"
#include "veingine/scene/schema.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/ecsdb/lua.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <luajit.h>
}
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <float.h>
#include <string.h>
namespace r=veingine::renderer3d;
namespace s=veingine::scene;
namespace e=veingine::ecs;
namespace db=veingine::ecsdb;
namespace sc=veingine::schema;
namespace a=veingine::assets;
namespace g=veingine::graphics;
namespace p=veingine::platform;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Point authoring: %s\n",label);exit(1);}}
struct World {e::EcsWorld *ecs{};s::SceneComponents scene{};r::RenderComponents render{};db::Database *catalog{};db::Draft *draft{};};
static World create(bool shift){
    World out{};
    out.ecs=e::ecs_create({16,s::scene_component_count+r::runtime_component_count+uint32_t(shift),16});
    e::EcsComponent dummy{};
    check(out.ecs&&(!shift||e::ecs_register(out.ecs,{0,1,e::ECS_SPARSE},&dummy)==e::ECS_OK)&&
          s::scene_register(out.ecs,&out.scene)==e::ECS_OK&&r::render_register(out.ecs,out.scene,&out.render)==e::ECS_OK,"runtime registration");
    const db::Binding bindings[]{{&s::transform_schema(),out.scene.local},{&r::point_light_schema(),out.render.point_light}};
    out.catalog=db::database_create(out.ecs,bindings,2,1024);out.draft=db::draft_create(out.catalog);
    check(out.catalog&&out.draft,"bind to actual native component IDs");
    return out;
}
static void destroy(World &w){db::draft_destroy(w.draft);db::database_destroy(w.catalog);e::ecs_destroy(w.ecs);}
static const r::PointLight &light(const World &w,e::EcsEntity ent){
    const auto *value=static_cast<const r::PointLight *>(e::ecs_get_const(w.ecs,ent,w.render.point_light));
    check(value&&r::point_light_valid(*value),"native sparse point value");return *value;
}
static bool read(lua_State *lua,db::Draft *draft,const char *text,db::DraftDiagnostic *diag=nullptr){
    lua_settop(lua,0);check(luaL_dostring(lua,text)==0,"Lua chunk");return db::draft_read_lua(draft,lua,-1,diag);
}
// A real native scene consumer of the same Lua/portable schema. This is a
// controlled lighting example, not Veinbash content or a full editor.
static void actual_scene(lua_State *lua,const char *capture_prefix){
    constexpr int width=128;
    g::RenderError error{};p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"Authored local lighting",width,width,3,3,0,true,false},&we),we.message);
    World w=create(false);auto *hierarchy=s::hierarchy_create(16);
    const char *warm="return {transform={['position.x']=-.65,['position.z']=.55},point_light={['intensity.r']=.7,['intensity.g']=.18,['intensity.b']=.02,range=1.1,source_radius=.2}}";
    const char *cold="return {transform={['position.x']=.65,['position.z']=.55},point_light={['intensity.r']=.03,['intensity.g']=.35,['intensity.b']=.7,range=1.1,source_radius=.2}}";
    // Authoring side has no runtime world or local ECS IDs. The consumer
    // restores the portable composition into its actual registered scene.
    const sc::Schema *descriptors[]{&s::transform_schema(),&r::point_light_schema()};
    auto *catalog=db::database_catalog(descriptors,2,1024);auto *authored_draft=db::draft_create(catalog);
    check(catalog&&authored_draft&&db::database_signature(catalog)==db::database_signature(w.catalog),"unbound authored catalog");
    const auto authored=[&](const char *text){
        uint8_t bytes[128]{};size_t written{};
        check(read(lua,authored_draft,text)&&db::draft_encode(authored_draft,bytes,sizeof(bytes),&written)&&
              db::draft_decode(w.draft,bytes,written),"scene Lua authored source through portable ECSDB bytes");
        e::EcsEntity ent{};check(db::draft_spawn(w.draft,&ent)==e::ECS_OK,"publish authored source");return ent;
    };
    const auto warm_ent=authored(warm),cold_ent=authored(cold);
    auto *server=a::asset_server_create({nullptr,8,3,4,1,128,4096,65536,256});
    r::MeshAssetSettings ms{g::BufferUsage::immutable};
    g::TextureAssetSettings ts{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    a::AssetTypeId mesh_type{},tex_type{},material_type{};
    check(server&&hierarchy&&a::asset_register(server,r::mesh_asset_loader(&ms),&mesh_type)==a::ASSET_OK&&
          a::asset_register(server,g::texture_asset_loader(&ts),&tex_type)==a::ASSET_OK&&
          a::asset_register(server,r::pbr_material_asset_loader(),&material_type)==a::ASSET_OK,"actual typed render assets");
    const auto request=[&](a::AssetTypeId type,const char *name,const void *bytes,size_t size){
        a::AssetHandle h{};check(a::asset_request_memory(server,type,name,0,bytes,size,&h)==a::ASSET_OK,"asset request");
        const auto start=SDL_GetTicks();
        while(SDL_GetTicks()-start<3000){
            a::asset_pump(server,4);a::AssetInfo info{};
            check(a::asset_info(server,h,&info)==a::ASSET_OK,"asset info");
            if(!info.pending){check(info.state==a::ASSET_READY,"asset ready");return h;}
            SDL_Delay(1);
        }
        check(false,"asset timeout");return h;
    };
    const a::MeshVertex vertices[]{
        {{-1,-1,0},{.7f,.7f,.7f},{0,0,1}},{{1,-1,0},{.7f,.7f,.7f},{0,0,1}},{{1,1,0},{.7f,.7f,.7f},{0,0,1}},
        {{-1,-1,0},{.7f,.7f,.7f},{0,0,1}},{{1,1,0},{.7f,.7f,.7f},{0,0,1}},{{-1,1,0},{.7f,.7f,.7f},{0,0,1}}};
    const size_t mesh_size=a::mesh_asset_size(6,1,0,false),material_size=r::pbr_material_asset_size();
    auto *mesh_bytes=static_cast<uint8_t *>(malloc(mesh_size));
    auto *material_bytes=static_cast<uint8_t *>(malloc(material_size));
    r::PbrMaterialAsset descriptor{};descriptor.roughness=.65f;
    check(mesh_bytes&&material_bytes&&a::mesh_asset_encode(mesh_bytes,mesh_size,vertices,6,1,nullptr,0,false)&&
          r::pbr_material_asset_encode(material_bytes,material_size,descriptor),"native material/mesh wire");
    const auto mesh=request(mesh_type,"scene/receiver.mesh",mesh_bytes,mesh_size);
    const auto material=request(material_type,"scene/receiver.mat",material_bytes,material_size);
    free(mesh_bytes);free(material_bytes);
    const auto spawn_native=[&](e::EcsComponent component,const void *data,s::Vec3 position){
        e::EcsEntity ent{};s::Transform local{};local.translation=position;
        check(e::ecs_spawn(w.ecs,{&component,1},&ent)==e::ECS_OK&&e::ecs_set(w.ecs,ent,component,data)==e::ECS_OK&&
              e::ecs_set(w.ecs,ent,w.scene.local,&local)==e::ECS_OK,"native scene entity");return ent;
    };
    r::MeshRenderer receiver{};receiver.mesh=mesh;receiver.material=material;
    spawn_native(w.render.mesh,&receiver,{0,0,0});
    const r::Camera3D camera{1,1,.1f,20,2};
    const r::DirectionalLight sun{{0,0,0},{.015f,.015f,.015f}};
    const auto cam=spawn_native(w.render.camera,&camera,{0,0,3}),light_ent=spawn_native(w.render.light,&sun,{0,0,0});
    // Example budget is explicit and exactly the authored source count.
    constexpr uint32_t source_budget=2;
    auto *scratch=r::render_create(4,server,mesh_type,tex_type,material_type,0,0,source_budget);
    r::LitProgram shader{};g::RenderTarget target{};
    check(scratch&&r::lit_program_create(&shader,&error,source_budget)&&
          g::target_create(&target,width,width,true,true,g::TextureFilter::nearest,&error),"actual render pass");
    uint8_t left[4]{},right[4]{};unsigned capture_index=0;
    const auto capture=[&](uint32_t lights,const char *label){
        check(s::hierarchy_update(hierarchy,w.ecs,w.scene)==s::HIERARCHY_OK,"actual scene hierarchy");
        g::target_bind(&target);glViewport(0,0,width,width);glDisable(GL_CULL_FACE);glDisable(GL_DEPTH_TEST);
        glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        check(r::render_draw(scratch,w.ecs,w.render,cam,light_ent,shader,nullptr,&error)&&
              r::render_stats(scratch).point_lights==lights&&r::render_stats(scratch).draw_calls==1&&
              g::read_rgba({22,width/2,1,1},left,sizeof(left),&error)&&g::read_rgba({105,width/2,1,1},right,sizeof(right),&error),label);
        printf("%s left %u/%u/%u right %u/%u/%u lights %u\n",label,left[0],left[1],left[2],right[0],right[1],right[2],lights);
        if(capture_prefix){
            // Exact native framebuffer, RGB PPM with top-left row order.
            uint8_t rgba[width*width*4]{},row[width*3]{};
            check(g::read_rgba({0,0,width,width},rgba,sizeof(rgba),&error),"capture actual frame");
            char filename[512];const int n=snprintf(filename,sizeof(filename),"%s-%u.ppm",capture_prefix,capture_index++);
            check(n>0&&size_t(n)<sizeof(filename),"capture path");
            FILE *file=fopen(filename,"wb");check(file,"open capture");
            bool ok=fprintf(file,"P6\n%d %d\n255\n",width,width)>0;
            for(int y=width-1;y>=0&&ok;--y){
                for(int x=0;x<width;++x)memcpy(row+x*3,rgba+(y*width+x)*4,3);
                ok=fwrite(row,1,sizeof(row),file)==sizeof(row);
            }
            const int closed=fclose(file);check(ok&&!closed,"write capture");
        }
    };
    capture(2,"Lua warm/cold rendered");
    check(left[0]>left[2]&&right[2]>right[0]&&left[0]>10&&right[2]>10,"distinct actual light colors");
    const uint8_t left_before=left[0],right_before=right[2];
    const s::Visibility hidden{false};check(e::ecs_add(w.ecs,warm_ent,w.scene.visibility,&hidden)==e::ECS_OK,"hide authored source");
    capture(1,"warm hidden");check(left[0]<left_before&&right[2]==right_before,"visibility removes only warm source");
    // Authored component remains intact: move the actual cold entity through
    // scene Transform, not another renderer-specific light position.
    s::Transform moved{};moved.translation={-.65f,0,.55f};
    check(e::ecs_set(w.ecs,cold_ent,w.scene.local,&moved)==e::ECS_OK,"move authored light");
    capture(1,"cold moved");check(left[2]>right[2]&&right[2]<right_before,"world position lighting follows source");
    // A brighter source follows the very same unbound Lua/portable authoring
    // path. Real half-float target must preserve radiance above display white.
    check(e::ecs_despawn(w.ecs,cold_ent)==e::ECS_OK,"replace visible authored source");
    const char *bright="return {transform={['position.x']=-.65,['position.z']=.55},point_light={['intensity.r']=4,['intensity.g']=1,['intensity.b']=.1,range=1.1,source_radius=.2}}";
    const auto bright_ent=authored(bright);check(light(w,bright_ent).intensity[0]==4,"bright authored intensity");
    g::RenderTarget hdr{};
    check(g::target_create(&hdr,width,width,g::TargetColorFormat::rgba16f,true,g::TextureFilter::nearest,&error)&&
          s::hierarchy_update(hierarchy,w.ecs,w.scene)==s::HIERARCHY_OK,"actual HDR target/hierarchy");
    g::target_bind(&hdr);glViewport(0,0,width,width);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    check(r::render_draw(scratch,w.ecs,w.render,cam,light_ent,shader,nullptr,&error)&&
          r::render_stats(scratch).point_lights==1,"actual authored HDR draw");
    float radiance[4]{};glReadPixels(22,width/2,1,1,GL_RGBA,GL_FLOAT,radiance);
    check(glGetError()==GL_NO_ERROR&&isfinite(radiance[0])&&radiance[0]>1&&
          isfinite(radiance[1])&&radiance[1]>radiance[2],"authored unclamped HDR radiance");
    printf("authored HDR warm %.6f/%.6f/%.6f\n",double(radiance[0]),double(radiance[1]),double(radiance[2]));
    g::target_destroy(&hdr);
    db::draft_destroy(authored_draft);db::database_destroy(catalog);
    r::render_destroy(scratch);r::lit_program_destroy(&shader);g::target_destroy(&target);
    s::hierarchy_destroy(hierarchy);destroy(w);a::asset_server_destroy(server);p::window_close(&window);
}
int main(int argc,char **argv){
    const bool gl=argc>1&&!strcmp(argv[1],"--gl");
    const bool capture=gl&&argc==4&&!strcmp(argv[2],"--capture-prefix")&&*argv[3];
    check(argc==1||(gl&&argc==2)||capture,"usage: [--gl [--capture-prefix PATH]]");
    const auto &schema=r::point_light_schema();size_t wire_size{};
    check(sc::schema_valid(schema)&&!sc::schema_default_valid(schema)&&!schema.required&&
          schema.storage.storage==e::ECS_SPARSE&&sc::schema_wire_size(schema,&wire_size)&&wire_size==5*sizeof(float),"one optional native descriptor with no fake default");
    World a=create(false),b=create(true);
    check(a.render.point_light!=b.render.point_light&&db::database_signature(a.catalog)==db::database_signature(b.catalog),"independent IDs same wire");
    const db::Binding wrong[]{{&schema,a.render.light}};
    check(!db::database_create(a.ecs,wrong,1,1024),"wrong native descriptor rejected");
    auto *lua=luaL_newstate();check(lua,"real LuaJIT");
    const char *authored="return {point_light={['intensity.r']=.8,['intensity.g']=.2,['intensity.b']=.1,range=3,source_radius=.25}}";
    check(read(lua,a.draft,authored),"authored Lua composition with implicit transform");
    e::EcsEntity first{};check(db::draft_spawn(a.draft,&first)==e::ECS_OK,"spawn actual required scene components");
    const auto &v=light(a,first);check(v.intensity[0]==.8f&&v.intensity[1]==.2f&&v.intensity[2]==.1f&&v.range==3&&v.source_radius==.25f,"author values");
    const auto *local=static_cast<const s::Transform *>(e::ecs_get_const(a.ecs,first,a.scene.local));
    check(local&&local->rotation.w==1&&local->scale.x==1&&e::ecs_has(a.ecs,first,a.scene.global)&&e::ecs_has(a.ecs,first,a.scene.parent),"required native identity transform");
    uint8_t bytes[128]{},again[128]{};size_t written{},roundtrip{};
    check(db::entity_encode(a.catalog,first,bytes,sizeof(bytes),&written)&&db::draft_decode(b.draft,bytes,written),"portable binary across IDs");
    e::EcsEntity second{};check(db::draft_spawn(b.draft,&second)==e::ECS_OK&&db::entity_encode(b.catalog,second,again,sizeof(again),&roundtrip)&&
        written==roundtrip&&!memcmp(bytes,again,written)&&!memcmp(&v,&light(b,second),sizeof(v)),"exact cross-world wire and native values");
    for(size_t i=0;i<written;++i)check(!db::draft_decode(b.draft,bytes,i),"truncation rejected");
    // Use a single-component catalog to derive wire payload position and the
    // descriptor property order; do not rely on world-local IDs/offsets.
    const sc::Schema *only_light[]{&schema};auto *only_catalog=db::database_catalog(only_light,1,1024);
    auto *only_draft=db::draft_create(only_catalog);
    uint8_t malformed[128]{};size_t malformed_size{};
    check(only_catalog&&only_draft&&db::draft_set_native(only_draft,0,&v)&&
          db::draft_encode(only_draft,malformed,sizeof(malformed),&malformed_size)&&malformed_size>wire_size,"canonical single-light payload");
    size_t range_offset=SIZE_MAX;
    for(uint32_t i=0;i<schema.property_count;++i){
        check(schema.properties[i].type==sc::PropertyType::f32,"point descriptor scalar wire type");
        if(!strcmp(schema.properties[i].key,"range"))range_offset=size_t(i)*sizeof(float);
    }
    check(range_offset<wire_size,"range wire property");
    veingine::assets::write_f32_le(malformed+malformed_size-wire_size+range_offset,.1f);
    check(!db::draft_decode(only_draft,malformed,malformed_size)&&!db::draft_value(only_draft,schema.key),"invalid complete binary invariant rejected");
    db::draft_destroy(only_draft);db::database_destroy(only_catalog);
    const auto count=e::ecs_entity_count(a.ecs);
    const char *invalid[]{
        "return {point_light={}}","return {point_light={range=3}}","return {point_light={range=1,source_radius=2}}",
        "return {point_light={range=3,source_radius=.2,['intensity.r']=-1}}",
        "return {point_light={range=3,source_radius=0}}",
        "return {point_light={range=3,source_radius=.2,['intensity.r']=0/0}}",
        "return {point_light={range=3,source_radius=.2,position=1}}",
        "return {point_light={range='3',source_radius=.2}}",
        "return {point_light={range=3,source_radius=1e-40,['intensity.r']=1}}"
    };
    for(const char *code:invalid){
        db::DraftDiagnostic diag{};check(!read(lua,a.draft,code,&diag)&&!db::draft_value(a.draft,"point_light")&&
            e::ecs_entity_count(a.ecs)==count,"invalid authored value clears draft, no world mutation");
    }
    check(read(lua,a.draft,authored),"recover valid draft");
    const auto *entry=sc::registry_find(a.catalog,schema.key);
    const uint32_t index=sc::registry_index(a.catalog,entry);r::PointLight invalid_native=v;invalid_native.range=0;
    check(!db::draft_set_native(a.draft,index,&invalid_native)&&db::draft_value(a.draft,"point_light")&&
          !memcmp(db::draft_value(a.draft,"point_light"),&v,sizeof(v)),"invalid native write preserves valid draft");
    check(db::draft_property(a.draft,"point_light","range","0.1"),"primitive staged field edit");
    size_t rejected_bytes=written;
    check(!db::draft_encode(a.draft,again,sizeof(again),&rejected_bytes)&&rejected_bytes==0,"invalid staged wire cannot serialize");
    const auto previous=e::EcsEntity{123,456};auto ent=previous;
    check(db::draft_spawn(a.draft,&ent)!=e::ECS_OK&&ent.index==previous.index&&ent.generation==previous.generation&&
          e::ecs_entity_count(a.ecs)==count,"invalid staged invariant rejects publication");
    check(db::draft_property(a.draft,"point_light","range","4")&&db::draft_spawn(a.draft,&ent)==e::ECS_OK&&light(a,ent).range==4,"repair draft without ghost row");
    check(read(lua,a.draft,"return {transform={}}"),"optional light omitted");
    e::EcsEntity unlit{};check(db::draft_spawn(a.draft,&unlit)==e::ECS_OK&&!e::ecs_has(a.ecs,unlit,a.render.point_light),"no magic point light fallback");
    printf("%s actual native ECSDB point schema %zu bytes, full entity %zu bytes, IDs %u/%u, roundtrip exact\n",
           LUAJIT_VERSION,wire_size,written,a.render.point_light,b.render.point_light);
    if(gl)actual_scene(lua,capture?argv[3]:nullptr);
    lua_close(lua);destroy(a);destroy(b);
}
