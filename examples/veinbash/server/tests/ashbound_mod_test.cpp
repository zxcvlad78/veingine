#include "assets.hpp"
#include "../../tests/support/finite_supply.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecsdb/database.hpp"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
namespace v=veingine::examples::veinbash;namespace s=v::server;namespace e=veingine::ecs;namespace d=veingine::ecsdb;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"%d: %s\n",__LINE__,#v);return 1;}}while(0)
namespace {
bool custom(const v::World &w,e::EcsEntity actor){
    const auto *tag=d::database_find(w.prefab_database,"ashbound.member"),*ledger=d::database_find(w.prefab_database,"ashbound.ledger");
    char value[32]{};
    const auto *data=ledger?e::ecs_get_const(w.ecs,actor,ledger->component):nullptr;
    return tag&&data&&e::ecs_has(w.ecs,actor,tag->component)&&
        veingine::schema::property_format(ledger->schema->properties[0],data,value,sizeof(value))&&!strcmp(value,"1");
}

}
int main(int argc,char **argv){
    CHECK(argc==3);s::Options opts{};opts.root=argv[1];opts.catalog="session_catalog.lua";opts.map="reach_of_the_fallen";
    volatile sig_atomic_t stop{};s::MatchSession state{};uint32_t cord{},porter{};
    CHECK(s::session_open(&state,opts,&stop)&&!v::content_find_resource(*state.match->world.content,"ashbound_cord",&cord)&&
        !v::content_find_actor(*state.match->world.content,"ashbound_porter",&porter));s::session_close(&state);
    const char *selected[]{"ashbound"};opts.mods=selected;opts.mod_count=1;
    CHECK(s::session_open(&state,opts,&stop)&&state.resolved_mods==1&&state.schemas.bundle);
    auto &m=*state.match;const auto &content=*m.world.content;
    CHECK(v::content_find_resource(content,"ashbound_cord",&cord)&&v::content_find_actor(content,"ashbound_porter",&porter));
    uint32_t recipe=UINT32_MAX,recruit=UINT32_MAX;
    for(uint32_t i=0;i<m.economy.recipe_count;++i)if(!strcmp(m.economy.source->recipes[i].id,"ashbound_twist_cord"))recipe=i;
    for(uint32_t i=0;i<m.economy.recruitment_count;++i)if(!strcmp(m.economy.source->recruitments[i].id,"ashbound_train_porter"))recruit=i;
    CHECK(recipe!=UINT32_MAX&&recruit!=UINT32_MAX);
    const auto &r=m.economy.recipes[recipe];const auto owner=m.players[0].entity;const auto *start=m.players[0].start;
    e::EcsEntity hq{};CHECK(v::match_place_headquarters(&m,owner,start->x,start->z,&hq)==v::PLACEMENT_OK);
    auto *stock=v::logistics_inventory(m.logistics);uint64_t amount{};CHECK(v::inventory_quantity(stock,hq,cord,&amount)&&amount==0);
    CHECK(v::match_recipe_start(&m,owner,hq,recipe)!=v::LOGISTICS_OK&&
        v::match_recruitment_start(&m,owner,hq,recruit)!=v::RECRUITMENT_OK);
    for(uint32_t i=0;i<r.input_count;++i){
        e::EcsEntity worker{};CHECK(veinbash_test::collect(m,owner,hq,r.inputs[i],&worker)&&veinbash_test::clear_access(m,owner,hq,worker));
    }
    CHECK(v::match_recipe_start(&m,owner,hq,recipe)==v::LOGISTICS_OK);
    for(uint64_t i=0;i<r.duration_ns/m.step_ns+2;++i)CHECK(v::match_tick(&m));
    CHECK(v::inventory_quantity(stock,hq,cord,&amount)&&amount==1&&v::match_recruitment_start(&m,owner,hq,recruit)==v::RECRUITMENT_OK);
    v::RecruitmentTask task{};for(uint64_t t=0;t<30000000000ULL/m.step_ns;++t){
        CHECK(v::match_tick(&m)&&v::recruitment_task(m.recruitment,hq,&task));
        if(task.phase==v::RECRUITMENT_COMPLETE)break;
    }
    CHECK(task.phase==v::RECRUITMENT_COMPLETE&&task.spawned.generation&&custom(m.world,task.spawned)&&
        v::inventory_quantity(stock,hq,cord,&amount)&&!amount);
    v::ActorView actor{};CHECK(v::world_actor_view(m.world,task.spawned,&actor)&&actor.definition==porter);
    const auto *capacity=v::world_inventory_capacity(m.world,task.spawned);v::InventoryTotals totals{};
    CHECK(capacity&&capacity->units==24&&capacity->mass_kg==72&&v::inventory_totals(stock,task.spawned,&totals)&&!totals.units);
    const auto id=v::world_identity(m.world,task.spawned),fingerprint=state.authority_fingerprint,tick=m.tick;
    CHECK(id&&fingerprint);
    opts.save_on_stop=argv[2];CHECK(s::session_save(state,opts)==v::MATCH_SAVE_OK);s::session_close(&state);
    opts.save_on_stop=nullptr;opts.load_save=argv[2];CHECK(s::session_open(&state,opts,&stop)&&state.authority_fingerprint==fingerprint&&state.match->tick==tick);
    const auto restored=v::world_resolve_identity(state.match->world,id);CHECK(restored.generation&&custom(state.match->world,restored)&&
        v::world_actor_view(state.match->world,restored,&actor)&&actor.definition==porter);
    s::session_close(&state);puts("Ashbound: actual finite harvest, cord production, recruitment with schema require, exact save/reload PASS");
}
