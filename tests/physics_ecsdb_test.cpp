#include "veingine/physics/physics.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/assets/mesh.hpp"
#include "veingine/physics/bullet.hpp"
#if defined(VEINGINE_PHYSICS_HAS_JOLT)
#include "veingine/physics/jolt.hpp"
#include "veingine/ecsdb/snapshot.hpp"
#endif
#include "veingine/physics/schema.hpp"
#include "veingine/ecsdb/database.hpp"
#include "veingine/scene/schema.hpp"
#include <unistd.h>
#include "veingine/ecsdb/lua.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace p=veingine::physics;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace d=veingine::ecsdb;
namespace {
void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Physics ECSDB: %s\n",label);exit(1);}}
e::EcsEntity body(e::EcsWorld *w,const s::SceneComponents &scene,const p::PhysicsComponents &ids,p::Motion3D motion,s::Vec3 at){
    e::EcsEntity entity{};const p::RigidBody3D rb{motion,motion==p::Motion3D::dynamic_body?2.f:0.f,.5f,0,0,0,1,1};
    const p::Collider3D shape{p::Shape3D::sphere,{.3f,0,0},0};s::Transform transform{};transform.translation=at;
    check(e::ecs_spawn(w,{&ids.body,1},&entity)==e::ECS_OK&&e::ecs_set(w,entity,ids.body,&rb)==e::ECS_OK&&
        e::ecs_set(w,entity,ids.collider,&shape)==e::ECS_OK&&e::ecs_set(w,entity,scene.local,&transform)==e::ECS_OK,"actual ECS body");return entity;
}
void mesh_authoring(bool triangle){
    namespace a=veingine::assets;
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"mesh owning module registration");
    const d::Binding bindings[]{{&p::rigid_body_schema(),ids.body},{&p::collider_schema(),ids.collider},
        {&p::mesh_collider_source_schema(),ids.mesh_source},{&p::velocity_schema(),ids.velocity},{&s::transform_schema(),scene.local}};
    auto *db=d::database_create(w,bindings,sizeof(bindings)/sizeof(*bindings),4096);auto *draft=d::draft_create(db);
    auto *l=luaL_newstate();check(db&&draft&&l,"actual mesh authoring registry");
    const auto &schema=p::mesh_collider_source_schema();
    check(schema.properties[0].asset_kind&&!strcmp(schema.properties[0].asset_kind,a::mesh_asset_kind)&&
        !veingine::schema::schema_default_valid(schema),"portable typed CPU mesh path, no hidden default");
    char authored_lua[256]{};
    const int size=snprintf(authored_lua,sizeof(authored_lua),"return {['physics.body3d']={motion=1,group=1,mask=1},"
        "['physics.collider3d']={shape=%u,convex_margin=0},"
        "['physics.mesh_collider_source3d']={path='geometry/shape.obj',variant=7}}",
        unsigned(triangle?p::Shape3D::triangle_mesh:p::Shape3D::convex_mesh));
    check(size>0&&size<int(sizeof(authored_lua))&&luaL_dostring(l,authored_lua)==0&&d::draft_read_lua(draft,l,-1),
        "actual Lua authored mesh path, variant, shape and body");
    e::EcsEntity entity{};check(d::draft_spawn(draft,&entity)==e::ECS_OK,"authored composition spawns actual body");
    auto src=*static_cast<const p::MeshColliderSource3D *>(e::ecs_get_const(w,entity,ids.mesh_source));
    check(!src.handle.owner&&!src.handle.generation&&!strcmp(src.path,"geometry/shape.obj")&&src.variant==7,"no fabricated native handle");
    uint8_t before[1024]{},after[1024]{};size_t before_size{},after_size{};
    check(d::entity_encode(db,entity,before,sizeof(before),&before_size),"portable mesh composition encodes");
    auto *as=a::asset_server_create({nullptr,4,1,2,1,128,4096,65536,512});a::AssetTypeId type{};
    check(as&&a::asset_register(as,a::mesh_source_loader(true),&type)==a::ASSET_OK,"actual CPU asset type");
    constexpr char obj[]="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    constexpr char planar[]="v 0 0 0\nv 1 0 0\nv 0 0 1\nf 1 3 2\n";
    check(a::asset_request_memory(as,type,src.path,src.variant,triangle?planar:obj,triangle?sizeof(planar)-1:sizeof(obj)-1,&src.handle)==a::ASSET_OK,"resolve exact authored asset key");
    for(uint32_t i=0;i<5000&&a::asset_stats(as).pending;++i){a::asset_pump(as,2);usleep(1000);}
    check(a::asset_get(as,src.handle,type),"real mesh decoded");
    p::PhysicsConfig cfg{2,16666667,{0,-9.81f,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100}};
    cfg.mesh_colliders={as,type,1,triangle?3u:16u,triangle?1u:0u};auto *physics=p::physics_create(w,scene,ids,cfg,p::bullet_backend());check(physics,"mesh physics world");
    check(p::physics_step(physics).status==p::PhysicsStatus::invalid_mesh&&!p::physics_stats(physics).bodies,"unbound portable path cannot simulate");
    check(e::ecs_set(w,entity,ids.mesh_source,&src)==e::ECS_OK&&d::entity_encode(db,entity,after,sizeof(after),&after_size)&&
        after_size==before_size&&!memcmp(before,after,before_size),"native handle excluded from canonical composition");
    check(d::draft_decode(draft,after,after_size),"restore canonical authored mesh");
    e::EcsEntity restored{};check(d::draft_spawn(draft,&restored)==e::ECS_OK,"restore portable mesh body");
    const auto *empty=static_cast<const p::MeshColliderSource3D *>(e::ecs_get_const(w,restored,ids.mesh_source));
    check(empty&&!empty->handle.owner&&!strcmp(empty->path,src.path)&&empty->variant==src.variant&&e::ecs_despawn(w,restored)==e::ECS_OK,"restored path needs local resolution");
    check(p::physics_step(physics).status==p::PhysicsStatus::ok,"real authored mesh solve");
    p::PhysicsHit3D hit{};
    check(p::physics_raycast(physics,{{.2f,3,.2f},{.2f,-1,.2f},1,1},&hit).status==p::PhysicsStatus::ok&&
        hit.hit&&hit.entity==entity&&fabsf(hit.position.y-(triangle?0.f:.6f))<.03f,"Lua authored shape actual ray");
    if(triangle)check(p::physics_raycast(physics,{{.8f,3,.8f},{.8f,-1,.8f},1,1},&hit).status==p::PhysicsStatus::ok&&!hit.hit,"Lua authored planar triangle does not cover its AABB");
    p::physics_destroy(physics);check(a::asset_release(as,src.handle)==a::ASSET_OK,"release owned handle");a::asset_server_destroy(as);
    lua_close(l);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
    printf("Physics ECSDB: actual Lua authored typed mesh path, canonical restore, native binding, real %s ray passed\n",triangle?"triangle":"hull");
}

void compound_authoring(){
    namespace a=veingine::assets;
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"compound owning module register");
    const d::Binding bindings[]{{&p::rigid_body_schema(),ids.body},{&p::collider_schema(),ids.collider},
        {&p::compound_child_schema(),ids.compound_child},{&p::mesh_collider_source_schema(),ids.mesh_source},
        {&s::transform_schema(),scene.local},{&p::velocity_schema(),ids.velocity}};
    auto *db=d::database_create(w,bindings,sizeof(bindings)/sizeof(*bindings),4096);auto *draft=d::draft_create(db);auto *l=luaL_newstate();
    check(db&&draft&&l,"actual compound Lua/ECSDB registry");
    const auto &tag=p::compound_child_schema();check(!tag.storage.size&&tag.storage.storage==e::ECS_SPARSE&&veingine::schema::schema_valid(tag),"single reflected sparse child tag");
    check(luaL_dostring(l,"return {['physics.body3d']={motion=1,group=1,mask=1},['physics.collider3d']={shape=6}}")==0&&d::draft_read_lua(draft,l,-1),"actual Lua authored compound root");
    e::EcsEntity root{};check(d::draft_spawn(draft,&root)==e::ECS_OK,"spawn root from canonical data");lua_pop(l,1);
    check(luaL_dostring(l,"return {['physics.compound_child3d']={},['physics.collider3d']={shape=1,['dimensions.x']=.5,['dimensions.y']=.5,['dimensions.z']=.5},transform={['position.x']=-2}}")==0&&
        d::draft_read_lua(draft,l,-1),"Lua authored child using existing collider/transform schemas");
    e::EcsEntity left{};check(d::draft_spawn(draft,&left)==e::ECS_OK&&e::ecs_has(w,left,ids.compound_child)&&!e::ecs_has(w,left,ids.body)&&
        !static_cast<const s::Parent *>(e::ecs_get_const(w,left,scene.parent))->entity.generation,"child tag needs explicit native Parent, not independent body");
    lua_pop(l,1);
    check(luaL_dostring(l,"return {['physics.compound_child3d']={},['physics.collider3d']={shape=4},transform={['position.x']=2},['physics.mesh_collider_source3d']={path='geometry/tetra.obj',variant=7}}")==0&&
        d::draft_read_lua(draft,l,-1),"actual Lua authored convex mesh child through existing source schema");
    e::EcsEntity right{};check(d::draft_spawn(draft,&right)==e::ECS_OK&&!e::ecs_has(w,right,ids.body),"mesh source does not invent a second body");
    uint8_t before[1024]{},after[1024]{};size_t n{},m{};
    check(d::entity_encode(db,right,before,sizeof(before),&n),"child portable bytes before local resolution");
    auto *as=a::asset_server_create({nullptr,4,1,2,1,128,4096,65536,512});a::AssetTypeId type{};
    check(as&&a::asset_register(as,a::mesh_source_loader(true),&type)==a::ASSET_OK,"owning mesh CPU source");
    p::PhysicsConfig cfg{1,16666667,{0,-9.81f,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100}};
    cfg.mesh_colliders={as,type,1,16};cfg.compounds={1,2,2};
    auto *physics=p::physics_create(w,scene,ids,cfg,p::bullet_backend());check(physics,"actual compound physics world");
    check(p::physics_step(physics).status==p::PhysicsStatus::invalid_compound&&!p::physics_stats(physics).bodies,"unbound child cannot create partial root");
    const s::Parent parent{root};
    check(e::ecs_set(w,left,scene.parent,&parent)==e::ECS_OK&&e::ecs_set(w,right,scene.parent,&parent)==e::ECS_OK,"resolve actual local parent handles");
    check(p::physics_step(physics).status==p::PhysicsStatus::invalid_mesh&&!p::physics_stats(physics).bodies,"unbound CPU source cannot create partial root");
    auto src=*static_cast<const p::MeshColliderSource3D *>(e::ecs_get_const(w,right,ids.mesh_source));
    constexpr char obj[]="v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
    check(a::asset_request_memory(as,type,src.path,src.variant,obj,sizeof(obj)-1,&src.handle)==a::ASSET_OK,"resolve actual mesh child key");
    for(uint32_t i=0;i<5000&&a::asset_stats(as).pending;++i){a::asset_pump(as,2);usleep(1000);}
    check(a::asset_get(as,src.handle,type)&&e::ecs_set(w,right,ids.mesh_source,&src)==e::ECS_OK&&
        d::entity_encode(db,right,after,sizeof(after),&m)&&m==n&&!memcmp(before,after,n),"local Parent and asset handle excluded from canonical composition");
    check(d::draft_decode(draft,after,m),"canonical child restore");e::EcsEntity copy{};
    check(d::draft_spawn(draft,&copy)==e::ECS_OK&&!static_cast<const s::Parent *>(e::ecs_get_const(w,copy,scene.parent))->entity.generation&&
        !static_cast<const p::MeshColliderSource3D *>(e::ecs_get_const(w,copy,ids.mesh_source))->handle.owner&&e::ecs_despawn(w,copy)==e::ECS_OK,
        "restored child requires explicit parent and asset resolution");
    check(p::physics_step(physics).status==p::PhysicsStatus::ok&&p::physics_stats(physics).compounds==1&&p::physics_stats(physics).compound_children==2&&
        p::physics_stats(physics).mesh_shapes==1,"actual authored compound solve");
    p::PhysicsHit3D hit{};
    check(p::physics_raycast(physics,{{-2,3,0},{-2,-1,0},1,1},&hit).status==p::PhysicsStatus::ok&&hit.entity==root&&fabsf(hit.position.y-.5f)<.03f,"actual authored primitive child hit");
    check(p::physics_raycast(physics,{{2.2f,3,.2f},{2.2f,-1,.2f},1,1},&hit).status==p::PhysicsStatus::ok&&hit.entity==root&&fabsf(hit.position.y-.6f)<.03f,"actual authored convex child hit");
    check(p::physics_raycast(physics,{{0,3,0},{0,-1,0},1,1},&hit).status==p::PhysicsStatus::ok&&!hit.hit,"actual authored gap");
    p::physics_destroy(physics);check(a::asset_release(as,src.handle)==a::ASSET_OK,"release source");a::asset_server_destroy(as);
    lua_close(l);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
    puts("Physics ECSDB: actual Lua compound tag/local pose/primitive+mesh source, identical portable bytes after native binding and actual gap/rays passed");
}

bool read_sensor_lua(d::Draft *draft,lua_State *lua,const char *code){
    lua_settop(lua,0);return luaL_dostring(lua,code)==0&&d::draft_read_lua(draft,lua,-1);
}
struct SensorEvents {e::EcsEntity actor,zone;uint32_t begin{},persist{},end{};bool valid{true};};
bool sensor_event(void *opaque,const p::PhysicsContactEvent3D &event){
    auto &seen=*static_cast<SensorEvents *>(opaque);
    if(!((event.a==seen.actor&&event.b==seen.zone)||(event.a==seen.zone&&event.b==seen.actor))){seen.valid=false;return false;}
    switch(event.phase){case p::ContactPhase::begin:++seen.begin;break;case p::ContactPhase::persist:++seen.persist;break;case p::ContactPhase::end:++seen.end;break;}
    return true;
}
void sensor_authoring(){
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"sensor owning registry");
    const d::Binding old[]{{&p::rigid_body_schema(),ids.body},{&p::collider_schema(),ids.collider},{&p::velocity_schema(),ids.velocity},
        {&p::load_schema(),ids.load},{&s::transform_schema(),scene.local}};
    auto *db=d::database_create(w,old,sizeof(old)/sizeof(*old),4096);auto *draft=d::draft_create(db);auto *lua=luaL_newstate();
    check(db&&draft&&lua,"actual original 3D registry");
    check(read_sensor_lua(draft,lua,"return {['physics.body3d']={motion=1,group=1,mask=1},['physics.collider3d']={shape=1,['dimensions.x']=4,['dimensions.y']=.5,['dimensions.z']=4,convex_margin=.01},transform={['position.y']=-.5}}"),"actual floor authored");
    e::EcsEntity floor{};check(d::draft_spawn(draft,&floor)==e::ECS_OK,"actual floor entity");
    check(read_sensor_lua(draft,lua,"return {['physics.body3d']={motion=2,mass=2,group=1,mask=1},['physics.collider3d']={shape=2,['dimensions.x']=.4},['physics.load3d']={['impulse.y']=2},transform={['position.y']=3}}"),"legacy authored physical body");
    e::EcsEntity actor{};check(d::draft_spawn(draft,&actor)==e::ECS_OK,"spawn original 3D entity");
    uint8_t bytes[1024]{},roundtrip[1024]{},sensor_bytes[1024]{};size_t n{},m{},sn{};
    check(d::entity_encode(db,actor,bytes,sizeof(bytes),&n)&&d::draft_decode(draft,bytes,n),"legacy exact encode/decode");
    e::EcsEntity restored{};check(d::draft_spawn(draft,&restored)==e::ECS_OK&&d::entity_encode(db,restored,roundtrip,sizeof(roundtrip),&m)&&
        n==m&&!memcmp(bytes,roundtrip,n)&&e::ecs_despawn(w,actor)==e::ECS_OK,"legacy entity roundtrip");
    const d::Binding extended[]{old[0],old[1],old[2],old[3],old[4],{&p::sensor_schema(),ids.sensor}};
    auto *sensor_db=d::database_create(w,extended,sizeof(extended)/sizeof(*extended),4096);auto *sensor_draft=d::draft_create(sensor_db);
    check(sensor_db&&sensor_draft&&d::database_signature(db)!=d::database_signature(sensor_db)&&!d::draft_decode(sensor_draft,bytes,n)&&
        d::entity_encode(db,restored,roundtrip,sizeof(roundtrip),&m)&&m==n&&!memcmp(bytes,roundtrip,n),"legacy registry identical, new signature rejects old bytes");
    check(d::entity_encode(sensor_db,restored,roundtrip,sizeof(roundtrip),&m)&&d::draft_decode(sensor_draft,roundtrip,m)&&
        d::draft_spawn(sensor_draft,&actor)==e::ECS_OK&&!e::ecs_has(w,actor,ids.sensor)&&e::ecs_despawn(w,restored)==e::ECS_OK,"explicit migration retains absence of sensor");
    check(d::entity_encode(db,actor,roundtrip,sizeof(roundtrip),&m)&&m==n&&!memcmp(bytes,roundtrip,n),"migrated legacy fields unchanged");
    check(read_sensor_lua(sensor_draft,lua,"return {['physics.sensor3d']={},['physics.body3d']={motion=1,group=1,mask=1},['physics.collider3d']={shape=1,['dimensions.x']=.6,['dimensions.y']=.2,['dimensions.z']=.6,convex_margin=.01},transform={['position.y']=1.7}}"),"Lua authoring of real 3D sensor");
    e::EcsEntity zone{};check(d::draft_spawn(sensor_draft,&zone)==e::ECS_OK&&e::ecs_has(w,zone,ids.sensor)&&
        e::ecs_has(w,zone,ids.body)&&!e::ecs_has(w,zone,ids.body2d)&&d::entity_encode(sensor_db,zone,sensor_bytes,sizeof(sensor_bytes),&sn)&&
        d::draft_decode(sensor_draft,sensor_bytes,sn),"sensor tag through same portable codec");
    e::EcsEntity decoded{};check(d::draft_spawn(sensor_draft,&decoded)==e::ECS_OK&&e::ecs_has(w,decoded,ids.sensor)&&
        d::entity_encode(sensor_db,decoded,roundtrip,sizeof(roundtrip),&m)&&sn==m&&!memcmp(sensor_bytes,roundtrip,sn)&&e::ecs_despawn(w,zone)==e::ECS_OK,"restore portable sensor exactly");
    auto cfg=p::PhysicsConfig{3,16666667,{0,-9.81f,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100}};
    cfg.max_overlap_pairs=1;cfg.max_contact_pairs=1;
    auto *physics=p::physics_create(w,scene,ids,cfg,p::bullet_backend());check(physics,"native Bullet from authored restored entities");
    SensorEvents seen{actor,decoded};
    for(uint32_t i=0;i<240;++i){
        check(p::physics_step(physics).status==p::PhysicsStatus::ok&&p::physics_visit_overlap_events(physics,sensor_event,&seen).status==p::PhysicsStatus::ok&&seen.valid,"actual overlap lifecycle from ECSDB");
        if(!i){const auto *v=static_cast<const p::Velocity3D *>(e::ecs_get_const(w,actor,ids.velocity));const auto *load=static_cast<const p::Load3D *>(e::ecs_get_const(w,actor,ids.load));
            check(v&&fabsf(v->linear.y-(1.f-9.81f/60))<.002f&&load&&load->impulse.y==0,"legacy authored impulse once");}
    }
    const auto *pose=static_cast<const s::Transform *>(e::ecs_get_const(w,actor,scene.local));
    p::PhysicsHit3D hit{};
    check(seen.begin==1&&seen.persist>0&&seen.end==1&&pose&&fabsf(pose->translation.y-.4f)<.03f&&
        p::physics_raycast(physics,{{0,3,0},{0,-1,0},1,1,p::SensorRayMode::only},&hit).status==p::PhysicsStatus::ok&&hit.hit&&hit.sensor&&hit.entity==decoded,"true trigger then actual floor; sensor-only ray");
    printf("Physics3D ECSDB: legacy %zu bytes; sensor %zu bytes, begin=%u persist=%u end=%u, floor y=%.5f\n",n,sn,seen.begin,seen.persist,seen.end,double(pose->translation.y));
    p::physics_destroy(physics);lua_close(lua);d::draft_destroy(sensor_draft);d::database_destroy(sensor_db);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}

void ccd_authoring(){
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"CCD owning registry");
    const d::Binding old[]{{&p::rigid_body_schema(),ids.body},{&p::collider_schema(),ids.collider},{&p::velocity_schema(),ids.velocity},
        {&s::transform_schema(),scene.local},{&p::sensor_schema(),ids.sensor}};
    auto *db=d::database_create(w,old,sizeof(old)/sizeof(*old),4096);auto *draft=d::draft_create(db);auto *lua=luaL_newstate();
    check(db&&draft&&lua,"actual former 3D registry");
    check(read_sensor_lua(draft,lua,"return {['physics.body3d']={motion=1,group=1,mask=1},['physics.collider3d']={shape=1,['dimensions.x']=.05,['dimensions.y']=2,['dimensions.z']=2,convex_margin=.01}}"),"actual authored thin wall");
    e::EcsEntity wall{};check(d::draft_spawn(draft,&wall)==e::ECS_OK,"wall entity");
    constexpr char original[]="return {['physics.body3d']={motion=2,mass=2,group=1,mask=1},['physics.collider3d']={shape=2,['dimensions.x']=.15},['physics.velocity3d']={['linear.x']=120},transform={['position.x']=-1}}";
    check(read_sensor_lua(draft,lua,original),"original actual dynamic body");
    e::EcsEntity actor{};check(d::draft_spawn(draft,&actor)==e::ECS_OK,"spawn original");
    uint8_t bytes[1024]{},roundtrip[1024]{},ccd_bytes[1024]{};size_t n{},m{},cn{};
    check(d::entity_encode(db,actor,bytes,sizeof(bytes),&n)&&d::draft_decode(draft,bytes,n),"legacy exact encode/decode");
    e::EcsEntity restored{};check(d::draft_spawn(draft,&restored)==e::ECS_OK&&d::entity_encode(db,restored,roundtrip,sizeof(roundtrip),&m)&&
        n==m&&!memcmp(bytes,roundtrip,n)&&e::ecs_despawn(w,actor)==e::ECS_OK,"legacy entity roundtrip");
    const d::Binding extended[]{old[0],old[1],old[2],old[3],old[4],{&p::ccd_schema(),ids.ccd}};
    auto *ccd_db=d::database_create(w,extended,sizeof(extended)/sizeof(*extended),4096);auto *ccd_draft=d::draft_create(ccd_db);
    check(ccd_db&&ccd_draft&&d::database_signature(db)!=d::database_signature(ccd_db)&&!d::draft_decode(ccd_draft,bytes,n)&&d::entity_encode(db,restored,roundtrip,sizeof(roundtrip),&m)&&m==n&&!memcmp(bytes,roundtrip,n),"legacy registry identical, new signature rejects old bytes");
    check(d::entity_encode(ccd_db,restored,roundtrip,sizeof(roundtrip),&m)&&d::draft_decode(ccd_draft,roundtrip,m)&&
        d::draft_spawn(ccd_draft,&actor)==e::ECS_OK&&!e::ecs_has(w,actor,ids.ccd)&&e::ecs_despawn(w,restored)==e::ECS_OK,"explicit migration keeps CCD absent");
    check(d::entity_encode(db,actor,roundtrip,sizeof(roundtrip),&m)&&m==n&&!memcmp(bytes,roundtrip,n),"migrated legacy fields unchanged");
    auto cfg=p::PhysicsConfig{2,16666667,{0,0,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100}};
    auto *physics=p::physics_create(w,scene,ids,cfg,p::bullet_backend());check(physics,"native Bullet legacy migrated body");
    check(p::physics_step(physics).status==p::PhysicsStatus::ok,"legacy discrete simulation");
    auto *transform=static_cast<const s::Transform *>(e::ecs_get_const(w,actor,scene.local));
    check(transform&&transform->translation.x>.8f&&!p::physics_stats(physics).ccd_bodies,"legacy migrated body really remains discrete");const float control=transform->translation.x;
    p::physics_destroy(physics);check(e::ecs_despawn(w,actor)==e::ECS_OK,"retire migrated body");
    check(!read_sensor_lua(ccd_draft,lua,"return {['physics.ccd3d']={motion_threshold=0,swept_radius=.15}}"),"invalid CCD schema authoring rejected");
    check(read_sensor_lua(ccd_draft,lua,"return {['physics.ccd3d']={motion_threshold=.1,swept_radius=.15},['physics.body3d']={motion=2,mass=2,group=1,mask=1},['physics.collider3d']={shape=2,['dimensions.x']=.15},['physics.velocity3d']={['linear.x']=120},transform={['position.x']=-1}}"),"actual Lua CCD authored using own schema");
    check(d::draft_spawn(ccd_draft,&actor)==e::ECS_OK&&e::ecs_has(w,actor,ids.ccd)&&e::ecs_has(w,actor,ids.body)&&!e::ecs_has(w,actor,ids.body2d)&&
        d::entity_encode(ccd_db,actor,ccd_bytes,sizeof(ccd_bytes),&cn)&&d::draft_decode(ccd_draft,ccd_bytes,cn),"actual CCD portable encode decode");
    check(d::draft_spawn(ccd_draft,&restored)==e::ECS_OK&&d::entity_encode(ccd_db,restored,roundtrip,sizeof(roundtrip),&m)&&m==cn&&!memcmp(ccd_bytes,roundtrip,cn)&&e::ecs_despawn(w,actor)==e::ECS_OK,"CCD exact portable reconstruction");
    physics=p::physics_create(w,scene,ids,cfg,p::bullet_backend());check(physics,"native restored CCD");
    check(p::physics_step(physics).status==p::PhysicsStatus::ok&&p::physics_stats(physics).ccd_bodies==1,"native authored CCD applied");
    transform=static_cast<const s::Transform *>(e::ecs_get_const(w,restored,scene.local));
    check(transform&&transform->translation.x<-.1f&&transform->translation.x>-.4f,"actual restored CCD clamps near thin wall");
    printf("Physics CCD ECSDB: legacy %zu bytes x=%.5f; CCD %zu bytes x=%.5f\n",n,double(control),cn,double(transform->translation.x));
    p::physics_destroy(physics);lua_close(lua);d::draft_destroy(ccd_draft);d::database_destroy(ccd_db);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}

#if defined(VEINGINE_PHYSICS_HAS_JOLT)
void cast_bindings(const s::SceneComponents &scene,const p::PhysicsComponents &ids,d::Binding (&out)[7]){
    const d::Binding values[]{{&p::rigid_body_schema(),ids.body},{&p::collider_schema(),ids.collider},{&p::velocity_schema(),ids.velocity},
        {&s::transform_schema(),scene.local},{&p::sensor_schema(),ids.sensor},{&p::ccd_schema(),ids.ccd},
        {&p::ccd_linear_cast_schema(),ids.ccd_linear_cast}};
    for(uint32_t i=0;i<7;++i)out[i]=values[i];
}
void linear_cast_authoring(){
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"linear cast owning registry");
    d::Binding bindings[7]{};cast_bindings(scene,ids,bindings);
    auto *legacy=d::database_create(w,bindings,6,4096);auto *legacy_draft=d::draft_create(legacy);
    auto *db=d::database_create(w,bindings,7,4096);auto *draft=d::draft_create(db);auto *lua=luaL_newstate();
    check(legacy&&legacy_draft&&db&&draft&&lua&&d::database_signature(legacy)!=d::database_signature(db),"explicit new registry signature");
    constexpr char authored_proxy[]="return {['physics.ccd3d']={motion_threshold=.1,swept_radius=.15},['physics.body3d']={motion=2,mass=2,group=1,mask=1},['physics.collider3d']={shape=2,['dimensions.x']=.15},['physics.velocity3d']={['linear.x']=120},transform={['position.x']=-1}}";
    check(read_sensor_lua(legacy_draft,lua,authored_proxy),"legacy authored Bullet CCD");
    e::EcsEntity actor{};check(d::draft_spawn(legacy_draft,&actor)==e::ECS_OK,"old proxy entity");
    uint8_t bytes[2048]{},again[2048]{},snapshot[4096]{};size_t n{},m{},saved{};
    check(d::entity_encode(legacy,actor,bytes,sizeof(bytes),&n)&&!d::draft_decode(draft,bytes,n)&&d::entity_encode(legacy,actor,again,sizeof(again),&m)&&
        m==n&&!memcmp(bytes,again,n),"old bytes unchanged; new signature rejects old bytes");
    check(d::entity_encode(db,actor,again,sizeof(again),&m)&&d::draft_decode(draft,again,m),"explicit migration with old schema values");
    e::EcsEntity migrated{};check(d::draft_spawn(draft,&migrated)==e::ECS_OK&&e::ecs_has(w,migrated,ids.ccd)&&!e::ecs_has(w,migrated,ids.ccd_linear_cast)&&
          e::ecs_despawn(w,actor)==e::ECS_OK&&d::entity_encode(legacy,migrated,again,sizeof(again),&m)&&m==n&&!memcmp(bytes,again,n),"no implicit conversion of legacy proxy");
    auto cfg=p::PhysicsConfig{2,16666667,{0,0,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100}};
    cfg.solver_resources={128,128,1024*1024};cfg.linear_cast={.75f,.25f};
    auto *physics=p::physics_create(w,scene,ids,cfg,p::jolt_backend());check(physics,"native world with explicit full-shape policy");
    check(p::physics_step(physics).status==p::PhysicsStatus::unsupported&&!p::physics_stats(physics).bodies,"legacy proxy refused on Jolt without mutation");
    p::physics_destroy(physics);check(e::ecs_despawn(w,migrated)==e::ECS_OK,"remove migrated legacy actor");
    check(read_sensor_lua(draft,lua,"return {['physics.body3d']={motion=1,group=1,mask=1},['physics.collider3d']={shape=1,['dimensions.x']=.05,['dimensions.y']=2,['dimensions.z']=2,convex_margin=.01}}"),"actual Lua thin wall");
    e::EcsEntity wall{};check(d::draft_spawn(draft,&wall)==e::ECS_OK,"actual wall");
    check(read_sensor_lua(draft,lua,"return {['physics.ccd_linear_cast3d']={},['physics.body3d']={motion=2,mass=2,group=1,mask=1},['physics.collider3d']={shape=2,['dimensions.x']=.15},['physics.velocity3d']={['linear.x']=120},transform={['position.x']=-1}}")&&
        d::draft_spawn(draft,&actor)==e::ECS_OK&&e::ecs_has(w,actor,ids.ccd_linear_cast)&&!e::ecs_has(w,actor,ids.ccd)&&e::ecs_has(w,actor,ids.body),"actual Lua native tag, distinct from proxy");
    const auto bullet_cfg=p::PhysicsConfig{2,16666667,{0,0,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100}};
    auto wrong=bullet_cfg;wrong.linear_cast=cfg.linear_cast;
    check(!p::physics_create(w,scene,ids,wrong,p::bullet_backend())&&!p::bullet_backend().create(wrong),"wrong backend rejects explicit linear cast config");
    physics=p::physics_create(w,scene,ids,bullet_cfg,p::bullet_backend());check(physics,"legacy backend without unsupported config");
    check(p::physics_step(physics).status==p::PhysicsStatus::unsupported&&!p::physics_stats(physics).bodies,"Bullet refuses authored full-shape tag");
    p::physics_destroy(physics);
    constexpr uint64_t signature=0x5080135a7ULL;const d::SnapshotEntity rows[]{{10,wall},{20,actor}};
    check(d::snapshot_encode(db,signature,0,rows,2,snapshot,sizeof(snapshot),&saved)==d::SNAPSHOT_OK,"actual portable snapshot of tagged scene");
    auto *dest=e::ecs_create({16,25,16});s::SceneComponents ds{};p::PhysicsComponents di{};
    check(dest&&s::scene_register(dest,&ds)==e::ECS_OK&&p::physics_register(dest,ds,&di)==e::ECS_OK,"candidate world own registry");
    d::Binding dest_bindings[7]{};cast_bindings(ds,di,dest_bindings);auto *dd=d::database_create(dest,dest_bindings,7,4096);auto *dr=d::draft_create(dd);
    e::EcsEntity spacer{};check(e::ecs_spawn(dest,{nullptr,0},&spacer)==e::ECS_OK&&dd&&dr,"unrelated local entity changes mapping");
    struct Restore {d::SnapshotEntity rows[2]{};uint32_t count{};} restored{};
    const auto visit=[](uint64_t id,d::Draft *row,void *opaque){
        auto &c=*static_cast<Restore *>(opaque);if(c.count>=2)return false;
        e::EcsEntity ent{};if(d::draft_spawn(row,&ent)!=e::ECS_OK)return false;c.rows[c.count++]={id,ent};return true;
    };
    d::SnapshotMetadata meta{};
    check(d::snapshot_visit(dr,snapshot,saved,signature,2,visit,&restored,&meta)==d::SNAPSHOT_OK&&restored.count==2&&
        restored.rows[0].id==10&&restored.rows[1].id==20&&e::ecs_has(dest,restored.rows[1].entity,di.ccd_linear_cast)&&
        !e::ecs_has(dest,restored.rows[1].entity,di.ccd),"restore real tag in distinct candidate");
    uint8_t snapshot2[4096]{};
    check(d::snapshot_encode(dd,signature,0,restored.rows,2,snapshot2,sizeof(snapshot2),&m)==d::SNAPSHOT_OK&&m==saved&&!memcmp(snapshot,snapshot2,m),"canonical snapshot byte-identical across runtime IDs");
    physics=p::physics_create(dest,ds,di,cfg,p::jolt_backend());check(physics,"actual restored Jolt world");
    check(p::physics_step(physics).status==p::PhysicsStatus::ok&&p::physics_stats(physics).ccd_bodies==1,"native restored full-shape quality");
    const auto *pos=static_cast<const s::Transform *>(e::ecs_get_const(dest,restored.rows[1].entity,ds.local));
    check(pos&&pos->translation.x<-.1f&&pos->translation.x>-.4f,"actual restored CCD stops thin wall");
    printf("Jolt linear cast ECSDB: legacy %zu bytes, actual canonical snapshot %zu bytes, restored CCD x=%.5f\n",n,saved,double(pos->translation.x));
    p::physics_destroy(physics);d::draft_destroy(dr);d::database_destroy(dd);e::ecs_destroy(dest);
    lua_close(lua);d::draft_destroy(draft);d::database_destroy(db);d::draft_destroy(legacy_draft);d::database_destroy(legacy);e::ecs_destroy(w);
}
#endif

}
int main(){
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"register owning modules");
    const d::Binding binding{&p::constraint_schema(),ids.constraint};auto *db=d::database_create(w,&binding,1,4096);auto *draft=d::draft_create(db);
    lua_State *l=luaL_newstate();check(db&&draft&&l,"actual registry and LuaJIT state");
    check(luaL_dostring(l,"return {['physics.constraint3d']={kind=2,collide_connected=false,['anchor_a.x']=1,['rotation_a.w']=1,['rotation_b.w']=1}}") ==0&&
        d::draft_read_lua(draft,l,-1),"actual Lua authored fixed joint parameters through shared schema");
    uint8_t authored[256]{},wired[256]{};size_t authored_bytes=0,wired_bytes=0;
    e::EcsEntity joint{};check(d::draft_encode(draft,authored,sizeof(authored),&authored_bytes)&&d::draft_spawn(draft,&joint)==e::ECS_OK,"portable authored composition creates actual ECS joint");
    const auto *empty=static_cast<const p::ConstraintBodies3D *>(e::ecs_get_const(w,joint,ids.constraint_bodies));
    check(empty&&!empty->a.generation&&!empty->b.generation&&!e::ecs_has(w,joint,ids.body),"native relation auto-required but not fabricated by authoring");
    const auto a=body(w,scene,ids,p::Motion3D::static_body,{0,4,0}),b=body(w,scene,ids,p::Motion3D::dynamic_body,{1,4,0});
    const p::PhysicsConfig cfg{2,16666667,{0,-9.81f,0},10,{1000,.01f,100,.01f,10000,150,100,100,4,1000,100,100,100},0,0,1,8};
    auto *physics=p::physics_create(w,scene,ids,cfg,p::bullet_backend());check(physics,"real backend");
    check(p::physics_step(physics).status==p::PhysicsStatus::invalid_constraint&&!p::physics_stats(physics).bodies,"unresolved native relation cannot step, no partial creation");
    const p::ConstraintBodies3D relation{a,b};check(e::ecs_set(w,joint,ids.constraint_bodies,&relation)==e::ECS_OK,"owner binds local handles after authored spawn");
    check(d::entity_encode(db,joint,wired,sizeof(wired),&wired_bytes)&&wired_bytes==authored_bytes&&!memcmp(authored,wired,wired_bytes),"bound local handles never change portable bytes");
    check(d::draft_decode(draft,wired,wired_bytes),"same canonical ECSDB codec accepts portable values");
    e::EcsEntity restored{};check(d::draft_spawn(draft,&restored)==e::ECS_OK,"restore portable parameters");
    empty=static_cast<const p::ConstraintBodies3D *>(e::ecs_get_const(w,restored,ids.constraint_bodies));
    check(empty&&!empty->a.generation&&!empty->b.generation&&e::ecs_despawn(w,restored)==e::ECS_OK,"restore requires explicit relationship resolution, never local ID replay");
    for(uint32_t i=0;i<120;++i)check(p::physics_step(physics).status==p::PhysicsStatus::ok,"actual authored fixed simulation");
    const auto *pose=static_cast<const s::Transform *>(e::ecs_get_const(w,b,scene.local));
    check(pose&&fabsf(pose->translation.y-4)<.02f&&fabsf(pose->translation.x-1)<.02f&&p::physics_stats(physics).constraints==1,"Lua-authored constraint actually holds the native dynamic body");
    p::physics_destroy(physics);lua_close(l);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
    puts("Physics ECSDB: actual Lua authored joint, canonical roundtrip, explicit native endpoint binding and real Bullet solve passed");mesh_authoring(false);mesh_authoring(true);compound_authoring();sensor_authoring();ccd_authoring();
#if defined(VEINGINE_PHYSICS_HAS_JOLT)
    linear_cast_authoring();
#endif
    return 0;
}
