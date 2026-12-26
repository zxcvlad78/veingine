#include "veingine/renderer2d/asset_sources.hpp"
#include "veingine/renderer2d/system.hpp"
#include "veingine/animation/atlas_player.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/texture.hpp"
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
namespace r=veingine::renderer2d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
namespace {
using Status=sc::AssetReferenceStatus;
constexpr int side=64;
constexpr size_t pixel_bytes=size_t(side)*side*4;
g::RenderError error{};
void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Typed atlas: %s (%s)\n",label,error.message);exit(1);}
}
bool same(a::AssetHandle x,a::AssetHandle y){return x.owner==y.owner&&x.slot==y.slot&&x.generation==y.generation;}
void write_file(const char *path,const void *bytes,size_t size){
    FILE *f=fopen(path,"wb");check(f&&fwrite(bytes,1,size,f)==size&&!fclose(f),"write authored fixture");
}
void pump(a::AssetServer *server){
    const auto deadline=SDL_GetTicks()+3000;
    while(a::asset_stats(server).pending&&SDL_GetTicks()<deadline){
        a::asset_pump(server,4);SDL_Delay(1);
    }
    check(!a::asset_stats(server).pending,"native atlas/texture jobs completed");
}
struct Consumer{
    a::AssetServer *server{};
    a::AssetKindCatalog *kinds{};
    a::AssetTypeId texture_type{},atlas_type{};
    e::EcsWorld *world{};
    s::Hierarchy *hierarchy{};
    r::RenderComponents render{};
    r::AtlasBinding binding{};
    e::EcsComponent texture_source{},atlas_source{};
    e::EcsEntity camera{},entity{};
    db::Database *database{};
    db::Draft *draft{};
    r::RenderScratch *scratch{};
};
Consumer consumer(a::AssetServer *server,g::TextureAssetSettings *settings,bool reverse){
    Consumer c{};c.server=server;
    check(server,"actual disk/package server");
    if(reverse){
        check(a::asset_register(server,an::atlas_asset_loader(),&c.atlas_type)==a::ASSET_OK&&
              a::asset_register(server,g::texture_asset_loader(settings),&c.texture_type)==a::ASSET_OK,"registered reverse native order");
    }else{
        check(a::asset_register(server,g::texture_asset_loader(settings),&c.texture_type)==a::ASSET_OK&&
              a::asset_register(server,an::atlas_asset_loader(),&c.atlas_type)==a::ASSET_OK,"registered native GPU/CPU payloads");
    }
    const a::AssetKindBinding kinds[]{
        {a::texture_asset_kind,c.texture_type,g::texture_asset_type_tag(),settings},
        {an::atlas_asset_kind,c.atlas_type,an::atlas_asset_type_tag(),nullptr}};
    check(a::asset_kind_catalog_create(server,kinds,2,sizeof(a::texture_asset_kind)+sizeof(an::atlas_asset_kind),&c.kinds)==a::ASSET_OK,
          "exact loader/context kind catalog");
    c.world=e::ecs_create({32,24,32});c.hierarchy=s::hierarchy_create(32);
    e::EcsComponent dummy{};
    check(c.world&&c.hierarchy&&(!reverse||e::ecs_register(c.world,{0,1,e::ECS_ARCHETYPE},&dummy)==e::ECS_OK),
          "independent ECS world");
    s::SceneComponents scene{};
    check(s::scene_register(c.world,&scene)==e::ECS_OK&&r::render_register(c.world,scene,&c.render)==e::ECS_OK&&
          an::atlas_register(c.world,&c.binding.player)==e::ECS_OK&&
          e::ecs_register(c.world,r::sprite_texture_source_schema().storage,&c.texture_source)==e::ECS_OK&&
          e::ecs_register(c.world,an::atlas_source_schema().storage,&c.atlas_source)==e::ECS_OK,
          "actual hot/cold native component registrations");
    c.binding.type=c.atlas_type;
    const db::Binding bindings[]{
        {&s::transform_schema(),scene.local},{&r::sprite2d_schema(),c.render.sprite},
        {&an::atlas_player_schema(),c.binding.player},{&r::sprite_texture_source_schema(),c.texture_source},
        {&an::atlas_source_schema(),c.atlas_source}};
    c.database=db::database_create(c.world,bindings,5,4096);c.draft=db::draft_create(c.database);
    c.scratch=r::render_create(32,server,c.texture_type);
    const r::Camera2D camera_value{{0,0},1};
    check(c.database&&c.draft&&c.scratch&&e::ecs_spawn(c.world,{&c.render.camera,1},&c.camera)==e::ECS_OK&&
          e::ecs_set(c.world,c.camera,c.render.camera,&camera_value)==e::ECS_OK,"reflection bound to actual renderer/world");
    return c;
}
void destroy(Consumer &c){
    r::render_destroy(c.scratch);db::draft_destroy(c.draft);db::database_destroy(c.database);
    s::hierarchy_destroy(c.hierarchy);e::ecs_destroy(c.world);
    a::asset_kind_catalog_destroy(c.kinds);a::asset_server_destroy(c.server);
}
const r::SpriteTextureSource &texture_source(const Consumer &c){
    auto *v=static_cast<const r::SpriteTextureSource *>(e::ecs_get_const(c.world,c.entity,c.texture_source));
    check(v,"actual authored texture source");return *v;
}
const an::AtlasSource &atlas_source(const Consumer &c){
    auto *v=static_cast<const an::AtlasSource *>(e::ecs_get_const(c.world,c.entity,c.atlas_source));
    check(v,"actual authored atlas source");return *v;
}
r::Sprite2D *sprite(const Consumer &c){
    auto *v=static_cast<r::Sprite2D *>(e::ecs_get(c.world,c.entity,c.render.sprite));
    check(v,"actual native sprite");return v;
}
an::AtlasPlayer *player(const Consumer &c){
    auto *v=static_cast<an::AtlasPlayer *>(e::ecs_get(c.world,c.entity,c.binding.player));
    check(v,"actual native player");return v;
}
struct Pair {sc::AssetReferenceLease texture{},atlas{};};
void authored(Consumer &c,const char *tex,const char *clip){
    r::SpriteTextureSource ts=texture_source(c);an::AtlasSource as=atlas_source(c);
    check(strlen(tex)<sizeof(ts.path)&&strlen(clip)<sizeof(as.path),"bounded source path");
    strcpy(ts.path,tex);strcpy(as.path,clip);
    check(e::ecs_set(c.world,c.entity,c.texture_source,&ts)==e::ECS_OK&&
          e::ecs_set(c.world,c.entity,c.atlas_source,&as)==e::ECS_OK,"author sources through ECS");
}
void request(const Consumer &c,Pair *pair){
    check(r::sprite_texture_request(c.kinds,texture_source(c),c.texture_type,&pair->texture).status==Status::ok&&
          an::atlas_source_request(c.kinds,atlas_source(c),c.atlas_type,&pair->atlas).status==Status::ok,"native named source requests");
}
void request_registry(const Consumer &c,Pair *pair){
    const auto *te=sc::registry_find(c.database,r::sprite_texture_source_schema().key);
    const auto *ae=sc::registry_find(c.database,an::atlas_source_schema().key);
    const auto ti=sc::registry_index(c.database,te),ai=sc::registry_index(c.database,ae);
    check(ti!=UINT32_MAX&&ai!=UINT32_MAX&&
          db::entity_asset_reference_request(c.database,c.entity,ti,0,c.kinds,texture_source(c).variant,
              &pair->texture,c.texture_type).status==Status::ok&&
          db::entity_asset_reference_request(c.database,c.entity,ai,0,c.kinds,atlas_source(c).variant,
              &pair->atlas,c.atlas_type).status==Status::ok,"direct actual ECSDB field resolver");
}
Status bind(const Consumer &c,const Pair &pair){
    return r::sprite_atlas_bind(c.kinds,texture_source(c),c.texture_type,pair.texture,
           atlas_source(c),c.atlas_type,pair.atlas,sprite(c),player(c)).status;
}
void release(const Consumer &c,Pair *pair){
    check(sc::asset_reference_release(c.kinds,&pair->texture)==a::ASSET_OK&&
          sc::asset_reference_release(c.kinds,&pair->atlas)==a::ASSET_OK,"exact typed release");
}
void capture(const char *prefix,const char *label,const uint8_t *pixels){
    if(!prefix)return;
    char path[512]{};
    const int n=snprintf(path,sizeof(path),"%s-%s.rgba",prefix,label);
    check(n>0&&size_t(n)<sizeof(path),"capture key");
    FILE *f=fopen(path,"wb");check(f&&fwrite(pixels,1,pixel_bytes,f)==pixel_bytes&&!fclose(f),"actual framebuffer capture");
}
using Pixel=uint8_t[4];
constexpr Pixel red{255,0,0,255},green{0,255,0,255},blue{0,0,255,255},
    gray{90,90,90,255},white{255,255,255,255},orange{255,96,0,255},black{0,0,0,255};
void frame(const Consumer &c,g::RenderTarget &target,r::SpriteInstanceBatch &batch,
           const Pixel &expected,const char *prefix,const char *label){
    const auto before=a::asset_stats(c.server);
    const auto scratch_before=r::render_stats(c.scratch).allocated_bytes;
    const auto sprite_handle=sprite(c)->texture,atlas_handle=player(c)->atlas;
    const auto sampled_time=player(c)->time;
    const g::Viewport view{0,0,side,side};
    g::target_bind(&target);glViewport(0,0,side,side);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    uint8_t pixels[pixel_bytes]{};
    check(r::render_draw(c.scratch,c.world,c.render,c.camera,&batch,side,side,view,&error,&c.binding)&&
          g::read_rgba(view,pixels,sizeof(pixels),&error)&&glGetError()==GL_NO_ERROR,"actual ECS atlas draw and framebuffer");
    for(int y=0;y<side;++y)for(int x=0;x<side;++x){
        const int sy=side-1-y;
        const auto &wanted=(sy>=4&&sy<28&&x>=4&&x<28)?expected:black;
        if(memcmp(pixels+(size_t(y)*side+x)*4,wanted,4)){
            fprintf(stderr,"%s pixel mismatch %d,%d\n",label,x,y);exit(1);
        }
    }
    const auto stats=r::render_stats(c.scratch);
    const auto after=a::asset_stats(c.server);
    check(stats.submitted==1&&stats.draw_calls==1&&!stats.unavailable&&stats.texture_lookups==1&&stats.atlas_lookups==1&&
          stats.allocated_bytes==scratch_before&&before.requests==after.requests&&before.hits==after.hits&&
          before.metadata_bytes==after.metadata_bytes&&
          (before.pending||after.pending||before.payload_bytes==after.payload_bytes)&&
          same(sprite(c)->texture,sprite_handle)&&same(player(c)->atlas,atlas_handle)&&player(c)->time==sampled_time,
          "no draw path request, state mutation or idle memory growth");
    capture(prefix,label,pixels);
}
void atlas_bytes(uint8_t *out,const float (&frames)[3][5]){
    memcpy(out,"VATL",4);a::write_u32_le(out+4,1);a::write_u32_le(out+8,1);a::write_u32_le(out+12,3);
    for(uint32_t f=0;f<3;++f)for(uint32_t j=0;j<5;++j)a::write_f32_le(out+16+f*20+j*4,frames[f][j]);
}
void run(const char *prefix){
    p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"Typed 2D assets",side,side,3,3,0,true,false},&we),we.message);
    char root[]="/tmp/vng-typed-2d-XXXXXX";check(mkdtemp(root),"fixture root");
    constexpr const char *names[]{"color-strip.tex","different-palette.tex","motion.vatl","other-action.vatl","broken.vatl","broken.tex","content.vngpck"};
    char files[7][256]{};
    for(size_t i=0;i<7;++i)snprintf(files[i],sizeof(files[i]),"%s/%s",root,names[i]);
    uint8_t rgba[]{4,0,0,0,1,0,0,0,255,0,0,255,0,255,0,255,0,0,255,255,255,180,0,255};
    uint8_t alt[]{4,0,0,0,1,0,0,0,0,255,255,255,255,0,255,255,255,255,255,255,90,90,90,255};
    uint8_t first[12+4+3*20]{},second[sizeof(first)]{};
    const float frames[3][5]{{.125f,.5f,0,.75f,1},{.375f,0,0,.25f,1},{.5f,.25f,0,.5f,1}};
    const float other[3][5]{{.125f,.75f,0,1,1},{.375f,0,0,.25f,1},{.5f,.25f,0,.5f,1}};
    atlas_bytes(first,frames);atlas_bytes(second,other);
    write_file(files[0],rgba,sizeof(rgba));write_file(files[1],alt,sizeof(alt));
    write_file(files[2],first,sizeof(first));write_file(files[3],second,sizeof(second));write_file(files[4],first,3);write_file(files[5],rgba,3);
    const a::PackLimits limits{8,4096,192,4096,65536};
    check(a::asset_pack_write(root,files[6],names,6,limits).status==a::ASSET_OK,"actual immutable file package");
    g::TextureAssetSettings disk_settings{g::TextureFormat::rgba8,g::TextureFilter::nearest},
                            pack_settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    auto disk=consumer(a::asset_server_create({root,16,2,8,1,192,4096,1<<20,1024}),&disk_settings,false);
    auto pack=consumer(a::asset_server_create_packed({nullptr,16,2,8,1,192,4096,1<<20,1024},files[6],limits),&pack_settings,true);
    check(disk.texture_type.index!=pack.texture_type.index&&disk.render.sprite!=pack.render.sprite&&
          db::database_signature(disk.database)==db::database_signature(pack.database),"independent IDs, identical portable schema");
    auto *lua=luaL_newstate();check(lua,"real Lua state");
    const char *script=
        "return { transform={['position.x']=4,['position.y']=4}, "
        "sprite2d={['size.x']=24,['size.y']=24,blend=1}, "
        "sprite_texture={path='color-strip.tex',variant=7}, "
        "atlas_source={path='motion.vatl',variant=11}, "
        "atlas_player={clip=0,time=0,rate=1,loop=true,playing=true} }";
    check(luaL_dostring(lua,script)==0&&db::draft_read_lua(disk.draft,lua,-1)&&
          db::draft_spawn(disk.draft,&disk.entity)==e::ECS_OK&&s::hierarchy_update(disk.hierarchy,disk.world,disk.render.scene)==s::HIERARCHY_OK,
          "actual Lua authored ECS composition");
    check(!sprite(disk)->texture.generation&&!player(disk)->atlas.generation&&!player(disk)->revision,
          "portable source does not invent local handles");
    Pair active{},remote{},candidate{};
    sc::AssetReferenceLease refused{};
    check(r::sprite_texture_request(disk.kinds,texture_source(disk),disk.atlas_type,&refused).status==Status::type_mismatch&&
          r::sprite_texture_request(disk.kinds,texture_source(disk),pack.texture_type,&refused).status==Status::type_mismatch&&
          !refused.handle.generation,"wrong native texture type/owner refused");
    request(disk,&active);pump(disk.server);
    check(bind(disk,active)==Status::ok,"real typed native pair publication");
    auto plain=*sprite(disk);plain.texture={};
    check(r::sprite_texture_bind(disk.kinds,texture_source(disk),disk.texture_type,active.texture,&plain).status==Status::ok&&
          same(plain.texture,active.texture.handle),"same typed source supports a plain sprite");
    uint8_t wire[1024]{},again[1024]{};size_t written{},roundtrip{};
    check(db::entity_encode(disk.database,disk.entity,wire,sizeof(wire),&written)&&
          db::draft_decode(pack.draft,wire,written)&&db::draft_spawn(pack.draft,&pack.entity)==e::ECS_OK&&
          s::hierarchy_update(pack.hierarchy,pack.world,pack.render.scene)==s::HIERARCHY_OK&&
          !sprite(pack)->texture.generation&&!player(pack)->atlas.generation&&!player(pack)->revision,
          "portable wire roundtrip, no local runtime fields");
    request_registry(pack,&remote);pump(pack.server);check(bind(pack,remote)==Status::ok&&
          db::entity_encode(pack.database,pack.entity,again,sizeof(again),&roundtrip)&&written==roundtrip&&!memcmp(wire,again,written),
          "independent packed GPU pair and byte-identical portable data");
    g::RenderTarget target{};r::SpriteInstanceBatch batch{};
    check(g::target_create(&target,side,side,true,false,g::TextureFilter::nearest,&error)&&
          r::sprite_instance_batch_create(&batch,&error,4),"native target and batch");
    frame(disk,target,batch,blue,prefix,"disk-blue");frame(pack,target,batch,blue,prefix,"pack-blue");
    check(an::atlas_update(disk.world,disk.binding.player,disk.server,disk.atlas_type,.125),"advance authored timeline");
    frame(disk,target,batch,red,prefix,"red");
    check(an::atlas_update(disk.world,disk.binding.player,disk.server,disk.atlas_type,.375),"advance variable frame duration");
    frame(disk,target,batch,green,prefix,"green");
    // Make next candidate selection while current playback is paused at zero.
    player(disk)->time=0;player(disk)->playing=false;
    check(an::atlas_update(disk.world,disk.binding.player,disk.server,disk.atlas_type,0),"sample old paused player");
    authored(disk,names[1],names[4]);request(disk,&candidate);
    check(bind(disk,candidate)==Status::waiting,"pending pair cannot partially publish texture");
    frame(disk,target,batch,blue,prefix,"pending");
    pump(disk.server);
    check(bind(disk,candidate)==Status::load_failed&&same(sprite(disk)->texture,active.texture.handle)&&
          same(player(disk)->atlas,active.atlas.handle),"bad atlas does not replace good texture");
    frame(disk,target,batch,blue,prefix,"failed");release(disk,&candidate);
    authored(disk,names[5],names[3]);request(disk,&candidate);pump(disk.server);
    check(bind(disk,candidate)==Status::load_failed&&same(sprite(disk)->texture,active.texture.handle)&&
          same(player(disk)->atlas,active.atlas.handle),"bad texture cannot replace ready atlas");
    frame(disk,target,batch,blue,prefix,"failed-texture");release(disk,&candidate);
    authored(disk,names[1],names[3]);request(disk,&candidate);pump(disk.server);
    auto invalid_player=*player(disk);invalid_player.clip=99;
    auto staged_sprite=*sprite(disk);
    check(r::sprite_atlas_bind(disk.kinds,texture_source(disk),disk.texture_type,candidate.texture,
          atlas_source(disk),disk.atlas_type,candidate.atlas,&staged_sprite,&invalid_player).status==Status::incompatible_payload&&
          same(staged_sprite.texture,active.texture.handle)&&same(invalid_player.atlas,active.atlas.handle)&&invalid_player.clip==99,
          "actual clip incompatibility preserves both caller values");
    auto invalid_sprite=*sprite(disk);invalid_sprite.blend=static_cast<r::BlendMode>(-1);
    auto old_player=*player(disk);
    check(!sc::schema_value_valid(r::sprite2d_schema(),&invalid_sprite)&&
          r::sprite_atlas_bind(disk.kinds,texture_source(disk),disk.texture_type,candidate.texture,
          atlas_source(disk),disk.atlas_type,candidate.atlas,&invalid_sprite,&old_player).status==Status::incompatible_payload&&
          same(invalid_sprite.texture,active.texture.handle)&&same(old_player.atlas,active.atlas.handle),
          "shared renderer state validation before binding");
    check(bind(disk,candidate)==Status::ok,"valid ready pair publishes together");release(disk,&active);
    active=candidate;candidate={};
    frame(disk,target,batch,gray,prefix,"new-pair");
    authored(pack,names[1],names[3]);request_registry(pack,&candidate);pump(pack.server);
    check(bind(pack,candidate)==Status::ok,"independent package pair");release(pack,&remote);
    remote=candidate;candidate={};frame(pack,target,batch,gray,prefix,"pack-gray");
    // Multiple cold acquisitions share exactly the existing two resident payloads.
    constexpr unsigned count=128;Pair shared[count]{};
    const auto resident=a::asset_stats(disk.server);
    for(auto &pair:shared){request(disk,&pair);check(same(pair.texture.handle,active.texture.handle)&&same(pair.atlas.handle,active.atlas.handle),"shared native pair");}
    a::AssetInfo ti{},ai{};
    check(a::asset_info(disk.server,active.texture.handle,&ti)==a::ASSET_OK&&
          a::asset_info(disk.server,active.atlas.handle,&ai)==a::ASSET_OK&&ti.references==count+1&&ai.references==count+1&&
          a::asset_stats(disk.server).payload_bytes==resident.payload_bytes,"128 pairs share only two resident payloads");
    printf("Shared pair: tracked resident payload %zu -> %zu bytes, refs %u/%u; hot sprite/player %zu/%zu bytes, cold sources %zu/%zu bytes\n",
           resident.payload_bytes,a::asset_stats(disk.server).payload_bytes,ti.references,ai.references,
           sizeof(r::Sprite2D),sizeof(an::AtlasPlayer),sizeof(r::SpriteTextureSource),sizeof(an::AtlasSource));
    for(auto &pair:shared)release(disk,&pair);
    // Exact variant/key mismatch must not publish the old handle as new data.
    auto changed=texture_source(disk);changed.variant++;
    check(r::sprite_atlas_bind(disk.kinds,changed,disk.texture_type,active.texture,atlas_source(disk),
          disk.atlas_type,active.atlas,sprite(disk),player(disk)).status==Status::key_mismatch,"changed texture variant rejected");
    // Real same-handle disk texture reload and atlas reload, independent package.
    memcpy(alt+8+3*4,orange,4);write_file(files[1],alt,sizeof(alt));
    check(a::asset_reload(disk.server,active.texture.handle)==a::ASSET_OK,"same-handle texture reload");
    frame(disk,target,batch,gray,prefix,"texture-pending");
    pump(disk.server);frame(disk,target,batch,orange,prefix,"texture-reload");
    a::write_f32_le(second+16+4,.5f);a::write_f32_le(second+16+12,.75f);write_file(files[3],second,sizeof(second));
    check(a::asset_reload(disk.server,active.atlas.handle)==a::ASSET_OK,"same-handle atlas reload");
    frame(disk,target,batch,orange,prefix,"atlas-pending");pump(disk.server);
    an::AtlasRect uv{};check(!an::atlas_player_rect(*player(disk),disk.server,disk.atlas_type,&uv)&&
          an::atlas_update(disk.world,disk.binding.player,disk.server,disk.atlas_type,0),"published atlas revision requires resample");
    frame(disk,target,batch,white,prefix,"atlas-reload");
    write_file(files[3],second,3);check(a::asset_reload(disk.server,active.atlas.handle)==a::ASSET_OK,"malformed same-handle reload");
    pump(disk.server);frame(disk,target,batch,white,prefix,"failed-reload");
    frame(pack,target,batch,gray,prefix,"pack-immutable");
    // Clear live borrowers before releasing their external resource ownership.
    check(e::ecs_despawn(disk.world,disk.entity)==e::ECS_OK&&e::ecs_despawn(pack.world,pack.entity)==e::ECS_OK,"remove live borrowers");
    release(disk,&active);release(pack,&remote);
    check(!a::asset_stats(disk.server).payload_bytes&&!a::asset_stats(pack.server).payload_bytes,"all resources reclaimed");
    printf("Typed 2D assets: %s; Lua -> %zu portable bytes -> two native registries, 128 shared pairs, 15 full framebuffer checks PASS\n",
           g::render_device_name(),written);
    lua_close(lua);r::sprite_instance_batch_destroy(&batch);g::target_destroy(&target);destroy(disk);destroy(pack);p::window_close(&window);
    for(const auto &file:files)unlink(file);
    check(!rmdir(root),"remove fixture root");
}
}
int main(int argc,char **argv){if(argc>2)return 2;run(argc==2?argv[1]:nullptr);}
