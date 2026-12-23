#include "content/match_config.hpp"
#include "asset_wait.hpp"
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace e=veingine::ecs;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Match configuration: %s\n",label);exit(1);}
}
static a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key){
    a::AssetHandle h{};a::AssetInfo info{};
    check(a::asset_request(server,type,key,0,&h)==a::ASSET_OK&&veinbash_test::wait_asset(server,h,&info,5000)&&info.state==a::ASSET_READY,key);
    return h;
}
int main(int argc,char **argv){
    check(argc==2,"asset root");
    const v::ContentLimits limits{4096,16*1024*1024,16*1024*1024,1024*1024,8000000};
    auto *server=a::asset_server_create({argv[1],8,4,2,1,1024,16*1024*1024,32*1024*1024,4096});
    a::AssetTypeId ct{},mt{},et{},wt{};
    check(server&&a::asset_register(server,v::content_asset_loader(&limits),&ct)==a::ASSET_OK&&
          a::asset_register(server,v::match_config_loader(),&mt)==a::ASSET_OK&&
          a::asset_register(server,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&
          a::asset_register(server,v::environment_config_loader(),&wt)==a::ASSET_OK,"CPU asset loaders");
    const auto ch=request(server,ct,"veinbash.lua"),mh=request(server,mt,"match.lua"),eh=request(server,et,"economy.lua"),wh=request(server,wt,"environment.lua");
    const auto *c=static_cast<const v::Content *>(a::asset_get(server,ch,ct));
    const auto *m=static_cast<const v::MatchConfig *>(a::asset_get(server,mh,mt));
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(server,eh,et));
    const auto *env=static_cast<const v::EnvironmentConfig *>(a::asset_get(server,wh,wt));
    check(c&&m&&raw&&env&&m->spawn_count>0&&m->player_count>0,"authored payloads");
    char error[256]{};auto *match=v::match_create(c,raw,env,*m,{},error,sizeof(error));
    if(!match)fprintf(stderr,"%s\n",error);
    check(match,"shipped match starts without view/graphics assets");
    check(!match->jobs.state&&veingine::jobs::job_worker_count(&match->jobs)==0,"small authored match has no unreachable worker pool");
    for(uint32_t i=0;i<m->player_count;++i){
        const auto *p=static_cast<const v::Player *>(e::ecs_get_const(match->world.ecs,match->players[i].entity,match->world.player));
        check(p&&bool(p->headquarters.generation)==m->players[i].place_at_start,"authoritative authored HQ policy");
    }
    for(uint32_t i=0;i<m->spawn_count;++i)if(m->spawns[i].appearance_count){
        const auto *prefab=v::world_prefab(match->world,match->initial_entities[i]);
        const auto *appearance=v::prefab_appearance(*prefab);
        const auto *layout=v::match_appearance_layout(*m,appearance->race);
        uint64_t expected{};check(v::match_appearance_code(layout,m->spawns[i].appearance,m->spawns[i].appearance_count,&expected),"named appearance resolved without art");
        const auto *actual=static_cast<const v::IndividualAppearance *>(e::ecs_get_const(match->world.ecs,match->initial_entities[i],match->world.appearance));
        check(actual&&actual->appearance_code==expected,"native appearance selected");
    }
    check(v::match_tick(match),"authoritative fixed tick without any client");
    v::match_destroy(match);
    // Capacity (not current deployment size) determines whether a match
    // could reach its configured dispatch threshold later.
    auto larger=*m;larger.actors.max_actors=1024;larger.actors.max_bodies=1024;
    match=v::match_create(c,raw,env,larger,{},error,sizeof(error));
    check(match&&veingine::jobs::job_worker_count(&match->jobs)==larger.jobs.worker_count,"reachable configured worker pool opens");
    check(v::match_tick(match),"reachable pool preserves actual match tick");
    v::match_destroy(match);
    auto invalid=*m;invalid.jobs.queue_capacity=SIZE_MAX;
    check(!v::match_create(c,raw,env,invalid,{},error,sizeof(error)),"invalid unreachable job configuration still rejected");
    if(m->spawns[0].appearance_count){
        const v::MatchAppearanceChoice unknown[]{ {"hair","invalid_choice"} };
        auto bad_spawn=m->spawns[0];bad_spawn.appearance=unknown;bad_spawn.appearance_count=1;
        invalid=*m;invalid.spawns=&bad_spawn;invalid.spawn_count=1;
        check(!v::match_create(c,raw,env,invalid,{},error,sizeof(error)),"unknown native named choice rejected without visual assets");
    }
    const char prefix[]=R"LUA(
local conf={players={{id="red",start="a",place_at_start=true},{id="blue",start="b",place_at_start=false}},
 spawns={{definition="worker",owner="red",x=0,z=0,appearance={{group="crest",choice="tall"}}}},
 appearances={{race="bird",groups={{id="crest",choices={"tall","short"}}}}},
 tick_hz=60,max_entities=128,max_components=32,max_archetypes=48,actor_limit=4,body_limit=8,corpse_loot_range=1.5,
 route_count=2,flow_budget_mib=1,terrain_budget_mib=1,identity_budget_mib=1,fog_budget_mib=1,
 detour_near_metres=2,detour_max_metres=4,order_queue_capacity=2,order_queue_budget_mib=1,
 inventory_stacks=64,inventory_terms=8,inventory_budget_mib=1,economy_budget_mib=1,construction_limit=8,
 workers=0,job_grain=8,job_min_items=8,job_min_cost=64,estimated_move_cost=1}
)LUA";
    const char *variants[]={"match_config(conf)","conf.corpse_loot_range=-1; match_config(conf)","conf.body_limit=3; match_config(conf)","conf.tick_hz=60.1; match_config(conf)",
        "conf.players[1].place_at_start=nil; match_config(conf)","conf.spawns[1].owner='missing'; match_config(conf)",
        "conf.players[2].id='red'; match_config(conf)","conf.appearances[1].groups[1].choices[2]='tall'; match_config(conf)",
        "conf.spawns[1].appearance[2]=conf.spawns[1].appearance[1]; match_config(conf)","conf.frame_hz=60; match_config(conf)"};
    for(uint32_t i=0;i<sizeof(variants)/sizeof(*variants);++i){
        char source[4096]{};const int n=snprintf(source,sizeof(source),"%s%s",prefix,variants[i]);check(n>0&&size_t(n)<sizeof(source),"fixture source");
        a::AssetHandle h{};a::AssetInfo info{};check(a::asset_request_memory(server,mt,"fixture_match.lua",i,source,size_t(n),&h)==a::ASSET_OK&&veinbash_test::wait_asset(server,h,&info,5000),"fixture load completion");
        if(!i){const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(server,h,mt));
            check(cfg&&cfg->spawn_count==1&&!strcmp(cfg->players[0].id,"blue")&&cfg->spawns[0].player==1,"canonical player order");
            const auto *layout=v::match_appearance_layout(*cfg,"bird");uint64_t code{};
            check(v::match_appearance_code(layout,cfg->spawns[0].appearance,1,&code)&&code==1,"canonical named appearance");
        }else check(info.state==a::ASSET_FAILED,"malformed match rejected");
        check(a::asset_release(server,h)==a::ASSET_OK,"fixture released");
    }
    a::asset_server_destroy(server);puts("CPU-only authored match config and named appearance verified.");return 0;
}
