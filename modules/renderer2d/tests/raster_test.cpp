#include "veingine/renderer2d/instances.hpp"
#include "veingine/renderer2d/system.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/platform/window.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
namespace r=veingine::renderer2d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static g::RenderError error{};
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Renderer2D raster: %s (%s)\n",label,error.message);exit(1);}}
namespace {
// Independent, actual GPU reference: draw each sprite separately in a
// simple insertion-sorted total painter order; never use ECS batch sorting.
struct PainterRecord {
    e::EcsEntity entity;
    r::Sprite2D sprite;
    r::SpriteInstance instance;
    uint32_t texture;
};
bool painter_less(const PainterRecord &x,const PainterRecord &y){
    if(x.sprite.order!=y.sprite.order)return x.sprite.order<y.sprite.order;
    return x.entity.index<y.entity.index;
}
a::AssetHandle painter_texture(a::AssetServer *server,a::AssetTypeId type,
                               const char *name,const uint8_t rgba[4]){
    uint8_t bytes[]{1,0,0,0,1,0,0,0,rgba[0],rgba[1],rgba[2],rgba[3]};
    a::AssetHandle handle{};
    check(a::asset_request_memory(server,type,name,0,bytes,sizeof(bytes),&handle)==a::ASSET_OK,
          "request actual painter texture");
    const auto started=SDL_GetTicks();
    while(SDL_GetTicks()-started<3000){
        a::asset_pump(server,4);
        a::AssetInfo info{};
        check(a::asset_info(server,handle,&info)==a::ASSET_OK,"painter texture info");
        if(!info.pending){
            check(info.state==a::ASSET_READY,"painter texture ready");
            return handle;
        }
        SDL_Delay(1);
    }
    check(false,"painter texture timeout");return {};
}
void slot_sampling_test(g::RenderTarget &target,r::SpriteInstanceBatch &legacy){
    constexpr int side=64;
    r::SpriteInstanceBatch multi{},invalid{};
    GLint fragment{};
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS,&fragment);
    check(!r::sprite_instance_batch_create(&invalid,&error,0)&&
          !r::sprite_instance_batch_create(&invalid,&error,r::max_sprite_texture_slots+1)&&
          !invalid.program&&!invalid.slots.program,"invalid slot budget leaves output untouched");
    if(fragment<int(r::max_sprite_texture_slots))
        check(!r::sprite_instance_batch_create(&invalid,&error,uint32_t(fragment)+1)&&
              !invalid.program,"actual fragment slot limit");
    check(r::sprite_instance_batch_create(&multi,&error,3),"sampling slot program");
    g::Texture textures[3]{};
    uint8_t rgba[8*8*4]{},gamma[16*16*4]{},mask[4*4]{};
    for(uint32_t i=0;i<8*8;++i){
        rgba[i*4]=uint8_t(i*7);rgba[i*4+1]=uint8_t(i*11);rgba[i*4+2]=uint8_t(i*13);rgba[i*4+3]=uint8_t(100+i*2);
    }
    for(uint32_t i=0;i<16*16;++i){
        gamma[i*4]=uint8_t(i*19);gamma[i*4+1]=uint8_t(i*7);gamma[i*4+2]=uint8_t(i*31);gamma[i*4+3]=uint8_t(120+i%128);
    }
    for(uint32_t i=0;i<16;++i)mask[i]=uint8_t(i*15);
    check(g::texture_create(&textures[0],8,8,g::TextureFormat::rgba8,g::TextureFilter::linear,rgba,&error)&&
          g::texture_create(&textures[1],16,16,g::TextureFormat::srgb8_alpha8,g::TextureFilter::trilinear,gamma,&error)&&
          g::texture_create(&textures[2],4,4,g::TextureFormat::mask8,g::TextureFilter::nearest,mask,&error),
          "real mixed sampler formats and filter textures");
    const uint32_t ids[]{textures[0].id,textures[1].id,textures[2].id};
    const uint8_t slots[]{0,1,2,0,2,1};
    const r::SpriteInstance sprites[]{
        {{3,5},{22,0},{0,19},{0,0},{1,1},{.8f,.3f,.6f,.63f}},
        {{7,8},{5,1},{-1,4},{0,0},{1,1},{.6f,.8f,.7f,.73f}},
        {{10,10},{26,2},{-2,28},{0,0},{1,1},{.2f,.7f,.5f,.5f}},
        {{24,34},{15,-3},{4,14},{.1f,0},{.9f,1},{.6f,.4f,.9f,.51f}},
        {{32,16},{25,0},{0,20},{1,0},{0,1},{.8f,.2f,.5f,.6f}},
        {{34,18},{3,0},{0,3},{0,0},{1,1},{.9f,.5f,.4f,.71f}}};
    const g::Viewport view{0,0,side,side};
    const r::BlendMode modes[]{r::BlendMode::alpha,r::BlendMode::additive,r::BlendMode::opaque};
    uint8_t expected[side*side*4]{},actual[side*side*4]{};
    auto clear=[&](){g::target_bind(&target);glViewport(0,0,side,side);glClearColor(.03f,.06f,.09f,1);glClear(GL_COLOR_BUFFER_BIT);};
    GLuint foreign_sampler{};glGenSamplers(1,&foreign_sampler);
    glSamplerParameteri(foreign_sampler,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glSamplerParameteri(foreign_sampler,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    const uint8_t bad_slots[]{3};
    check(!r::sprite_instance_batch_draw_slots(&multi,ids,3,sprites,bad_slots,1,side,side,view,modes[0],&error),
          "invalid sprite slot index rejected");
    check(!r::sprite_instance_batch_draw_slots(&multi,ids,4,sprites,slots,1,side,side,view,modes[0],&error),
          "slot count beyond allocated program rejected");
    for(auto blend:modes){
        clear();
        for(uint32_t i=0;i<6;++i)
            check(r::sprite_instance_batch_draw(&legacy,ids[slots[i]],&sprites[i],1,side,side,view,blend,&error),
                  "independent mixed sampler reference");
        check(g::read_rgba(view,expected,sizeof(expected),&error),"mixed sampler reference pixels");
        clear();
        for(uint32_t i=0;i<3;++i)glBindSampler(i,foreign_sampler);
        glActiveTexture(GL_TEXTURE2);
        check(r::sprite_instance_batch_draw_slots(&multi,ids,3,sprites,slots,6,side,side,view,blend,&error)&&
              g::read_rgba(view,actual,sizeof(actual),&error)&&!memcmp(actual,expected,sizeof(actual)),
              "actual textureGrad slots match independent mixed-format/filter draw");
        GLint active{},enabled{};glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        glGetVertexAttribiv(6,GL_VERTEX_ATTRIB_ARRAY_ENABLED,&enabled);
        check(active==GL_TEXTURE0&&!enabled&&!glIsEnabled(GL_BLEND),"slot state returns to ordinary stream contract");
        for(uint32_t i=0;i<3;++i){
            GLint sampler{};glGetIntegeri_v(GL_SAMPLER_BINDING,i,&sampler);
            check(!sampler,"foreign sampler cleared for every used slot");
        }
        // Single-texture draw on the very same optional batch stays valid.
        clear();check(r::sprite_instance_batch_draw(&multi,ids[1],&sprites[1],1,side,side,view,blend,&error)&&
              g::read_rgba(view,actual,sizeof(actual),&error),"ordinary draw after slots");
        clear();check(r::sprite_instance_batch_draw(&legacy,ids[1],&sprites[1],1,side,side,view,blend,&error)&&
              g::read_rgba(view,expected,sizeof(expected),&error)&&!memcmp(actual,expected,sizeof(actual)),
              "ordinary path exact after optional slot stream");
    }
    printf("2D slots: actual GL limit %d, RGBA8 linear / sRGB trilinear / mask nearest, alpha/additive/opaque exact\n",fragment);
    glDeleteSamplers(1,&foreign_sampler);
    r::sprite_instance_batch_destroy(&multi);
    for(auto &texture:textures)g::texture_destroy(&texture);
}
void painter_test(g::RenderTarget &target,r::SpriteInstanceBatch &batch){
    // 64 cells × eight genuine overlapping sprites with distinct material,
    // tint, alpha/additive blending and repeated/extreme signed order keys.
    constexpr uint32_t side=64,layers=8,cols=8,count=cols*cols*layers;
    auto *world=e::ecs_create({count+1,16,16});
    auto *hierarchy=s::hierarchy_create(count+1);
    auto *server=a::asset_server_create({nullptr,8,2,2,1,128,4096,1<<20,4096});
    s::SceneComponents scene{};
    r::RenderComponents ids{};
    a::AssetTypeId type{};
    g::TextureAssetSettings settings{g::TextureFormat::rgba8,g::TextureFilter::nearest};
    e::EcsComponent tag{};
    check(world&&hierarchy&&server&&s::scene_register(world,&scene)==e::ECS_OK&&
          r::render_register(world,scene,&ids)==e::ECS_OK&&
          e::ecs_register(world,{0,1,e::ECS_ARCHETYPE},&tag)==e::ECS_OK&&
          a::asset_register(server,g::texture_asset_loader(&settings),&type)==a::ASSET_OK,
          "painter ECS setup");
    const uint8_t colors[][4]{{255,64,32,144},{48,208,112,192},{112,48,240,128}};
    const char *names[]{"painter/red","painter/green","painter/blue"};
    a::AssetHandle handles[3]{};
    uint32_t textures[3]{};
    for(uint32_t i=0;i<3;++i){
        handles[i]=painter_texture(server,type,names[i],colors[i]);
        const auto *tex=static_cast<const g::Texture *>(a::asset_get(server,handles[i],type));
        check(tex&&tex->id,"painter texture id");textures[i]=tex->id;
    }
    auto *scratch=r::render_create(count,server,type);
    r::SpriteInstanceBatch multi[2]{};
    check(r::sprite_instance_batch_create(&multi[0],&error,2)&&
          r::sprite_instance_batch_create(&multi[1],&error,3),"actual painter slot budgets");
    const r::Camera2D camera_value{{0,0},1};
    e::EcsEntity camera{};
    check(scratch&&e::ecs_spawn(world,{&ids.camera,1},&camera)==e::ECS_OK&&
          e::ecs_set(world,camera,ids.camera,&camera_value)==e::ECS_OK,"painter camera");
    PainterRecord records[count]{};
    uint32_t order[count]{};
    const int32_t keys[]{INT32_MIN,7,-90,7,0,INT32_MAX,-90,0};
    for(uint32_t i=0;i<count;++i){
        auto &record=records[i];
        const uint32_t cell=i/layers,layer=i%layers,texture=(cell+layer/2)%3;
        const float x=float((cell%cols)*layers+layer%2),y=float((cell/cols)*layers+(layer/2)%2);
        auto &sprite=record.sprite;
        sprite.size={6,6};sprite.texture=handles[texture];sprite.order=keys[layer];
        sprite.blend=layer%3==0?r::BlendMode::additive:r::BlendMode::alpha;
        sprite.tint[0]=.2f+.1f*float(layer%3);sprite.tint[1]=.3f+.08f*float(layer);
        sprite.tint[2]=.75f-.07f*float(layer);sprite.tint[3]=.4f;
        s::Transform transform{};transform.translation={x,y,0};
        record.texture=textures[texture];
        record.instance={{x,y},{6,0},{0,6},sprite.uv_min,sprite.uv_max,
                         {sprite.tint[0],sprite.tint[1],sprite.tint[2],sprite.tint[3]}};
        check(e::ecs_spawn(world,{&ids.sprite,1},&record.entity)==e::ECS_OK&&
              e::ecs_set(world,record.entity,ids.sprite,&sprite)==e::ECS_OK&&
              e::ecs_set(world,record.entity,scene.local,&transform)==e::ECS_OK,
              "painter spawn");
    }
    // Move rows between archetypes, making traversal order different from
    // stable entity index. Equal signed order must still be deterministic.
    for(uint32_t i=0;i<count;i+=3)
        check(e::ecs_add(world,records[i].entity,tag,nullptr)==e::ECS_OK,"painter archetype migration");
    uint8_t actual[side*side*4]{},expected[side*side*4]{},reversed[side*side*4]{};
    const g::Viewport view{0,0,int(side),int(side)};
    auto clear=[&](){g::target_bind(&target);glViewport(0,0,side,side);
                     glClearColor(.03f,.06f,.09f,1);glClear(GL_COLOR_BUFFER_BIT);};
    auto reference=[&](bool reverse,uint8_t *pixels){
        clear();
        for(uint32_t i=0;i<count;++i){
            const auto &record=records[order[reverse?count-1-i:i]];
            if(!record.texture)continue;
            check(r::sprite_instance_batch_draw(&batch,record.texture,&record.instance,1,side,side,
                                                view,record.sprite.blend,&error),"independent painter draw");
        }
        check(g::read_rgba(view,pixels,sizeof(actual),&error),"independent painter readback");
    };
    auto slot_groups=[&](uint32_t capacity){
        // Independent expected run count from actual reference order.
        uint32_t groups=0,n=0,current[3]{};
        r::BlendMode blend{};
        for(uint32_t i=0;i<count;++i){
            const auto &record=records[order[i]];
            if(!record.texture)continue;
            if(!n||blend!=record.sprite.blend){++groups;n=0;blend=record.sprite.blend;}
            bool found=false;for(uint32_t t=0;t<n;++t)found|=current[t]==record.texture;
            if(!found){
                if(n==capacity){++groups;n=0;}
                current[n++]=record.texture;
            }
        }
        return groups;
    };
    auto verify_slots=[&](uint32_t unavailable){
        for(auto &b:multi){
            clear();
            check(r::render_draw(scratch,world,ids,camera,&b,side,side,view,&error)&&
                  g::read_rgba(view,actual,sizeof(actual),&error)&&!memcmp(actual,expected,sizeof(actual)),
                  "actual slot batches match independent painter framebuffer");
            const auto stats=r::render_stats(scratch);
            check(stats.submitted==count-unavailable&&stats.unavailable==unavailable&&!stats.culled&&
                  stats.draw_calls==slot_groups(b.slots.count),"exact slot-budget/blend partition");
            printf("ECS painter slots%u: %u draws, %u submitted, %u unavailable, scratch %zu\n",
                   b.slots.count,stats.draw_calls,stats.submitted,stats.unavailable,stats.allocated_bytes);
        }
    };
    for(uint32_t phase=0;phase<2;++phase){
        if(phase){
            for(uint32_t i=0;i<count;i+=5){
                auto &record=records[i];
                record.sprite.order=keys[(i+3)%layers];
                check(e::ecs_set(world,record.entity,ids.sprite,&record.sprite)==e::ECS_OK,
                      "painter live order update");
            }
            for(uint32_t i=0;i<count;i+=6)
                check(e::ecs_remove(world,records[i].entity,tag)==e::ECS_OK,"painter reverse migration");
        }
        check(s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"painter hierarchy");
        for(uint32_t i=0;i<count;++i){
            uint32_t j=i;
            while(j&&painter_less(records[i],records[order[j-1]])){order[j]=order[j-1];--j;}
            order[j]=i;
        }
        clear();
        check(r::render_draw(scratch,world,ids,camera,&batch,side,side,view,&error)&&
              g::read_rgba(view,actual,sizeof(actual),&error),"actual ECS painter result");
        const auto stats=r::render_stats(scratch);
        uint32_t groups=0;
        for(uint32_t i=0;i<count;++i){
            const auto &record=records[order[i]];
            if(!i||record.texture!=records[order[i-1]].texture||
                   record.sprite.blend!=records[order[i-1]].sprite.blend)++groups;
        }
        check(stats.submitted==count&&!stats.culled&&!stats.unavailable&&
              stats.draw_calls==groups&&groups<count,"actual adjacent-only painter batches");
        reference(false,expected);reference(true,reversed);
        check(!memcmp(actual,expected,sizeof(actual)),"exact RGBA in stable total painter order");
        uint32_t different=0;
        uint64_t hash=14695981039346656037ull;
        for(uint32_t i=0;i<sizeof(actual);i+=4){
            different+=memcmp(expected+i,reversed+i,4)!=0;
            for(uint32_t c=0;c<4;++c){hash^=actual[i+c];hash*=1099511628211ull;}
        }
        check(different>100,"fixture proves blend order affects actual pixels");
        printf("ECS painter phase%u: %u sprites %u adjacent groups, %u reversed pixels, checksum %016llx, scratch %zu\n",
               phase,count,groups,different,(unsigned long long)hash,stats.allocated_bytes);
        verify_slots(0);
    }
    // Same handle, new resident GL object. Both slot paths must resolve
    // the current resource each draw, never retain a texture id.
    const uint8_t replacement[]{1,0,0,0,1,0,0,0,208,48,192,200};
    a::AssetInfo before_reload{};
    check(a::asset_info(server,handles[1],&before_reload)==a::ASSET_OK,"painter before reload");
    check(a::asset_reload_memory(server,handles[1],replacement,sizeof(replacement))==a::ASSET_OK,
          "actual painter texture reload");
    const auto started=SDL_GetTicks();
    a::AssetInfo info{};
    do{
        a::asset_pump(server,4);
        check(a::asset_info(server,handles[1],&info)==a::ASSET_OK,"painter reload info");
        if(info.pending)SDL_Delay(1);
    }while(info.pending&&SDL_GetTicks()-started<3000);
    check(!info.pending&&info.state==a::ASSET_READY&&info.revision!=before_reload.revision&&
          info.error.status==a::ASSET_OK,"painter reload published a new revision");
    const auto *reloaded=static_cast<const g::Texture *>(a::asset_get(server,handles[1],type));
    check(reloaded&&reloaded->id,"painter reloaded texture");
    for(auto &record:records)
        if(record.sprite.texture.slot==handles[1].slot)record.texture=reloaded->id;
    reference(false,expected);
    check(memcmp(actual,expected,sizeof(actual))!=0,"actual reload changes painter pixels");
    verify_slots(0);
    // A malformed reload leaves the last ready revision and exact pixels.
    const uint8_t broken[]{0};
    const uint64_t published=info.revision;
    check(a::asset_reload_memory(server,handles[1],broken,sizeof(broken))==a::ASSET_OK,
          "actual failed painter reload request");
    const auto failed_started=SDL_GetTicks();
    do{
        a::asset_pump(server,4);
        check(a::asset_info(server,handles[1],&info)==a::ASSET_OK,"failed painter reload info");
        if(info.pending)SDL_Delay(1);
    }while(info.pending&&SDL_GetTicks()-failed_started<3000);
    check(!info.pending&&info.state==a::ASSET_READY&&info.revision==published&&
          info.error.status!=a::ASSET_OK,"failed reload preserves ready revision");
    verify_slots(0);
    // Final release invalidates the old generation even if the same slot
    // and GL name are later reused. A real foreign server is also excluded.
    const auto stale=handles[2];
    check(a::asset_release(server,stale)==a::ASSET_OK&&!a::asset_get(server,stale,type),"release painter generation");
    handles[2]=painter_texture(server,type,names[2],colors[2]);
    check(handles[2].generation!=stale.generation||handles[2].slot!=stale.slot,"new painter generation");
    const auto *renewed=static_cast<const g::Texture *>(a::asset_get(server,handles[2],type));
    check(renewed&&renewed->id,"new painter texture id");
    uint32_t unavailable=0;
    for(uint32_t i=0;i<count;++i){
        auto &record=records[i];
        if(record.sprite.texture.slot!=stale.slot)continue;
        if(i%2){
            record.sprite.texture=handles[2];record.texture=renewed->id;
            check(e::ecs_set(world,record.entity,ids.sprite,&record.sprite)==e::ECS_OK,"painter new generation");
        }else{record.texture=0;++unavailable;}
    }
    auto *foreign=a::asset_server_create({nullptr,4,2,2,1,128,4096,1<<20,4096});
    a::AssetTypeId foreign_type{};
    check(foreign&&a::asset_register(foreign,g::texture_asset_loader(&settings),&foreign_type)==a::ASSET_OK,
          "foreign painter server");
    auto foreign_handle=painter_texture(foreign,foreign_type,"foreign/texture",colors[0]);
    auto original=records[0];
    check(original.texture!=0,"foreign fixture originally resident");
    records[0].sprite.texture=foreign_handle;records[0].texture=0;++unavailable;
    check(e::ecs_set(world,records[0].entity,ids.sprite,&records[0].sprite)==e::ECS_OK,"foreign painter handle");
    reference(false,expected);verify_slots(unavailable);
    records[0]=original;
    check(e::ecs_set(world,original.entity,ids.sprite,&original.sprite)==e::ECS_OK,"restore painter handle");
    for(auto &record:records)if(!record.texture){
        record.sprite.texture=handles[2];record.texture=renewed->id;
        check(e::ecs_set(world,record.entity,ids.sprite,&record.sprite)==e::ECS_OK,"restore stale painter texture");
    }
    check(a::asset_release(foreign,foreign_handle)==a::ASSET_OK,"foreign texture release");
    a::asset_server_destroy(foreign);
    for(auto &b:multi)r::sprite_instance_batch_destroy(&b);

    // Genuine affine screen boundaries: exact right/left/top/bottom
    // contact is culled; a reflected axis must obey the same contract.
    const s::Vec3 locations[]{{64,0,0},{-6,8,0},{16,-6,0},{24,64,0},
                              {63.5f,24,0},{0,32,0},{.5f,40,0}};
    for(uint32_t i=0;i<sizeof(locations)/sizeof(*locations);++i){
        s::Transform transform{};transform.translation=locations[i];
        if(i>=5)transform.scale.x=-1;
        check(e::ecs_set(world,records[i].entity,scene.local,&transform)==e::ECS_OK,
              "painter boundary transform");
    }
    check(s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK,"boundary hierarchy");
    clear();
    check(r::render_draw(scratch,world,ids,camera,&batch,side,side,view,&error),"actual painter boundary draw");
    const auto boundary=r::render_stats(scratch);
    check(boundary.culled==5&&boundary.submitted==count-5,"exact screen and reflected-axis boundary culling");
    auto malformed=records[0].sprite;malformed.tint[0]=NAN;
    check(e::ecs_set(world,records[0].entity,ids.sprite,&malformed)==e::ECS_OK&&
          !r::render_draw(scratch,world,ids,camera,&batch,side,side,view,&error)&&
          strstr(error.message,"invalid sprite component"),"offscreen malformed sprite still rejected");
    check(e::ecs_set(world,records[0].entity,ids.sprite,&records[0].sprite)==e::ECS_OK,
          "restore malformed sprite");
    auto invalid_matrix=*static_cast<const s::GlobalTransform *>(
        e::ecs_get_const(world,records[0].entity,scene.global));
    invalid_matrix.matrix.values[3]=.1f;
    check(e::ecs_set(world,records[0].entity,scene.global,&invalid_matrix)==e::ECS_OK&&
          !r::render_draw(scratch,world,ids,camera,&batch,side,side,view,&error)&&
          strstr(error.message,"invalid sprite component"),"offscreen perspective matrix still rejected");
    printf("ECS painter boundary: %u visible, %u culled; invalid sprite/matrix fail closed\n",
           boundary.submitted,boundary.culled);
    r::render_destroy(scratch);
    for(auto h:handles)check(a::asset_release(server,h)==a::ASSET_OK,"painter texture release");
    a::asset_server_destroy(server);s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);
}
}
int main(){
    p::Window window{};p::WindowError we{};
    check(p::window_open(&window,{"2D raster regression",64,64,3,3,0,true,false},&we),we.message);
    g::RenderTarget target{};g::Texture texture{};r::SpriteInstanceBatch batch{};
    const uint8_t white[]{255,255,255,255};
    check(g::target_create(&target,64,64,true,false,g::TextureFilter::nearest,&error)&&
          g::texture_create(&texture,1,1,g::TextureFormat::rgba8,g::TextureFilter::nearest,white,&error)&&
          r::sprite_instance_batch_create(&batch,&error),"create real GL targets");
    g::target_bind(&target);glViewport(0,0,64,64);glClearColor(0,0,1,1);glClear(GL_COLOR_BUFFER_BIT);
    // Reproduce incompatible raster/sampling state from a prior pass.
    glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_FALSE);glPolygonMode(GL_FRONT_AND_BACK,GL_LINE);
    glEnable(GL_STENCIL_TEST);glStencilFunc(GL_NEVER,0,~0u);glEnable(GL_RASTERIZER_DISCARD);
    glEnable(GL_COLOR_LOGIC_OP);glLogicOp(GL_CLEAR);glEnable(GL_CULL_FACE);
    GLuint sampler{};glGenSamplers(1,&sampler);glBindSampler(0,sampler);
    const r::SpriteInstance sprite{{0,0},{32,0},{0,32},{0,0},{1,1},{1,0,0,.5f}};
    check(r::sprite_instance_batch_draw(&batch,texture.id,&sprite,1,64,64,{0,0,64,64},r::BlendMode::alpha,&error),"draw sprite");
    uint8_t pixel[4]{};check(g::read_rgba({16,48,1,1},pixel,4,&error)&&pixel[0]>=126&&pixel[0]<=129&&pixel[2]>=126&&pixel[2]<=129&&pixel[3]==255,"blended interior visible");
    check(g::read_rgba({48,16,1,1},pixel,4,&error)&&pixel[0]==0&&pixel[2]==255,"outside sprite unchanged");
    GLint bound{},polygon[2]{};GLboolean mask[4]{};
    glGetIntegerv(GL_SAMPLER_BINDING,&bound);glGetIntegerv(GL_POLYGON_MODE,polygon);glGetBooleanv(GL_COLOR_WRITEMASK,mask);
    check(!bound&&polygon[0]==GL_FILL&&mask[0]&&mask[1]&&mask[2]&&mask[3]&&!glIsEnabled(GL_STENCIL_TEST)&&
          !glIsEnabled(GL_RASTERIZER_DISCARD)&&!glIsEnabled(GL_COLOR_LOGIC_OP)&&!glIsEnabled(GL_BLEND),"shared 2D state contract");
    glDeleteSamplers(1,&sampler);
    slot_sampling_test(target,batch);
    painter_test(target,batch);
    r::sprite_instance_batch_destroy(&batch);g::texture_destroy(&texture);g::target_destroy(&target);p::window_close(&window);
    puts("Renderer2D actual sprite pixels after incompatible prior pass state PASS");
}
