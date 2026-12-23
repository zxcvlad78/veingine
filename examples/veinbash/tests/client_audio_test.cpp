#include "../client_audio.hpp"
#include "../content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Veinbash audio: %s\n",label);exit(1);}
}
constexpr char source[]=
 "local costs,heights={},{} for i=1,400 do costs[i]=1 end "
 "for z=0,20 do for x=0,20 do heights[#heights+1]=x>=18 and -2 or 0 end end return {version=2,"
 "resources={{id='axe',name='Axe',unit_mass=1},{id='timber',name='Timber',unit_mass=1},"
 "{id='iron',name='Iron',unit_mass=1},{id='stone',name='Stone',unit_mass=1},"
 "{id='plank',name='Plank',unit_mass=1},{id='iron_ingot',name='Ingot',unit_mass=1}},"
 "actors={{id='worker',name='Worker',mesh='worker.mesh',hp=100,speed=3,radius=.2}},"
 "buildings={{id='store',name='Store',mesh='store.mesh',hp=100,width=1,depth=1},"
 "{id='site',name='Site',mesh='site.mesh',hp=100,width=1,depth=1}},"
 "map={columns=20,rows=20,cell_size=1,costs=costs,heights=heights,max_gradient=2.5,water_level=-1,starts={{id='hall',building='store',x=-5.5,z=-5.5}},"
 "objects={{mesh='models/forest_pine.mesh',x=3.5,z=-5.5,yaw=0,scale=1,width=.8,depth=.8,"
 "harvest={resource='timber',required_tool='axe',quantity=3,work_ns=400000000,interact_range=1.8}}}}}";
int main(int argc,char **argv){
    check(argc==2,"asset root");
    auto *assets=a::asset_server_create({argv[1],128,2,4,1,512,16<<20,32<<20,4096});
    v::ClientAudio *audio=nullptr;
    check(assets&&v::client_audio_load(&audio,assets),"actual authored audio assets");
    v::Content c{};char error[256]{};
    check(v::content_load(&c,source,sizeof(source)-1,{4096,1<<20,4<<20,1<<16,1000000},error,sizeof(error)),"fixture content");
    uint32_t tool{},resource{},store_def{},site_def{};
    check(v::content_find_resource(c,"axe",&tool)&&v::content_find_resource(c,"timber",&resource)&&
          v::content_find_building(c,"store",&store_def)&&v::content_find_building(c,"site",&site_def),"fixture definitions");
    v::EconomyActor actors_def[]{ {3,20,tool} };
    v::EconomyBuilding buildings[2]{};buildings[store_def]={20,20,2,0,1.1f};buildings[site_def]={20,20,2,0,1.1f};
    const auto &obj=c.objects[0];v::EconomyDeposit deposit[]{ {resource,tool,obj.quantity,obj.work_ns,obj.x,obj.z,obj.interact_range,0} };
    v::EconomyDefinitions defs{};defs.content=&c;defs.actors=actors_def;defs.actor_count=1;defs.buildings=buildings;defs.building_count=2;
    defs.deposits=deposit;defs.deposit_count=1;defs.blocked_retry_ns=2000000000;defs.handling_ns=200000000;
    v::World w{};const uint32_t capacity=32+v::client_audio_entity_capacity(audio);
    check(v::world_create(&w,&c,{{capacity,48,48},1<<20}),"world");
    auto *actors=v::actors_create(&w,{8,8,1<<20,64});
    auto *log=v::logistics_create(&w,actors,&defs,{64,4,1<<20});
    auto *hierarchy=s::hierarchy_create(capacity);
    e::EcsEntity owner{},hq{},site{},worker{},camera{};
    check(actors&&log&&hierarchy&&v::world_add_player(&w,store_def,&owner)==e::ECS_OK&&
          v::world_place_headquarters(&w,owner,-5.5f,-5.5f,&hq)==v::PLACEMENT_OK&&
          v::world_place_building(&w,owner,site_def,-5.5f,5.5f,&site)==v::PLACEMENT_OK&&
          v::logistics_register_building(log,hq)==v::INVENTORY_OK&&v::logistics_register_building(log,site)==v::INVENTORY_OK,"real storage endpoints");
    const v::ActorSpawn spawn{owner,0,-1.5f,-5.5f};
    check(v::actors_spawn(actors,&spawn,1,&worker)==v::ACTORS_OK&&v::logistics_register_actor(log,worker)==v::INVENTORY_OK,"worker inventory");
    const s::Transform listener{};
    check(e::ecs_spawn(w.ecs,{&w.scene.local,1},&camera)==e::ECS_OK&&
          e::ecs_set(w.ecs,camera,w.scene.local,&listener)==e::ECS_OK,"listener");
    v::logistics_finish_bootstrap(log);
    check(v::client_audio_attach(audio,&w,log,camera,false,&defs),"offline ECS sound system");
    constexpr uint64_t dt=100000000;
    float night=0,rain=0,wind=0;
    auto tick=[&](){
        check(v::actors_tick(actors,.1f),"actual actor tick");
        check(v::logistics_tick(log,dt),"actual logistics tick");
        check(v::client_audio_tick(audio,dt),"audio event observation");
        check(v::client_audio_environment(audio,night,rain,wind,.1),"recorded spatial climate mix");
        check(s::hierarchy_update(hierarchy,w.ecs,w.scene)==s::HIERARCHY_OK,"audio ECS transform hierarchy");
        check(v::client_audio_frame(audio,.1),"offline audio mix");
    };
    for(uint32_t i=0;i<50;++i)tick();
    auto stats=v::client_audio_stats(audio);
    check(stats.emitted==13&&!stats.footsteps&&!stats.extractions&&!stats.drops&&!stats.device&&
          stats.mixed_frames>0&&stats.mixed_peak>0&&stats.mixed_peak<=1&&stats.environment_gain[0]>.4f&&stats.recorded_water_gain>.3f&&!stats.recorded_wind_gain,
          "only persistent recorded landscape layers during idle");
    const float calm=stats.frame_rms,day=stats.environment_gain[0];const uint64_t loops=stats.emitted;
    night=1;rain=1;wind=1;
    for(uint32_t i=0;i<50;++i)tick();
    stats=v::client_audio_stats(audio);
    check(stats.emitted==loops&&stats.environment_gain[0]<day&&stats.environment_gain[1]>0&&
          stats.recorded_rain_gain>.5f&&stats.recorded_wind_gain>.3f&&stats.frame_rms>calm&&!stats.footsteps,
          "recorded night/storm gain and mixed energy increase without replay");
    const float storm_rms=stats.frame_rms;
    // The SAME active recordings must attenuate at actual camera altitude.
    s::Transform high{};high.translation.y=200;
    check(e::ecs_set(w.ecs,camera,w.scene.local,&high)==e::ECS_OK,"high camera listener");
    tick();stats=v::client_audio_stats(audio);
    const float high_rms=stats.frame_rms;
    check(high_rms<1e-7f&&stats.emitted==loops,"high camera outside spatial max distance is silent");
    check(e::ecs_set(w.ecs,camera,w.scene.local,&listener)==e::ECS_OK,"restore near camera");
    tick();stats=v::client_audio_stats(audio);
    check(stats.frame_rms>high_rms&&stats.emitted==loops,"actual listener height restores landscape sound");
    night=0;rain=0;wind=0;
    for(uint32_t i=0;i<70;++i)tick();
    stats=v::client_audio_stats(audio);
    check(stats.emitted==loops&&stats.recorded_rain_gain<.05f&&stats.recorded_wind_gain<.01f&&stats.environment_gain[0]>.4f,
          "smooth recorded rain attenuation without new one-shots");
    printf("Spatial recorded weather: calm %.6f storm %.6f high-camera %.6f\n",calm,storm_rms,high_rms);
    check(v::logistics_assign(log,owner,worker,v::logistics_deposit_entity(log,0),hq)==v::LOGISTICS_OK,"assign real tree harvest");
    auto *stock=v::logistics_inventory(log);uint64_t total{};
    for(uint32_t i=0;i<1200&&total<3;++i){tick();check(v::inventory_quantity(stock,hq,resource,&total),"actual stock");}
    stats=v::client_audio_stats(audio);
    check(total==3&&stats.footsteps&&stats.extractions==3&&stats.depletions==1&&stats.drops==2&&
          !stats.pickups&&!stats.dropped,"actual movement, three timed extractions, one depletion, two unloads");
    for(uint32_t i=0;i<80;++i)tick();
    stats=v::client_audio_stats(audio);
    check(stats.environment_gain[0]<.01f&&stats.environment_gain[1]<.01f&&stats.recorded_wind_gain<.01f,
          "last harvested tree removes live forest source cluster");
    // All forest/work voices have faded; only the real wet-cell recording
    // remains. Compare a camera in the river vicinity to a distant camera.
    s::Transform by_water{};by_water.translation={8,0,0};
    check(e::ecs_set(w.ecs,camera,w.scene.local,&by_water)==e::ECS_OK,"listener by actual wet cells");
    tick();const float water_near=v::client_audio_stats(audio).frame_rms;
    s::Transform far_water{};far_water.translation={-100,0,0};
    check(e::ecs_set(w.ecs,camera,w.scene.local,&far_water)==e::ECS_OK,"listener away from actual wet cells");
    tick();const float water_far=v::client_audio_stats(audio).frame_rms;
    check(water_near>0&&water_far<1e-7f&&v::client_audio_stats(audio).recorded_water_gain>.3f,
          "actual running-water recording is spatially audible near river, silent far away");
    printf("Spatial recorded water: near %.6f far %.6f\n",water_near,water_far);
    check(e::ecs_set(w.ecs,camera,w.scene.local,&listener)==e::ECS_OK,"restore listener for haul");
    check(v::logistics_cancel(log,owner,worker)==v::LOGISTICS_OK&&
          v::logistics_haul(log,owner,worker,hq,site,{resource,2})==v::LOGISTICS_OK,"assign real haul");
    total=0;
    for(uint32_t i=0;i<1000&&total<2;++i){tick();check(v::inventory_quantity(stock,site,resource,&total),"haul stock");}
    stats=v::client_audio_stats(audio);
    check(total==2&&stats.pickups==1&&stats.drops==3&&stats.extractions==3&&stats.depletions==1&&!stats.dropped,
          "actual haul pickup and unload without duplicate extraction");
    check(stats.mixed_peak>0&&stats.mixed_peak<=1&&!stats.device,"finite bounded silent mix");
    printf("Veinbash audio: %llu footsteps, %llu extraction, %llu pickup, %llu unload, %llu depletion; %llu offline frames peak %.4f\n",
           (unsigned long long)stats.footsteps,(unsigned long long)stats.extractions,(unsigned long long)stats.pickups,
           (unsigned long long)stats.drops,(unsigned long long)stats.depletions,(unsigned long long)stats.mixed_frames,stats.mixed_peak);
    v::client_audio_detach(audio);s::hierarchy_destroy(hierarchy);v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&w);
    a::asset_server_destroy(assets);v::client_audio_destroy(audio);v::content_destroy(&c);
}
