#include "content/content.hpp"
#include "content/client_visuals.hpp"
#include "content/match_config.hpp"
#include "simulation/match/match.hpp"
#include "simulation/world/world_identity.hpp"
#include "support/combat_fixture.hpp"
#include "asset_wait.hpp"
#include "client/assets/assets.hpp"
#include "client/render/ground_view.hpp"
#include "presentation/world.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/post.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/graphics/target.hpp"
#include <GL/glew.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace r=veingine::renderer3d;
namespace g=veingine::graphics;
namespace p=veingine::platform;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Ground renderer line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *path,const void *bytes=nullptr,size_t size=0){
    a::AssetHandle h{};a::AssetInfo info{};
    auto rc=bytes?a::asset_request_memory(server,type,path,0,bytes,size,&h):a::asset_request(server,type,path,0,&h);
    if(rc!=a::ASSET_OK||!veinbash_test::wait_asset(server,h,&info,5000)||info.state!=a::ASSET_READY){fprintf(stderr,"Asset failure: %s\n",path);abort();}
    return h;
}
bool rejects(a::AssetServer *server,a::AssetTypeId type,const char *path){
    a::AssetHandle h{};a::AssetInfo info{};
    return a::asset_request(server,type,path,0,&h)==a::ASSET_OK&&veinbash_test::wait_asset(server,h,&info,5000)&&
        info.state==a::ASSET_FAILED&&a::asset_release(server,h)==a::ASSET_OK;
}
struct Visibility {v::MatchRuntime *match;e::EcsEntity owner;};
bool visible(void *ctx,float x,float z){const auto &read=*static_cast<Visibility *>(ctx);return v::match_visible(*read.match,read.owner,x,z);}
bool same(a::AssetHandle a,a::AssetHandle b){return a.owner==b.owner&&a.slot==b.slot&&a.generation==b.generation;}
bool draw_ground(v::PresentationWorld &world,const r::RenderComponents &ids,r::RenderScratch *scratch,
        const r::LitProgram &program,r::PostPass *post,g::RenderTarget &target,g::RenderTarget &display,e::EcsEntity proxy,float x,float y,float z,const r::Bounds3D &bounds,const char *path){
    if(veingine::scene::hierarchy_update(world.hierarchy,world.ecs,world.scene)!=veingine::scene::HIERARCHY_OK){fprintf(stderr,"Ground draw hierarchy failed\n");return false;}
    // Framing follows actual common native bounds, not item/resource identity.
    float extent=0;for(unsigned i=0;i<3;++i)extent=fmaxf(extent,bounds.max[i]-bounds.min[i]);
    const float center=y+(bounds.min[1]+bounds.max[1])*.5f;
    const r::View3D camera{{x+extent,center+extent,z+1.7f*extent},{x,center,z},{0,1,0},.65f,320.f/240.f,.02f,20};
    r::DirectionalLightParams light{{.5f,.8f,.5f},{2,1.8f,1.4f},{.22f,.24f,.28f}};
    light.environment.hemisphere=true;
    light.environment.sky[0]=.42f;light.environment.sky[1]=.48f;light.environment.sky[2]=.56f;
    light.environment.ground[0]=.16f;light.environment.ground[1]=.13f;light.environment.ground[2]=.11f;
    light.environment.rim_color[0]=.25f;light.environment.rim_color[1]=.29f;light.environment.rim_color[2]=.34f;
    light.environment.rim_strength=.17f;
    const r::RenderItem item{proxy,{}};g::RenderError error{};g::target_bind(&target);
    glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);glDepthFunc(GL_LESS);glClearDepth(1);glClearColor(.02f,.03f,.04f,1);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    if(!r::render_draw_entities(scratch,world.ecs,ids,&item,1,camera,light,program,&error)||
       r::render_stats(scratch).submitted!=1||!r::render_stats(scratch).triangles){const auto stats=r::render_stats(scratch);fprintf(stderr,"Ground explicit draw: %s submit=%u culled=%u unavailable=%u triangles=%llu\n",error.message,stats.submitted,stats.culled,stats.unavailable,(unsigned long long)stats.triangles);return false;}
    r::Matrix4 projection{};
    if(!r::projection_perspective(&projection,camera.vertical_fov,camera.aspect,camera.near_plane,camera.far_plane)||
       !r::post_draw(post,target,&display,320,240,projection,{1,.15f,.5f,.01f,12},&error)){fprintf(stderr,"Ground HDR post: %s\n",error.message);return false;}
    g::target_bind(&display);uint8_t rgb[320*240*3]{};glReadPixels(0,0,320,240,GL_RGB,GL_UNSIGNED_BYTE,rgb);
    uint32_t changed=0;for(size_t i=0;i<sizeof(rgb);i+=3)changed+=abs(int(rgb[i])-int(rgb[0]))>5||abs(int(rgb[i+1])-int(rgb[1]))>5||abs(int(rgb[i+2])-int(rgb[2]))>5;
    if(changed<10){fprintf(stderr,"Ground draw pixels changed=%u GL error=%u\n",changed,glGetError());return false;}
    FILE *f=fopen(path,"wb");if(!f)return false;fprintf(f,"P6\n320 240\n255\n");
    bool ok=true;for(int y=239;y>=0;--y)ok=fwrite(rgb+size_t(y)*320*3,1,320*3,f)==320*3&&ok;
    return fclose(f)==0&&ok;
}
bool actual_lod(v::PresentationWorld &present,const r::RenderComponents &ids,e::EcsComponent lod,
                const v::ClientAssets &assets,e::EcsEntity proxy,float x,float y,float z){
    const auto *selected=static_cast<const r::MeshLod *>(e::ecs_get_const(present.ecs,proxy,lod));
    if(!selected||selected->set>=assets.lod_count)return false;
    const auto &set=assets.lod_sets[selected->set];
    if(!r::lod_validate(assets.server,assets.mesh_type,set))return false;
    e::EcsEntity camera{};const r::Camera3D c{.65f,320.f/240.f,.02f,200};
    if(e::ecs_spawn(present.ecs,{&ids.camera,1},&camera)!=e::ECS_OK||e::ecs_set(present.ecs,camera,ids.camera,&c)!=e::ECS_OK)return false;
    float extent=0;for(unsigned i=0;i<3;++i)extent=fmaxf(extent,set.bounds.max[i]-set.bounds.min[i]);
    // These are finite QA camera distances relative to measured native bounds.
    const float distances[]{extent,extent*4.5f,extent*30,extent};
    const uint32_t expected[]{0,1,2,0};
    bool ok=true;for(unsigned i=0;i<4&&ok;++i){
        const veingine::scene::Transform t{{x,y+(set.bounds.min[1]+set.bounds.max[1])*.5f,z+distances[i]}};
        r::LodStats stats{};ok=e::ecs_set(present.ecs,camera,present.scene.local,&t)==e::ECS_OK&&
            veingine::scene::hierarchy_update(present.hierarchy,present.ecs,present.scene)==veingine::scene::HIERARCHY_OK&&
            r::lod_update(present.ecs,ids,lod,assets.lod_sets,assets.lod_count,assets.server,assets.mesh_type,camera,240,&stats);
        const auto *mesh=static_cast<const r::MeshRenderer *>(e::ecs_get_const(present.ecs,proxy,ids.mesh));
        ok=ok&&stats.entities==1&&mesh&&same(mesh->mesh,set.levels[expected[i]].mesh);
        if(!ok)fprintf(stderr,"Ground LOD phase %u (distance %.3fm, expected %u) failed\n",i,distances[i],expected[i]);
    }
    return e::ecs_despawn(present.ecs,camera)==e::ECS_OK&&ok;
}
}
int main(int argc,char **argv){
    CHECK(argc==2);p::Window window{};p::WindowError we{};
    CHECK(p::window_open(&window,{"Actual ground resource fixture",320,240,3,3,0,true,false},&we));
    v::ClientAssets assets{};assets.limits={128,1<<20,2<<20,65536,1000000};assets.limits.physical_inventory_profile=true;
    auto *server=a::asset_server_create({argv[1],32,12,4,1,1024,16<<20,64<<20,4096});CHECK(server);assets.server=server;
    a::AssetTypeId ct{},et{},mt{},wt{},vt{},srgb{};
    CHECK(a::asset_register(server,v::content_asset_loader(&assets.limits),&ct)==a::ASSET_OK&&
          a::asset_register(server,v::economy_content_asset_loader(&assets.limits),&et)==a::ASSET_OK&&
          a::asset_register(server,v::match_config_loader(),&mt)==a::ASSET_OK&&
          a::asset_register(server,v::environment_config_loader(),&wt)==a::ASSET_OK&&
          a::asset_register(server,v::visual_config_loader(),&vt)==a::ASSET_OK&&
          a::asset_register(server,r::mesh_file_asset_loader(&assets.mesh_settings),&assets.mesh_type)==a::ASSET_OK&&
          a::asset_register(server,g::texture_asset_loader(&assets.texture_settings),&assets.texture_type)==a::ASSET_OK&&
          a::asset_register(server,g::texture_asset_loader(&assets.srgb_settings),&srgb)==a::ASSET_OK&&
          a::asset_register(server,r::pbr_material_asset_loader(),&assets.material_type)==a::ASSET_OK);
    CHECK(rejects(server,vt,"duplicate.lua")&&rejects(server,vt,"missing_binding.lua"));
    const auto ch=request(server,ct,"scenario.lua"),eh=request(server,et,"economy.lua"),
        mh=request(server,mt,"match.lua"),wh=request(server,wt,"environment.lua"),vh=request(server,vt,"visuals.lua");
    const auto *c=static_cast<const v::Content *>(a::asset_get(server,ch,ct));
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(server,eh,et));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(server,mh,mt));
    const auto *weather=static_cast<const v::EnvironmentConfig *>(a::asset_get(server,wh,wt));
    const auto *visual=static_cast<const v::VisualConfig *>(a::asset_get(server,vh,vt));CHECK(c&&raw&&cfg&&weather&&visual&&visual->ground_model_count==2);
    v::GroundModelAsset models[2]{};r::MeshLodSet sets[2]{};r::MeshLodLevel levels[2][3]{};
    for(uint32_t i=0;i<2;++i){
        const auto model=visual->ground_models[i];uint32_t binding{};
        CHECK(v::content_find_resource(*c,model.resource,&models[i].resource)&&v::visual_find_binding(*visual,model.mesh,&binding));
        const auto bd=visual->bindings[binding];CHECK(bd.lod_count==3);
        const auto mat=visual->materials[bd.material];r::PbrMaterialAsset pbr{};
        pbr.albedo=request(server,srgb,mat.albedo);pbr.orm=request(server,assets.texture_type,mat.orm);pbr.normal=request(server,assets.texture_type,mat.normal);
        pbr.metallic=mat.metallic;pbr.roughness=mat.roughness;pbr.ao=mat.ao;pbr.normal_scale=mat.normal_scale;pbr.team_strength=mat.team_strength;
        const auto size=r::pbr_material_asset_size();auto *bytes=malloc(size);CHECK(bytes&&r::pbr_material_asset_encode(bytes,size,pbr));
        models[i].material=request(server,assets.material_type,model.resource,bytes,size);free(bytes);
        for(uint32_t j=0;j<3;++j){
            levels[i][j]={request(server,assets.mesh_type,bd.lods[j].mesh),bd.lods[j].min_pixels};
            const auto *mesh=static_cast<const r::Mesh3D *>(a::asset_get(server,levels[i][j].mesh,assets.mesh_type));
            CHECK(mesh&&!mesh->joint_count&&mesh->has_bounds);
            for(unsigned k=0;k<3;++k){if(!j||mesh->bounds.min[k]<sets[i].bounds.min[k])sets[i].bounds.min[k]=mesh->bounds.min[k];
                if(!j||mesh->bounds.max[k]>sets[i].bounds.max[k])sets[i].bounds.max[k]=mesh->bounds.max[k];}
        }
        models[i].mesh=levels[i][0].mesh;sets[i].levels=levels[i];sets[i].count=3;
    }
    if(models[0].resource>models[1].resource){const auto t=models[0];models[0]=models[1];models[1]=t;}
    assets.ground_models=models;assets.ground_model_count=2;assets.lod_sets=sets;assets.lod_count=2;
    char error[512]{};auto *m=v::match_create(c,raw,weather,*cfg,{},error,sizeof(error));if(!m)fprintf(stderr,"%s\n",error);CHECK(m);
    auto *stock=v::logistics_inventory(m->logistics);const auto alpha=m->players[0].entity,beta=m->players[1].entity;
    const auto actor=veinbash_test::subject(*m,"strong",0);CHECK(actor.generation);
    const auto *player=static_cast<const v::Player *>(e::ecs_get_const(m->world.ecs,alpha,m->world.player));CHECK(player);const auto hq=player->headquarters;
    CHECK(veinbash_test::reach_storage(*m,actor,hq));v::ItemInstanceView kit[2]{};uint32_t count{};
    CHECK(v::inventory_read_instances(stock,alpha,hq,kit,2,&count)&&count==2);
    const auto bag=kit[0].entity;const auto bag_id=v::world_identity(m->world,bag);
    CHECK(v::match_equip_item_instance(m,alpha,actor,bag_id,0)==v::INVENTORY_OK);
    uint32_t ore{},pack{};CHECK(v::content_find_resource(*c,"ore",&ore)&&v::content_find_resource(*c,"pack",&pack));
    const auto mine=v::logistics_deposit_entity(m->logistics,0);uint64_t load{};
    CHECK(veinbash_test::order(*m,actor,{v::ORDER_GATHER,mine,hq}));
    for(uint32_t t=0;t<4000&&load<3;++t)CHECK(v::match_tick(m)&&v::inventory_quantity(stock,bag,ore,&load));
    CHECK(load>=3&&veinbash_test::order(*m,actor,{v::ORDER_STOP})&&veinbash_test::reach_storage(*m,actor,hq));
    const float x=-2.f,z=-4.5f;CHECK(v::match_visible(*m,alpha,x,z)&&!v::match_visible(*m,beta,x,z));
    uint64_t sr{},dr{};CHECK(v::inventory_read_revision(stock,alpha,bag,&sr));
    e::EcsEntity ground{};v::GroundStackView view{};v::InventoryEndpoint first{bag};
    CHECK(v::match_drop_stack(m,alpha,actor,first,{ore,2},sr,x,z,&ground)==v::INVENTORY_OK&&v::inventory_ground_stack_view(stock,ground,&view));
    const auto ground_id=v::world_identity(m->world,ground);CHECK(ground_id);
    v::PresentationWorld present{};r::RenderComponents ids{};e::EcsComponent lod{};v::GroundPresentation gp{};
    CHECK(v::presentation_create(&present,m->world.ecs,m->world.scene,{16,32,32})&&
          r::render_register(present.ecs,present.scene,&ids)==e::ECS_OK&&r::lod_register(present.ecs,ids,&lod)==e::ECS_OK&&
          v::ground_view_create(gp,present,5));
    Visibility local{m,alpha};
    auto update=[&](){return v::ground_view_update(gp,present,m->world,ids,lod,assets,stock,visible,&local)&&v::presentation_sync(present);};
    assets.ground_model_count=0;CHECK(!update()&&!v::presentation_proxy(present,ground).generation);
    assets.ground_model_count=2;CHECK(update());const auto proxy=v::presentation_proxy(present,ground);CHECK(proxy.generation);
    const auto *mesh=static_cast<const r::MeshRenderer *>(e::ecs_get_const(present.ecs,proxy,ids.mesh));
    const v::GroundModelAsset *model=nullptr;for(auto &entry:models)if(entry.resource==ore)model=&entry;
    CHECK(mesh&&model&&same(mesh->mesh,model->mesh)&&same(mesh->material,model->material)&&e::ecs_has(present.ecs,proxy,lod));
    g::RenderError render_error{};r::LitProgram program{};g::RenderTarget target{},display{};
    auto *scratch=r::render_create(8,server,assets.mesh_type,assets.texture_type,assets.material_type);
    auto *post=r::post_create(&render_error);
    CHECK(scratch&&post&&r::lit_program_create(&program,&render_error)&&
          g::target_create(&target,320,240,g::TargetColorFormat::rgba16f,true,g::TextureFilter::nearest,&render_error)&&
          g::target_create(&display,320,240,true,false,g::TextureFilter::nearest,&render_error));
    CHECK(actual_lod(present,ids,lod,assets,proxy,view.x,view.y,view.z));
    uint32_t lod_set{};CHECK(v::client_mesh_lod(assets,model->mesh,&lod_set));
    CHECK(draw_ground(present,ids,scratch,program,post,target,display,proxy,view.x,view.y,view.z,sets[lod_set].bounds,"ground-ore.ppm"));
    CHECK(update()&&v::presentation_proxy(present,ground)==proxy);
    CHECK(v::inventory_read_revision(stock,alpha,bag,&dr)&&
          v::match_pickup_stack(m,alpha,actor,ground_id,first,1,view.revision,dr)==v::INVENTORY_OK&&
          v::inventory_ground_stack_view(stock,ground,&view)&&view.amount.quantity==1&&update()&&v::presentation_proxy(present,ground)==proxy);
    local.owner=beta;CHECK(update()&&!v::presentation_proxy(present,ground).generation&&!e::ecs_alive(present.ecs,proxy));
    local.owner=alpha;CHECK(update());const auto visible_proxy=v::presentation_proxy(present,ground);CHECK(visible_proxy.generation&&visible_proxy!=proxy);
    CHECK(v::inventory_read_revision(stock,alpha,bag,&dr)&&
          v::match_pickup_stack(m,alpha,actor,ground_id,first,1,view.revision,dr)==v::INVENTORY_OK&&
          !e::ecs_alive(m->world.ecs,ground)&&update()&&!e::ecs_alive(present.ecs,visible_proxy));
    CHECK(v::inventory_read_revision(stock,alpha,actor,&sr)&&v::match_drop_item_instance(m,alpha,actor,bag_id,0,sr,x,z)==v::INVENTORY_OK);
    v::GroundItemView gv{};CHECK(v::inventory_ground_view(stock,bag,&gv)&&update());const auto bag_proxy=v::presentation_proxy(present,bag);CHECK(bag_proxy.generation);
    const auto *bag_mesh=static_cast<const r::MeshRenderer *>(e::ecs_get_const(present.ecs,bag_proxy,ids.mesh));model=nullptr;for(auto &entry:models)if(entry.resource==pack)model=&entry;
    CHECK(model&&bag_mesh&&same(bag_mesh->mesh,model->mesh)&&same(bag_mesh->material,model->material)&&
          actual_lod(present,ids,lod,assets,bag_proxy,gv.x,gv.y,gv.z)&&v::client_mesh_lod(assets,model->mesh,&lod_set)&&
          draw_ground(present,ids,scratch,program,post,target,display,bag_proxy,gv.x,gv.y,gv.z,sets[lod_set].bounds,"ground-bag.ppm"));
    CHECK(v::inventory_read_revision(stock,alpha,actor,&dr)&&v::match_pickup_item_instance(m,alpha,actor,bag_id,0,gv.revision,dr)==v::INVENTORY_OK&&
          e::ecs_alive(m->world.ecs,bag)&&v::world_identity(m->world,bag)==bag_id&&!e::ecs_has(m->world.ecs,bag,m->world.scene.local)&&
          update()&&!e::ecs_alive(present.ecs,bag_proxy)&&!v::presentation_proxy(present,bag).generation&&v::inventory_integrity(stock));
    puts("Ground renderer actual native GPU assets, canonical partial/full, fog, same alive item generation and missing mapping PASS");
    g::target_destroy(&display);g::target_destroy(&target);r::post_destroy(post);r::lit_program_destroy(&program);r::render_destroy(scratch);
    v::ground_view_destroy(gp);v::presentation_destroy(&present);v::match_destroy(m);
    a::asset_server_destroy(server);p::window_close(&window);return 0;
}
