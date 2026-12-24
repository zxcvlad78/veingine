#include "asset_wait.hpp"
#include "content/content.hpp"
#include "content/match_config.hpp"
#include "simulation/match/match.hpp"
#include "simulation/match/match_save.hpp"
#include "content/session_catalog.hpp"
#include "veingine/ecs/world.hpp"
#include <unistd.h>
#include <time.h>
#include "simulation/actors/navigation.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
static void check(bool valid,const char *label,const char *error=""){
    if(!valid){fprintf(stderr,"Seeded map: %s (%s)\n",label,error);exit(1);}
}
static a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key){
    a::AssetHandle h{};a::AssetInfo info{};
    check(a::asset_request(server,type,key,0,&h)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,h,&info,5000)&&info.state==a::ASSET_READY,key);
    return h;
}
static uint64_t hash_bytes(uint64_t h,const void *data,size_t bytes){
    auto *p=static_cast<const unsigned char *>(data);
    for(size_t i=0;i<bytes;++i){h^=p[i];h*=UINT64_C(1099511628211);}
    return h;
}
static uint64_t map_hash(const v::Content &c){
    uint64_t h=UINT64_C(14695981039346656037);const auto &t=c.terrain;
    uint32_t vertices{};check(v::terrain_vertex_count(t,&vertices),"vertex count");
    h=hash_bytes(h,t.costs,size_t(t.columns)*t.rows*sizeof(*t.costs));
    h=hash_bytes(h,t.heights,size_t(vertices)*sizeof(*t.heights));
    for(uint32_t i=0;i<c.object_count;++i){
        const auto &o=c.objects[i];h=hash_bytes(h,&o.prefab,sizeof(o.prefab));
        h=hash_bytes(h,&o.x,sizeof(o.x));h=hash_bytes(h,&o.z,sizeof(o.z));
        h=hash_bytes(h,&o.yaw,sizeof(o.yaw));h=hash_bytes(h,&o.scale,sizeof(o.scale));
        if(o.resource)h=hash_bytes(h,o.resource,strlen(o.resource));
    }
    if(c.biome_surface){
        h=hash_bytes(h,&c.biome_strength,sizeof(c.biome_strength));h=hash_bytes(h,c.biome_surface,size_t(t.columns)*t.rows*4);
        for(uint32_t i=0;i<c.object_count;++i){const auto &o=c.objects[i];h=hash_bytes(h,&o.quantity,sizeof(o.quantity));h=hash_bytes(h,&o.work_ns,sizeof(o.work_ns));}
    }
    return h;
}
static uint64_t authority_fingerprint(const char *root,uint64_t selection,const char *scenario=nullptr,size_t scenario_bytes=0){
    // Hash the actual immutable root entrypoint bytes for this shipped test.
    // These sources are read before any mutation; production must use the
    // resolved session's exact source leases, not this test's file helper.
    const char *names[v::SESSION_ROLE_COUNT]={"veinbash.lua","match.lua","economy.lua",nullptr,"environment.lua"};
    v::SessionSourceBytes inputs[v::SESSION_ROLE_COUNT]{};
    for(auto role:v::session_authority_roles){
        if(role==v::SESSION_SCENARIO&&scenario){inputs[role]={names[role],reinterpret_cast<const uint8_t *>(scenario),scenario_bytes};continue;}
        char path[4096]{};const int n=snprintf(path,sizeof(path),"%s/%s",root,names[role]);
        check(n>0&&size_t(n)<sizeof(path),"authority source path");FILE *f=fopen(path,"rb");check(f&&fseek(f,0,SEEK_END)==0,"authority source");
        const long size=ftell(f);check(size>0&&fseek(f,0,SEEK_SET)==0,"source extent");
        auto *bytes=static_cast<uint8_t *>(malloc(size_t(size)));check(bytes&&fread(bytes,1,size_t(size),f)==size_t(size)&&fclose(f)==0,"source bytes");
        inputs[role]={names[role],bytes,size_t(size)};
    }
    uint64_t result{};check(v::session_role_fingerprint(selection,v::session_authority_mask,inputs,&result),"actual source fingerprint");
    for(auto role:v::session_authority_roles)if(!scenario||role!=v::SESSION_SCENARIO)free(const_cast<uint8_t *>(inputs[role].bytes));
    return result;
}
static uint64_t monotonic_ns(){timespec t{};check(clock_gettime(CLOCK_MONOTONIC,&t)==0,"monotonic clock");return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;}
static size_t identical_files(const char *a,const char *b){
    FILE *left=fopen(a,"rb"),*right=fopen(b,"rb");check(left&&right,"canonical checkpoints open");
    size_t total=0;uint8_t l[4096],r[4096];
    for(;;){const size_t ln=fread(l,1,sizeof(l),left),rn=fread(r,1,sizeof(r),right);check(ln==rn&&!memcmp(l,r,ln),"canonical checkpoint identical after remap");total+=ln;if(ln<sizeof(l)){check(feof(left)&&feof(right)&&!ferror(left)&&!ferror(right),"canonical read");break;}}
    fclose(left);fclose(right);return total;
}
static void actual_save_roundtrip(const char *root,v::MatchRuntime &source,const v::Content *c,const v::EconomyContent *raw,const v::EnvironmentConfig *env,const v::MatchConfig &cfg,uint64_t selection,const char *scenario=nullptr,size_t scenario_bytes=0){
    const auto fingerprint=authority_fingerprint(root,selection,scenario,scenario_bytes);
    char path[]="/tmp/veinbash-full-save-XXXXXX",copy[]="/tmp/veinbash-full-copy-XXXXXX";
    char *paths[]{path,copy};for(auto p:paths){const int fd=mkstemp(p);check(fd>=0&&close(fd)==0&&unlink(p)==0,"private full checkpoint");}
    const v::MatchSaveLimits budget{64<<20,64<<20,1<<20};
    // Save actual unmodified simulation at a fixed tick. Derived routes, fog
    // caches, entity storage and renderer objects are not serialized.
    const auto start=monotonic_ns();check(v::match_save_file(source,path,fingerprint,budget,true)==v::MATCH_SAVE_OK,"full shipped match save");
    const auto saved=monotonic_ns();v::MatchRuntime *loaded=nullptr;
    check(v::match_load_file(&loaded,path,fingerprint,budget,c,raw,env,cfg)==v::MATCH_SAVE_OK,"full shipped match restore");
    const auto restored=monotonic_ns();check(loaded&&loaded->tick==source.tick&&veingine::ecs::ecs_entity_count(loaded->world.ecs)==veingine::ecs::ecs_entity_count(source.world.ecs),"all actual world entities restored");
    check(v::match_save_file(*loaded,copy,fingerprint,budget,true)==v::MATCH_SAVE_OK,"canonical restored checkpoint");
    const size_t bytes=identical_files(path,copy);
    for(unsigned i=0;i<5;++i)check(v::match_tick(&source)&&v::match_tick(loaded),"full live continuation");
    check(v::match_save_file(source,path,fingerprint,budget)==v::MATCH_SAVE_OK&&v::match_save_file(*loaded,copy,fingerprint,budget)==v::MATCH_SAVE_OK,"full continued snapshots");
    identical_files(path,copy);
    printf("full save generator=%u seed=%u entities=%u bytes=%zu save_ms=%.3f load_ms=%.3f exact bytes and five ticks PASS\n",c->generation_version,c->generation_seed,
           veingine::ecs::ecs_entity_count(loaded->world.ecs),bytes,double(saved-start)/1e6,double(restored-saved)/1e6);
    check(unlink(path)==0&&unlink(copy)==0,"remove own full checkpoint files");v::match_destroy(loaded);
}
static uint64_t run(const char *root,uint32_t version,uint32_t seed,const char *scenario=nullptr,size_t scenario_bytes=0){
    const bool generated=version!=0;
    const v::ContentLimits limits{4096,16*1024*1024,16*1024*1024,1024*1024,8000000};
    auto map_limits=limits;map_limits.has_seed_override=generated;map_limits.seed_override=seed;map_limits.generation_version_override=version;
    if(!scenario){
        char path[4096]{};snprintf(path,sizeof(path),"%s/veinbash.lua",root);
        FILE *f=fopen(path,"rb");check(f,"source open");
        check(fseek(f,0,SEEK_END)==0,"source seek");const long bytes=ftell(f);
        check(bytes>0&&fseek(f,0,SEEK_SET)==0,"source extent");
        auto *source=static_cast<char *>(malloc(size_t(bytes)));check(source,"source storage");
        check(fread(source,1,size_t(bytes),f)==size_t(bytes),"source read");fclose(f);
        v::Content parsed{};char parse_error[512]{};
        check(v::content_load(&parsed,source,size_t(bytes),map_limits,parse_error,sizeof(parse_error)),"direct parse",parse_error);
        v::content_destroy(&parsed);free(source);
    }else{
        v::Content parsed{};char parse_error[512]{};
        check(v::content_load(&parsed,scenario,scenario_bytes,map_limits,parse_error,sizeof(parse_error)),"V5 direct parse",parse_error);
        check(parsed.biome_surface&&parsed.biome_strength,"V5 surface field");v::content_destroy(&parsed);
    }
    auto *server=a::asset_server_create({root,5,4,2,1,1024,16*1024*1024,32*1024*1024,4096});
    a::AssetTypeId ct{},vt{},et{},nt{};
    check(server&&a::asset_register(server,v::content_asset_loader(&map_limits),&ct)==a::ASSET_OK&&
          a::asset_register(server,v::match_config_loader(),&vt)==a::ASSET_OK&&
          a::asset_register(server,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&
          a::asset_register(server,v::environment_config_loader(),&nt)==a::ASSET_OK,"loaders");
    a::AssetHandle ch{};
    if(scenario){a::AssetInfo info{};check(a::asset_request_memory(server,ct,"test/biome-v5.lua",0,scenario,scenario_bytes,&ch)==a::ASSET_OK&&
        veinbash_test::wait_asset(server,ch,&info,5000)&&info.state==a::ASSET_READY,"V5 composed test asset");}
    else ch=request(server,ct,"veinbash.lua");
    const auto vh=request(server,vt,"match.lua"),eh=request(server,et,"economy.lua"),nh=request(server,nt,"environment.lua");
    const auto *c=static_cast<const v::Content *>(a::asset_get(server,ch,ct));
    const auto *cfg=static_cast<const v::MatchConfig *>(a::asset_get(server,vh,vt));
    const auto *raw=static_cast<const v::EconomyContent *>(a::asset_get(server,eh,et));
    const auto *env=static_cast<const v::EnvironmentConfig *>(a::asset_get(server,nh,nt));
    check(c&&cfg&&raw&&env,"actual assets");
    check(c->generation_version==version&&(!generated||c->generation_seed==seed)&&
        (version==v::map_generation_version?(!c->terrain.bridge_count&&!c->terrain.water_enabled):(c->terrain.bridge_count>0&&c->terrain.water_enabled)),"map identity");
    auto result=map_hash(*c);
    char error[512]{};auto *match=v::match_create(c,raw,env,*cfg,{},error,sizeof(error));
    check(match,"actual authoritative match",error);
    // Match creation must use the loaded map identity, not a second UI seed
    // or an asset default. Compare the portable clock against native selection.
    auto *weather_world=veingine::ecs::ecs_create({3,2,3});
    v::EnvironmentRuntime expected_weather{};v::EnvironmentState actual_state{},expected_state{};
    check(weather_world&&v::environment_create(&expected_weather,weather_world,env,version,c->generation_seed)&&
          v::environment_checkpoint_capture(match->environment,&actual_state)&&
          v::environment_checkpoint_capture(expected_weather,&expected_state)&&actual_state.rng==expected_state.rng&&
          actual_state.weather_duration_ns==expected_state.weather_duration_ns&&
          match->environment.climate==expected_weather.climate,"actual match weather derives loaded map version and seed");
    veingine::ecs::ecs_destroy(weather_world);
    check(match->player_count==cfg->player_count&&match->economy.deposit_count>0,"real players and harvest deposits");
    for(uint32_t i=0;i<match->player_count;++i){
        const auto &site=*match->players[i].start;
        if(!cfg->players[i].place_at_start){
            veingine::ecs::EcsEntity hq{};
            check(v::match_place_headquarters(match,match->players[i].entity,site.x,site.z,&hq)==v::PLACEMENT_OK,"real HQ placement");
        }
    }
    if(version>=v::map_generation_wet_version){
        check(c->terrain.bridge_count==1&&c->path_count==c->start_count+1,"one physical river crossing and connected approach roads");
        const auto &b=c->terrain.bridges[0];uint32_t flooded=0,deck=0;
        for(uint32_t z=0;z<c->terrain.rows;++z)for(uint32_t x=0;x<c->terrain.columns;++x){
            const auto cell=x+z*c->terrain.columns;
            if(!v::terrain_cell_flooded(c->terrain,cell))continue;
            uint16_t cost{};check(v::map_cell_cost(match->world.map,cell,&cost),"actual world cell cost");
            const bool bridge=x>=b.x0&&x<b.x1&&z>=b.z0&&z<b.z1;
            if(bridge){check(cost>0,"flooded river under physical passable deck");++deck;}
            else{check(!cost,"flooded river outside deck blocks navigation");++flooded;}
        }
        check(flooded>0&&deck>0,"real water and deck");
        auto *flow=v::flow_create(v::map_cell_count(match->world.map),16<<20);check(flow,"flow");
        uint32_t from{},to{};
        const auto &first=*match->players[0].start,&last=*match->players[1].start;
        const auto *a=v::prefab_interaction_access(*c->buildings[first.building]),*z=v::prefab_interaction_access(*c->buildings[last.building]);
        float largest=0;
        for(uint32_t i=0;i<c->actor_count;++i){const auto &p=*c->actors[i];const auto *m=v::prefab_motion(p);if(m)largest=fmaxf(largest,m->radius*v::prefab_scale_max(p));}
        check(a&&z&&v::map_world_to_cell(match->world.map,first.x+a->offset_x,first.z+a->offset_z,&from)&&
            v::map_world_to_cell(match->world.map,last.x+z->offset_x,last.z+z->offset_z,&to)&&v::flow_build(flow,match->world.map,to,largest),"cross-bank route build");
        bool crossed=false;
        for(uint32_t step=0;step<v::map_cell_count(match->world.map)&&from!=to;++step){
            const uint32_t x=from%c->terrain.columns,z=from/c->terrain.columns;
            crossed|=x>=b.x0&&x<b.x1&&z>=b.z0&&z<b.z1;
            uint32_t next{};check(v::flow_next(flow,match->world.map,from,&next)==v::FlowStatus::step,"cross-bank actual flow step");from=next;
        }
        check(from==to&&crossed,"actual path crosses the only bridge");v::flow_destroy(flow);
        printf("wet blocked=%u flooded deck=%u actual cross-bank route PASS\n",flooded,deck);
        if(v::map_generation_natural(version)){
            check(c->generation_groundcover_first<c->object_count,"natural finite groundcover generation");
            uint64_t fiber=0;
            for(uint32_t i=c->generation_groundcover_first;i<c->object_count;++i){v::Footprint shape{};const auto &o=c->objects[i];
                check(v::map_object_shape(*c,o,&shape)&&shape.width==0&&o.resource&&o.quantity,"actual nonblocking harvest entity");fiber+=o.quantity;}
            printf("natural groundcover: %u finite entities, %llu stock\n",c->object_count-c->generation_groundcover_first,(unsigned long long)fiber);
        }
    }
    for(uint32_t i=0;i<60;++i)check(v::match_tick(match),"match tick");
    if(!version||((version==v::map_generation_cluster_version||version==v::map_generation_biome_version)&&seed==42))
        actual_save_roundtrip(root,*match,c,raw,env,*cfg,result,scenario,scenario_bytes);
    printf("generator=%u seed=%u objects=%u deposits=%u hash=%016llx\n",version,seed,c->object_count,match->economy.deposit_count,(unsigned long long)result);
    v::match_destroy(match);a::asset_server_destroy(server);return result;
}
static void arbitrary_starts(){
    constexpr char fixture[]=R"LUA(
local starts={}
for i=0,3 do
 starts[#starts+1]={id="start:"..i,building="hall",x=(i%2)*32-16,z=math.floor(i/2)*32-16}
end
local seed,version=...
local cluster=version==4;local natural=version==3 or cluster
return {version=3,prefabs={
 {id="hall",components={footprint={width=2,depth=2},interaction_access={offset_x=0,offset_z=3,range=1.5}}},
 {id="walker",components={motion={speed=1,radius=.4}}},
 {id="berry",components={identity={name="Berry"},item_mass={unit_mass=.1}}},
 {id="bush",components={footprint={width=1,depth=1}}},{id="grass",components={identity={name="Grass"}}}
},map=seeded_map{
 seed=seed,version=version,terrace_cells=natural and 2 or nil,terrace_fade_cells=natural and 2 or nil,biome_variation_percent=natural and 30 or nil,tree_clear_cells=cluster and 4 or nil,road_reserve_cells=cluster and 3 or nil,shore_tree_margin_cells=cluster and 4 or nil,groundcover=natural and {step_cells=3,clear_cells=3,density_percent=30,shore_density_percent=cluster and 60 or nil,shore_band_cells=cluster and 3 or nil,cluster_variation_percent=cluster and 20 or nil,templates={{prefab="grass",scale=1,yaw=0,harvest={resource="berry",quantity=1,work_ns=1000000000,interact_range=2}}}} or nil,river=natural and {center_x=32,crossing_z=32,span_cells=12,lane_cells=4,bank_cells=1,meander_cells=1,period_cells=16,fade_cells=5,water_level=-.8,bed_depth=.7,deck_height=-.25,natural_half_cells=3,natural_bank_cells=3,width_variation_cells=.5,transition_cells=5} or version==2 and {center_x=32,crossing_z=32,span_cells=12,lane_cells=4,bank_cells=1,meander_cells=2,period_cells=16,fade_cells=5,water_level=-2,bed_depth=1,deck_height=0} or nil,columns=64,rows=64,cell_size=1,max_gradient=.9,relief=1,noise_cells=8,
 clearing_cells=5,slot_cells=5,resource_radius_cells=16,terrain_cost=2,path_width=2,path_cost=1,
 vegetation_percent=0,starts=starts,
 resource_templates={{prefab="bush",scale=1,yaw=0,harvest={resource="berry",quantity=3,work_ns=1000000000,interact_range=2}}},
 vegetation_templates={}
}}
)LUA";
    v::ContentLimits limits{512,1<<20,4<<20,1<<16,1000000};limits.has_seed_override=true;limits.seed_override=17;
    v::Content content{};char error[512]{};
    check(v::content_load(&content,fixture,sizeof(fixture)-1,limits,error,sizeof(error)),"four-player content",error);
    check(content.start_count==4&&content.object_count==4&&content.path_count==3,"one guaranteed physical source per start");
    const auto *old=content.strings;const auto expected=map_hash(content);
    auto invalid=limits;invalid.instruction_budget=1;
    check(!v::content_load(&content,fixture,sizeof(fixture)-1,invalid,error,sizeof(error))&&content.strings==old&&map_hash(content)==expected,
          "failed budget load preserves previous immutable content");
    constexpr char ignores[]="return {version=3,prefabs={{id='hall',components={footprint={width=1,depth=1}}}},map={columns=2,rows=2,cell_size=1,costs={1,1,1,1},starts={{id='start',building='hall',x=0,z=0}}}}";
    check(!v::content_load(&content,ignores,sizeof(ignores)-1,limits,error,sizeof(error))&&content.strings==old,"ignored override fails closed");
    // Make the physical source too large to fit its slot. Normal parser and
    // generated map validation must reject it and leave working content intact.
    char bad[sizeof(fixture)];memcpy(bad,fixture,sizeof(bad));
    char *shape=strstr(bad,"width=1,depth=1");check(shape,"fixture shape");
    shape[6]='9';shape[14]='9';
    check(!v::content_load(&content,bad,sizeof(bad)-1,limits,error,sizeof(error))&&content.strings==old,"oversized generated source rejects",error);
    v::content_destroy(&content);
    limits.generation_version_override=v::map_generation_wet_version;
    check(v::content_load(&content,fixture,sizeof(fixture)-1,limits,error,sizeof(error)),"four-player river content",error);
    check(content.start_count==4&&content.object_count==4&&content.path_count==5&&content.terrain.bridge_count==1,"four-player actual resource and river connection validation");
    v::content_destroy(&content);
    limits.generation_version_override=v::map_generation_natural_version;
    check(v::content_load(&content,fixture,sizeof(fixture)-1,limits,error,sizeof(error)),"four-player natural river content",error);
    check(content.start_count==4&&content.generation_groundcover_first==4&&content.object_count>4&&content.path_count==5&&content.terrain.bridge_count==1,"four-player natural actual resource and river connection validation");
    v::content_destroy(&content);
    limits.generation_version_override=v::map_generation_cluster_version;
    check(v::content_load(&content,fixture,sizeof(fixture)-1,limits,error,sizeof(error)),"four-player river cluster content",error);
    check(content.start_count==4&&content.generation_groundcover_first==4&&content.object_count>4&&content.path_count==5&&content.terrain.bridge_count==1,"four-player cluster actual resource and river connection validation");
    v::content_destroy(&content);
}
static char *read_text(const char *path,size_t *size){
    FILE *f=fopen(path,"rb");check(f&&fseek(f,0,SEEK_END)==0,"fixture source");
    const long n=ftell(f);check(n>0&&fseek(f,0,SEEK_SET)==0,"fixture extent");
    auto *text=static_cast<char *>(malloc(size_t(n)+1));check(text&&fread(text,1,size_t(n),f)==size_t(n)&&fclose(f)==0,"fixture bytes");
    text[n]=0;*size=size_t(n);return text;
}
static void biome_fixture(const char *root,const char *fixture_path){
    char path[4096]{};snprintf(path,sizeof(path),"%s/veinbash.lua",root);
    size_t original_bytes{},fixture_bytes{};auto *original=read_text(path,&original_bytes);auto *fixture=read_text(fixture_path,&fixture_bytes);
    const char *marker=strstr(original,"-- An explicit seed selects");check(marker,"shared original scenario prefix");
    const size_t prefix=size_t(marker-original),bytes=prefix+fixture_bytes;
    auto *source=static_cast<char *>(malloc(bytes+1));check(source,"composed fixture");
    memcpy(source,original,prefix);memcpy(source+prefix,fixture,fixture_bytes+1);free(fixture);
    v::ContentLimits limits{4096,16<<20,16<<20,1<<20,8000000};limits.has_seed_override=true;limits.generation_version_override=v::map_generation_biome_version;
    v::Content c{};char error[512]{};uint64_t prior{};uint64_t load_ns[64]{},total_ns=0;
    for(uint32_t i=0;i<64;++i){
        limits.seed_override=i==63?UINT32_MAX:i;const auto begin=monotonic_ns();
        check(v::content_load(&c,source,bytes,limits,error,sizeof(error)),"V5 seed load",error);
        load_ns[i]=monotonic_ns()-begin;total_ns+=load_ns[i];check(c.biome_surface&&c.biome_strength==192&&c.object_count>8,"V5 generated field and harvest");
        const size_t cells=size_t(c.terrain.columns)*c.terrain.rows;uint32_t moss=0,ash=0,soil=0,stone=0;
        for(size_t j=0;j<cells;++j){const auto *p=c.biome_surface+j*4;
            check(unsigned(p[0])+p[1]+p[2]+p[3]==255,"V5 normalized surface");
            moss+=p[2]>p[0]&&p[2]>p[1]&&p[2]>p[3];ash+=p[0]>p[2];soil+=p[1]>p[2];stone+=p[3]>p[2];}
        if(!(moss&&soil+ash+stone))fprintf(stderr,"seed=%u moss=%u soil=%u ash=%u stone=%u\n",limits.seed_override,moss,soil,ash,stone);
        check(moss&&soil+ash+stone,"V5 varied physical surface composition");
        const auto h=map_hash(c);check(!i||h!=prior,"different V5 seed hash");prior=h;
        if(i==0||i==42||i==63){
            v::Content legacy{};auto old_limits=limits;old_limits.generation_version_override=v::map_generation_cluster_version;
            check(v::content_load(&legacy,original,original_bytes,old_limits,error,sizeof(error)),"V4 comparison",error);
            uint32_t vertices{};check(v::terrain_vertex_count(c.terrain,&vertices),"V5 vertices");
            check(!memcmp(c.terrain.costs,legacy.terrain.costs,cells*sizeof(uint16_t))&&!memcmp(c.terrain.heights,legacy.terrain.heights,size_t(vertices)*sizeof(float)),"V5 exact V4 geometry/costs");
            for(uint32_t j=0;j<c.start_count*4;++j){
                const auto &a=c.objects[j],&b=legacy.objects[j];
                check(a.prefab==b.prefab&&a.x==b.x&&a.z==b.z&&a.yaw==b.yaw&&a.scale==b.scale&&a.quantity==b.quantity&&a.work_ns==b.work_ns&&!strcmp(a.resource,b.resource),"V5 mandatory resource positions/stock identical V4");
            }
            v::content_destroy(&legacy);
            printf("V5 biome seed=%u objects=%u moss_dominant=%u soil_gt_moss=%u ash_gt_moss=%u stone_gt_moss=%u hash=%016llx\n",limits.seed_override,c.object_count,moss,soil,ash,stone,(unsigned long long)h);
        }
        v::content_destroy(&c);
    }
    for(uint32_t i=1;i<64;++i){const auto value=load_ns[i];uint32_t j=i;while(j&&load_ns[j-1]>value){load_ns[j]=load_ns[j-1];--j;}load_ns[j]=value;}
    printf("V5 64 native loads mean_ms=%.3f p50_ms=%.3f p95_ms=%.3f (not runtime FPS)\n",double(total_ns)/64e6,double(load_ns[31])/1e6,double(load_ns[60])/1e6);
    const auto a=run(root,v::map_generation_biome_version,0,source,bytes),b=run(root,v::map_generation_biome_version,0,source,bytes);
    check(a==b&&a!=run(root,v::map_generation_biome_version,42,source,bytes),"V5 actual MatchRuntime exact repeat and seed distinction");
    run(root,v::map_generation_biome_version,UINT32_MAX,source,bytes);
    // Invalid authored layers must reject atomically, not produce alternate map.
    limits.seed_override=0;check(v::content_load(&c,source,bytes,limits,error,sizeof(error)),"V5 valid baseline",error);
    const auto expected=map_hash(c);const auto *old=c.biome_surface;
    char *bad=strstr(source,"layers={8,43,188,16}");check(bad,"fixture layer marker");bad[8]='9';
    check(!v::content_load(&c,source,bytes,limits,error,sizeof(error))&&c.biome_surface==old&&map_hash(c)==expected,"V5 invalid weights preserve previous Content");
    bad[8]='8';
    v::content_destroy(&c);
    char *four=strstr(source,"local four=false");check(four,"four-start author fixture");memcpy(four+11,"true ",5);
    limits.seed_override=17;
    check(v::content_load(&c,source,bytes,limits,error,sizeof(error)),"V5 four-player native content",error);
    check(c.start_count==4&&c.path_count==5&&c.generation_groundcover_first>=16&&c.terrain.bridge_count==1,"V5 actual four starts/river/mandatory deposits");
    for(uint32_t s=0;s<c.start_count;++s){
        uint32_t found=0;
        for(uint32_t j=0;j<16;++j){
            const auto &o=c.objects[j];uint32_t nearest=0;double distance=1e9;
            for(uint32_t k=0;k<c.start_count;++k){const auto &site=c.starts[k];const double d=fmax(fabs(double(o.x)-site.x),fabs(double(o.z)-site.z));if(d<distance){nearest=k;distance=d;}}
            if(nearest==s){check(o.resource&&o.quantity&&distance<=35,"actual four-start finite access radius");++found;}
        }
        check(found==4,"each authored start has four guaranteed resources");
    }
    printf("V5 four-start seed=%u objects=%u actual native access/river PASS\n",limits.seed_override,c.object_count);
    v::content_destroy(&c);free(original);free(source);
}
int main(int argc,char **argv){
    check(argc==2||argc==3,"asset root and optional biome fixture");
    if(argc==3){biome_fixture(argv[1],argv[2]);return 0;}
    arbitrary_starts();
    const auto authored=run(argv[1],0,0);
    const auto h0=run(argv[1],v::map_generation_version,0),h1=run(argv[1],v::map_generation_version,0),h2=run(argv[1],v::map_generation_version,UINT32_MAX);
    check(authored==UINT64_C(0xdd5fad0abb642aa0)&&h0==UINT64_C(0xba7e3dfabeb4c3c1)&&h2==UINT64_C(0xbd076169513d4d9b)&&h0==h1,"authored and old dry content unchanged");
    const auto w0=run(argv[1],v::map_generation_wet_version,0),w1=run(argv[1],v::map_generation_wet_version,0),w2=run(argv[1],v::map_generation_wet_version,UINT32_MAX);
    check(w0==UINT64_C(0xa4bc9ff00557fbca)&&w2==UINT64_C(0x8ea1bb4551f66d1f)&&w0==w1,"prior wet v2 preserved");
    const auto n0=run(argv[1],v::map_generation_natural_version,0),n1=run(argv[1],v::map_generation_natural_version,0),n2=run(argv[1],v::map_generation_natural_version,UINT32_MAX);
    check(n0==UINT64_C(0x62d753f86cdb67f8)&&n1==n0&&n2==UINT64_C(0x936b8974d2d69778),"prior natural v3 preserved");
    const auto c0=run(argv[1],v::map_generation_cluster_version,0),c1=run(argv[1],v::map_generation_cluster_version,0),c2=run(argv[1],v::map_generation_cluster_version,UINT32_MAX);
    check(c0==UINT64_C(0xc51ee76a91d2451e)&&c2==UINT64_C(0x93f3eca152dad677)&&c0==c1&&c0!=n0,"cluster V4 exact goldens preserved");
    const uint32_t probes[]{1,42,987123,314159265};
    for(uint32_t seed:probes)check(run(argv[1],v::map_generation_cluster_version,seed)!=0,"additional clustered seed and real match");
}
