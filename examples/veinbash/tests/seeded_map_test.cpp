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
    return h;
}
static uint64_t authority_fingerprint(const char *root,uint64_t selection){
    // Hash the actual immutable root entrypoint bytes for this shipped test.
    // These sources are read before any mutation; production must use the
    // resolved session's exact source leases, not this test's file helper.
    const char *names[v::SESSION_ROLE_COUNT]={"veinbash.lua","match.lua","economy.lua",nullptr,"environment.lua"};
    v::SessionSourceBytes inputs[v::SESSION_ROLE_COUNT]{};
    for(auto role:v::session_authority_roles){
        char path[4096]{};const int n=snprintf(path,sizeof(path),"%s/%s",root,names[role]);
        check(n>0&&size_t(n)<sizeof(path),"authority source path");FILE *f=fopen(path,"rb");check(f&&fseek(f,0,SEEK_END)==0,"authority source");
        const long size=ftell(f);check(size>0&&fseek(f,0,SEEK_SET)==0,"source extent");
        auto *bytes=static_cast<uint8_t *>(malloc(size_t(size)));check(bytes&&fread(bytes,1,size_t(size),f)==size_t(size)&&fclose(f)==0,"source bytes");
        inputs[role]={names[role],bytes,size_t(size)};
    }
    uint64_t result{};check(v::session_role_fingerprint(selection,v::session_authority_mask,inputs,&result),"actual source fingerprint");
    for(auto role:v::session_authority_roles)free(const_cast<uint8_t *>(inputs[role].bytes));
    return result;
}
static uint64_t monotonic_ns(){timespec t{};check(clock_gettime(CLOCK_MONOTONIC,&t)==0,"monotonic clock");return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;}
static size_t identical_files(const char *a,const char *b){
    FILE *left=fopen(a,"rb"),*right=fopen(b,"rb");check(left&&right,"canonical checkpoints open");
    size_t total=0;uint8_t l[4096],r[4096];
    for(;;){const size_t ln=fread(l,1,sizeof(l),left),rn=fread(r,1,sizeof(r),right);check(ln==rn&&!memcmp(l,r,ln),"canonical checkpoint identical after remap");total+=ln;if(ln<sizeof(l)){check(feof(left)&&feof(right)&&!ferror(left)&&!ferror(right),"canonical read");break;}}
    fclose(left);fclose(right);return total;
}
static void actual_save_roundtrip(const char *root,v::MatchRuntime &source,const v::Content *c,const v::EconomyContent *raw,const v::EnvironmentConfig *env,const v::MatchConfig &cfg,uint64_t selection){
    const auto fingerprint=authority_fingerprint(root,selection);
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
static uint64_t run(const char *root,uint32_t version,uint32_t seed){
    const bool generated=version!=0;
    const v::ContentLimits limits{4096,16*1024*1024,16*1024*1024,1024*1024,8000000};
    auto map_limits=limits;map_limits.has_seed_override=generated;map_limits.seed_override=seed;map_limits.generation_version_override=version;
    char path[4096]{};snprintf(path,sizeof(path),"%s/veinbash.lua",root);
    FILE *f=fopen(path,"rb");check(f,"source open");
    check(fseek(f,0,SEEK_END)==0,"source seek");const long bytes=ftell(f);
    check(bytes>0&&fseek(f,0,SEEK_SET)==0,"source extent");
    auto *source=static_cast<char *>(malloc(size_t(bytes)));check(source,"source storage");
    check(fread(source,1,size_t(bytes),f)==size_t(bytes),"source read");fclose(f);
    v::Content parsed{};char parse_error[512]{};
    check(v::content_load(&parsed,source,size_t(bytes),map_limits,parse_error,sizeof(parse_error)),"direct parse",parse_error);
    v::content_destroy(&parsed);free(source);
    auto *server=a::asset_server_create({root,5,4,2,1,1024,16*1024*1024,32*1024*1024,4096});
    a::AssetTypeId ct{},vt{},et{},nt{};
    check(server&&a::asset_register(server,v::content_asset_loader(&map_limits),&ct)==a::ASSET_OK&&
          a::asset_register(server,v::match_config_loader(),&vt)==a::ASSET_OK&&
          a::asset_register(server,v::economy_content_asset_loader(&limits),&et)==a::ASSET_OK&&
          a::asset_register(server,v::environment_config_loader(),&nt)==a::ASSET_OK,"loaders");
    const auto ch=request(server,ct,"veinbash.lua"),vh=request(server,vt,"match.lua"),
        eh=request(server,et,"economy.lua"),nh=request(server,nt,"environment.lua");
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
    if(!version||(version==v::map_generation_cluster_version&&seed==42))actual_save_roundtrip(root,*match,c,raw,env,*cfg,result);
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
int main(int argc,char **argv){
    check(argc==2,"asset root");
    arbitrary_starts();
    const auto authored=run(argv[1],0,0);
    const auto h0=run(argv[1],v::map_generation_version,0),h1=run(argv[1],v::map_generation_version,0),h2=run(argv[1],v::map_generation_version,UINT32_MAX);
    check(authored==UINT64_C(0xdd5fad0abb642aa0)&&h0==UINT64_C(0xba7e3dfabeb4c3c1)&&h2==UINT64_C(0xbd076169513d4d9b)&&h0==h1,"authored and old dry content unchanged");
    const auto w0=run(argv[1],v::map_generation_wet_version,0),w1=run(argv[1],v::map_generation_wet_version,0),w2=run(argv[1],v::map_generation_wet_version,UINT32_MAX);
    check(w0==UINT64_C(0xa4bc9ff00557fbca)&&w2==UINT64_C(0x8ea1bb4551f66d1f)&&w0==w1,"prior wet v2 preserved");
    const auto n0=run(argv[1],v::map_generation_natural_version,0),n1=run(argv[1],v::map_generation_natural_version,0),n2=run(argv[1],v::map_generation_natural_version,UINT32_MAX);
    check(n0==UINT64_C(0x62d753f86cdb67f8)&&n1==n0&&n2==UINT64_C(0x936b8974d2d69778),"prior natural v3 preserved");
    const auto c0=run(argv[1],v::map_generation_cluster_version,0),c1=run(argv[1],v::map_generation_cluster_version,0),c2=run(argv[1],v::map_generation_cluster_version,UINT32_MAX);
    check(c0!=n0&&c0==c1&&c0!=c2,"cluster generator deterministic and version distinct");
    const uint32_t probes[]{1,42,987123,314159265};
    for(uint32_t seed:probes)check(run(argv[1],v::map_generation_cluster_version,seed)!=0,"additional clustered seed and real match");
}
