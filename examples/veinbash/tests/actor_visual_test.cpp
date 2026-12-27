#include "../../../tests/skeleton_fixture.hpp"
#include "asset_wait.hpp"
#include "client/render/actor_visuals.hpp"
#include "client/render/actor_sections.hpp"
#include "client/assets/lod.hpp"
#include "simulation/actors/actor_timing.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/scene/visibility.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace an=veingine::animation;
namespace e=veingine::ecs;
namespace r=veingine::renderer3d;
namespace s=veingine::scene;

static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Veinbash actor visual: %s\n",label);exit(1);}
}
constexpr an::AffineMatrix identity{{1,0,0,0,0,1,0,0,0,0,1,0}};
constexpr an::Joint joint{an::root_joint,identity};
constexpr an::AffineMatrix frames[]{identity,identity};
constexpr an::Clip clips[]{{2,2,frames},{2,2,frames}};
constexpr r::SkinClip palette_clips[]{{0,2,2},{2,2,2}};
template<typename T> static a::AssetError decoded(a::AssetArena *arena,const T &value,void **out){
    auto *p=static_cast<T *>(a::asset_allocate(arena,sizeof(T),alignof(T)));
    if(!p)return {a::asset_allocation_status(arena),0};
    *p=value;*out=p;return {a::ASSET_OK,0};
}
static a::SkeletonLayoutId skeleton(){
    uint8_t bind[skeleton_fixture::record]{};
    skeleton_fixture::layout(bind);a::SkeletonLayoutId id{};
    check(a::skeleton_layout_decode({bind,sizeof(bind)},1,&id),"fixture skeleton");
    return id;
}
static a::AssetError rig(const a::AssetInput &input,a::AssetArena *arena,void *,void **out){
    return decoded(arena,an::RigData{1,2,&joint,clips,skeleton(),input.size,a::crc32c(input.bytes,input.size)},out);
}
static a::AssetError palette(const a::AssetInput &input,a::AssetArena *arena,void *,void **out){
    // CPU fixture has valid timing metadata, no graphics context or GL handles.
    return decoded(arena,r::SkinPalette{0,0,1,4,2,palette_clips,skeleton(),input.size,a::crc32c(input.bytes,input.size)},out);
}
static a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key){
    const char byte{};a::AssetHandle handle{};
    check(a::asset_request_memory(server,type,key,0,&byte,sizeof(byte),&handle)==a::ASSET_OK,"request fixture asset");
    a::AssetInfo info{};
    check(veinbash_test::wait_asset(server,handle,&info,2000)&&info.state==a::ASSET_READY,"publish fixture asset");
    return handle;
}
static a::AssetError mesh_metadata(const a::AssetInput &,a::AssetArena *arena,void *,void **out){
    r::Mesh3D m{};
    m.vao=1;m.layout_valid=true;m.frames=1;m.vertex_count=3;m.has_bounds=true;
    m.bounds={{-1,0,-1},{1,2,1}};
    return decoded(arena,m,out);
}
static void construction_lod(v::ClientAssets &assets,e::EcsWorld *world,const r::RenderComponents &ids){
    e::EcsComponent lod_id{};e::EcsEntity site{},camera{};
    check(r::lod_register(world,ids,&lod_id)==e::ECS_OK&&
          e::ecs_spawn(world,{&lod_id,1},&site)==e::ECS_OK&&
          e::ecs_spawn(world,{&ids.camera,1},&camera)==e::ECS_OK,"construction render entity and camera");
    check(a::asset_register(assets.server,{mesh_metadata,nullptr,nullptr,nullptr,r::mesh_asset_type_tag()},&assets.mesh_type)==a::ASSET_OK,
          "register test-only CPU metadata for resident LOD sets");
    const auto scaffold=request(assets.server,assets.mesh_type,"scaffold"),
        scaffold_low=request(assets.server,assets.mesh_type,"scaffold-low"),
        finished=request(assets.server,assets.mesh_type,"finished"),
        finished_low=request(assets.server,assets.mesh_type,"finished-low"),
        plain=request(assets.server,assets.mesh_type,"plain");
    const a::AssetHandle material{};
    const r::MeshLodLevel before[]{{scaffold,100},{scaffold_low,0}},after[]{{finished,100},{finished_low,0}};
    const r::Bounds3D bounds{{-1,0,-1},{1,2,1}};
    r::MeshLodSet sets[]{{before,2,bounds},{after,2,bounds}};
    size_t offsets[2]{};uint64_t counts[4]{};
    assets.lod_sets=sets;assets.lod_count=2;assets.lod_offsets=offsets;
    assets.lod_triangles=counts;assets.lod_triangle_capacity=4;
    check(v::client_prepare_lods(assets),"preflight shared prepared LOD cache");
    r::MeshRenderer old{};old.mesh=scaffold;old.has_bounds=true;old.team_color[0]=.5f;
    check(e::ecs_set(world,site,ids.mesh,&old)==e::ECS_OK&&
          v::client_replace_lod_mesh(assets,world,site,ids.mesh,lod_id,finished,material),"switch to finished LOD set");
    const auto *lod=static_cast<const r::MeshLod *>(e::ecs_get_const(world,site,lod_id));
    const auto *mesh=static_cast<const r::MeshRenderer *>(e::ecs_get_const(world,site,ids.mesh));
    check(lod&&lod->set==1&&mesh&&mesh->mesh.slot==finished.slot&&mesh->material.slot==material.slot&&
          !mesh->has_bounds&&mesh->team_color[0]==.5f,"replace stale handle and bounds, preserve draw metadata");
    const r::Camera3D c{1,1,.1f,1000};
    check(e::ecs_set(world,camera,ids.camera,&c)==e::ECS_OK,"camera projection");
    s::Transform position{};position.translation.z=-5;
    s::GlobalTransform global{};
    check(s::transform_matrix(position,&global.matrix)&&e::ecs_set(world,site,ids.scene.global,&global)==e::ECS_OK,
          "near zoom presentation matrix");
    check(s::transform_matrix({},&global.matrix)&&e::ecs_set(world,camera,ids.scene.global,&global)==e::ECS_OK&&
          r::lod_update_prepared(world,ids,lod_id,assets.prepared_lods,assets.server,camera,1080)&&mesh->mesh.slot==finished.slot,
          "near evaluation uses finished high mesh");
    position.translation.z=-250;
    check(s::transform_matrix(position,&global.matrix)&&e::ecs_set(world,site,ids.scene.global,&global)==e::ECS_OK&&
          r::lod_update_prepared(world,ids,lod_id,assets.prepared_lods,assets.server,camera,1080)&&mesh->mesh.slot==finished_low.slot,
          "far evaluation uses finished lower mesh, never old scaffold");
    check(v::client_replace_lod_mesh(assets,world,site,ids.mesh,lod_id,plain,material)&&
          !e::ecs_has(world,site,lod_id)&&r::lod_update_prepared(world,ids,lod_id,assets.prepared_lods,assets.server,camera,1080),
          "final mesh without LOD removes scaffold binding");
    mesh=static_cast<const r::MeshRenderer *>(e::ecs_get_const(world,site,ids.mesh));
    check(mesh&&mesh->mesh.slot==plain.slot&&!mesh->has_bounds,"plain final model remains selected");
    check(v::client_replace_lod_mesh(assets,world,site,ids.mesh,lod_id,{},{})&&
          !e::ecs_has(world,site,ids.mesh)&&e::ecs_has(world,site,ids.scene.local),
          "invisible final prefab removes the scaffold renderer, not transform");
    assets.lod_sets=nullptr;assets.lod_count=0;assets.lod_offsets=nullptr;assets.lod_triangles=nullptr;
    assets.lod_triangle_capacity=0;assets.prepared_lods={};
}
// Renderer lifecycle fixture only: callback inputs simulate a validated
// reader; actual anatomical authority/finite crafting is tested through SDL.
struct SectionRead {bool missing{},covered{},ancestor{};};
static bool section_slot(void *opaque,uint32_t slot,uint32_t *resource){
    const auto &read=*static_cast<const SectionRead *>(opaque);
    if(slot==0)*resource=7;
    else if(slot==1)*resource=read.covered?8:v::inventory_no_item;
    else return false;
    return true;
}
static bool section_region(void *opaque,v::AnatomyRegionRef,v::AnatomyRegionState *state){
    const auto &read=*static_cast<const SectionRead *>(opaque);
    *state=read.ancestor?v::ANATOMY_ANCESTOR_MISSING:read.missing?v::ANATOMY_CUT_BOUNDARY:v::ANATOMY_PRESENT;return true;
}
static void sparse_regions(){
    auto *world=e::ecs_create({4,32,32});check(world,"region fixture world");
    s::SceneComponents scene{};r::RenderComponents ids{};v::ActorVisualComponents visual{};
    check(s::scene_register(world,&scene)==e::ECS_OK&&r::render_register(world,scene,&ids)==e::ECS_OK&&
          v::actor_visual_register_proxy(world,&visual),"region fixture register");
    e::EcsEntity proxy{},body{};const e::EcsComponent required[]{ids.mesh,ids.skin};
    check(e::ecs_spawn(world,{nullptr,0},&proxy)==e::ECS_OK&&e::ecs_spawn(world,{required,2},&body)==e::ECS_OK,"region fixture body");
    v::RegionSectionAsset sections[2]{};sections[0].present={1,1,1};sections[0].missing={1,2,1};
    sections[0].cover_slot=1;sections[0].cover_resource=8;
    sections[1].present={1,3,1};sections[1].slot=0;sections[1].resource=7;
    v::ActorSkinAsset skin{};skin.sections=sections;skin.section_count=2;
    v::ClientAssets assets{};SectionRead source{};const v::ActorVisualRead read{&source,section_slot,nullptr,section_region};
    uint32_t count{};e::EcsEntity intact[2]{},current[2]{};
    check(!v::actor_regions_attach(world,ids,visual,assets,skin,proxy,body,{&source,section_slot})&&e::ecs_entity_count(world)==2,"missing reader fails before creating sections");
    check(v::actor_regions_attach(world,ids,visual,assets,skin,proxy,body,read)&&
          v::actor_regions_parts(world,visual,proxy,intact,2,&count)&&count==2&&e::ecs_entity_count(world)==4,"only actual visible sections allocate");
    const auto initial=e::ecs_stats(world);
    const r::SkinRenderer pose{{1,9,1},2,3,.5f};bool dirty{};
    for(uint32_t i=0;i<1000;++i)check(v::actor_regions_update(world,ids,visual,assets,skin,proxy,pose,read,&dirty)&&!dirty,"unchanged region state has no structural work");
    check(v::actor_regions_parts(world,visual,proxy,current,2,&count)&&count==2&&current[0]==intact[0]&&current[1]==intact[1]&&
          e::ecs_stats(world).allocated_bytes==initial.allocated_bytes,"same entity generations and bytes after 1000 updates");
    source.missing=true;
    check(v::actor_regions_update(world,ids,visual,assets,skin,proxy,pose,read,&dirty)&&dirty&&e::ecs_entity_count(world)==4&&
          v::actor_regions_reconcile(world,ids,visual,assets,skin,proxy,body,read)&&v::actor_regions_parts(world,visual,proxy,current,2,&count)&&count==1&&
          current[0]==intact[0]&&!e::ecs_alive(world,intact[1])&&e::ecs_entity_count(world)==3,"loss retires sleeve and switches body slot without structural query mutation");
    source.covered=true;
    check(v::actor_regions_update(world,ids,visual,assets,skin,proxy,pose,read,&dirty)&&dirty&&
          v::actor_regions_reconcile(world,ids,visual,assets,skin,proxy,body,read)&&v::actor_regions_parts(world,visual,proxy,nullptr,0,&count)&&!count&&
          !e::ecs_alive(world,intact[0])&&e::ecs_entity_count(world)==2,"covered stump is retired, not a hidden unused child");
    source.covered=false;
    check(v::actor_regions_update(world,ids,visual,assets,skin,proxy,pose,read,&dirty)&&dirty&&
          v::actor_regions_reconcile(world,ids,visual,assets,skin,proxy,body,read)&&v::actor_regions_parts(world,visual,proxy,current,2,&count)&&
          count==1&&current[0]!=intact[0],"uncover recreates valid generation");
    const auto stump=current[0];source.ancestor=true;
    check(v::actor_regions_update(world,ids,visual,assets,skin,proxy,pose,read,&dirty)&&dirty&&
          v::actor_regions_reconcile(world,ids,visual,assets,skin,proxy,body,read)&&
          v::actor_regions_parts(world,visual,proxy,nullptr,0,&count)&&!count&&!e::ecs_alive(world,stump)&&
          v::actor_regions_detach(world,visual,proxy)&&e::ecs_entity_count(world)==2,"ancestor loss retires child stump even without a replacement");
    source.ancestor=false;
    // A one-free-entity limit fails on the second section; attach rolls back
    // both the first child and its sparse list, leaving no orphan.
    e::EcsEntity blocker{};check(e::ecs_spawn(world,{nullptr,0},&blocker)==e::ECS_OK,"reserve one remaining entity");
    source.missing=false;
    check(!v::actor_regions_attach(world,ids,visual,assets,skin,proxy,body,read)&&
          v::actor_regions_parts(world,visual,proxy,nullptr,0,&count)&&!count&&e::ecs_entity_count(world)==3,"bounded partial attach rollback");
    printf("Sparse sections CPU: 1000 unchanged updates, exact bytes %zu, visible count 2->1->0->1; capacity rollback PASS\n",initial.allocated_bytes);
    e::ecs_destroy(world);
}
static bool same(const s::Transform &a,const s::Transform &b){
    return a.translation.x==b.translation.x&&a.translation.y==b.translation.y&&a.translation.z==b.translation.z&&
           a.rotation.x==b.rotation.x&&a.rotation.y==b.rotation.y&&a.rotation.z==b.rotation.z&&a.rotation.w==b.rotation.w&&
           a.scale.x==b.scale.x&&a.scale.y==b.scale.y&&a.scale.z==b.scale.z;
}
// Two completely partitioned items and a mixed slot use one logical
// reservation each. Only real common geometry may own an attachment child.
struct PartitionRead {uint32_t item[2]{7,8};bool missing[2]{};};
static bool partition_slot(void *opaque,uint32_t slot,uint32_t *resource){
    if(slot>=2)return false;
    *resource=static_cast<const PartitionRead *>(opaque)->item[slot];return true;
}
static bool partition_region(void *opaque,v::AnatomyRegionRef region,v::AnatomyRegionState *state){
    if(region.part>=2)return false;
    *state=static_cast<const PartitionRead *>(opaque)->missing[region.part]?v::ANATOMY_CUT_BOUNDARY:v::ANATOMY_PRESENT;return true;
}
static void partitioned_wearables(const v::ClientAssets &assets,const v::ActorSkinAsset &original){
    auto *world=e::ecs_create({32,64,64});check(world,"partition fixture world");
    s::SceneComponents scene{};r::RenderComponents ids{};v::ActorVisualComponents visual{};
    check(s::scene_register(world,&scene)==e::ECS_OK&&r::render_register(world,scene,&ids)==e::ECS_OK&&
          v::actor_visual_register_proxy(world,&visual),"partition fixture register");
    e::EcsEntity proxy{};check(e::ecs_spawn(world,{&scene.local,1},&proxy)==e::ECS_OK,"partition fixture root");
    v::WearableMeshAsset wearables[3]{};
    wearables[0].slot=0;wearables[0].resource=7;
    wearables[1].slot=1;wearables[1].resource=8;
    wearables[2].slot=1;wearables[2].resource=9;wearables[2].mesh={1,4,1};
    v::WearableFitAsset fit{7,{1,21,1},{1,22,1}};
    wearables[2].fit_slot=0;wearables[2].fits=&fit;wearables[2].fit_count=1;
    v::RegionSectionAsset sections[3]{};
    for(uint32_t i=0;i<3;++i){
        sections[i].slot=i<2?0:1;sections[i].resource=i<2?7:8;
        sections[i].region.part=i==1?1:0;sections[i].present={1,i+5,1};
    }
    auto skin=original;skin.wearables=wearables;skin.wearable_count=3;skin.wearable_core_slot_count=1;
    skin.sections=sections;skin.section_count=3;
    auto fixture=assets;fixture.skins=&skin;
    PartitionRead source{};const v::ActorVisualRead read{&source,partition_slot,nullptr,partition_region};
    const s::Transform root{};r::MeshRenderer draw{};draw.mesh={1,3,1};
    check(v::actor_visual_attach_proxy(world,ids,visual,fixture,proxy,0,0,root,draw,read,false)&&
          e::ecs_entity_count(world)==6,"three live sections, one real mixed-slot core, no dummy core");
    e::EcsEntity parts[4]{},initial[3]{};uint32_t count{};
    v::ActorVisualStats stats{};
    check(v::actor_visual_parts_proxy(world,visual,proxy,parts,4,&count)&&count==4&&
          v::actor_regions_parts(world,visual,proxy,initial,3,&count)&&count==3&&
          v::actor_visual_proxy_stats(world,ids,visual,fixture,proxy,read,&stats)&&!stats.wearables,
          "section-only alternatives hide common mesh, no fabricated visible common gear");
    const auto *core=static_cast<const r::MeshRenderer *>(e::ecs_get_const(world,parts[0],ids.mesh));
    check(core&&core->mesh.generation&&core->mesh.slot==wearables[2].mesh.slot,"mixed slot owns an actual alternate mesh");
    const auto memory=e::ecs_stats(world).allocated_bytes;
    // Real rig distinguishes a stationary committed work action from visual
    // movement caused only by remote position correction. Pending prediction
    // must continue to show gait despite the previous authority action sample.
    check(skin.handle_clip!=UINT32_MAX&&skin.move_clip!=skin.handle_clip,"distinct authored work and gait");
    v::ActorActionSample drop{};drop.kind=v::ACTOR_ACTION_DROP;drop.phase=.25f;drop.face_x=1;
    auto corrected=root;corrected.translation.x=.2f;
    check(v::actor_visual_update_proxy(world,ids,visual,fixture,proxy,corrected,.01,read,drop,true)&&
          v::actor_visual_proxy_stats(world,ids,visual,fixture,proxy,read,&stats)&&stats.clip==skin.handle_clip&&!stats.walking,
          "authoritative stationary DROP wins over residual render correction");
    corrected.translation.x=.4f;
    check(v::actor_visual_update_proxy(world,ids,visual,fixture,proxy,corrected,.01,read,drop,false)&&
          v::actor_visual_proxy_stats(world,ids,visual,fixture,proxy,read,&stats)&&stats.clip==skin.move_clip&&stats.walking,
          "actual predicted motion retains walking before reconciliation");
    check(!v::actor_visual_update_proxy(world,ids,visual,fixture,proxy,corrected,.01,read,{},true),"idle cannot claim stationary work");
    for(uint32_t i=0;i<1000;++i)
        check(v::actor_visual_update_proxy(world,ids,visual,fixture,proxy,root,.01,read),"partition unchanged update");
    e::EcsEntity unchanged[3]{};
    check(v::actor_regions_parts(world,visual,proxy,unchanged,3,&count)&&count==3&&
          unchanged[0]==initial[0]&&unchanged[1]==initial[1]&&unchanged[2]==initial[2]&&
          e::ecs_stats(world).allocated_bytes==memory,"unchanged region generations and allocation");
    source.missing[0]=true;
    check(v::actor_visual_update_proxy(world,ids,visual,fixture,proxy,root,.01,read)&&
          v::actor_regions_parts(world,visual,proxy,unchanged,3,&count)&&count==1&&unchanged[0]==initial[1]&&
          !e::ecs_alive(world,initial[0])&&!e::ecs_alive(world,initial[2]),"independent sections suppress only the lost region");
    source.missing[1]=true;source.item[1]=9;
    check(v::actor_visual_update_proxy(world,ids,visual,fixture,proxy,root,.01,read)&&
          v::actor_regions_parts(world,visual,proxy,nullptr,0,&count)&&count==0&&e::ecs_entity_count(world)==3&&
          v::actor_visual_proxy_stats(world,ids,visual,fixture,proxy,read,&stats)&&stats.wearables==1,
          "simultaneous losses retire all affected children, normal mixed alternative appears");
    const auto *fitted=static_cast<const r::MeshRenderer *>(e::ecs_get_const(world,parts[0],ids.mesh));
    check(fitted&&fitted->mesh.slot==fit.mesh.slot&&fitted->material.slot==fit.material.slot,"actual fit mesh and material use other equipped resource");
    source.item[0]=v::inventory_no_item;
    check(v::actor_visual_update_proxy(world,ids,visual,fixture,proxy,root,.01,read)&&
          v::actor_visual_proxy_stats(world,ids,visual,fixture,proxy,read,&stats)&&stats.wearables==1&&
          e::ecs_entity_count(world)==3,"fit removal returns same attachment to base");
    fitted=static_cast<const r::MeshRenderer *>(e::ecs_get_const(world,parts[0],ids.mesh));
    check(fitted&&fitted->mesh.slot==wearables[2].mesh.slot,"naked fit fallback exact geometry");
    source.item[0]=7;
    check(v::actor_visual_update_proxy(world,ids,visual,fixture,proxy,root,.01,read)&&
          v::actor_visual_proxy_stats(world,ids,visual,fixture,proxy,read,&stats)&&stats.wearables==1&&
          e::ecs_entity_count(world)==3,"fit restored with no structural recreation");
    source.item[1]=8;
    check(v::actor_visual_update_proxy(world,ids,visual,fixture,proxy,root,.01,read)&&
          v::actor_visual_proxy_stats(world,ids,visual,fixture,proxy,read,&stats)&&!stats.wearables&&
          e::ecs_entity_count(world)==3,"section-only alternative cannot reintroduce a lost part");
    check(v::actor_visual_detach_proxy(world,visual,proxy)&&e::ecs_entity_count(world)==1,"partitioned attachment cleanup");
    printf("Partition-only/mixed wearables: visible section counts 3->1->0; unchanged bytes %zu PASS\n",memory);
    e::ecs_destroy(world);
}

// Exercise true presentation update + engine LOD selection with resident typed
// metadata, not only the scalar hysteresis function. Native GPU meshes are
// tested separately by the actual game render fixture.
static a::AssetError skinned_lod_metadata(const a::AssetInput &,a::AssetArena *arena,void *,void **out){
    r::Mesh3D m{};m.vao=1;m.layout_valid=true;m.frames=1;m.vertex_count=3;
    m.joint_count=1;m.skeleton=skeleton();return decoded(arena,m,out);
}
struct LodRead{uint32_t item{7};bool cut{};};
static bool lod_slot(void *opaque,uint32_t slot,uint32_t *resource){
    if(slot!=0)return false;
    *resource=static_cast<LodRead *>(opaque)->item;return true;
}
static bool lod_region(void *opaque,v::AnatomyRegionRef,v::AnatomyRegionState *state){
    *state=static_cast<LodRead *>(opaque)->cut?v::ANATOMY_CUT_BOUNDARY:v::ANATOMY_PRESENT;return true;
}
static bool same_lod_handle(a::AssetHandle a,a::AssetHandle b){
    return a.owner==b.owner&&a.slot==b.slot&&a.generation==b.generation;
}
static void retained_attachment_lod(const v::ActorSkinAsset &original){
    v::ClientAssets assets{};
    assets.server=a::asset_server_create({nullptr,16,3,16,1,128,4096,65536,1024});
    check(assets.server&&
          a::asset_register(assets.server,{rig,nullptr,nullptr,nullptr,an::rig_asset_type_tag()},&assets.rig_type)==a::ASSET_OK&&
          a::asset_register(assets.server,{palette,nullptr,nullptr,nullptr,r::skin_palette_asset_type_tag()},&assets.skin_palette_type)==a::ASSET_OK&&
          a::asset_register(assets.server,{skinned_lod_metadata,nullptr,nullptr,nullptr,r::mesh_asset_type_tag()},&assets.mesh_type)==a::ASSET_OK,
          "retained LOD fixture typed assets");
    auto skin=original;
    skin.rig=request(assets.server,assets.rig_type,"retained-rig");
    skin.palette=request(assets.server,assets.skin_palette_type,"retained-palette");
    r::MeshLodLevel levels[5][2]{};
    const char *names[]{"body","gear","gear-alternate","section","stump"};
    const r::Bounds3D bounds{{-1,0,-1},{1,2,1}};
    r::MeshLodSet sets[5]{};
    size_t offsets[5]{};uint64_t counts[10]{};
    for(uint32_t i=0;i<5;++i){
        char high[48]{},low[48]{};snprintf(high,sizeof(high),"%s-high",names[i]);snprintf(low,sizeof(low),"%s-low",names[i]);
        levels[i][0]={request(assets.server,assets.mesh_type,high),100};levels[i][1]={request(assets.server,assets.mesh_type,low),0};
        sets[i]={levels[i],2,bounds,.2f};
    }
    assets.lod_sets=sets;assets.lod_count=5;assets.lod_offsets=offsets;assets.lod_triangles=counts;assets.lod_triangle_capacity=10;
    check(v::client_prepare_lods(assets),"prepared retained LODs");
    v::WearableMeshAsset wearables[2]{};
    for(uint32_t i=0;i<2;++i){wearables[i].slot=0;wearables[i].resource=7+i;wearables[i].mesh=levels[1+i][0].mesh;wearables[i].material=skin.palette;}
    v::RegionSectionAsset section{};section.present=levels[3][0].mesh;section.missing=levels[4][0].mesh;
    section.present_material=section.missing_material=skin.palette;
    skin.bounds=bounds;skin.wearables=wearables;skin.wearable_count=2;skin.wearable_core_slot_count=1;
    skin.sections=&section;skin.section_count=1;skin.cargo=nullptr;skin.cargo_count=0;skin.cosmetics=nullptr;skin.cosmetic_count=0;skin.cosmetic_combinations=1;
    assets.actor_count=1;assets.skins=&skin;
    auto *world=e::ecs_create({16,64,64});auto *hierarchy=s::hierarchy_create(16);
    s::SceneComponents scene{};r::RenderComponents ids{};v::ActorVisualComponents visual{};e::EcsComponent lod_id{};
    check(world&&hierarchy&&s::scene_register(world,&scene)==e::ECS_OK&&r::render_register(world,scene,&ids)==e::ECS_OK&&
          r::lod_register(world,ids,&lod_id)==e::ECS_OK&&v::actor_visual_register_proxy(world,&visual,lod_id),"register retained actor LOD");
    e::EcsEntity proxy{},camera{};
    check(e::ecs_spawn(world,{&scene.local,1},&proxy)==e::ECS_OK&&e::ecs_spawn(world,{&ids.camera,1},&camera)==e::ECS_OK,
          "retained actor and camera");
    s::Transform root{};root.translation.z=-10;
    check(e::ecs_set(world,proxy,scene.local,&root)==e::ECS_OK,"actor root transform");
    LodRead source{};const v::ActorVisualRead read{&source,lod_slot,nullptr,lod_region};
    r::MeshRenderer draw{};draw.mesh=levels[0][0].mesh;
    check(v::actor_visual_attach_proxy(world,ids,visual,assets,proxy,0,0,root,draw,read,false),"actor LOD attach");
    e::EcsEntity children[2]{},regions[1]{};uint32_t n{};
    check(v::actor_visual_parts_proxy(world,visual,proxy,children,2,&n)&&n==2&&
          v::actor_regions_parts(world,visual,proxy,regions,1,&n)&&n==1,"wearable and region child");
    const auto gear=children[0],region=regions[0],body=v::actor_visual_body_proxy(world,visual,proxy);
    check(children[1]==region&&gear.generation&&body.generation,"exact actor part identity");
    auto selected=[&](e::EcsEntity entity,a::AssetHandle expected){
        const auto *m=static_cast<const r::MeshRenderer *>(e::ecs_get_const(world,entity,ids.mesh));
        return m&&same_lod_handle(m->mesh,expected);
    };
    auto update=[&](){return v::actor_visual_update_proxy(world,ids,visual,assets,proxy,root,.01,read);};
    auto evaluate=[&](float height,r::LodStats *stats){
        const r::Camera3D c{0,1,.1f,100,height};
        return e::ecs_set(world,camera,ids.camera,&c)==e::ECS_OK&&s::hierarchy_update(hierarchy,world,scene)==s::HIERARCHY_OK&&
               r::lod_update_prepared(world,ids,lod_id,assets.prepared_lods,assets.server,camera,1000,stats);
    };
    r::LodStats stats{};
    check(evaluate(40,&stats)&&stats.changed==3&&selected(body,levels[0][1].mesh)&&
          selected(gear,levels[1][1].mesh)&&selected(region,levels[3][1].mesh),"initial distant low LOD for all actual parts");
    // Previously every animation update assigned the authored high mesh,
    // undoing the renderer's retained low LOD even without a new choice.
    const auto bytes=e::ecs_stats(world).allocated_bytes;
    uint64_t spurious=0;
    for(uint32_t i=0;i<1000;++i){
        check(update()&&evaluate(40,&stats)&&selected(gear,levels[1][1].mesh)&&selected(region,levels[3][1].mesh),"distant attachment update");
        spurious+=stats.changed;
    }
    printf("Retained LOD: 1000 distant frames, %llu spurious mesh changes\n",(unsigned long long)spurious);
    check(!spurious&&update()&&selected(gear,levels[1][1].mesh)&&selected(region,levels[3][1].mesh),
          "unchanged attachment preserves previously selected mesh");
    for(uint32_t i=0;i<1000;++i){
        check(update()&&evaluate(i&1?18.5f:21.f,&stats)&&stats.changed==0&&
              selected(body,levels[0][1].mesh)&&selected(gear,levels[1][1].mesh)&&selected(region,levels[3][1].mesh),
              "jitter between actual thresholds retains all three low choices");
    }
    v::ActorVisualStats visual_stats{};
    check(v::actor_visual_proxy_stats(world,ids,visual,assets,proxy,read,&visual_stats)&&visual_stats.wearables==1&&
          bytes==e::ecs_stats(world).allocated_bytes,"diagnostic matches retained identity without extra bytes");
    check(update()&&evaluate(15,&stats)&&stats.changed==3&&selected(gear,levels[1][0].mesh)&&selected(region,levels[3][0].mesh),
          "real upper boundary transition");
    check(update()&&evaluate(22,&stats)&&stats.changed==0&&selected(gear,levels[1][0].mesh),"retained high inside lower band");
    check(update()&&evaluate(40,&stats)&&stats.changed==3,"real lower boundary transition");
    source.item=v::inventory_no_item;
    check(update()&&selected(gear,levels[1][1].mesh),"hide preserves underlying valid retained mesh");
    source.item=7;
    check(update()&&evaluate(18.5f,&stats)&&stats.changed==0&&selected(gear,levels[1][1].mesh),"same choice reappears retaining LOD");
    source.item=8;source.cut=true;
    check(update()&&selected(gear,levels[2][0].mesh)&&selected(region,levels[4][0].mesh),
          "real equipment/anatomy change resets only affected choices to new authored geometry");
    check(evaluate(40,&stats)&&stats.changed==2&&selected(gear,levels[2][1].mesh)&&selected(region,levels[4][1].mesh),
          "new sets select their own low geometry and never stale old mesh");
    auto *m=static_cast<r::MeshRenderer *>(e::ecs_get(world,gear,ids.mesh));check(m,"fixture mutable mesh");
    m->mesh.generation^=UINT32_C(0x10000);
    check(update()&&selected(gear,levels[2][0].mesh),"unexpected stale render handle repairs to correct binding");
    e::EcsEntity current[2]{};check(v::actor_visual_parts_proxy(world,visual,proxy,current,2,&n)&&n==2&&
          current[0]==gear&&current[1]==region&&bytes==e::ecs_stats(world).allocated_bytes,"same live entities and allocated bytes throughout");
    s::hierarchy_destroy(hierarchy);e::ecs_destroy(world);a::asset_server_destroy(assets.server);
    puts("Retained LOD: actual attachment/region updates, 1000 jitter frames, 0 spurious mesh changes, equipment/hide/stale transitions PASS");
}

int main(){
    double phase{};
    check(v::finite_action_pose_progress(.3,.6,.4,false,&phase)&&fabs(phase-.2)<1e-8&&
          v::finite_action_pose_progress(.59,.6,.4,true,&phase)&&phase==.4&&
          v::finite_action_pose_progress(.8,.6,.4,false,&phase)&&fabs(phase-.7)<1e-8&&
          v::finite_action_pose_progress(1,.6,.4,false,&phase)&&phase==1&&
          v::finite_action_pose_progress(1,1,.4,true,&phase)&&phase==.4&&
          !v::finite_action_pose_progress(.5,0,.4,false,&phase),"finite native pickup contact/recovery maps to authored marker without loop");

    constexpr char source[]=
        "return {version=3,prefabs={"
        "{id='worker',components={identity={name='Worker'},motion={speed=1,radius=.25}}},"
        "{id='item',components={identity={name='Item'},item_mass={unit_mass=1}}},"
        "{id='hall',components={identity={name='Hall'},footprint={width=.4,depth=.4}}}},"
        "map={columns=4,rows=4,cell_size=2,costs={1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},"
        "starts={{id='start',building='hall',x=-3,z=-3}}}}";
    v::Content content{};char error[256]{};
    check(v::content_load(&content,source,sizeof(source)-1,{64,65536,1<<20,65536,100000},error,sizeof(error)),error);
    v::World world{};
    check(v::world_create(&world,&content,{{8,64,64},1<<20}),"create world");
    v::PresentationWorld present{};
    r::RenderComponents render{};v::ActorVisualComponents visual{};
    check(v::presentation_create(&present,world.ecs,world.scene,{16,32,64})&&
          r::render_register(present.ecs,present.scene,&render)==e::ECS_OK&&
          v::actor_visual_register(present,&visual),"register rendering in independent ECS");
    uint32_t worker{};
    check(v::content_find_actor(content,"worker",&worker),"resolve worker");
    e::EcsEntity actor{};
    check(v::world_spawn_prefab(world,*content.actors[worker],{&world.scene.local,1},1,&actor)==e::ECS_OK,"spawn root");
    auto *stock=v::inventory_create(world.ecs,&content,{8,4,1<<20},world.owner,world.inventory_capacity);
    check(stock,"stock ledger");
    e::EcsEntity owner{};uint32_t item{};
    check(e::ecs_spawn(world.ecs,{nullptr,0},&owner)==e::ECS_OK&&
          v::content_find_resource(content,"item",&item),"slot fixture owner/item");
    const v::InventoryEquipmentSlot slots[]{{"left",&item,1,item},{"right",&item,1,item}};
    check(v::inventory_attach(stock,actor,owner,{4,4},slots,2)==v::INVENTORY_OK&&
          v::inventory_seed_slots(stock,owner,actor)==v::INVENTORY_OK,"two actual same-resource equipment slots");
    v::ClientAssets assets{};
    assets.server=a::asset_server_create({nullptr,8,3,8,1,128,4096,65536,1024});
    check(assets.server&&a::asset_register(assets.server,{rig,nullptr,nullptr,nullptr,an::rig_asset_type_tag()},&assets.rig_type)==a::ASSET_OK&&
          a::asset_register(assets.server,{palette,nullptr,nullptr,nullptr,r::skin_palette_asset_type_tag()},&assets.skin_palette_type)==a::ASSET_OK,
          "register test-only CPU asset loaders");
    v::ActorSkinAsset skin{};skin.skeleton=skeleton();
    skin.rig=request(assets.server,assets.rig_type,"rig");
    skin.palette=request(assets.server,assets.skin_palette_type,"palette");
    skin.idle_clip=0;skin.move_clip=1;skin.move_speed=1;skin.move_clip_seconds=1;skin.turn_speed=4;
    skin.cosmetic_combinations=1;
    skin.corpse_clip=0;skin.corpse_time=0;skin.corpse_roll=1.5707963f;skin.corpse_offset=.25f;
    // Independent slot-specific authored meshes and work clips. Handles are
    // CPU fixture identities; actual GPU mesh skins are verified by smoke.
    v::WearableMeshAsset wearables[2]{};
    for(uint32_t i=0;i<2;++i){
        wearables[i].slot=i;wearables[i].resource=item;wearables[i].mesh=skin.rig;
        wearables[i].mesh.slot+=i;wearables[i].material=skin.palette;
        wearables[i].work_clip=i;wearables[i].work_contact=.5f;wearables[i].work_clip_seconds=1;
    }
    skin.wearables=wearables;skin.wearable_count=skin.wearable_core_slot_count=2;
    float stance=.25f;skin.footfall_phases=&stance;skin.footfall_count=1;
    assets.actor_count=1;assets.skins=&skin;
    s::Transform transform{};
    transform.translation={-1,0,-1};transform.rotation={0,.25f,0,sqrtf(1-.25f*.25f)};
    const v::IndividualAppearance appearance{0,0};
    r::MeshRenderer draw{};e::EcsEntity proxy{};
    check(e::ecs_set(world.ecs,actor,world.scene.local,&transform)==e::ECS_OK&&
          v::presentation_bind(present,actor,&proxy)==e::ECS_OK&&
          e::ecs_add(world.ecs,actor,world.appearance,&appearance)==e::ECS_OK&&
          v::actor_visual_attach(present,world,render,visual,assets,stock,actor,draw),"attach body");
    bool shown{};uint32_t parts{};
    check(v::actor_visual_parts(present,visual,actor,nullptr,0,&parts)&&parts==2&&
          v::actor_visual_equipment_matches(present,world,render,visual,assets,stock,actor,&shown)&&shown&&
          v::actor_equipped_work_visual(skin,stock,actor,item)==wearables,
          "both independent slot meshes and first real matching work clip");
    check(v::inventory_unequip_slot(stock,owner,actor,0)==v::INVENTORY_OK&&
          v::actor_visual_update(present,world,render,visual,assets,stock,.01)&&
          v::actor_visual_equipment_matches(present,world,render,visual,assets,stock,actor,&shown)&&shown&&
          v::actor_equipped_work_visual(skin,stock,actor,item)==wearables+1,
          "same resource in another slot still renders and selects its own clip");
    uint64_t held_items{};
    check(v::inventory_unequip_slot(stock,owner,actor,1)==v::INVENTORY_OK&&
          v::actor_visual_update(present,world,render,visual,assets,stock,.01)&&
          v::actor_visual_equipment_matches(present,world,render,visual,assets,stock,actor,&shown)&&!shown&&
          !v::actor_equipped_work_visual(skin,stock,actor,item)&&v::inventory_quantity(stock,actor,item,&held_items)&&held_items==2,
          "unequipped physical items retained, both meshes hidden and no work clip");
    const auto body=v::actor_visual_body(present,visual,actor);
    const auto *parent=static_cast<const s::Parent *>(e::ecs_get_const(present.ecs,body,present.scene.parent));
    const auto *root=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,actor,world.scene.local));
    check(body!=proxy&&parent&&parent->entity==proxy&&root&&same(*root,transform)&&
          !e::ecs_has(present.ecs,proxy,render.mesh)&&e::ecs_has(present.ecs,body,render.mesh),
          "attach must not overwrite authoritative Transform, body alone is rendered");
    check(s::scene_visible(present.ecs,body,present.scene),"visible child inherits root");
    const s::Visibility hidden{false};
    check(e::ecs_set(present.ecs,proxy,present.scene.visibility,&hidden)==e::ECS_OK&&
          !s::scene_visible(present.ecs,body,present.scene),"fog hides body through root");
    transform.translation.x+=1;
    check(e::ecs_set(world.ecs,actor,world.scene.local,&transform)==e::ECS_OK&&
          v::presentation_sync(present)&&v::actor_visual_update(present,world,render,visual,assets,stock,.25),"tick walking turn");
    uint32_t footfalls{};
    check(!e::ecs_has(world.ecs,actor,world.health)&&v::world_alive(world,actor)&&
          v::actor_visual_footfalls(present,visual,actor,&footfalls)&&footfalls==1,
          "healthless live moving prefab emits its actual stance contact");
    root=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,actor,world.scene.local));
    const auto *turned=static_cast<const s::Transform *>(e::ecs_get_const(present.ecs,body,present.scene.local));
    const auto *pose=static_cast<const r::SkinRenderer *>(e::ecs_get_const(present.ecs,body,render.skin));
    check(root&&same(*root,transform)&&turned&&fabsf(turned->rotation.y)>.1f&&pose&&pose->frame_a>=2&&pose->frame_b>=2,
          "walk blend and yaw affect body only; authoritative pose is bit-for-value unchanged");
    check(s::hierarchy_update(present.hierarchy,present.ecs,present.scene)==s::HIERARCHY_OK,"resolve actor presentation hierarchy");
    const auto *global=static_cast<const s::GlobalTransform *>(e::ecs_get_const(present.ecs,body,present.scene.global));
    check(global&&global->matrix.values[12]==transform.translation.x&&
          global->matrix.values[14]==transform.translation.z,"render child remains at actor position after turn");
    const float yaw=skin.turn_speed*.25f;
    const auto forward=s::transform_vector(global->matrix,{0,0,1});
    check(fabsf(forward.x-sinf(yaw))<1e-5f&&fabsf(forward.y)<1e-5f&&fabsf(forward.z-cosf(yaw))<1e-5f,
          "composed child faces desired world yaw, not root yaw plus turn");
    // Root pose can change without locomotion; preserve the last world heading,
    // including the cancellation of pitch/roll on the presentation child.
    transform.rotation={.25f,0,0,sqrtf(1-.25f*.25f)};
    check(e::ecs_set(world.ecs,actor,world.scene.local,&transform)==e::ECS_OK&&
          v::presentation_sync(present)&&v::actor_visual_update(present,world,render,visual,assets,stock,.25)&&
          s::hierarchy_update(present.hierarchy,present.ecs,present.scene)==s::HIERARCHY_OK,"idle tick with changed authority");
    root=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,actor,world.scene.local));
    global=static_cast<const s::GlobalTransform *>(e::ecs_get_const(present.ecs,body,present.scene.global));
    check(root&&same(*root,transform)&&global,"idle presentation cannot write root");
    const auto held=s::transform_vector(global->matrix,{0,0,1});
    check(fabsf(held.x-forward.x)<1e-5f&&fabsf(held.y-forward.y)<1e-5f&&fabsf(held.z-forward.z)<1e-5f,
          "last world heading survives a nonidentity authoritative rotation");
    transform.rotation={0,0,0,1};
    check(e::ecs_set(world.ecs,actor,world.scene.local,&transform)==e::ECS_OK&&
          v::presentation_sync(present)&&v::actor_visual_update(present,world,render,visual,assets,stock,.25)&&
          s::hierarchy_update(present.hierarchy,present.ecs,present.scene)==s::HIERARCHY_OK,"identity root after pitch");
    global=static_cast<const s::GlobalTransform *>(e::ecs_get_const(present.ecs,body,present.scene.global));
    check(global,"identity root world transform");
    const auto identity_forward=s::transform_vector(global->matrix,{0,0,1});
    check(fabsf(identity_forward.x-forward.x)<1e-5f&&fabsf(identity_forward.y)<1e-5f&&
          fabsf(identity_forward.z-forward.z)<1e-5f,"identity fast path clears stale root compensation");
    const v::Corpse corpse{1,false};
    check(e::ecs_add(world.ecs,actor,world.corpse,&corpse)==e::ECS_OK&&
          v::actor_visual_update(present,world,render,visual,assets,stock,.25)&&
          s::hierarchy_update(present.hierarchy,present.ecs,present.scene)==s::HIERARCHY_OK,
          "retained corpse enters an authored static pose");
    const auto *fallen=static_cast<const s::Transform *>(e::ecs_get_const(present.ecs,body,present.scene.local));
    check(fallen&&fabsf(fallen->translation.y-.25f)<1e-5f&&v::actor_visual_footfalls(present,visual,actor,&footfalls)&&!footfalls,
          "corpse authored ground offset, no live gait");
    const auto frozen=*fallen;
    check(v::actor_visual_update(present,world,render,visual,assets,stock,10)&&
          same(*static_cast<const s::Transform *>(e::ecs_get_const(present.ecs,body,present.scene.local)),frozen)&&
          same(*static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,actor,world.scene.local)),transform),
          "corpse pose stays fixed and authoritative root unchanged");
    // Actual retained corpse bodies can outnumber the live movement limit.
    // Native presentation still owns skin poses for their physical worn meshes.
    v::ActorRuntimeConfig limits{1,1,1<<20,64};limits.max_bodies=3;
    uint32_t skin_limit{};
    check(v::actor_visual_capacity(assets)==3&&v::actor_visual_world_capacity(assets)==4&&
          v::actor_visual_skinned_capacity(assets,limits,16,&skin_limit)&&skin_limit==9,
          "live 1, total bodies 3, identical color/shadow skin scratch bound");
    uint32_t unchanged=skin_limit;
    check(!v::actor_visual_skinned_capacity(assets,limits,8,&unchanged)&&unchanged==skin_limit,
          "insufficient presentation capacity rejects instead of silently clamping");
    auto overflow=limits;overflow.max_bodies=UINT32_MAX;
    check(!v::actor_visual_skinned_capacity(assets,overflow,UINT32_MAX,&unchanged)&&unchanged==skin_limit,
          "overflowing body/part product rejected before narrowing");
    auto invalid=limits;invalid.max_actors=4;
    check(!v::actor_visual_skinned_capacity(assets,invalid,16,&unchanged)&&unchanged==skin_limit,
          "body limit below live limit rejected");
    v::ClientAssets rigid{};
    check(v::actor_visual_skinned_capacity(rigid,limits,16,&unchanged)&&unchanged==0,
          "no authored rig reserves no skin scratch");
    auto *runtime=v::actors_create(&world,limits);
    const v::Player player{};
    check(runtime&&e::ecs_add(world.ecs,owner,world.player,&player)==e::ECS_OK&&v::actors_refresh_population(runtime),
          "body population fixture with actual retained corpse");
    for(uint32_t i=0;i<2;++i){
        const v::ActorSpawn spawn{owner,worker,1.f+float(i),1.f};e::EcsEntity newborn{},proxy2{};
        check(v::actors_spawn(runtime,&spawn,1,&newborn)==v::ACTORS_OK&&
              v::inventory_attach(stock,newborn,owner,{4,4},slots,2)==v::INVENTORY_OK&&
              v::inventory_seed_slots(stock,owner,newborn)==v::INVENTORY_OK&&
              v::presentation_bind(present,newborn,&proxy2)==e::ECS_OK&&
              v::actor_visual_attach(present,world,render,visual,assets,stock,newborn,draw),
              "spawn actual body with two equipped meshes above live-only limit");
        const v::Health dead{0};
        check(e::ecs_add(world.ecs,newborn,world.health,&dead)==e::ECS_OK&&
              v::actors_retire_bodies(runtime,&newborn,1,2+i)&&v::presentation_sync(present)&&
              v::actor_visual_update(present,world,render,visual,assets,stock,.25),"retire while preserving skin poses");
    }
    const auto population=v::actors_stats(runtime);
    check(population.actors==0&&population.bodies==3&&population.corpses==3,"persistent bodies exceed live capacity");
    e::EcsQuery skin_query{};e::EcsBatch skin_batch{};uint32_t actual_visible=0;
    check(e::ecs_query_begin(present.ecs,{&render.skin,1},{},&skin_query)==e::ECS_OK,"actual visible skin query");
    e::EcsStatus skin_status{};
    while((skin_status=e::ecs_query_next(&skin_query,&skin_batch))==e::ECS_OK)
        for(uint32_t i=0;i<skin_batch.count;++i)actual_visible+=s::scene_visible(present.ecs,skin_batch.entities[i],present.scene);
    check(skin_status==e::ECS_END&&actual_visible==6&&actual_visible>limits.max_actors*v::actor_visual_capacity(assets)&&
          actual_visible<=skin_limit,"retained visible skin parts exceed original live-only scratch, fit new limit");
    const v::ActorSpawn refused{owner,worker,-3,1};e::EcsEntity sentinel{99,99};
    check(v::actors_spawn(runtime,&refused,1,&sentinel)==v::ACTORS_LIMIT&&sentinel==e::EcsEntity{99,99},
          "authoritative body admission rejects over-limit new body without allocating visuals");
    v::actors_destroy(runtime);
    printf("Veinbash corpse skin capacity: %u actual visible skin parts, live-only %u, body-aware %u PASS\n",
           actual_visible,limits.max_actors*v::actor_visual_capacity(assets),skin_limit);
    uint32_t replacement{};
    check(v::content_find_prefab(content,"hall",&replacement),"resolve different authored prefab");
    const v::PrefabRef changed{&content.prefabs[replacement]};
    check(e::ecs_set(world.ecs,actor,world.prefab,&changed)==e::ECS_OK&&
          v::presentation_sync(present)&&!v::actor_visual_update(present,world,render,visual,assets,stock,.25),"cached visual rejects changed prefab binding");
    construction_lod(assets,present.ecs,render);
    sparse_regions();
    partitioned_wearables(assets,skin);
    retained_attachment_lod(skin);
    v::presentation_destroy(&present);
    v::inventory_destroy(stock);a::asset_server_destroy(assets.server);
    v::world_destroy(&world);v::content_destroy(&content);
    puts("Veinbash CPU actor visuals: body parent, inherited fog, walking skin and yaw isolation passed.");
}
