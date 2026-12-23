#include "veingine/ecsdb/database.hpp"
#include "veingine/ecsdb/lua.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace d=veingine::ecsdb;
void check(bool ok,const char *label){if(!ok){fprintf(stderr,"ECSDB: %s\n",label);exit(1);}}
struct MotionA { float speed; bool active; uint64_t serial; char label[15]; };
struct MotionB { char label[15]; uint64_t serial; bool active; float speed; };
constexpr s::Property fields_a[]{
    {"speed","Speed",s::PropertyType::f32,offsetof(MotionA,speed),0},
    {"active","Active",s::PropertyType::boolean,offsetof(MotionA,active),0},
    {"serial","Serial",s::PropertyType::u64,offsetof(MotionA,serial),0},
    {"label","Label",s::PropertyType::text,offsetof(MotionA,label),sizeof(MotionA::label)}};
constexpr s::Property fields_b[]{
    {"speed","Speed",s::PropertyType::f32,offsetof(MotionB,speed),0},
    {"active","Active",s::PropertyType::boolean,offsetof(MotionB,active),0},
    {"serial","Serial",s::PropertyType::u64,offsetof(MotionB,serial),0},
    {"label","Label",s::PropertyType::text,offsetof(MotionB,label),sizeof(MotionB::label)}};
bool validate_a(const void *p){const auto &v=*static_cast<const MotionA *>(p);return v.speed>=0;}
bool validate_b(const void *p){const auto &v=*static_cast<const MotionB *>(p);return v.speed>=0;}
constexpr MotionA defaults_a{1.5f,true,17,"base"};
constexpr MotionB defaults_b{"base",17,true,1.5f};
constexpr s::Schema motion_a{"motion","Motion",fields_a,&defaults_a,{sizeof(MotionA),alignof(MotionA),e::ECS_ARCHETYPE},4,false,validate_a};
constexpr s::Schema motion_b{"motion","Motion",fields_b,&defaults_b,{sizeof(MotionB),alignof(MotionB),e::ECS_SPARSE},4,false,validate_b};
constexpr s::Schema tag{"swimmer","Swimmer",nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
constexpr s::Schema marker{"marker","Marker",nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
int main(){
    auto *a=e::ecs_create({20,20,20}),*b=e::ecs_create({20,20,20});
    e::EcsComponent ma{},mb{},ta{},tb{},dummy{},dependency{},native_only{};
    check(a&&b&&e::ecs_register(a,motion_a.storage,&ma)==e::ECS_OK&&e::ecs_register(a,tag.storage,&ta)==e::ECS_OK&&
          e::ecs_register(a,marker.storage,&dependency)==e::ECS_OK&&e::ecs_require(a,ta,dependency)==e::ECS_OK&&e::ecs_register(a,{sizeof(uint32_t),alignof(uint32_t),e::ECS_ARCHETYPE},&native_only)==e::ECS_OK&&
          e::ecs_register(b,tag.storage,&tb)==e::ECS_OK&&e::ecs_register(b,marker.storage,&dummy)==e::ECS_OK&&e::ecs_register(b,motion_b.storage,&mb)==e::ECS_OK&&
          e::ecs_require(b,tb,dummy)==e::ECS_OK,"entities and different component IDs/storage");
    const d::Binding aa[]{{&tag,ta},{&motion_a,ma},{&marker,dependency}},bb[]{{&motion_b,mb},{&marker,dummy},{&tag,tb}};
    auto *da=d::database_create(a,aa,3,4096),*db=d::database_create(b,bb,3,4096);
    check(da&&db&&ma!=mb&&d::database_signature(da)==d::database_signature(db)&&d::database_find(da,"motion")->component==ma,"layout independent schema signature and sorted lookup");
    check(!d::database_create(a,aa,3,1),"scratch budget");
    const d::Binding repeated[]{{&tag,ta},{&tag,ta}};check(!d::database_create(a,repeated,2,4096),"duplicate registration");
    auto *x=d::draft_create(da),*y=d::draft_create(db);check(x&&y,"reusable drafts");
    lua_State *l=luaL_newstate();check(l,"Lua state");
    check(luaL_dostring(l,"return {motion={speed=2.25,serial='18446744073709551615',label='wolf'},swimmer={}}") == 0&&d::draft_read_lua(x,l,-1),"data-driven arbitrary component composition from Lua");
    e::EcsEntity first{};check(d::draft_value(x,"motion")&&d::draft_value(x,"swimmer")&&d::draft_spawn(x,&first)==e::ECS_OK&&e::ecs_has(a,first,ta)&&e::ecs_has(a,first,dependency),"actual ECS spawn incl requirement");
    const auto *v=static_cast<const MotionA *>(e::ecs_get_const(a,first,ma));check(v&&v->speed==2.25f&&v->active&&v->serial==UINT64_MAX&&!strcmp(v->label,"wolf"),"defaults and explicit fields");
    uint8_t bytes[128]{};size_t written{};check(d::entity_encode(da,first,bytes,sizeof(bytes),&written)&&written>16,"schema wire");
    check(d::draft_decode(y,bytes,written),"cross layout decode");e::EcsEntity second{};check(d::draft_spawn(y,&second)==e::ECS_OK&&e::ecs_has(b,second,tb)&&e::ecs_has(b,second,dummy),"restore actual membership");
    const auto *q=static_cast<const MotionB *>(e::ecs_get_const(b,second,mb));check(q&&q->serial==UINT64_MAX&&q->active&&q->speed==2.25f&&!strcmp(q->label,"wolf"),"one schema works across different layouts");
    uint8_t again[128]{};size_t n{};check(d::entity_encode(db,second,again,sizeof(again),&n)&&n==written&&!memcmp(bytes,again,n),"canonical byte comparison");
    for(size_t i=0;i<written;++i)check(!d::draft_decode(y,bytes,i),"reject every truncated length");
    bytes[4]^=1;check(!d::draft_decode(y,bytes,written),"reject different schema signature");bytes[4]^=1;
    // marker tag entry precedes motion; locate bool after four-byte float.
    bytes[28]=2;check(!d::draft_decode(y,bytes,written),"reject invalid bool payload");bytes[28]=1;
    lua_settop(l,0);
    const char *invalid[]{"return {motion={unknown=1}}","return {unknown={}}","return {motion={active=1}}","return {motion={label='a\\0b'}}","return {motion={serial=2^64}}","return {motion={speed=0/0}}"};
    for(const auto *code:invalid){check(luaL_dostring(l,code)==0&&!d::draft_read_lua(x,l,-1),"strict Lua rejection");lua_settop(l,0);}
    check(d::draft_add(x,"motion")&&d::draft_property(x,"motion","speed","-1")&&!d::draft_value(x,"motion")&&d::draft_spawn(x,&first)==e::ECS_INVALID,"domain invariant checked before spawn");
    d::draft_reset(x);
    check(d::draft_add(x,"swimmer")&&d::draft_spawn(x,&first)==e::ECS_OK&&!e::ecs_has(a,first,ma)&&e::ecs_has(a,first,ta),"no forced actor/resource fields");
    d::draft_reset(x);MotionA native{3,true,42,"custom"};
    uint32_t motion_index=0;
    while(d::database_binding(da,motion_index)&&d::database_binding(da,motion_index)->component!=ma)++motion_index;
    check(d::draft_set_native(x,motion_index,&native),"validated native component copy");
    e::EcsEntity group[4]{};check(d::draft_spawn_many_with(x,{&native_only,1},4,group)==e::ECS_OK,"bulk entity composition with runtime-only type");
    check(d::draft_spawn_many_with(x,{&ma,1},1,&first)==e::ECS_INVALID,"duplicate reflected and native ID rejected");
    for(auto entity:group){const auto *motion=static_cast<const MotionA *>(e::ecs_get_const(a,entity,ma));check(motion&&motion->speed==3&&motion->serial==42&&!e::ecs_has(a,entity,ta)&&e::ecs_has(a,entity,native_only),"bulk correct actual data without implicit other type");}
    const auto live=e::ecs_stats(a).entities; e::EcsEntity overflow[20]{};
    check(d::draft_spawn_many(x,20,overflow)==e::ECS_LIMIT&&e::ecs_stats(a).entities==live,"bulk capacity failure atomic");
    lua_close(l);d::draft_destroy(x);d::draft_destroy(y);d::database_destroy(da);d::database_destroy(db);e::ecs_destroy(a);e::ecs_destroy(b);
    puts("ECSDB composition, reflection, Lua, canonical wire, and strict rollback passed");
}
