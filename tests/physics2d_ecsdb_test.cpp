#include "veingine/physics/physics2d.hpp"
#include "veingine/physics/box2d.hpp"
#include "veingine/physics/box2d3.hpp"
#include "veingine/physics/schema.hpp"
#include "veingine/assets/server.hpp"
#include <unistd.h>
#include "veingine/scene/schema.hpp"
#include "veingine/ecsdb/database.hpp"
#include "veingine/ecsdb/lua.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace p=veingine::physics;namespace e=veingine::ecs;namespace s=veingine::scene;namespace d=veingine::ecsdb;
namespace {
p::Backend2D native_backend(){
#if defined(VEINGINE_PHYSICS_HAS_BOX2D3)
    return p::box2d3_backend();
#else
    return p::box2d_backend();
#endif
}
p::PhysicsConfig2D native_config(p::PhysicsConfig2D cfg){
    if(native_backend().capabilities&p::physics2d_substep_solver){
        cfg.velocity_iterations=cfg.position_iterations=0;cfg.native_substeps=4;cfg.limits.max_angular_speed=40;
    }
    return cfg;
}

void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Physics2D ECSDB: %s\n",label);exit(1);}}
bool read(d::Draft *draft,lua_State *lua,const char *code){
    const bool ok=luaL_dostring(lua,code)==0&&d::draft_read_lua(draft,lua,-1);lua_settop(lua,0);return ok;
}
struct SeenOverlap {e::EcsEntity actor,zone;uint32_t begins{},persists{},ends{};bool valid{true};};
bool overlap_event(void *opaque,const p::PhysicsOverlapEvent2D &event){
    auto &v=*static_cast<SeenOverlap *>(opaque);
    if(!((event.a==v.actor&&event.b==v.zone)||(event.a==v.zone&&event.b==v.actor))){v.valid=false;return false;}
    switch(event.phase){case p::ContactPhase::begin:++v.begins;break;case p::ContactPhase::persist:++v.persists;break;case p::ContactPhase::end:++v.ends;break;}
    return true;
}

void author_ccd_joint(){
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"new fixture");
    const d::Binding old[]{{&p::rigid_body2d_schema(),ids.body2d},{&p::collider2d_schema(),ids.collider2d},
        {&p::velocity2d_schema(),ids.velocity2d},{&s::transform_schema(),scene.local},{&p::sensor2d_schema(),ids.sensor2d}};
    const d::Binding ext[]{{&p::rigid_body2d_schema(),ids.body2d},{&p::collider2d_schema(),ids.collider2d},
        {&p::velocity2d_schema(),ids.velocity2d},{&s::transform_schema(),scene.local},{&p::sensor2d_schema(),ids.sensor2d},
        {&p::ccd2d_schema(),ids.ccd2d},{&p::constraint2d_schema(),ids.constraint2d}};
    auto *db=d::database_create(w,old,sizeof(old)/sizeof(*old),4096);auto *draft=d::draft_create(db);
    auto *new_db=d::database_create(w,ext,sizeof(ext)/sizeof(*ext),4096);auto *next=d::draft_create(new_db);
    auto *lua=luaL_newstate();check(db&&draft&&new_db&&next&&lua,"one shared registry per version");
    const char *actor_code="return {['physics.body2d']={motion=2,mass=2,group=1,mask=1},['physics.collider2d']={shape=2,['dimensions.x']=.15},['physics.velocity2d']={['linear.x']=90},transform={['position.x']=-.6,['position.z']=9}}";
    check(read(draft,lua,actor_code),"old authored body");
    e::EcsEntity actor{};check(d::draft_spawn(draft,&actor)==e::ECS_OK,"old body");
    uint8_t bytes[1024]{},copy[1024]{};size_t n{},m{};
    check(d::entity_encode(db,actor,bytes,sizeof(bytes),&n)&&!d::draft_decode(next,bytes,n)&&d::database_signature(db)!=d::database_signature(new_db),"explicit extended schema migration");
    check(d::entity_encode(new_db,actor,copy,sizeof(copy),&m)&&d::draft_decode(next,copy,m),"re-encode old decoded body");
    e::EcsEntity migrated{};check(d::draft_spawn(next,&migrated)==e::ECS_OK&&!e::ecs_has(w,migrated,ids.ccd2d)&&
        d::entity_encode(db,migrated,copy,sizeof(copy),&m)&&m==n&&!memcmp(bytes,copy,n)&&e::ecs_despawn(w,actor)==e::ECS_OK&&e::ecs_despawn(w,migrated)==e::ECS_OK,"no invented CCD on migration");
    check(read(next,lua,"return {['physics.ccd2d']={},['physics.body2d']={motion=2,mass=2,group=1,mask=1},['physics.collider2d']={shape=2,['dimensions.x']=.15},['physics.velocity2d']={['linear.x']=90},transform={['position.x']=-.6,['position.z']=9}}")&&d::draft_spawn(next,&actor)==e::ECS_OK,"actual Lua CCD tag");
    size_t ccd_bytes{};check(d::entity_encode(new_db,actor,bytes,sizeof(bytes),&ccd_bytes)&&d::draft_decode(next,bytes,ccd_bytes),"canonical CCD bytes");
    e::EcsEntity restored{};check(d::draft_spawn(next,&restored)==e::ECS_OK&&e::ecs_has(w,restored,ids.ccd2d)&&d::entity_encode(new_db,restored,copy,sizeof(copy),&m)&&m==ccd_bytes&&!memcmp(bytes,copy,m)&&e::ecs_despawn(w,actor)==e::ECS_OK,"actual restored CCD body");
    e::EcsEntity target{};check(read(next,lua,"return {['physics.body2d']={motion=2,mass=100,group=1,mask=1},['physics.collider2d']={shape=1,['dimensions.x']=.04,['dimensions.y']=.6}}")&&d::draft_spawn(next,&target)==e::ECS_OK,"actual dynamic obstacle");
    p::PhysicsConfig2D cfg{4,16666667,{},8,3,{1000,.01f,100,.01f,10000,100,80,100,4,1000,100,100,100}};
    cfg.max_constraints=1;cfg.max_constraint_anchor=10;cfg.max_constraint_length=20;cfg.max_constraint_angle=20;
    cfg=native_config(cfg);if(cfg.native_substeps)cfg.native_substeps=1;
    auto *world=p::physics2d_create(w,scene,ids,cfg,native_backend());check(world&&p::physics2d_step(world).status==p::PhysicsStatus::ok,"real restored CCD solve");
    const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(w,restored,scene.local));
    check(t&&t->translation.x<-.08f&&t->translation.z==9&&p::physics2d_stats(world).ccd_bodies==1,"native restored bullet prevents dynamic tunnelling");const float ccd_x=t->translation.x;
    check(e::ecs_despawn(w,restored)==e::ECS_OK&&e::ecs_despawn(w,target)==e::ECS_OK,"retire exact CCD bodies");
    e::EcsEntity a{},b{},joint{};
    check(read(next,lua,"return {['physics.body2d']={motion=1,group=1,mask=1},['physics.collider2d']={shape=2,['dimensions.x']=.2},transform={['position.y']=3}}")&&d::draft_spawn(next,&a)==e::ECS_OK,"actual anchor");
    check(read(next,lua,"return {['physics.body2d']={motion=2,mass=2,group=1,mask=1},['physics.collider2d']={shape=2,['dimensions.x']=.2},transform={['position.x']=2.3,['position.y']=3}}")&&d::draft_spawn(next,&b)==e::ECS_OK,"actual bob");
    check(read(next,lua,"return {['physics.constraint2d']={kind=1,length=2}}")&&d::draft_spawn(next,&joint)==e::ECS_OK&&e::ecs_has(w,joint,ids.constraint_bodies),"Lua authored constraint requires real relation");
    const p::ConstraintBodies relation{a,b};check(e::ecs_set(w,joint,ids.constraint_bodies,&relation)==e::ECS_OK,"native bind original relationship");
    size_t joint_bytes{};check(d::entity_encode(new_db,joint,bytes,sizeof(bytes),&joint_bytes)&&d::draft_decode(next,bytes,joint_bytes),"portable joint schema");
    e::EcsEntity decoded{};check(d::draft_spawn(next,&decoded)==e::ECS_OK&&e::ecs_has(w,decoded,ids.constraint_bodies)&&
        d::entity_encode(new_db,decoded,copy,sizeof(copy),&m)&&m==joint_bytes&&!memcmp(bytes,copy,m)&&e::ecs_despawn(w,joint)==e::ECS_OK,"portable bytes omit local relationship");
    const auto *rel=static_cast<const p::ConstraintBodies *>(e::ecs_get_const(w,decoded,ids.constraint_bodies));
    check(rel&&!rel->a.generation&&!rel->b.generation&&p::physics2d_step(world).status==p::PhysicsStatus::invalid_constraint&&!p::physics2d_stats(world).faulted,"decode never invents endpoint identities");
    check(e::ecs_set(w,decoded,ids.constraint_bodies,&relation)==e::ECS_OK,"explicitly bind current generation endpoints");
    for(unsigned i=0;i<60;++i)check(p::physics2d_step(world).status==p::PhysicsStatus::ok,"real restored native joint");
    const auto *pa=static_cast<const s::Transform *>(e::ecs_get_const(w,a,scene.local));const auto *pb=static_cast<const s::Transform *>(e::ecs_get_const(w,b,scene.local));
    const float len=hypotf(pa->translation.x-pb->translation.x,pa->translation.y-pb->translation.y);
    check(fabsf(len-2)<.02f&&p::physics2d_stats(world).constraints==1,"actual native authored length");
    printf("2D ECSDB extended: old %zu bytes, CCD %zu bytes x=%.5f; joint %zu bytes bound distance=%.5f\n",n,ccd_bytes,double(ccd_x),joint_bytes,double(len));
    p::physics2d_destroy(world);lua_close(lua);d::draft_destroy(next);d::database_destroy(new_db);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}

void author_compound(){
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"compound registry world");
    const d::Binding old[]{{&p::rigid_body2d_schema(),ids.body2d},{&p::collider2d_schema(),ids.collider2d},
        {&p::velocity2d_schema(),ids.velocity2d},{&s::transform_schema(),scene.local},{&p::sensor2d_schema(),ids.sensor2d},
        {&p::ccd2d_schema(),ids.ccd2d},{&p::constraint2d_schema(),ids.constraint2d}};
    const d::Binding ext[]{{&p::rigid_body2d_schema(),ids.body2d},{&p::collider2d_schema(),ids.collider2d},
        {&p::velocity2d_schema(),ids.velocity2d},{&s::transform_schema(),scene.local},{&p::sensor2d_schema(),ids.sensor2d},
        {&p::ccd2d_schema(),ids.ccd2d},{&p::constraint2d_schema(),ids.constraint2d},{&p::compound_child2d_schema(),ids.compound_child2d}};
    auto *db=d::database_create(w,old,sizeof(old)/sizeof(*old),4096);auto *draft=d::draft_create(db);
    auto *new_db=d::database_create(w,ext,sizeof(ext)/sizeof(*ext),4096);auto *next=d::draft_create(new_db);
    auto *lua=luaL_newstate();check(db&&draft&&new_db&&next&&lua,"real separate registry versions, single owning schema");
    check(read(draft,lua,"return {['physics.body2d']={motion=1,group=1,mask=1},['physics.collider2d']={shape=1,['dimensions.x']=1,['dimensions.y']=.5}}"),"old rectangle author");
    e::EcsEntity original{};check(d::draft_spawn(draft,&original)==e::ECS_OK,"old body");
    uint8_t bytes[1024]{},copy[1024]{};size_t n{},m{};
    check(d::entity_encode(db,original,bytes,sizeof(bytes),&n)&&!d::draft_decode(next,bytes,n)&&d::database_signature(db)!=d::database_signature(new_db),"explicit binding migration");
    check(d::entity_encode(new_db,original,copy,sizeof(copy),&m)&&d::draft_decode(next,copy,m),"legacy re-encode");
    e::EcsEntity migrated{};check(d::draft_spawn(next,&migrated)==e::ECS_OK&&!e::ecs_has(w,migrated,ids.compound_child2d)&&
        d::entity_encode(db,migrated,copy,sizeof(copy),&m)&&m==n&&!memcmp(bytes,copy,n)&&e::ecs_despawn(w,original)==e::ECS_OK&&e::ecs_despawn(w,migrated)==e::ECS_OK,"portable legacy bytes unchanged; no invented tag");
    check(read(next,lua,"return {['physics.body2d']={motion=1,group=1,mask=1},['physics.collider2d']={shape=4},transform={['position.z']=7}}"),"Lua authored compound root");
    e::EcsEntity root{};check(d::draft_spawn(next,&root)==e::ECS_OK&&d::entity_encode(new_db,root,bytes,sizeof(bytes),&n)&&d::draft_decode(next,bytes,n),"canonical authored compound root");
    e::EcsEntity restored{};check(d::draft_spawn(next,&restored)==e::ECS_OK&&d::entity_encode(new_db,restored,copy,sizeof(copy),&m)&&m==n&&!memcmp(bytes,copy,m)&&e::ecs_despawn(w,root)==e::ECS_OK,"actual restored root bytes");
    size_t sizes[2]{};e::EcsEntity children[2]{};
    const char *child_code[]{"return {['physics.compound_child2d']={},['physics.collider2d']={shape=2,['dimensions.x']=.3},transform={['position.x']=-2}}",
        "return {['physics.compound_child2d']={},['physics.collider2d']={shape=3,['dimensions.x']=.7},transform={['position.x']=2,['position.y']=.2}}"};
    for(unsigned i=0;i<2;++i){
        e::EcsEntity child{};check(read(next,lua,child_code[i])&&d::draft_spawn(next,&child)==e::ECS_OK&&
            e::ecs_has(w,child,ids.compound_child2d)&&e::ecs_has(w,child,scene.parent)&&!e::ecs_has(w,child,ids.body2d)&&
            !e::ecs_has(w,child,ids.velocity2d),"child required actual collider and native relation only");
        const s::Parent relation{restored};check(e::ecs_set(w,child,scene.parent,&relation)==e::ECS_OK,"explicit native author binding");
        check(d::entity_encode(new_db,child,bytes,sizeof(bytes),&sizes[i])&&d::draft_decode(next,bytes,sizes[i])&&
            d::draft_spawn(next,&children[i])==e::ECS_OK&&d::entity_encode(new_db,children[i],copy,sizeof(copy),&m)&&m==sizes[i]&&!memcmp(bytes,copy,m)&&
            e::ecs_despawn(w,child)==e::ECS_OK,"portable child bytes validated and restored without native parent");
        const auto *parent=static_cast<const s::Parent *>(e::ecs_get_const(w,children[i],scene.parent));check(parent&&!parent->entity.generation,"no fabricated native parent identity");
    }
    p::PhysicsConfig2D cfg{1,16666667,{},8,3,{1000,.01f,100,.01f,10000,100,80,100,4,1000,100,100,100}};
    cfg.compounds={1,2,2};auto *world=p::physics2d_create(w,scene,ids,native_config(cfg),native_backend());
    check(world&&p::physics2d_step(world).status==p::PhysicsStatus::invalid_compound&&!p::physics2d_stats(world).bodies,"restored relation must bind before stepping");
    for(const auto c:children){const s::Parent relation{restored};check(e::ecs_set(w,c,scene.parent,&relation)==e::ECS_OK,"bind exact current native parent");}
    check(p::physics2d_step(world).status==p::PhysicsStatus::ok&&p::physics2d_stats(world).bodies==1&&p::physics2d_stats(world).compound_children==2,"Lua to real native two-fixture root");
    p::PhysicsHit2D left{},right{},gap{};
    check(p::physics2d_raycast(world,{{-2,2},{-2,-2},1,1},&left).status==p::PhysicsStatus::ok&&left.entity==restored&&fabsf(left.position.y-.3f)<.01f&&
        p::physics2d_raycast(world,{{2,2},{2,-2},1,1},&right).status==p::PhysicsStatus::ok&&right.entity==restored&&fabsf(right.position.y-.2f)<.01f&&
        p::physics2d_raycast(world,{{0,2},{0,-2},1,1},&gap).status==p::PhysicsStatus::ok&&!gap.hit,"real decoded circle and native edge geometry, not a fake envelope");
    printf("2D ECSDB actual compound root %zu bytes, child circle/edge %zu/%zu bytes; decoded native ray Y=%.5f/%.5f, gap empty\n",n,sizes[0],sizes[1],double(left.position.y),double(right.position.y));
    p::physics2d_destroy(world);lua_close(lua);d::draft_destroy(next);d::database_destroy(new_db);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}

void author_polygon(){
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"polygon world with common owning registry");
    const d::Binding old[]{{&p::rigid_body2d_schema(),ids.body2d},{&p::collider2d_schema(),ids.collider2d},
        {&p::velocity2d_schema(),ids.velocity2d},{&s::transform_schema(),scene.local},{&p::sensor2d_schema(),ids.sensor2d},
        {&p::ccd2d_schema(),ids.ccd2d},{&p::constraint2d_schema(),ids.constraint2d},{&p::compound_child2d_schema(),ids.compound_child2d}};
    const d::Binding ext[]{{&p::rigid_body2d_schema(),ids.body2d},{&p::collider2d_schema(),ids.collider2d},
        {&p::velocity2d_schema(),ids.velocity2d},{&s::transform_schema(),scene.local},{&p::sensor2d_schema(),ids.sensor2d},
        {&p::ccd2d_schema(),ids.ccd2d},{&p::constraint2d_schema(),ids.constraint2d},{&p::compound_child2d_schema(),ids.compound_child2d},
        {&p::polygon2d_schema(),ids.polygon2d}};
    auto *db=d::database_create(w,old,sizeof(old)/sizeof(*old),4096);auto *draft=d::draft_create(db);
    auto *new_db=d::database_create(w,ext,sizeof(ext)/sizeof(*ext),4096);auto *next=d::draft_create(new_db);
    auto *lua=luaL_newstate();check(db&&draft&&new_db&&next&&lua,"real canonical polygon registry");
    check(read(draft,lua,"return {['physics.body2d']={motion=1,group=1,mask=1},['physics.collider2d']={shape=2,['dimensions.x']=.3}}"),"old circle author");
    e::EcsEntity old_entity{};check(d::draft_spawn(draft,&old_entity)==e::ECS_OK,"old body");
    uint8_t bytes[1024]{},copy[1024]{};size_t old_n{},n{},m{};
    check(d::entity_encode(db,old_entity,bytes,sizeof(bytes),&old_n)&&d::database_signature(db)!=d::database_signature(new_db)&&
        !d::draft_decode(next,bytes,old_n),"explicit extended schema migration");
    check(d::entity_encode(new_db,old_entity,copy,sizeof(copy),&m)&&d::draft_decode(next,copy,m),"legacy decode/re-encode migration");
    e::EcsEntity migrated{};check(d::draft_spawn(next,&migrated)==e::ECS_OK&&!e::ecs_has(w,migrated,ids.polygon2d)&&
        d::entity_encode(db,migrated,copy,sizeof(copy),&m)&&m==old_n&&!memcmp(bytes,copy,m)&&e::ecs_despawn(w,old_entity)==e::ECS_OK&&e::ecs_despawn(w,migrated)==e::ECS_OK,
        "old exact bytes unchanged, no invented vertex source");
    check(!read(next,lua,"return {['physics.polygon2d']={count=3,['vertices.1.x']=1,['vertices.2.x']=.5}}"),"shared native schema rejects collinear author");
    check(!read(next,lua,"return {['physics.polygon2d']={count=3,['vertices.1.y']=1,['vertices.2.x']=1}}"),"shared schema rejects clockwise author");
    const char *active="return {['physics.body2d']={motion=1,group=1,mask=1},['physics.collider2d']={shape=5},['physics.polygon2d']={count=3,['vertices.1.x']=2,['vertices.2.y']=1},transform={['position.z']=7}}";
    check(read(next,lua,active),"Lua authored exact CCW polygon");
    e::EcsEntity standalone{},restored{};check(d::draft_spawn(next,&standalone)==e::ECS_OK&&
        d::entity_encode(new_db,standalone,bytes,sizeof(bytes),&n)&&d::draft_decode(next,bytes,n)&&d::draft_spawn(next,&restored)==e::ECS_OK&&
        d::entity_encode(new_db,restored,copy,sizeof(copy),&m)&&m==n&&!memcmp(bytes,copy,n)&&e::ecs_despawn(w,standalone)==e::ECS_OK,"real standalone polygon canonical restore");
    const size_t standalone_bytes=n;
    if(!(native_backend().capabilities&p::physics2d_compound)){
        p::PhysicsConfig2D cfg{1,16666667,{},8,3,{1000,.01f,100,.01f,10000,100,80,100,4,1000,100,100,100}};cfg.max_polygons=1;
        auto *world=p::physics2d_create(w,scene,ids,native_config(cfg),native_backend());
        p::PhysicsHit2D hit{},empty{};
        check(world&&p::physics2d_step(world).status==p::PhysicsStatus::ok&&p::physics2d_stats(world).polygons==1&&
            p::physics2d_raycast(world,{{1,2},{1,-2},1,1},&hit).status==p::PhysicsStatus::ok&&hit.entity==restored&&fabsf(hit.position.y-.5f)<.002f&&
            p::physics2d_raycast(world,{{1.7f,.8f},{1.99f,.8f},1,1},&empty).status==p::PhysicsStatus::ok&&!empty.hit,
            "restored canonical actual native polygon and empty corner");
        printf("2D ECSDB polygon legacy %zu bytes, standalone %zu bytes; decoded native ray Y=%.5f\n",old_n,standalone_bytes,double(hit.position.y));
        p::physics2d_destroy(world);
    }else{
        check(read(next,lua,"return {['physics.body2d']={motion=1,group=1,mask=1},['physics.collider2d']={shape=4},transform={['position.x']=5}}"),"Lua authored compound root");
        e::EcsEntity root{};check(d::draft_spawn(next,&root)==e::ECS_OK,"actual compound owner");
        check(read(next,lua,"return {['physics.compound_child2d']={},['physics.collider2d']={shape=5},['physics.polygon2d']={count=3,['vertices.1.x']=2,['vertices.2.y']=1},transform={['position.y']=2}}"),"Lua authored polygon fixture");
        e::EcsEntity child{},restored_child{};check(d::draft_spawn(next,&child)==e::ECS_OK&&e::ecs_has(w,child,ids.polygon2d)&&
            e::ecs_has(w,child,scene.parent)&&!e::ecs_has(w,child,ids.body2d),"child required actual collider and relation without body");
        const s::Parent relation{root};check(e::ecs_set(w,child,scene.parent,&relation)==e::ECS_OK,"native parent bind");
        check(d::entity_encode(new_db,child,bytes,sizeof(bytes),&n)&&d::draft_decode(next,bytes,n)&&d::draft_spawn(next,&restored_child)==e::ECS_OK&&
            d::entity_encode(new_db,restored_child,copy,sizeof(copy),&m)&&m==n&&!memcmp(bytes,copy,n)&&e::ecs_despawn(w,child)==e::ECS_OK,"actual canonical child bytes without local identity");
        const auto *parent=static_cast<const s::Parent *>(e::ecs_get_const(w,restored_child,scene.parent));check(parent&&!parent->entity.generation,"decoded parent must resolve explicitly");
        p::PhysicsConfig2D cfg{2,16666667,{},8,3,{1000,.01f,100,.01f,10000,100,80,100,4,1000,100,100,100}};
        cfg.compounds={1,1,1};cfg.max_polygons=2;
        auto *world=p::physics2d_create(w,scene,ids,native_config(cfg),native_backend());
        check(world&&p::physics2d_step(world).status==p::PhysicsStatus::invalid_compound&&!p::physics2d_stats(world).bodies,"reject unbound portable parent");
        check(e::ecs_set(w,restored_child,scene.parent,&relation)==e::ECS_OK&&p::physics2d_step(world).status==p::PhysicsStatus::ok&&
            p::physics2d_stats(world).bodies==2&&p::physics2d_stats(world).polygons==2&&p::physics2d_stats(world).compound_children==1,"actual body and compound fixture restored");
        p::PhysicsHit2D a{},b{},gap{};
        check(p::physics2d_raycast(world,{{1,2},{1,-2},1,1},&a).status==p::PhysicsStatus::ok&&a.entity==restored&&fabsf(a.position.y-.5f)<.002f&&
            p::physics2d_raycast(world,{{6,4},{6,0},1,1},&b).status==p::PhysicsStatus::ok&&b.entity==root&&fabsf(b.position.y-2.5f)<.002f&&
            p::physics2d_raycast(world,{{3,4},{3,-2},1,1},&gap).status==p::PhysicsStatus::ok&&!gap.hit,"real decoded triangle shapes and empty gap");
        printf("2D ECSDB polygon legacy %zu bytes, standalone %zu bytes, child %zu bytes; decoded native ray Y=%.5f/%.5f\n",old_n,standalone_bytes,n,double(a.position.y),double(b.position.y));
        p::physics2d_destroy(world);
    }
    lua_close(lua);d::draft_destroy(next);d::database_destroy(new_db);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}

void author_chain(){
    namespace a=veingine::assets;
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"terrain owning module");
    const d::Binding bindings[]{{&p::rigid_body2d_schema(),ids.body2d},{&p::collider2d_schema(),ids.collider2d},
        {&p::velocity2d_schema(),ids.velocity2d},{&s::transform_schema(),scene.local},{&p::chain_collider_source2d_schema(),ids.chain_source2d}};
    auto *db=d::database_create(w,bindings,sizeof(bindings)/sizeof(*bindings),4096);auto *draft=d::draft_create(db);auto *lua=luaL_newstate();
    const auto &schema=p::chain_collider_source2d_schema();
    check(db&&draft&&lua&&schema.properties[0].asset_kind&&!strcmp(schema.properties[0].asset_kind,a::chain2d_asset_kind)&&
        !veingine::schema::schema_default_valid(schema),"one real typed chain schema with no default path");
    check(!read(draft,lua,"return {['physics.chain_collider_source2d']={path='../bad.chain'}}"),"typed path confinement");
    check(read(draft,lua,"return {['physics.body2d']={motion=1,group=1,mask=1},['physics.collider2d']={shape=6},['physics.chain_collider_source2d']={path='terrain/ridge.chain',variant=7}}"),"actual Lua chain authoring");
    e::EcsEntity ent{},restored{};check(d::draft_spawn(draft,&ent)==e::ECS_OK,"spawn portable source");
    auto src=*static_cast<const p::ChainColliderSource2D *>(e::ecs_get_const(w,ent,ids.chain_source2d));
    check(!src.handle.owner&&!src.handle.generation&&!strcmp(src.path,"terrain/ridge.chain")&&src.variant==7,"portable source has no local handle");
    uint8_t bytes[1024]{},copy[1024]{};size_t n{},m{};
    check(d::entity_encode(db,ent,bytes,sizeof(bytes),&n),"portable path and variant bytes");
    a::ChainImportLimits2D limits{16,128};a::AssetTypeId type{};auto *as=a::asset_server_create({nullptr,4,1,2,1,128,4096,65536,512});
    check(as&&a::asset_register(as,a::chain2d_source_loader(&limits),&type)==a::ASSET_OK,"registered AssetServer chain");
    const a::ChainPoint2D points[]{{2,0},{0,1},{-2,0}};const a::ChainData2D shape{points,3,a::ChainKind2D::open,{4,0},{-4,0}};
    uint8_t encoded[128]{};check(a::chain2d_asset_encode(encoded,sizeof(encoded),shape,limits)&&a::asset_request_memory(as,type,src.path,src.variant,encoded,a::chain2d_asset_size(shape.count),&src.handle)==a::ASSET_OK,"real author asset bytes");
    for(uint32_t i=0;i<5000&&a::asset_stats(as).pending;++i){a::asset_pump(as,2);usleep(1000);}
    check(a::asset_get(as,src.handle,type),"ready immutable terrain asset");
    p::PhysicsConfig2D cfg{2,16666667,{},8,3,{1000,.01f,100,.01f,10000,100,80,100,4,1000,100,100,100}};cfg.chains={as,type,1,16,16};
    auto *world=p::physics2d_create(w,scene,ids,native_config(cfg),native_backend());
    check(world&&p::physics2d_step(world).status==p::PhysicsStatus::invalid_chain,"unresolved portable shape fails closed");
    check(e::ecs_set(w,ent,ids.chain_source2d,&src)==e::ECS_OK&&d::entity_encode(db,ent,copy,sizeof(copy),&m)&&m==n&&!memcmp(bytes,copy,n),
        "native handle absent from canonical bytes");
    check(d::draft_decode(draft,copy,m)&&d::draft_spawn(draft,&restored)==e::ECS_OK&&e::ecs_despawn(w,ent)==e::ECS_OK,"restore portable chain");
    const auto *empty=static_cast<const p::ChainColliderSource2D *>(e::ecs_get_const(w,restored,ids.chain_source2d));
    check(empty&&!empty->handle.owner&&!strcmp(empty->path,src.path)&&empty->variant==src.variant&&p::physics2d_step(world).status==p::PhysicsStatus::invalid_chain,
        "decoded handle explicitly unresolved");
    check(e::ecs_set(w,restored,ids.chain_source2d,&src)==e::ECS_OK&&p::physics2d_step(world).status==p::PhysicsStatus::ok,"real decoded geometry bound");
    p::PhysicsHit2D hit{},ghost{};check(p::physics2d_raycast(world,{{1,3},{1,-2},1,1},&hit).status==p::PhysicsStatus::ok&&hit.entity==restored&&fabsf(hit.position.y-.5f)<.001f&&
        p::physics2d_raycast(world,{{3,3},{3,-2},1,1},&ghost).status==p::PhysicsStatus::ok&&!ghost.hit,"real decoded slope and nonphysical ghost");
    printf("2D ECSDB chain: %zu canonical bytes, native ray Y=%.5f\n",n,double(hit.position.y));
    p::physics2d_destroy(world);check(a::asset_release(as,src.handle)==a::ASSET_OK,"release owned chain");a::asset_server_destroy(as);lua_close(lua);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
}

}
int main(){
    auto *w=e::ecs_create({16,25,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
    check(w&&s::scene_register(w,&scene)==e::ECS_OK&&p::physics_register(w,scene,&ids)==e::ECS_OK,"register common owning module");
    check(p::rigid_body_schema().properties==p::rigid_body2d_schema().properties,"shared body property metadata");
    const d::Binding bindings[]{{&p::rigid_body2d_schema(),ids.body2d},{&p::collider2d_schema(),ids.collider2d},
        {&p::velocity2d_schema(),ids.velocity2d},{&p::load2d_schema(),ids.load2d},{&s::transform_schema(),scene.local}};
    auto *db=d::database_create(w,bindings,sizeof(bindings)/sizeof(*bindings),4096);auto *draft=d::draft_create(db);auto *lua=luaL_newstate();
    check(db&&draft&&lua,"actual shared schema registry and LuaJIT");
    check(!read(draft,lua,"return {['physics.body2d']={motion=2,mass=2,group=65536,mask=1}}"),"native filter schema rejects oversized category");
    check(read(draft,lua,"return {['physics.body2d']={motion=1,group=1,mask=1},['physics.collider2d']={shape=1,['dimensions.x']=8,['dimensions.y']=.5},transform={['position.y']=-.5}}"),"Lua authored 2D floor");
    e::EcsEntity floor{};check(d::draft_spawn(draft,&floor)==e::ECS_OK,"actual floor entity");
    check(read(draft,lua,"return {['physics.body2d']={motion=2,mass=2,friction=.7,group=1,mask=1},['physics.collider2d']={shape=2,['dimensions.x']=.5},['physics.load2d']={['impulse.y']=2},transform={['position.y']=3,['position.z']=9}}"),"Lua actual body, shape, queued load and scene pose");
    e::EcsEntity actor{};check(d::draft_spawn(draft,&actor)==e::ECS_OK&&e::ecs_has(w,actor,ids.velocity2d)&&
        !e::ecs_has(w,actor,ids.body)&&!e::ecs_has(w,actor,ids.collider),"true required 2D composition not a 3D body");
    uint8_t bytes[1024]{},restored_bytes[1024]{};size_t n{},m{};
    check(d::entity_encode(db,actor,bytes,sizeof(bytes),&n)&&d::draft_decode(draft,bytes,n),"canonical ECSDB serialization");
    e::EcsEntity restored{};check(d::draft_spawn(draft,&restored)==e::ECS_OK&&d::entity_encode(db,restored,restored_bytes,sizeof(restored_bytes),&m)&&
        n==m&&!memcmp(bytes,restored_bytes,n)&&e::ecs_despawn(w,actor)==e::ECS_OK,"exact portable restored data without native cache");
    // Old binding remains byte-identical; a registry with an added tag
    // has a deliberately different schema signature and needs explicit migration.
    const d::Binding extended[]{{&p::rigid_body2d_schema(),ids.body2d},{&p::collider2d_schema(),ids.collider2d},
        {&p::velocity2d_schema(),ids.velocity2d},{&p::load2d_schema(),ids.load2d},{&s::transform_schema(),scene.local},
        {&p::sensor2d_schema(),ids.sensor2d}};
    auto *sensor_db=d::database_create(w,extended,sizeof(extended)/sizeof(*extended),4096);
    auto *sensor_draft=d::draft_create(sensor_db);
    check(sensor_db&&sensor_draft&&d::database_signature(db)!=d::database_signature(sensor_db)&&
        !d::draft_decode(sensor_draft,bytes,n)&&d::entity_encode(db,restored,restored_bytes,sizeof(restored_bytes),&m)&&
        m==n&&!memcmp(bytes,restored_bytes,n),"old binding remains byte-identical and extended signature fails closed");
    check(d::entity_encode(sensor_db,restored,restored_bytes,sizeof(restored_bytes),&m)&&d::draft_decode(sensor_draft,restored_bytes,m),
        "explicit re-encode decoded legacy entity in extended registry");
    e::EcsEntity migrated{};size_t old_again{};
    check(d::draft_spawn(sensor_draft,&migrated)==e::ECS_OK&&!e::ecs_has(w,migrated,ids.sensor2d)&&
        d::entity_encode(db,migrated,restored_bytes,sizeof(restored_bytes),&old_again)&&old_again==n&&!memcmp(bytes,restored_bytes,n)&&
        e::ecs_despawn(w,restored)==e::ECS_OK,"legacy semantics preserved without fabricated sensor");restored=migrated;
    check(read(sensor_draft,lua,"return {['physics.sensor2d']={},['physics.body2d']={motion=1,group=1,mask=1},['physics.collider2d']={shape=1,['dimensions.x']=.7,['dimensions.y']=.2},transform={['position.y']=2}}"),"Lua authored native sensor tag");
    e::EcsEntity sensor{};check(d::draft_spawn(sensor_draft,&sensor)==e::ECS_OK&&e::ecs_has(w,sensor,ids.sensor2d)&&
        e::ecs_has(w,sensor,ids.body2d)&&!e::ecs_has(w,sensor,ids.body),"required 2D physical composition for sensor");
    uint8_t sensor_bytes[1024]{};size_t sn{};
    check(d::entity_encode(sensor_db,sensor,sensor_bytes,sizeof(sensor_bytes),&sn)&&d::draft_decode(sensor_draft,sensor_bytes,sn),"sensor tag canonical encode/decode");
    e::EcsEntity zone{};check(d::draft_spawn(sensor_draft,&zone)==e::ECS_OK&&e::ecs_has(w,zone,ids.sensor2d)&&
        d::entity_encode(sensor_db,zone,restored_bytes,sizeof(restored_bytes),&m)&&m==sn&&!memcmp(sensor_bytes,restored_bytes,sn)&&
        e::ecs_despawn(w,sensor)==e::ECS_OK,"restore portable authored sensor exactly");
    const p::PhysicsConfig2D cfg{3,16666667,{0,-9.81f},8,3,{1000,.01f,100,.01f,10000,100,80,100,4,1000,100,100,100},1,1};
    auto *physics=p::physics2d_create(w,scene,ids,native_config(cfg),native_backend());check(physics,"native solver from restored Lua data");
    check(p::physics2d_step(physics).status==p::PhysicsStatus::ok,"real first step");
    const auto *v=static_cast<const p::Velocity2D *>(e::ecs_get_const(w,restored,ids.velocity2d));
    const auto *load=static_cast<const p::Load2D *>(e::ecs_get_const(w,restored,ids.load2d));
    check(v&&fabsf(v->linear.y-(1.f-9.81f/60))<.002f&&load&&load->impulse.y==0,"restored physical queued impulse executed exactly once");
    SeenOverlap seen{restored,zone};
    for(uint32_t i=0;i<240;++i){
        check(p::physics2d_step(physics).status==p::PhysicsStatus::ok,"real fixed steps");
        check(p::physics2d_visit_overlap_events(physics,overlap_event,&seen).status==p::PhysicsStatus::ok&&seen.valid,"actual native sensor events");
    }
    check(seen.begins==1&&seen.persists>0&&seen.ends==1,"fall through real native sensor then reach actual floor");
    const auto *pose=static_cast<const s::Transform *>(e::ecs_get_const(w,restored,scene.local));
    p::PhysicsHit2D hit{};
    check(pose&&fabsf(pose->translation.y-.5f)<.03f&&pose->translation.z==9&&
        p::physics2d_raycast(physics,{{0,3},{0,-2},1,1},&hit).status==p::PhysicsStatus::ok&&hit.entity==restored,"Lua entity real collision, ray and layer");
    printf("Physics2D ECSDB: actual Lua -> %zu portable bytes -> native Box2D y=%.5f, Z layer=%.1f; sensor %zu bytes, begin=%u persist=%u end=%u\n",n,double(pose->translation.y),double(pose->translation.z),sn,seen.begins,seen.persists,seen.ends);
    check(p::physics2d_raycast(physics,{{0,3},{0,-2},1,1,p::SensorRayMode2D::only},&hit).status==p::PhysicsStatus::ok&&hit.entity==zone&&hit.sensor,"real sensor-only ray on restored entity");
    p::physics2d_destroy(physics);lua_close(lua);d::draft_destroy(sensor_draft);d::database_destroy(sensor_db);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);author_ccd_joint();if(native_backend().capabilities&p::physics2d_compound)author_compound();author_polygon();if(native_backend().capabilities&p::physics2d_chains)author_chain();return 0;
}
