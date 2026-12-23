#include "../../../tests/skeleton_fixture.hpp"
#include "asset_wait.hpp"
#include "client/render/actor_visuals.hpp"
#include "client/assets/lod.hpp"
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
constexpr r::SkinClip palette_clips[]{{0,2},{2,2}};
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
static a::AssetError rig(const a::AssetInput &,a::AssetArena *arena,void *,void **out){
    return decoded(arena,an::RigData{1,2,&joint,clips,skeleton()},out);
}
static a::AssetError palette(const a::AssetInput &,a::AssetArena *arena,void *,void **out){
    // CPU fixture has valid timing metadata, no graphics context or GL handles.
    return decoded(arena,r::SkinPalette{0,0,1,4,2,palette_clips,skeleton()},out);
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
static bool same(const s::Transform &a,const s::Transform &b){
    return a.translation.x==b.translation.x&&a.translation.y==b.translation.y&&a.translation.z==b.translation.z&&
           a.rotation.x==b.rotation.x&&a.rotation.y==b.rotation.y&&a.rotation.z==b.rotation.z&&a.rotation.w==b.rotation.w&&
           a.scale.x==b.scale.x&&a.scale.y==b.scale.y&&a.scale.z==b.scale.z;
}
int main(){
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
    skin.wearables=wearables;skin.wearable_count=skin.wearable_slot_count=2;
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
    v::presentation_destroy(&present);
    v::inventory_destroy(stock);a::asset_server_destroy(assets.server);
    v::world_destroy(&world);v::content_destroy(&content);
    puts("Veinbash CPU actor visuals: body parent, inherited fog, walking skin and yaw isolation passed.");
}
