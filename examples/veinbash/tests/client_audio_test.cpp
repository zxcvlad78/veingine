#include "economy_fixture.hpp"
#include "client/audio/audio.hpp"
#include "content/content.hpp"
#include "simulation/actors/actor_timing.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/scene/hierarchy.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "veingine/assets/binary.hpp"
namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace s=veingine::scene;
namespace a=veingine::assets;
static void check(bool valid,const char *label){
    if(!valid){fprintf(stderr,"Veinbash audio: %s\n",label);exit(1);}
}
static bool attach_audio(v::ClientAudio *audio,const v::World &w,const v::Logistics *log,
                         e::EcsWorld *view,const s::SceneComponents &scene,e::EcsEntity camera,
                         const v::EconomyDefinitions &defs){
    const auto before=e::ecs_stats(w.ecs);
    const auto view_before=e::ecs_stats(view).entities;
    if(!v::client_audio_attach(audio,&w,log,view,scene,camera,false,&defs))return false;
    const auto after=e::ecs_stats(w.ecs);
    return after.entities==before.entities&&after.components==before.components&&
           after.archetypes==before.archetypes&&after.allocated_bytes==before.allocated_bytes&&
           e::ecs_stats(view).entities==view_before+v::client_audio_entity_capacity(audio);
}

struct Capture {FILE *file{};uint32_t rate{};uint64_t frames{};};
static bool begin_capture(Capture &out,const char *path,uint32_t rate){
    out.file=fopen(path,"wb");out.rate=rate;
    if(!out.file||!rate)return false;
    const uint8_t header[44]{};
    return fwrite(header,1,sizeof(header),out.file)==sizeof(header);
}
static bool pcm_sink(void *context,const float *pcm,size_t frames){
    auto &c=*static_cast<Capture *>(context);
    if(!c.file||frames>(UINT32_MAX-44)/4-c.frames)return false;
    uint8_t buffer[4096];
    for(size_t first=0;first<frames;){
        const size_t count=frames-first<1024?frames-first:1024;
        for(size_t i=0;i<count*2;++i){
            const auto v=uint16_t(int16_t(lroundf(fmaxf(-1,fminf(1,pcm[first*2+i]))*32767)));
            buffer[2*i]=uint8_t(v);buffer[2*i+1]=uint8_t(v>>8);
        }
        if(fwrite(buffer,4,count,c.file)!=count)return false;
        first+=count;
    }
    c.frames+=frames;return true;
}
static bool end_capture(Capture &c){
    if(!c.file)return true;
    uint8_t h[44]{};memcpy(h,"RIFF",4);a::write_u32_le(h+4,uint32_t(36+c.frames*4));
    memcpy(h+8,"WAVEfmt ",8);a::write_u32_le(h+16,16);h[20]=1;h[22]=2;
    a::write_u32_le(h+24,c.rate);a::write_u32_le(h+28,c.rate*4);h[32]=4;h[34]=16;
    memcpy(h+36,"data",4);a::write_u32_le(h+40,uint32_t(c.frames*4));
    const bool ok=fseek(c.file,0,SEEK_SET)==0&&fwrite(h,1,sizeof(h),c.file)==sizeof(h);
    const bool closed=fclose(c.file)==0;c.file=nullptr;return ok&&closed;
}
constexpr char source[]=
 "local costs,heights={},{} for i=1,400 do costs[i]=1 end for z=0,20 do for x=0,20 do heights[#heights+1]=x==18 and -2 or 0 end end return {ve"
    "rsion=3,prefabs={{id='axe',components={identity={name='Axe'},item_mass={unit_mass=1}}},\n"
    "{id='fiber',components={identity={name='Fiber'},item_mass={unit_mass=1}}},\n"
    "{id='timber',components={identity={name='Timber'},item_mass={unit_mass=1}}},\n"
    "{id='iron',components={identity={name='Iron'},item_mass={unit_mass=1}}},\n"
    "{id='stone',components={identity={name='Stone'},item_mass={unit_mass=1}}},\n"
    "{id='plank',components={identity={name='Plank'},item_mass={unit_mass=1}}},\n"
    "{id='iron_ingot',components={identity={name='Ingot'},item_mass={unit_mass=1}}},\n"
    "{id='worker',components={inventory_capacity={units=3,mass_kg=20},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=100},motion={speed=3,radius=.2}}},\n"
    "{id='store',components={inventory_capacity={units=20,mass_kg=20},interaction_access={offset_x=2,offset_z=0,range=1.1},identity={name='Store'},mesh={key='store.mesh'},health={hp=100},footprint={width=1,depth=1}}},\n"
    "{id='site',components={inventory_capacity={units=20,mass_kg=20},interaction_access={offset_x=2,offset_z=0,range=1.1},identity={name='Site'},mesh={key='site.mesh'},health={hp=100},footprint={width=1,depth=1}}}},map={columns=20,rows=20,"
    "cell_size=1,costs=costs,heights=heights,max_gradient=2.5,water_level=-1,bridges={{x0=17,z0=9,x1=19,z1=11,height=0,cost=1,along_x=true}},path"
    "s={{x0=-8,z0=-5.5,x1=4,z1=-5.5,width=2,cost=1}},starts={{id='hall',building='store',x=-5.5,z=-5.5}},objects={{mesh='models/forest_pine.mesh'"
    ",x=3.5,z=-5.5,yaw=0,scale=1,width=.8,depth=.8,harvest={resource='timber',required_tool='axe',quantity=3,work_ns=400000000,interact_range=1.8"
    "}}}}}";
static void report_groups(v::ClientAudio *audio,const char *label){
    const auto stats=v::client_audio_stats(audio);
    printf("%s actual preclip peak %.6f clipped %llu; group limited %llu pool dropped %llu\n",label,
           stats.preclip_peak,(unsigned long long)stats.clipped_samples,(unsigned long long)stats.group_limited,
           (unsigned long long)stats.dropped);
    for(uint32_t i=0;i<v::client_audio_group_count(audio);++i){
        v::ClientAudioGroupStats group{};check(v::client_audio_group_stats(audio,i,&group),"actual group metrics");
        printf("%s group %s maximum peak-bound %.6f minimum scale %.6f active voices %u limited %llu\n",label,group.id,
               group.peak_bound,group.min_scale,group.max_voices,(unsigned long long)group.limited);
    }
}
static void crowd_test(const char *root,const char *capture_path){
    constexpr uint32_t count=18;
    constexpr char crowd_source[]=
        "local costs,objects={},{} for i=1,1200 do costs[i]=1 end for i=0,17 do objects[#objects+1]={mesh='models/forest_pine.mesh',x=-10+4*(i%6),z=-"
    "3+4*math.floor(i/6),yaw=0,scale=1,width=.8,depth=.8,harvest={resource='timber',required_tool='axe',quantity=2,work_ns=400000000,interact_ran"
    "ge=1.8}} end return {version=3,prefabs={{id='axe',components={identity={name='Axe'},item_mass={unit_mass=1}}},\n"
    "{id='fiber',components={identity={name='Fiber'},item_mass={unit_mass=1}}},\n"
    "{id='timber',components={identity={name='Timber'},item_mass={unit_mass=1}}},\n"
    "{id='iron',components={identity={name='Iron'},item_mass={unit_mass=1}}},\n"
    "{id='stone',components={identity={name='Stone'},item_mass={unit_mass=1}}},\n"
    "{id='plank',components={identity={name='Plank'},item_mass={unit_mass=1}}},\n"
    "{id='iron_ingot',components={identity={name='Ingot'},item_mass={unit_mass=1}}},\n"
    "{id='worker',components={inventory_capacity={units=3,mass_kg=20},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=100},motion={speed=3,radius=.2}}},\n"
    "{id='store',components={inventory_capacity={units=100,mass_kg=100},interaction_access={offset_x=2,offset_z=0,range=1.1},identity={name='Store'},mesh={key='store.mesh'},health={hp=100},footprint={width=1,depth=1}}}},map={columns=40,rows="
    "30,cell_size=1,costs=costs,objects=objects,starts={{id='hall',building='store',x=-17.5,z=-10.5}}}}";
    auto *assets=a::asset_server_create({root,128,2,4,1,512,16<<20,32<<20,4096});
    v::ClientAudio *audio=nullptr;
    check(assets&&v::client_audio_load(&audio,assets,"audio.lua"),"crowd real recorded assets");
    v::Content c{};char error[256]{};
    check(v::content_load(&c,crowd_source,sizeof(crowd_source)-1,{4096,1<<20,4<<20,1<<16,1000000},error,sizeof(error))&&c.object_count==count,"crowd authored trees");
    uint32_t tool{},resource{};
    check(v::content_find_resource(c,"axe",&tool)&&v::content_find_resource(c,"timber",&resource),"crowd resource definitions");
    v::EconomyPrefab native[12]{};const v::EconomyPrefab *actors_def[1]{},*buildings[1]{};
    v::EconomyDeposit deposits[count]{};
    for(uint32_t i=0;i<count;++i){const auto &o=c.objects[i];deposits[i]={resource,tool,o.quantity,o.work_ns,o.x,o.z,o.interact_range,i};}
    v::EconomyDefinitions defs{};check(veinbash_test::economy_fixture(c,defs,native,actors_def,buildings),"native audio fixture capabilities");
    const v::InventoryEquipmentSlot slot{"held",&tool,1,tool};
    auto &equipment=native[c.actors[0]-c.prefabs];equipment.slots=&slot;equipment.slot_count=1;
    defs.deposits=deposits;defs.deposit_count=count;defs.blocked_retry_ns=2000000000;defs.handling_ns=200000000;
    v::World w{};const uint32_t capacity=2*count+16;
    check(v::world_create(&w,&c,{{capacity,48,48},1<<20}),"crowd actual world");
    auto *actors=v::actors_create(&w,{count,8,1<<20,64});
    auto *log=v::logistics_create(&w,actors,&defs,{128,4,1<<20});
    const auto view_capacity=v::client_audio_entity_capacity(audio)+1;
    auto *view=e::ecs_create({view_capacity,16,16});s::SceneComponents view_scene{};
    check(view&&s::scene_register(view,&view_scene)==e::ECS_OK,"independent audio presentation scene");
    auto *hierarchy=s::hierarchy_create(view_capacity);
    e::EcsEntity owner{},hq{},camera{},workers[count]{};
    check(actors&&log&&hierarchy&&v::world_add_player(&w,0,&owner)==e::ECS_OK&&
          v::world_place_headquarters(&w,owner,-17.5f,-10.5f,&hq)==v::PLACEMENT_OK&&
          v::logistics_register_building(log,hq)==v::INVENTORY_OK,"crowd HQ");
    v::ActorSpawn spawns[count]{};
    for(uint32_t i=0;i<count;++i)spawns[i]={owner,0,c.objects[i].x+1.5f,c.objects[i].z};
    check(v::actors_spawn(actors,spawns,count,workers)==v::ACTORS_OK,"18 distinct physical workers adjacent to their own trees");
    for(auto worker:workers)check(v::logistics_register_actor(log,worker)==v::INVENTORY_OK,"crowd actual tool");
    s::Transform listener{};
    check(e::ecs_spawn(view,{&view_scene.local,1},&camera)==e::ECS_OK&&
          e::ecs_set(view,camera,view_scene.local,&listener)==e::ECS_OK,"crowd listener");
    v::logistics_finish_bootstrap(log);
    check(attach_audio(audio,w,log,view,view_scene,camera,defs),"crowd offline mixer");
    Capture capture{};
    char name[1024]{};
    if(capture_path){
        const int n=snprintf(name,sizeof(name),"%s.crowd.wav",capture_path);
        check(n>0&&size_t(n)<sizeof(name)&&begin_capture(capture,name,v::client_audio_sample_rate(audio))&&
            v::client_audio_capture(audio,pcm_sink,&capture),"crowd actual WAV capture");
    }
    const auto tick=[&](){
        check(v::actors_tick(actors,.1f)&&v::logistics_tick(log,100000000)&&v::client_audio_tick(audio,100000000)&&
              v::client_audio_environment(audio,0,0,.2f,.1)&&
              s::hierarchy_update(hierarchy,view,view_scene)==s::HIERARCHY_OK&&v::client_audio_frame(audio,.1),"crowd actual mix tick");
    };
    for(uint32_t i=0;i<20;++i)tick();
    for(uint32_t i=0;i<count;++i)
        check(v::logistics_assign(log,owner,workers[i],v::logistics_deposit_entity(log,i),hq)==v::LOGISTICS_OK,"crowd physical extraction order");
    for(uint32_t i=0;i<8;++i)tick();
    const auto stats=v::client_audio_stats(audio);
    uint64_t carried=0,left=0;
    for(uint32_t i=0;i<count;++i){
        uint64_t amount{},remaining{};
        check(v::inventory_quantity(v::logistics_inventory(log),workers[i],resource,&amount)&&
              v::inventory_deposit_remaining(v::logistics_inventory(log),v::logistics_deposit_entity(log,i),&remaining),"crowd real stock");
        carried+=amount;left+=remaining;
    }
    check(carried==2*count&&!left&&stats.extractions==2*count&&stats.depletions==count&&stats.mixed_peak<=1,"36 actual synchronized cuts, 18 depleted trees, bounded mix");
    for(uint32_t i=0;i<20;++i)tick();
    const auto final=v::client_audio_stats(audio);
    report_groups(audio,"Crowd");
    if(v::client_audio_group_count(audio)>1)
        check(final.preclip_peak<=1&&final.clipped_samples==0&&final.group_limited>0,"authored crowd group headroom and intentional polyphony cap");
    printf("Crowd mix: %u workers, %llu extraction, %llu depletion, %llu dropped by bounded pool, peak %.6f; %llu frames\n",
           count,(unsigned long long)stats.extractions,(unsigned long long)stats.depletions,
           (unsigned long long)final.dropped,final.mixed_peak,(unsigned long long)final.mixed_frames);
    if(capture_path)check(v::client_audio_capture(audio,nullptr,nullptr)&&end_capture(capture),"finalize crowd PCM");
    v::client_audio_detach(audio);s::hierarchy_destroy(hierarchy);e::ecs_destroy(view);v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&w);
    a::asset_server_destroy(assets);v::client_audio_destroy(audio);v::content_destroy(&c);
}
struct TailProbe {size_t frames{},skip{};double energy{};float peak{};};
static bool tail_sink(void *context,const float *pcm,size_t n){
    auto &p=*static_cast<TailProbe *>(context);
    for(size_t i=0;i<n;++i,++p.frames)if(p.frames>=p.skip){
        for(uint32_t c=0;c<2;++c){const float x=pcm[2*i+c];p.energy+=double(x)*x;p.peak=fmaxf(p.peak,fabsf(x));}
    }
    return true;
}
static void camera_jump_test(const char *root){
    constexpr char widely_separated[]=
        "local costs,objects={},{} for i=1,240*40 do costs[i]=1 end for _,x in ipairs({-102,-82,-62,62,82,102}) do objects[#objects+1]={mesh='models/"
    "forest_pine.mesh',x=x,z=0,yaw=0,scale=1,width=.8,depth=.8} end return {version=3,prefabs={{id='axe',components={identity={name='Axe'},item_m"
    "ass={unit_mass=1}}},\n"
    "{id='fiber',components={identity={name='Fiber'},item_mass={unit_mass=1}}},\n"
    "{id='timber',components={identity={name='Timber'},item_mass={unit_mass=1}}},\n"
    "{id='iron',components={identity={name='Iron'},item_mass={unit_mass=1}}},\n"
    "{id='stone',components={identity={name='Stone'},item_mass={unit_mass=1}}},\n"
    "{id='plank',components={identity={name='Plank'},item_mass={unit_mass=1}}},\n"
    "{id='iron_ingot',components={identity={name='Ingot'},item_mass={unit_mass=1}}},\n"
    "{id='worker',components={inventory_capacity={units=3,mass_kg=20},identity={name='Worker'},mesh={key='worker.mesh'},health={hp=100},motion={speed=3,radius=.2}}},\n"
    "{id='store',components={inventory_capacity={units=20,mass_kg=20},interaction_access={offset_x=2,offset_z=0,range=1.1},identity={name='Store'},mesh={key='store.mesh'},health={hp=100},footprint={width=1,depth=1}}}},map={columns=240,rows"
    "=40,cell_size=1,costs=costs,objects=objects,starts={{id='hall',building='store',x=0,z=-10}}}}";
    auto *assets=a::asset_server_create({root,128,2,4,1,512,16<<20,32<<20,4096});
    v::ClientAudio *audio=nullptr;
    v::Content c{};char error[256]{};
    check(assets&&v::client_audio_load(&audio,assets,"audio.lua")&&
          v::content_load(&c,widely_separated,sizeof(widely_separated)-1,{4096,1<<20,4<<20,1<<16,1000000},error,sizeof(error)),
          "wide forest fixture with real recorded assets");
    v::EconomyPrefab native[12]{};const v::EconomyPrefab *actors_def[1]{},*buildings[1]{};
    v::EconomyDefinitions defs{};check(veinbash_test::economy_fixture(c,defs,native,actors_def,buildings),"native audio fixture capabilities");
    v::World w{};const uint32_t capacity=8;
    check(v::world_create(&w,&c,{{capacity,48,48},1<<20}),"wide world");
    auto *actors=v::actors_create(&w,{1,1,1<<20,64});
    auto *log=v::logistics_create(&w,actors,&defs,{8,4,1<<20});
    const auto view_capacity=v::client_audio_entity_capacity(audio)+1;
    auto *view=e::ecs_create({view_capacity,16,16});s::SceneComponents view_scene{};
    check(view&&s::scene_register(view,&view_scene)==e::ECS_OK,"independent audio presentation scene");
    auto *hierarchy=s::hierarchy_create(view_capacity);
    e::EcsEntity camera{};s::Transform listener{};listener.translation={-82,0,0};
    check(actors&&log&&hierarchy&&e::ecs_spawn(view,{&view_scene.local,1},&camera)==e::ECS_OK&&
          e::ecs_set(view,camera,view_scene.local,&listener)==e::ECS_OK&&
          attach_audio(audio,w,log,view,view_scene,camera,defs),"wide camera and offline sound");
    auto frame=[&](double dt){
        check(v::client_audio_environment(audio,0,0,0,dt)&&
              s::hierarchy_update(hierarchy,view,view_scene)==s::HIERARCHY_OK&&
              v::client_audio_frame(audio,dt),"publish current camera and actual recorded PCM");
    };
    frame(.1);const auto prepared=v::client_audio_stats(audio);
    for(uint32_t i=1;i<50;++i)frame(.1);
    const auto before=v::client_audio_stats(audio);check(before.frame_rms>0,"initial forest audible");
    check(prepared.zone_searches&&prepared.zone_distance_tests&&before.zone_searches==prepared.zone_searches&&
          before.zone_distance_tests==prepared.zone_distance_tests,"49 stationary frames perform zero additional anchor searches");
    TailProbe probe{};probe.skip=v::client_audio_sample_rate(audio)/200; // authored 5 ms
    check(v::client_audio_capture(audio,tail_sink,&probe),"PCM probe");
    listener.translation.x=82;
    check(e::ecs_set(view,camera,view_scene.local,&listener)==e::ECS_OK,"jump 164 metres");
    frame(.02);
    const auto moved=v::client_audio_stats(audio);
    check(moved.zone_searches>before.zone_searches&&moved.zone_distance_tests>before.zone_distance_tests,
          "listener movement refreshes actual nearest cluster selection");
    check(probe.frames==v::client_audio_sample_rate(audio)/50&&probe.energy>0&&moved.frame_rms>.001f&&
          moved.emitted==before.emitted,"new nearby forest audible within first 20 ms, same recording instances");
    const double jump_rms=sqrt(probe.energy/(2*(probe.frames-probe.skip)));
    probe={};probe.skip=v::client_audio_sample_rate(audio)/200;
    listener.translation.y=200;
    check(e::ecs_set(view,camera,view_scene.local,&listener)==e::ECS_OK,"jump high out of all source range");
    frame(.02);check(probe.frames>probe.skip&&probe.peak==0,"old spatial sound exactly silent after 5 ms dezipper");
    probe={};probe.skip=v::client_audio_sample_rate(audio)/200;
    listener.translation={-82,0,0};
    check(e::ecs_set(view,camera,view_scene.local,&listener)==e::ECS_OK,"jump back to original forest");
    frame(.02);check(probe.energy>0&&v::client_audio_stats(audio).emitted==before.emitted,
          "return audible in first block without sample restart");
    printf("Camera jump: 164m in one frame, initial RMS %.6f first 20ms %.6f after-ramp %.6f; far tail exactly silent\n",
           before.frame_rms,moved.frame_rms,jump_rms);
    check(v::client_audio_capture(audio,nullptr,nullptr),"stop probe");
    v::client_audio_detach(audio);s::hierarchy_destroy(hierarchy);e::ecs_destroy(view);v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&w);
    a::asset_server_destroy(assets);v::client_audio_destroy(audio);v::content_destroy(&c);
}
int main(int argc,char **argv){
    check(argc==2||(argc==4&&!strcmp(argv[2],"--capture")),"asset root [--capture path.wav]");
    camera_jump_test(argv[1]);
    constexpr float markers[]{0,.5f};
    check(v::walk_contact_crossings(0,.49,1,markers,2)==0&&
          v::walk_contact_crossings(.49,.02,1,markers,2)==1&&
          v::walk_contact_crossings(.51,.43,1,markers,2)==0&&
          v::walk_contact_crossings(.94,.1,1,markers,2)==1&&
          v::walk_contact_crossings(.1,2.1,1,markers,2)==4&&
          v::walk_contact_crossings(.5,0,1,markers,2)==0,"walk marker interval/wrap and stationary behavior");
    check(fabs(v::action_pose_phase(900,1800,.58,false,false)-.29)<1e-8&&
          v::action_pose_phase(0,1800,.58,true,true)==.58&&
          fabs(v::action_pose_phase(0,1800,.58,true,false)-.58)<1e-8&&
          fabs(v::action_pose_phase(900,1800,.58,true,false)-.08)<1e-8&&
          v::action_pose_phase(0,1000,.43,false,true)==.43,"authoritative first/repeat work and handling contact timing");
    auto *assets=a::asset_server_create({argv[1],128,2,4,1,512,16<<20,32<<20,4096});
    v::ClientAudio *audio=nullptr;
    check(assets&&v::client_audio_load(&audio,assets,"audio.lua"),"actual authored audio assets");
    const auto loaded=a::asset_stats(assets);
    check(loaded.ready==loaded.entries&&loaded.entries>0&&loaded.publications==uint64_t(loaded.entries)+1,
          "only PCM leases remain; one parsed audio definition was reclaimed");
    v::Content c{};char error[256]{};
    check(v::content_load(&c,source,sizeof(source)-1,{4096,1<<20,4<<20,1<<16,1000000},error,sizeof(error)),"fixture content");
    uint32_t tool{},resource{},fiber{},store_def{},site_def{};
    check(v::content_find_resource(c,"axe",&tool)&&v::content_find_resource(c,"timber",&resource)&&
          v::content_find_resource(c,"fiber",&fiber)&&
          v::content_find_building(c,"store",&store_def)&&v::content_find_building(c,"site",&site_def),"fixture definitions");
    v::EconomyPrefab native[12]{};const v::EconomyPrefab *actors_def[1]{},*buildings[2]{};
    const auto &obj=c.objects[0];v::EconomyDeposit deposit[]{ {resource,tool,obj.quantity,obj.work_ns,obj.x,obj.z,obj.interact_range,0},
        {fiber,v::inventory_no_tool,2,400000000,9.5f,.5f,1.1f} };
    v::EconomyDefinitions defs{};check(veinbash_test::economy_fixture(c,defs,native,actors_def,buildings),"native audio fixture capabilities");
    const v::InventoryEquipmentSlot slot{"held",&tool,1,tool};
    auto &equipment=native[c.actors[0]-c.prefabs];equipment.slots=&slot;equipment.slot_count=1;
    defs.deposits=deposit;defs.deposit_count=2;defs.blocked_retry_ns=2000000000;defs.handling_ns=200000000;
    v::World w{};const uint32_t capacity=32;
    check(v::world_create(&w,&c,{{capacity,48,48},1<<20}),"world");
    auto *actors=v::actors_create(&w,{8,8,1<<20,64});
    auto *log=v::logistics_create(&w,actors,&defs,{64,4,1<<20});
    const auto view_capacity=v::client_audio_entity_capacity(audio)+1;
    auto *view=e::ecs_create({view_capacity,16,16});s::SceneComponents view_scene{};
    check(view&&s::scene_register(view,&view_scene)==e::ECS_OK,"independent audio presentation scene");
    auto *hierarchy=s::hierarchy_create(view_capacity);
    e::EcsEntity owner{},hq{},site{},worker{},camera{};
    check(actors&&log&&hierarchy&&v::world_add_player(&w,store_def,&owner)==e::ECS_OK&&
          v::world_place_headquarters(&w,owner,-5.5f,-5.5f,&hq)==v::PLACEMENT_OK&&
          v::world_place_building(&w,owner,site_def,-5.5f,5.5f,&site)==v::PLACEMENT_OK&&
          v::logistics_register_building(log,hq)==v::INVENTORY_OK&&v::logistics_register_building(log,site)==v::INVENTORY_OK,"real storage endpoints");
    const v::ActorSpawn spawn{owner,0,-1.5f,-5.5f};
    check(v::actors_spawn(actors,&spawn,1,&worker)==v::ACTORS_OK&&v::logistics_register_actor(log,worker)==v::INVENTORY_OK,"worker inventory");
    const s::Transform listener{};
    check(e::ecs_spawn(view,{&view_scene.local,1},&camera)==e::ECS_OK&&
          e::ecs_set(view,camera,view_scene.local,&listener)==e::ECS_OK,"listener");
    v::logistics_finish_bootstrap(log);
    check(attach_audio(audio,w,log,view,view_scene,camera,defs),"offline ECS sound system");
    Capture capture{};
    if(argc==4)check(begin_capture(capture,argv[3],v::client_audio_sample_rate(audio))&&
        v::client_audio_capture(audio,pcm_sink,&capture),"start real offline WAV capture");
    uint64_t stage_start{};
    auto stage=[&](const char *name){
        const auto end=v::client_audio_stats(audio).mixed_frames;
        printf("Mix stage %s %.3f %.3f\n",name,double(stage_start)/v::client_audio_sample_rate(audio),double(end)/v::client_audio_sample_rate(audio));
        stage_start=end;
    };
    constexpr uint64_t dt=100000000;
    float night=0,rain=0,wind=0;
    auto *stock=v::logistics_inventory(log);
    auto tick=[&](){
        uint64_t before{},after{};check(v::inventory_quantity(stock,worker,resource,&before),"before actual cargo");
        const auto old=v::client_audio_stats(audio);
        check(v::actors_tick(actors,.1f),"actual actor tick");
        check(v::logistics_tick(log,dt),"actual logistics tick");
        check(v::inventory_quantity(stock,worker,resource,&after),"after actual cargo");
        v::LogisticsTask task{};
        const bool committed=v::logistics_task(log,worker,&task)&&task.commit.tick==v::logistics_tick_id(log);
        check((before!=after)==committed,"sound timing derives from committed physical transfer only");
        if(committed){
            const auto amount=before>after?before-after:after-before;
            check(amount==task.commit.amount,"authoritative batch amount");
        }
        check(v::client_audio_tick(audio,dt),"audio event observation");
        const auto current=v::client_audio_stats(audio);
        check(current.extractions-old.extractions==uint64_t(committed&&task.commit.kind==v::LOGISTICS_COMMIT_EXTRACT)&&
              current.pickups-old.pickups==uint64_t(committed&&task.commit.kind==v::LOGISTICS_COMMIT_PICKUP)&&
              current.drops-old.drops==uint64_t(committed&&task.commit.kind==v::LOGISTICS_COMMIT_DROP)&&
              current.depletions-old.depletions==uint64_t(committed&&task.commit.depleted),"audio event onset in exact successful transfer tick");
        check(v::client_audio_tick(audio,dt),"duplicate observation safe");
        const auto duplicate=v::client_audio_stats(audio);
        check(duplicate.emitted==current.emitted&&duplicate.footsteps==current.footsteps,"same tick cannot replay events");

        check(v::client_audio_environment(audio,night,rain,wind,.1),"recorded spatial climate mix");
        check(s::hierarchy_update(hierarchy,view,view_scene)==s::HIERARCHY_OK,"audio ECS transform hierarchy");
        check(v::client_audio_frame(audio,.1),"offline audio mix");
    };
    for(uint32_t i=0;i<50;++i)tick();
    auto stats=v::client_audio_stats(audio);
    check(stats.emitted==13&&!stats.footsteps&&!stats.extractions&&!stats.drops&&!stats.device&&
          stats.mixed_frames>0&&stats.mixed_peak>0&&stats.mixed_peak<=1&&stats.environment_gain[0]>.4f&&stats.recorded_water_gain>.3f&&!stats.recorded_wind_gain,
          "only persistent recorded landscape layers during idle");
    stage("calm");
    const float calm=stats.frame_rms,day=stats.environment_gain[0];const uint64_t loops=stats.emitted;
    const auto zone_searches_before_storm=stats.zone_searches,zone_distance_before_storm=stats.zone_distance_tests;
    night=1;rain=1;wind=1;
    for(uint32_t i=0;i<50;++i)tick();
    stats=v::client_audio_stats(audio);
    check(stats.zone_searches==zone_searches_before_storm&&stats.zone_distance_tests==zone_distance_before_storm,
          "weather gain change does not rescan stationary source clusters");
    check(stats.emitted==loops&&stats.environment_gain[0]<day&&stats.environment_gain[1]>0&&
          stats.recorded_rain_gain>.5f&&stats.recorded_wind_gain>.3f&&stats.frame_rms>calm&&!stats.footsteps,
          "recorded night/storm gain and mixed energy increase without replay");
    stage("storm");
    const float storm_rms=stats.frame_rms;
    // The SAME active recordings must attenuate at actual camera altitude.
    s::Transform high{};high.translation.y=200;
    check(e::ecs_set(view,camera,view_scene.local,&high)==e::ECS_OK,"high camera listener");
    tick();tick();stats=v::client_audio_stats(audio); // first 5 ms dezipper verified by camera_jump_test
    const float high_rms=stats.frame_rms;stage("high-camera");
    check(high_rms<1e-7f&&stats.emitted==loops,"high camera outside spatial max distance is silent");
    check(e::ecs_set(view,camera,view_scene.local,&listener)==e::ECS_OK,"restore near camera");
    tick();stats=v::client_audio_stats(audio);
    check(stats.frame_rms>high_rms&&stats.emitted==loops,"actual listener height restores landscape sound");
    night=0;rain=0;wind=0;
    for(uint32_t i=0;i<70;++i)tick();
    stats=v::client_audio_stats(audio);
    check(stats.emitted==loops&&stats.recorded_rain_gain<.05f&&stats.recorded_wind_gain<.01f&&stats.environment_gain[0]>.4f,
          "smooth recorded rain attenuation without new one-shots");
    stage("weather-clearing");
    printf("Spatial recorded weather: calm %.6f storm %.6f high-camera %.6f\n",calm,storm_rms,high_rms);
    check(v::logistics_assign(log,owner,worker,v::logistics_deposit_entity(log,0),hq)==v::LOGISTICS_OK,"assign real tree harvest");
    uint64_t total{};
    for(uint32_t i=0;i<1200&&total<3;++i){tick();check(v::inventory_quantity(stock,hq,resource,&total),"actual stock");}
    stats=v::client_audio_stats(audio);
    check(total==3&&stats.footsteps&&stats.extractions==3&&stats.depletions==1&&stats.drops==2&&
          !stats.pickups&&!stats.dropped,"actual movement, three timed extractions, one depletion, two unloads");
    stage("harvest-and-delivery");
    for(uint32_t i=0;i<80;++i)tick();
    stats=v::client_audio_stats(audio);
    check(stats.environment_gain[0]<.01f&&stats.environment_gain[1]<.01f&&stats.recorded_wind_gain<.01f,
          "last harvested tree removes live forest source cluster");
    stage("water-only-settle");
    // All forest/work voices have faded; only the real wet-cell recording
    // remains. Compare a camera in the river vicinity to a distant camera.
    s::Transform by_water{};by_water.translation={8,0,0};
    check(e::ecs_set(view,camera,view_scene.local,&by_water)==e::ECS_OK,"listener by actual wet cells");
    tick();const float water_near=v::client_audio_stats(audio).frame_rms;stage("water-near");
    s::Transform far_water{};far_water.translation={-100,0,0};
    check(e::ecs_set(view,camera,view_scene.local,&far_water)==e::ECS_OK,"listener away from actual wet cells");
    tick();tick();const float water_far=v::client_audio_stats(audio).frame_rms;stage("water-far");
    check(water_near>0&&water_far<1e-7f&&v::client_audio_stats(audio).recorded_water_gain>.3f,
          "actual running-water recording is spatially audible near river, silent far away");
    printf("Spatial recorded water: near %.6f far %.6f\n",water_near,water_far);
    check(e::ecs_set(view,camera,view_scene.local,&listener)==e::ECS_OK,"restore listener for haul");
    check(v::logistics_cancel(log,owner,worker)==v::LOGISTICS_OK&&
          v::logistics_haul(log,owner,worker,hq,site,{resource,2})==v::LOGISTICS_OK,"assign real haul");
    total=0;
    for(uint32_t i=0;i<1000&&total<2;++i){tick();check(v::inventory_quantity(stock,site,resource,&total),"haul stock");}
    stats=v::client_audio_stats(audio);
    check(total==2&&stats.pickups==1&&stats.drops==3&&stats.extractions==3&&stats.depletions==1&&!stats.dropped,
          "actual haul pickup and unload without duplicate extraction");
    stage("haul");
    check(v::logistics_cancel(log,owner,worker)==v::LOGISTICS_OK&&
          v::actors_move(actors,owner,&worker,1,9.5f,-.5f)==v::ACTORS_OK,"actual crossing movement");
    bool arrived=false;
    for(uint32_t i=0;i<1000&&!arrived;++i){
        tick();
        const auto *move=static_cast<const v::MoveOrder *>(e::ecs_get_const(w.ecs,worker,w.movement));
        arrived=move&&move->state==v::MOVE_ARRIVED;
    }
    stats=v::client_audio_stats(audio);
    check(arrived&&stats.path_footsteps&&stats.ground_footsteps&&stats.bridge_footsteps&&
          stats.footsteps==stats.path_footsteps+stats.ground_footsteps+stats.bridge_footsteps,
          "actual footsteps use authored path, terrain and bridge topology");
    printf("Surface steps: path %llu ground %llu bridge %llu\n",(unsigned long long)stats.path_footsteps,
           (unsigned long long)stats.ground_footsteps,(unsigned long long)stats.bridge_footsteps);
    stage("crossing");
    // Large dt can commit multiple extraction units as one atomic batch.
    // First observation occurs AFTER the commit, no prior cargo snapshot or
    // prior extracting phase; exactly one real audio impact event is emitted.
    const auto old=stats;
    const auto source_entity=v::logistics_deposit_entity(log,1);
    check(v::logistics_cancel(log,owner,worker)==v::LOGISTICS_OK&&
          v::logistics_assign(log,owner,worker,source_entity,hq)==v::LOGISTICS_OK,"assign adjacent batch source");
    check(v::actors_tick(actors,.1f)&&v::logistics_tick(log,800000000),"two units in one actual work interval");
    v::LogisticsTask batch{};uint64_t carried{},left{};
    check(v::logistics_task(log,worker,&batch)&&batch.commit.tick==v::logistics_tick_id(log)&&
          batch.commit.kind==v::LOGISTICS_COMMIT_EXTRACT&&batch.commit.amount==2&&batch.commit.depleted&&
          v::inventory_quantity(stock,worker,fiber,&carried)&&carried==2&&
          v::inventory_deposit_remaining(stock,source_entity,&left)&&left==0,"actual atomic batch and depletion stamp");
    check(v::client_audio_tick(audio,800000000)&&v::client_audio_tick(audio,800000000),"first and repeated batch observation");
    stats=v::client_audio_stats(audio);
    check(stats.extractions==old.extractions+1&&stats.depletions==old.depletions+1&&
          stats.emitted==old.emitted+1,"one recorded contact for one real 2-unit batch; no false replay");
    check(s::hierarchy_update(hierarchy,view,view_scene)==s::HIERARCHY_OK&&v::client_audio_frame(audio,.1),"actual batch sound mix");
    stats=v::client_audio_stats(audio);
    stage("batch-extraction");
    printf("Atomic first-observation batch: %llu units, one contact event\n",(unsigned long long)batch.commit.amount);

    check(stats.mixed_peak>0&&stats.mixed_peak<=1&&!stats.device,"finite bounded silent mix");
    printf("Veinbash audio: %llu footsteps, %llu extraction, %llu pickup, %llu unload, %llu depletion; %llu offline frames peak %.4f\n",
           (unsigned long long)stats.footsteps,(unsigned long long)stats.extractions,(unsigned long long)stats.pickups,
           (unsigned long long)stats.drops,(unsigned long long)stats.depletions,(unsigned long long)stats.mixed_frames,stats.mixed_peak);
    report_groups(audio,"Single");
    check(stats.clipped_samples==0,"single scenario has no unclamped clipping");
    if(argc==4)check(v::client_audio_capture(audio,nullptr,nullptr)&&end_capture(capture),"finalize actual mixed WAV");
    v::client_audio_detach(audio);s::hierarchy_destroy(hierarchy);e::ecs_destroy(view);v::logistics_destroy(log);v::actors_destroy(actors);v::world_destroy(&w);
    a::asset_server_destroy(assets);v::client_audio_destroy(audio);v::content_destroy(&c);
    crowd_test(argv[1],argc==4?argv[3]:nullptr);
}
