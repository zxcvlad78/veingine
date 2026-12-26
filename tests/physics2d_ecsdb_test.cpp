#include "veingine/physics/physics2d.hpp"
#include "veingine/physics/box2d.hpp"
#include "veingine/physics/schema.hpp"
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
void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Physics2D ECSDB: %s\n",label);exit(1);}}
bool read(d::Draft *draft,lua_State *lua,const char *code){
    const bool ok=luaL_dostring(lua,code)==0&&d::draft_read_lua(draft,lua,-1);lua_settop(lua,0);return ok;
}
}
int main(){
    auto *w=e::ecs_create({16,24,16});s::SceneComponents scene{};p::PhysicsComponents ids{};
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
    const p::PhysicsConfig2D cfg{2,16666667,{0,-9.81f},8,3,{1000,.01f,100,.01f,10000,100,80,100,4,1000,100,100,100}};
    auto *physics=p::physics2d_create(w,scene,ids,cfg,p::box2d_backend());check(physics,"native solver from restored Lua data");
    check(p::physics2d_step(physics).status==p::PhysicsStatus::ok,"real first step");
    const auto *v=static_cast<const p::Velocity2D *>(e::ecs_get_const(w,restored,ids.velocity2d));
    const auto *load=static_cast<const p::Load2D *>(e::ecs_get_const(w,restored,ids.load2d));
    check(v&&fabsf(v->linear.y-(1.f-9.81f/60))<.002f&&load&&load->impulse.y==0,"restored physical queued impulse executed exactly once");
    for(uint32_t i=0;i<240;++i)check(p::physics2d_step(physics).status==p::PhysicsStatus::ok,"real fixed steps");
    const auto *pose=static_cast<const s::Transform *>(e::ecs_get_const(w,restored,scene.local));
    p::PhysicsHit2D hit{};
    check(pose&&fabsf(pose->translation.y-.5f)<.03f&&pose->translation.z==9&&
        p::physics2d_raycast(physics,{{0,3},{0,-2},1,1},&hit).status==p::PhysicsStatus::ok&&hit.entity==restored,"Lua entity real collision, ray and layer");
    printf("Physics2D ECSDB: actual Lua -> %zu portable bytes -> native Box2D y=%.5f, Z layer=%.1f\n",n,double(pose->translation.y),double(pose->translation.z));
    p::physics2d_destroy(physics);lua_close(lua);d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);return 0;
}
