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
        auto reference=[&](bool reverse,uint8_t *pixels){
            clear();
            for(uint32_t i=0;i<count;++i){
                const auto &record=records[order[reverse?count-1-i:i]];
                check(r::sprite_instance_batch_draw(&batch,record.texture,&record.instance,1,side,side,
                                                    view,record.sprite.blend,&error),"independent painter draw");
            }
            check(g::read_rgba(view,pixels,sizeof(actual),&error),"independent painter readback");
        };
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
    }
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
    painter_test(target,batch);
    r::sprite_instance_batch_destroy(&batch);g::texture_destroy(&texture);g::target_destroy(&target);p::window_close(&window);
    puts("Renderer2D actual sprite pixels after incompatible prior pass state PASS");
}
