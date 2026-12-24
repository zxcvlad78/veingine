#include "assets.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecsdb/database.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace v=veingine::examples::veinbash;namespace s=v::server;namespace e=veingine::ecs;namespace d=veingine::ecsdb;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
namespace {
bool values(const v::World &w,e::EcsEntity actor,const char *score){
    const auto *skill=d::database_find(w.prefab_database,"mod.skill"),*tag=d::database_find(w.prefab_database,"mod.marker"),
        *passive=d::database_find(w.prefab_database,"mod.passive");
    if(!skill||!tag||!passive||!e::ecs_has(w.ecs,actor,tag->component))return false;
    const auto *p=e::ecs_get_const(w.ecs,actor,skill->component),*q=e::ecs_get_const(w.ecs,actor,passive->component);char value[64];
    return p&&q&&veingine::schema::property_format(skill->schema->properties[0],p,value,sizeof(value))&&!strcmp(value,score)&&
        veingine::schema::property_format(skill->schema->properties[1],p,value,sizeof(value))&&!strcmp(value,"7")&&
        veingine::schema::property_format(passive->schema->properties[0],q,value,sizeof(value))&&!strcmp(value,"11");
}
e::EcsEntity subject(const v::MatchRuntime &m){
    for(uint32_t i=0;i<m.initial_count;++i)if(values(m.world,m.initial_entities[i],"3.25"))return m.initial_entities[i];
    return {};
}
}
int main(int argc,char **argv){
    CHECK(argc==2);
    s::Options options{};options.root=argv[1];options.catalog="session_catalog.lua";options.map="a_schema";
    volatile sig_atomic_t stop{};s::MatchSession state{};CHECK(s::session_open(&state,options,&stop)&&state.schemas.bundle);
    auto actor=subject(*state.match);CHECK(actor.generation);
    const auto &w=state.match->world;const auto *skill=d::database_find(w.prefab_database,"mod.skill");
    CHECK(skill&&veingine::schema::property_parse(skill->schema->properties[0],e::ecs_get(w.ecs,actor,skill->component),"8.5")&&values(w,actor,"8.5"));
    const auto id=v::world_identity(w,actor),fingerprint=state.authority_fingerprint;CHECK(id&&fingerprint);
    char path[]="/tmp/veinbash-schema-runtime-save-XXXXXX";const int fd=mkstemp(path);CHECK(fd>=0&&close(fd)==0&&unlink(path)==0);
    options.save_on_stop=path;CHECK(v::match_tick(state.match)&&s::session_save(state,options)==v::MATCH_SAVE_OK);
    s::session_close(&state);options.load_save=path;
    CHECK(s::session_open(&state,options,&stop)&&state.authority_fingerprint==fingerprint&&state.match->tick==1);
    CHECK(values(state.match->world,v::world_resolve_identity(state.match->world,id),"8.5"));
    s::session_close(&state);CHECK(unlink(path)==0);
    options.load_save=options.save_on_stop=nullptr;options.map="b_mod";
    const char *selected[]{"test_mod"};options.mods=selected;options.mod_count=1;
    CHECK(s::session_open(&state,options,&stop)&&state.resolved_mods==1&&state.authority_fingerprint!=fingerprint&&subject(*state.match).generation);
    s::session_close(&state);
    puts("Schema session: actual map and selected mod native ECS, custom required defaults, mutated field restored by operator MatchSave PASS");
}
