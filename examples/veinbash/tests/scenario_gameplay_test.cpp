#include "asset_wait.hpp"
#include "client_config.hpp"
#include "logistics.hpp"
#include "veingine/ecs/component.hpp"
#include <stdio.h>
#include <stdlib.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Shipped gameplay: %s\n",label);exit(1);}
}
static a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key){
    a::AssetHandle h{};a::AssetInfo info{};
    check(a::asset_request(server,type,key,0,&h)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,h,&info,5000)&&info.state==a::ASSET_READY,key);
    return h;
}
int main(int argc,char **argv){
    check(argc==2,"asset root");
    const v::ContentLimits limits{4096,16*1024*1024,16*1024*1024,1024*1024,8000000};
    auto *server=a::asset_server_create({argv[1],5,3,2,1,1024,16*1024*1024,32*1024*1024,4096});
    a::AssetTypeId ct{},vt{},et{};
    check(server&&a::asset_register(server,v::content_asset_loader(&limits),&ct)==a::ASSET_OK&&
          a::asset_register(server,v::client_config_loader(),&vt)==a::ASSET_OK&&
          a::asset_register(server,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK,"loaders");
    const auto ch=request(server,ct,"veinbash.lua"),vh=request(server,vt,"client.lua"),eh=request(server,et,"economy.lua");
    const auto *c=static_cast<const v::Content *>(a::asset_get(server,ch,ct));
    const auto *cfg=static_cast<const v::ClientConfig *>(a::asset_get(server,vh,vt));
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(server,eh,et));
    v::EconomyDefinitions economy{};char error[256]{};
    check(c&&cfg&&raw&&v::economy_resolve(*raw,*c,&economy,16*1024*1024,error,sizeof(error)),"resolved authored content");
    check(c->terrain.bridge_count>0&&cfg->player_count>0&&cfg->spawn_count>0,"crossing and deployment");
    v::World world{};
    const uint64_t capacity=uint64_t(c->object_count)+cfg->spawn_count*2ULL+cfg->player_count*2ULL+economy.deposit_count+4;
    check(capacity<=UINT32_MAX&&v::world_create(&world,c,{{uint32_t(capacity),32,48},size_t(cfg->terrain_budget_mib)*1024*1024}),"actual world");
    auto *actors=v::actors_create(&world,{cfg->spawn_count,cfg->route_count,size_t(cfg->flow_budget_mib)*1024*1024,cfg->estimated_move_cost});
    auto *log=actors?v::logistics_create(&world,actors,&economy,{cfg->inventory_stacks,cfg->inventory_terms,size_t(cfg->inventory_budget_mib)*1024*1024}):nullptr;
    check(actors&&log,"actual logistics runtime");
    auto *players=static_cast<e::EcsEntity *>(calloc(cfg->player_count,sizeof(e::EcsEntity)));
    auto *hq=static_cast<e::EcsEntity *>(calloc(cfg->player_count,sizeof(e::EcsEntity)));
    auto *spawns=static_cast<v::ActorSpawn *>(calloc(cfg->spawn_count,sizeof(v::ActorSpawn)));
    auto *units=static_cast<e::EcsEntity *>(calloc(cfg->spawn_count,sizeof(e::EcsEntity)));
    check(players&&hq&&spawns&&units,"bounded deployment");
    for(uint32_t i=0;i<cfg->player_count;++i){
        uint32_t si{};check(v::content_find_start(*c,cfg->players[i].start,&si),"start");
        const auto &start=c->starts[si];
        check(v::world_add_player(&world,start.building,&players[i])==e::ECS_OK&&
              v::logistics_storage_placement_clear(log,start.building,start.x,start.z)&&
              v::world_place_headquarters(&world,players[i],start.x,start.z,&hq[i])==v::PLACEMENT_OK&&
              v::logistics_register_building(log,hq[i])==v::INVENTORY_OK,"actual HQ/access");
    }
    for(uint32_t i=0;i<cfg->spawn_count;++i){
        const auto &sp=cfg->spawns[i];uint32_t definition{};
        check(sp.owner<cfg->player_count&&v::content_find_actor(*c,sp.definition,&definition),"spawn definition");
        spawns[i]={players[sp.owner],definition,sp.x,sp.z};
    }
    check(v::actors_spawn(actors,spawns,cfg->spawn_count,units)==v::ACTORS_OK,"actual deployment");
    for(uint32_t i=0;i<cfg->spawn_count;++i)check(v::logistics_register_actor(log,units[i])==v::INVENTORY_OK,"unit inventory");
    v::logistics_finish_bootstrap(log);
    const auto &bridge=c->terrain.bridges[0];float x0{},z0{},x1{},z1{};
    check(v::terrain_bridge_rect(c->terrain,bridge,&x0,&z0,&x1,&z1),"deck rect");
    auto *stock=v::logistics_inventory(log);
    uint32_t chosen=UINT32_MAX,deposit=UINT32_MAX;
    for(uint32_t i=0;i<cfg->spawn_count&&chosen==UINT32_MAX;++i){
        if(cfg->spawns[i].owner!=cfg->local_player)continue;
        const auto tool=economy.actors[spawns[i].definition].equipped_tool;
        for(uint32_t j=0;j<economy.deposit_count;++j){
            const auto &d=economy.deposits[j];
            const bool opposite=bridge.along_x?
                (spawns[i].x<x0&&d.x>x1)||(spawns[i].x>x1&&d.x<x0):
                (spawns[i].z<z0&&d.z>z1)||(spawns[i].z>z1&&d.z<z0);
            if(tool==d.required_tool&&opposite){chosen=i;deposit=j;break;}
        }
    }
    check(chosen!=UINT32_MAX,"authored local worker with compatible tool and far-bank deposit");
    const auto worker=units[chosen],owner=players[cfg->local_player],storage=hq[cfg->local_player];
    const auto res=economy.deposits[deposit].resource;
    uint64_t before{},quantity{};
    check(v::inventory_quantity(stock,storage,res,&before)&&
          v::logistics_assign(log,owner,worker,v::logistics_deposit_entity(log,deposit),storage)==v::LOGISTICS_OK,"assign real far-bank gathering");
    const uint64_t step_ns=1000000000ULL/cfg->tick_hz;
    const uint64_t max_ticks=240ULL*cfg->tick_hz;
    uint64_t steps=0;uint32_t deck_samples=0;bool extracted=false,return_deck=false;
    for(;steps<max_ticks;++steps){
        check(v::actors_tick(actors,float(double(step_ns)*1e-9))&&v::logistics_tick(log,step_ns),"actual tick");
        const auto *t=static_cast<const s::Transform *>(e::ecs_get_const(world.ecs,worker,world.scene.local));
        v::LogisticsTask task{};
        check(t&&v::logistics_task(log,worker,&task),"worker task/transform");
        const auto p=t->translation;
        if(task.phase==v::LOGISTICS_EXTRACTING||task.phase==v::LOGISTICS_TO_STORAGE)extracted=true;
        if(p.x>=x0&&p.x<x1&&p.z>=z0&&p.z<z1){
            check(p.y==bridge.height,"worker on actual deck height");
            ++deck_samples;if(extracted)return_deck=true;
        }
        check(v::inventory_quantity(stock,storage,res,&quantity),"storage quantity");
        if(quantity>before)break;
        if(task.phase==v::LOGISTICS_PAUSED){
            fprintf(stderr,"Gather paused: phase=%u status=%u position=(%.2f,%.2f)\n",unsigned(task.phase),unsigned(task.status),p.x,p.z);
            break;
        }
    }
    check(quantity>before&&deck_samples&&extracted&&return_deck&&v::inventory_integrity(stock),"far-bank extraction, round-trip crossing and actual storage delivery");
    printf("Shipped gameplay: %u units, %u players, %.2fs; %u bridge samples, %llu units harvested across river and delivered.\n",
           cfg->spawn_count,cfg->player_count,double(steps+1)*double(step_ns)*1e-9,deck_samples,(unsigned long long)(quantity-before));
    free(units);free(spawns);free(hq);free(players);
    v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&world);v::economy_definitions_destroy(&economy);
    a::asset_server_destroy(server);
}
