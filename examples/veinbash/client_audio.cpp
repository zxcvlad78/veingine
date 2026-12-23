#include "client_audio.hpp"
#include "content.hpp"
#include "path_cells.hpp"
#include "veingine/audio/asset.hpp"

#include "veingine/audio/device.hpp"
#include "veingine/audio/system.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/script/native.hpp"
#include <SDL3/SDL.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
namespace veingine::examples::veinbash {
namespace {
enum Event : uint8_t { FOOTSTEP,FOOTSTEP_PATH,FOOTSTEP_GROUND,FOOTSTEP_BRIDGE,EXTRACT,PICKUP,DROP,DEPLETED,EVENT_COUNT };
constexpr const char *names[]{"footstep","footstep_path","footstep_ground","footstep_bridge","extract","pickup","drop","depleted"};
enum ZoneKind : uint8_t { ZONE_OBJECTS,ZONE_WATER,ZONE_TERRAIN };
enum ZoneDriver : uint8_t { ZONE_NORMAL,ZONE_RAIN,ZONE_WIND };
struct PathDef { char path[256]; };
struct ZoneDef {
    ZoneKind kind;
    ZoneDriver driver;
    const PathDef *meshes;
    uint32_t mesh_count,max_sources,group;
    char day_clip[256],night_clip[256];
    float cluster_m,height_m,reference_distance,max_distance,day_gain,night_gain,rain_mask,wind_boost,smooth_seconds;
};
constexpr uint32_t any_resource=UINT32_MAX;
struct ClipDef { char path[256];float gain; };
struct GroupDef {char id[64];float gain,budget,release_seconds;uint32_t max_voices;};
struct GroupState {GroupDef def;float max_peak,min_scale;uint32_t max_voices;uint64_t limited;};
struct EventDef {
    char key[64];
    Event event;
    float gain,reference_distance,max_distance;
    const ClipDef *clips;
    uint32_t count,group;
};
struct Definition {
    uint32_t sample_rate,max_voices,scratch_frames,pcm_budget_mib,event_count;
    float master,stride_m;
    const EventDef *events;
    const ZoneDef *zones;
    uint32_t zone_count,group_count;
    const GroupDef *groups;
};
struct LoadedEvent {
    char key[64];
    Event event;
    float gain,reference_distance,max_distance;
    uint32_t resource,first,count,group;
};
struct LoadedClip { char path[256];assets::AssetHandle handle;float gain; };
struct ActorAudio {
    uint32_t generation,serial;
    scene::Vec3 position;
    double stride,pending_distance;
    uint64_t commit_tick,footfall_tick,motion_tick;
};
struct Emitter { ecs::EcsEntity entity; uint32_t revision; bool reserved; };
struct Anchor { double x,y,z;uint32_t count; };
struct ZoneSlot {uint32_t anchor;float fade;bool selected,reassigned;};
struct Zone {
    ZoneDef definition;
    PathDef *meshes;
    Anchor *anchors;
    ZoneSlot *slots;
    uint32_t *desired;
    uint32_t columns,rows,first_emitter,day_clip,night_clip,layers;
    float group_m;
};
struct Parse {assets::AssetArena *arena;const assets::AssetInput *input;Definition *def;};
char tag;
void require(lua_State *l,bool ok,const char *label){if(!ok)luaL_error(l,"%s",label);}
template<size_t N> void keys(lua_State *l,int table,const char *const (&allowed)[N]){
    require(l,lua_istable(l,table),"expected audio table");
    lua_pushnil(l);
    while(lua_next(l,table)){
        bool known=false;
        if(lua_type(l,-2)==LUA_TSTRING){
            size_t n{};const char *s=lua_tolstring(l,-2,&n);
            for(const auto *k:allowed)known|=n==strlen(k)&&!memcmp(s,k,n);
        }
        require(l,known,"unknown audio field");
        lua_pop(l,1);
    }
}
double number(lua_State *l,int t,const char *k,double low,double high){
    lua_getfield(l,t,k);const auto n=lua_tonumber(l,-1);
    require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(n)&&n>=low&&n<=high,k);
    lua_pop(l,1);return n;
}
uint32_t integer(lua_State *l,int t,const char *k,uint32_t low,uint32_t high){
    const auto n=number(l,t,k,low,high);require(l,floor(n)==n,k);return uint32_t(n);
}
bool present(lua_State *l,int t,const char *k){
    lua_getfield(l,t,k);const bool found=!lua_isnil(l,-1);lua_pop(l,1);return found;
}
void copy_string(lua_State *l,int t,char *out,size_t cap){
    require(l,lua_type(l,t)==LUA_TSTRING,"invalid audio string");
    size_t n{};const auto *v=lua_tolstring(l,t,&n);
    require(l,v&&n&&n<cap&&!memchr(v,0,n),"invalid audio string");
    memcpy(out,v,n);out[n]=0;
}
uint32_t group(lua_State *l,int row,const Definition &d){
    lua_getfield(l,row,"group");
    if(lua_isnil(l,-1)){lua_pop(l,1);return 0;}
    char id[64]{};copy_string(l,-1,id,sizeof(id));lua_pop(l,1);
    for(uint32_t i=0;i<d.group_count;++i)if(!strcmp(d.groups[i].id,id))return i+1;
    require(l,false,"unknown audio group");return 0;
}
uint32_t array(lua_State *l,int t,const char *k){
    lua_getfield(l,t,k);require(l,lua_istable(l,-1),"expected audio array");
    const int list=lua_gettop(l);const size_t n=lua_objlen(l,list);
    require(l,n>0&&n<=1024,"audio array budget");
    size_t seen{};
    lua_pushnil(l);while(lua_next(l,list)){
        const auto i=lua_tonumber(l,-2);
        require(l,lua_type(l,-2)==LUA_TNUMBER&&i>=1&&i<=double(n)&&floor(i)==i,"audio array index");
        ++seen;lua_pop(l,1);
    }
    require(l,seen==n,"audio array holes");return uint32_t(n);
}
template<typename T> T *allocate(lua_State *l,Parse &p,uint32_t n){
    auto *out=static_cast<T *>(assets::asset_allocate(p.arena,size_t(n)*sizeof(T),alignof(T)));
    require(l,out!=nullptr,"audio definition budget");memset(out,0,size_t(n)*sizeof(T));return out;
}
void parse(lua_State *l,void *opaque){
    auto &p=*static_cast<Parse *>(opaque);
    if(luaL_loadbufferx(l,reinterpret_cast<const char *>(p.input->bytes),p.input->size,"veinbash-audio","t"))lua_error(l);
    lua_call(l,0,1);const int t=lua_gettop(l);
    const char *const top[]{"version","sample_rate","max_voices","scratch_frames","pcm_budget_mib","master","stride_m","events","ambience","groups"};
    keys(l,t,top);require(l,integer(l,t,"version",1,1)==1,"version");
    auto *d=allocate<Definition>(l,p,1);p.def=d;
    d->sample_rate=integer(l,t,"sample_rate",8000,96000);
    d->max_voices=integer(l,t,"max_voices",1,128);
    d->scratch_frames=integer(l,t,"scratch_frames",64,8192);
    d->pcm_budget_mib=integer(l,t,"pcm_budget_mib",1,64);
    d->master=float(number(l,t,"master",0,1));d->stride_m=float(number(l,t,"stride_m",.1,3));
    if(present(l,t,"groups")){
        d->group_count=array(l,t,"groups");const int list=lua_gettop(l);
        require(l,d->group_count<=d->max_voices,"audio group budget");
        auto *groups=allocate<GroupDef>(l,p,d->group_count);d->groups=groups;
        for(uint32_t i=0;i<d->group_count;++i){
            lua_rawgeti(l,list,int(i+1));const int row=lua_gettop(l);
            const char *const fields[]{"id","gain","peak_budget","release_seconds","max_voices"};
            keys(l,row,fields);auto &g=groups[i];
            lua_getfield(l,row,"id");copy_string(l,-1,g.id,sizeof(g.id));lua_pop(l,1);
            for(uint32_t j=0;j<i;++j)require(l,strcmp(groups[j].id,g.id),"duplicate audio group");
            g.gain=float(number(l,row,"gain",0,1));
            if(present(l,row,"peak_budget")){
                g.budget=float(number(l,row,"peak_budget",0,1));
                if(g.budget>0)g.release_seconds=float(number(l,row,"release_seconds",.01,10));
            }
            g.max_voices=present(l,row,"max_voices")?integer(l,row,"max_voices",1,d->max_voices):d->max_voices;
            lua_pop(l,1);
        }
        lua_pop(l,1);
    }
    d->event_count=array(l,t,"events");const int list=lua_gettop(l);
    auto *events=allocate<EventDef>(l,p,d->event_count);d->events=events;
    uint32_t total_clips=0;
    for(uint32_t i=0;i<d->event_count;++i){
        lua_rawgeti(l,list,int(i+1));const int row=lua_gettop(l);
        const char *const fields[]{"event","key","gain","reference_distance","max_distance","clips","group"};
        keys(l,row,fields);
        auto &e=events[i];char name[32]{};
        lua_getfield(l,row,"event");copy_string(l,-1,name,sizeof(name));lua_pop(l,1);
        uint32_t id=0;while(id<EVENT_COUNT&&strcmp(name,names[id]))++id;
        require(l,id<EVENT_COUNT,"unknown audio event");e.event=Event(id);
        lua_getfield(l,row,"key");if(!lua_isnil(l,-1))copy_string(l,-1,e.key,sizeof(e.key));lua_pop(l,1);
        if(e.event<=FOOTSTEP_BRIDGE)require(l,!e.key[0],"unkeyed audio event");
        else require(l,e.key[0],"resource audio key required");
        for(uint32_t j=0;j<i;++j)require(l,events[j].event!=e.event||strcmp(events[j].key,e.key),"duplicate sound mapping");
        e.gain=float(number(l,row,"gain",0,1));e.group=group(l,row,*d);
        e.reference_distance=float(number(l,row,"reference_distance",0,1000));
        e.max_distance=float(number(l,row,"max_distance",0,10000));
        require(l,e.reference_distance>0&&e.max_distance>e.reference_distance,"invalid sound distance");
        e.count=array(l,row,"clips");require(l,e.count<=1024-total_clips,"clip budget");total_clips+=e.count;
        auto *clips=allocate<ClipDef>(l,p,e.count);e.clips=clips;
        for(uint32_t j=0;j<e.count;++j){
            lua_rawgeti(l,-1,int(j+1));
            const int item=lua_gettop(l);auto &clip=clips[j];clip.gain=1;
            if(lua_istable(l,item)){
                const char *const fields[]{"path","gain"};keys(l,item,fields);
                lua_getfield(l,item,"path");copy_string(l,-1,clip.path,sizeof(clip.path));lua_pop(l,1);
                clip.gain=float(number(l,item,"gain",0,1));
            }else copy_string(l,item,clip.path,sizeof(clip.path));
            lua_pop(l,1);
            const auto *extension=strrchr(clips[j].path,'.');
            require(l,extension&&!strcmp(extension,".wav"),"only decoded PCM WAV clips");
            for(uint32_t k=0;k<j;++k)require(l,strcmp(clips[k].path,clips[j].path),"duplicate sound variant");
        }
        lua_pop(l,2);
    }
    lua_pop(l,1);
    d->zone_count=array(l,t,"ambience");const int zones=lua_gettop(l);
    auto *definitions=allocate<ZoneDef>(l,p,d->zone_count);d->zones=definitions;
    uint32_t persistent=0;
    for(uint32_t i=0;i<d->zone_count;++i){
        lua_rawgeti(l,zones,int(i+1));const int row=lua_gettop(l);
        const char *const fields[]{"kind","driver","meshes","day_clip","night_clip","cluster_m","height_m","reference_distance","max_distance","day_gain","night_gain","rain_mask","wind_boost","smooth_seconds","max_sources","group"};
        keys(l,row,fields);auto &z=definitions[i];char kind[32]{};
        lua_getfield(l,row,"kind");copy_string(l,-1,kind,sizeof(kind));lua_pop(l,1);
        require(l,!strcmp(kind,"objects")||!strcmp(kind,"water")||!strcmp(kind,"terrain"),"ambience geometry kind");
        z.kind=!strcmp(kind,"objects")?ZONE_OBJECTS:!strcmp(kind,"water")?ZONE_WATER:ZONE_TERRAIN;
        lua_getfield(l,row,"driver");copy_string(l,-1,kind,sizeof(kind));lua_pop(l,1);
        require(l,!strcmp(kind,"normal")||!strcmp(kind,"rain")||!strcmp(kind,"wind"),"ambience driver");
        z.driver=!strcmp(kind,"normal")?ZONE_NORMAL:!strcmp(kind,"rain")?ZONE_RAIN:ZONE_WIND;
        if(z.kind==ZONE_OBJECTS){
            z.mesh_count=array(l,row,"meshes");auto *meshes=allocate<PathDef>(l,p,z.mesh_count);z.meshes=meshes;
            for(uint32_t j=0;j<z.mesh_count;++j){
                lua_rawgeti(l,-1,int(j+1));copy_string(l,-1,meshes[j].path,sizeof(meshes[j].path));lua_pop(l,1);
                for(uint32_t k=0;k<j;++k)require(l,strcmp(meshes[k].path,meshes[j].path),"duplicate ambience mesh");
            }
            lua_pop(l,1);
        }else{lua_getfield(l,row,"meshes");require(l,lua_isnil(l,-1),"water zone has no mesh binding");lua_pop(l,1);}
        lua_getfield(l,row,"day_clip");copy_string(l,-1,z.day_clip,sizeof(z.day_clip));lua_pop(l,1);
        lua_getfield(l,row,"night_clip");copy_string(l,-1,z.night_clip,sizeof(z.night_clip));lua_pop(l,1);
        const auto *day=strrchr(z.day_clip,'.'),*night=strrchr(z.night_clip,'.');
        require(l,day&&night&&!strcmp(day,".wav")&&!strcmp(night,".wav"),"recorded ambience PCM paths");
        z.cluster_m=float(number(l,row,"cluster_m",1,1000));z.height_m=float(number(l,row,"height_m",0,100));
        z.reference_distance=float(number(l,row,"reference_distance",.1,1000));
        z.max_distance=float(number(l,row,"max_distance",z.reference_distance+.1,10000));
        z.group=group(l,row,*d);
        z.day_gain=float(number(l,row,"day_gain",0,1));z.night_gain=float(number(l,row,"night_gain",0,1));
        z.rain_mask=float(number(l,row,"rain_mask",0,1));z.wind_boost=float(number(l,row,"wind_boost",0,1));
        z.smooth_seconds=float(number(l,row,"smooth_seconds",.01,10));
        const uint32_t layers=strcmp(z.day_clip,z.night_clip)?2:1;
        z.max_sources=integer(l,row,"max_sources",1,d->max_voices);
        require(l,z.max_sources<=(d->max_voices-persistent)/layers,"ambience emitter budget");
        persistent+=layers*z.max_sources;lua_pop(l,1);
    }
    require(l,persistent<d->max_voices,"leave event emitter capacity");
    lua_pop(l,1);
    bool fully_budgeted=d->group_count>0;
    for(uint32_t i=0;i<d->event_count;++i)fully_budgeted&=d->events[i].group!=0;
    for(uint32_t i=0;i<d->zone_count;++i)fully_budgeted&=d->zones[i].group!=0;
    double sum=0;
    for(uint32_t i=0;i<d->group_count;++i){
        fully_budgeted&=d->groups[i].budget>0;sum+=d->groups[i].budget;
        uint32_t reserved=0;
        for(uint32_t j=0;j<d->zone_count;++j)if(d->zones[j].group==i+1)
            reserved+=d->zones[j].max_sources*(strcmp(d->zones[j].day_clip,d->zones[j].night_clip)?2:1);
        require(l,reserved<=d->groups[i].max_voices,"group persistent emitter capacity");
    }
    require(l,!fully_budgeted||sum*d->master<=1.000001,"group peak budgets exceed master headroom");
}
assets::AssetError decode(const assets::AssetInput &in,assets::AssetArena *arena,void *,void **out){
    if(!arena||!out||!in.bytes||!in.size||in.size>64*1024)return {assets::ASSET_INVALID,0};
    char error[256]{};auto *vm=script::script_create({1024*1024,64*1024,100000},error,sizeof(error));
    if(!vm)return {assets::ASSET_MEMORY,0};
    Parse p{arena,&in,nullptr};const auto result=script::script_protect(vm,parse,&p,error,sizeof(error));script::script_destroy(vm);
    if(result!=script::SCRIPT_OK||!p.def){fprintf(stderr,"Audio config: %s\n",error);return {assets::ASSET_DECODE,int(result)};}
    *out=p.def;return {assets::ASSET_OK,0};
}
bool await_asset(assets::AssetServer *server,assets::AssetHandle handle){
    const auto start=SDL_GetTicks();
    while(SDL_GetTicks()-start<5000){
        assets::asset_pump(server,8);assets::AssetInfo info{};
        if(assets::asset_info(server,handle,&info)!=assets::ASSET_OK)return false;
        if(!info.pending)return info.state==assets::ASSET_READY;
        SDL_Delay(1);
    }
    return false;
}
bool request(assets::AssetServer *server,assets::AssetTypeId type,const char *path,assets::AssetHandle *out){
    return assets::asset_request(server,type,path,0,out)==assets::ASSET_OK&&await_asset(server,*out);
}
uint32_t variation(uint32_t entity,uint32_t serial){
    uint32_t x=entity^(serial*0x9e3779b9u);x^=x>>16;x*=0x7feb352du;x^=x>>15;x*=0x846ca68bu;return x^(x>>16);
}

} // namespace
struct ClientAudio {
    assets::AssetServer *assets;
    assets::AssetTypeId definition_type,clip_type;
    assets::AssetHandle definition_handle;
    audio::AudioMixer *mixer;
    audio::AudioSystem *system;
    audio::AudioComponents ids;
    World *world;
    Logistics *logistics;
    ecs::EcsEntity listener;
    LoadedEvent *events;
    LoadedClip *clips;
    uint32_t event_count,clip_count,voices,sample_rate,scratch_frames;
    float stride;
    Zone *zones;
    uint32_t zone_count,persistent,group_count;
    GroupState *groups;
    const EconomyDefinitions *economy;
    Emitter *emitters;
    ActorAudio *actors;
    uint32_t *depletion_generations;
    uint8_t *surface;
    float *mix;
    AudioPcmSink capture;
    void *capture_context;
    double mix_fraction;
    ClientAudioStats stats;
};
namespace {
const LoadedEvent *mapping(const ClientAudio *a,Event event,uint32_t resource){
    for(uint32_t i=0;i<a->event_count;++i)
        if(a->events[i].event==event&&a->events[i].resource==resource)return &a->events[i];
    return nullptr;
}
bool emit(ClientAudio *a,Event event,uint32_t resource,const scene::Vec3 &position,uint32_t seed){
    const auto *e=mapping(a,event,resource);
    if(!e)return true; // no authored sound for this event/resource
    uint32_t free_slot=UINT32_MAX,active_group=0;
    for(uint32_t i=0;i<a->voices;++i){
        const auto &slot=a->emitters[i];
        const auto *source=static_cast<const audio::AudioSource *>(ecs::ecs_get_const(a->world->ecs,slot.entity,a->ids.source));
        const auto *state=static_cast<const audio::AudioPlayback *>(ecs::ecs_get_const(a->world->ecs,slot.entity,a->ids.playback));
        if(!source||!state)return false;
        const bool busy=source->requested&&(state->status==audio::Playback::Playing||state->revision!=source->revision||
           state->status==audio::Playback::Idle);
        if(busy&&source->bus==e->group)++active_group;
        if(!busy&&i>=a->persistent&&free_slot==UINT32_MAX)free_slot=i;
    }
    if(e->group&&active_group>=a->groups[e->group].def.max_voices){
        ++a->stats.group_limited;++a->groups[e->group].limited;
        return true; // intentional polyphony limit, not pool exhaustion
    }
    if(free_slot==UINT32_MAX){++a->stats.dropped;return true;}
    auto &slot=a->emitters[free_slot];
    auto *source=static_cast<audio::AudioSource *>(ecs::ecs_get(a->world->ecs,slot.entity,a->ids.source));
    auto *transform=static_cast<scene::Transform *>(ecs::ecs_get(a->world->ecs,slot.entity,a->world->scene.local));
    if(!source||!transform)return false;
    if(++slot.revision==0)++slot.revision;
    const auto &clip=a->clips[e->first+seed%e->count];
    *source={clip.handle,e->gain*clip.gain,0,e->reference_distance,e->max_distance,e->group,slot.revision,true,false,true};
    transform->translation=position;
    ++a->stats.emitted;return true;
}
bool build_surface(ClientAudio *a){
    const auto &content=*a->world->content;const auto *map=a->world->map;
    const uint32_t cols=map_columns(map),cells=map_cell_count(map);
    a->surface=static_cast<uint8_t *>(malloc(cells));if(!a->surface)return false;
    memset(a->surface,FOOTSTEP_GROUND,cells);
    // Exact same authored capsule membership as navigation, independent of
    // cost and visual textures. Classification is cached once.
    if(content.path_count&&!content.paths)return false;
    for(uint32_t i=0;i<content.path_count;++i)
        if(!visit_path_cells(map,content.paths[i],[&](uint32_t cell){
            a->surface[cell]=FOOTSTEP_PATH;return true;
        }))return false;
    for(uint32_t i=0;i<content.terrain.bridge_count;++i){
        const auto &b=content.terrain.bridges[i];
        for(uint32_t z=b.z0;z<b.z1;++z)for(uint32_t x=b.x0;x<b.x1;++x)
            a->surface[x+z*cols]=FOOTSTEP_BRIDGE;
    }
    return true;
}
bool footfall(ClientAudio *a,ecs::EcsEntity entity,ActorAudio &state,const scene::Vec3 &pos){
    uint32_t cell{};
    if(!map_world_to_cell(a->world->map,pos.x,pos.z,&cell))return false;
    const auto surface=Event(a->surface[cell]);
    const auto event=mapping(a,surface,any_resource)?surface:FOOTSTEP;
    ++a->stats.footsteps;
    if(surface==FOOTSTEP_PATH)++a->stats.path_footsteps;
    if(surface==FOOTSTEP_BRIDGE)++a->stats.bridge_footsteps;
    if(surface==FOOTSTEP_GROUND)++a->stats.ground_footsteps;
    return emit(a,event,any_resource,pos,variation(entity.index,++state.serial));
}
const scene::Transform *transform(const ClientAudio *a,ecs::EcsEntity e){
    return static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,e,a->world->scene.local));
}
bool bound_mesh(const Zone &z,const char *mesh){
    if(!mesh||z.definition.kind!=ZONE_OBJECTS)return false;
    for(uint32_t i=0;i<z.definition.mesh_count;++i)if(!strcmp(mesh,z.meshes[i].path))return true;
    return false;
}
uint32_t anchor_index(const ClientAudio *a,const Zone &z,float x,float y){
    const auto &c=*a->world->content;
    const double cx=(double(x)+c.map_width*.5)/z.group_m,cz=(double(y)+c.map_depth*.5)/z.group_m;
    if(!(cx>=0&&cz>=0&&cx<z.columns&&cz<z.rows))return UINT32_MAX;
    return uint32_t(cx)+uint32_t(cz)*z.columns;
}
bool add_anchor(const ClientAudio *a,Zone &z,float x,float y,float pz){
    const uint32_t index=anchor_index(a,z,x,pz);if(index==UINT32_MAX)return false;
    auto &anchor=z.anchors[index];
    if(anchor.count==UINT32_MAX)return false;
    anchor.x+=x;anchor.y+=y;anchor.z+=pz;++anchor.count;return true;
}
bool create_zone(ClientAudio *a,Zone &z){
    const auto &c=*a->world->content;const auto *map=a->world->map;
    // Do not oversample geometry below the existing terrain resolution.
    z.group_m=fmaxf(z.definition.cluster_m,map_cell_size(map));
    const double columns=ceil(double(c.map_width)/z.group_m),rows=ceil(double(c.map_depth)/z.group_m);
    if(!(columns>=1&&rows>=1&&columns*rows<UINT32_MAX))return false;
    z.columns=uint32_t(columns);z.rows=uint32_t(rows);
    if(size_t(z.columns)>SIZE_MAX/sizeof(Anchor)/z.rows)return false;
    z.anchors=static_cast<Anchor *>(calloc(size_t(z.columns)*z.rows,sizeof(Anchor)));
    z.slots=static_cast<ZoneSlot *>(calloc(z.definition.max_sources,sizeof(ZoneSlot)));
    z.desired=static_cast<uint32_t *>(malloc(size_t(z.definition.max_sources)*sizeof(uint32_t)));
    if(!z.anchors||!z.slots||!z.desired)return false;
    if(z.definition.kind==ZONE_OBJECTS){
        for(uint32_t i=0;i<c.object_count;++i){
            const auto &object=c.objects[i];if(!bound_mesh(z,object.mesh))continue;
            float elevation{};
            if(!map_sample(map,object.x,object.z,&elevation)||!add_anchor(a,z,object.x,elevation,object.z))return false;
        }
    }else if(z.definition.kind==ZONE_TERRAIN||c.terrain.water_enabled){
        // Real terrain rain beds or wet-cell water geometry, including the
        // actual river beneath bridge decks. No listener-relative source.
        for(uint32_t cell=0;cell<map_cell_count(map);++cell){
            const bool wet=c.terrain.water_enabled&&terrain_cell_flooded(c.terrain,cell);
            if(z.definition.kind==ZONE_WATER&&!wet)continue;
            float x{},y{},pz{};
            if(!map_cell_center(map,cell,&x,&pz))return false;
            if(wet)y=c.terrain.water_level;
            else if(!map_sample(map,x,pz,&y))return false;
            if(!add_anchor(a,z,x,y,pz))return false;
        }
    }
    for(uint32_t i=0;i<z.definition.max_sources;++i){
        z.slots[i].anchor=UINT32_MAX;
        for(uint32_t j=0;j<z.layers;++j){
            auto &slot=a->emitters[z.first_emitter+z.layers*i+j];
            auto *source=static_cast<audio::AudioSource *>(ecs::ecs_get(a->world->ecs,slot.entity,a->ids.source));
            if(!source)return false;
            slot.reserved=true;slot.revision=1;
            const auto clip=j?z.night_clip:z.day_clip;
            *source={a->clips[clip].handle,0,0,z.definition.reference_distance,z.definition.max_distance,z.definition.group,slot.revision,true,true,true};
            ++a->stats.emitted; // only the two persistent recordings per cluster slot
        }
    }
    return true;
}
bool update_zone(ClientAudio *a,Zone &z,const scene::Vec3 &listener,float night,float rain,float wind,double seconds){
    const auto &def=z.definition;const uint32_t count=def.max_sources;
    const float factor=float(1-exp(-seconds/def.smooth_seconds));
    const uint32_t anchors=z.columns*z.rows;
    // Closest actual occupied clusters, with stable index tie break. Slots
    // retain their role while selected; departing voices fade completely
    // before being reassigned, never restart their recording.
    for(uint32_t i=0;i<count;++i){
        uint32_t chosen=UINT32_MAX;double best=INFINITY;
        for(uint32_t k=0;k<anchors;++k){
            const auto &anchor=z.anchors[k];if(!anchor.count)continue;
            bool used=false;for(uint32_t j=0;j<i;++j)used|=z.desired[j]==k;
            if(used)continue;
            const double dx=anchor.x/anchor.count-listener.x,dz=anchor.z/anchor.count-listener.z;
            const double d=dx*dx+dz*dz;
            if(d<best){best=d;chosen=k;}
        }
        z.desired[i]=chosen;
    }
    for(uint32_t i=0;i<count;++i){
        auto &slot=z.slots[i];slot.selected=false;slot.reassigned=false;
        if(slot.anchor==UINT32_MAX)continue;
        for(uint32_t j=0;j<count;++j)if(z.desired[j]==slot.anchor){
            slot.selected=true;z.desired[j]=UINT32_MAX;break;
        }
        if(!slot.selected){
            slot.fade*=1-factor;
            if(slot.fade<.005f){slot.fade=0;slot.anchor=UINT32_MAX;}
        }
    }
    for(uint32_t i=0;i<count;++i){
        auto &slot=z.slots[i];
        if(slot.anchor==UINT32_MAX){
            for(uint32_t j=0;j<count;++j)if(z.desired[j]!=UINT32_MAX){
                slot.anchor=z.desired[j];z.desired[j]=UINT32_MAX;slot.selected=true;slot.reassigned=true;break;
            }
        }
        if(slot.selected)slot.fade+=(1-slot.fade)*factor;
        scene::Vec3 pos{};
        if(slot.anchor!=UINT32_MAX){
            const auto &anchor=z.anchors[slot.anchor];
            if(anchor.count)pos={float(anchor.x/anchor.count),float(anchor.y/anchor.count)+def.height_m,float(anchor.z/anchor.count)};
        }
        const float intensity=def.driver==ZONE_RAIN?rain:def.driver==ZONE_WIND?wind:1;
        const float weather=(1-rain*def.rain_mask)*(1+wind*def.wind_boost)*intensity;
        const float gains[]{def.day_gain*(1-night)*weather*slot.fade,def.night_gain*night*weather*slot.fade};
        for(uint32_t j=0;j<z.layers;++j){
            auto &emitter=a->emitters[z.first_emitter+z.layers*i+j];
            auto *source=static_cast<audio::AudioSource *>(ecs::ecs_get(a->world->ecs,emitter.entity,a->ids.source));
            auto *tr=static_cast<scene::Transform *>(ecs::ecs_get(a->world->ecs,emitter.entity,a->world->scene.local));
            if(!source||!tr)return false;
            // Do not move an old depleted source to the origin while fading.
            if(slot.anchor!=UINT32_MAX&&z.anchors[slot.anchor].count)tr->translation=pos;
            const float target=fminf(1,z.layers==1?gains[0]+gains[1]:gains[j]);
            if(slot.reassigned)source->volume=0;
            source->volume+=(target-source->volume)*factor;
            if(slot.anchor==UINT32_MAX)source->volume=0;
            if(def.driver==ZONE_RAIN)a->stats.recorded_rain_gain+=source->volume;
            else if(def.driver==ZONE_WIND)a->stats.recorded_wind_gain+=source->volume;
            else if(def.kind==ZONE_WATER)a->stats.recorded_water_gain+=source->volume;
            else a->stats.environment_gain[j]+=source->volume;
        }
    }
    return true;
}
void retire_object(ClientAudio *a,uint32_t deposit){
    if(!a->economy||deposit>=a->economy->deposit_count)return;
    const uint32_t index=a->economy->deposits[deposit].object_index;
    const auto &content=*a->world->content;
    if(index>=content.object_count)return;
    const auto &object=content.objects[index];
    float elevation{};if(!map_sample(a->world->map,object.x,object.z,&elevation))return;
    for(uint32_t i=0;i<a->zone_count;++i){
        auto &z=a->zones[i];if(!bound_mesh(z,object.mesh))continue;
        const uint32_t k=anchor_index(a,z,object.x,object.z);if(k==UINT32_MAX)continue;
        auto &anchor=z.anchors[k];if(!anchor.count)continue;
        anchor.x-=object.x;anchor.y-=elevation;anchor.z-=object.z;--anchor.count;
        if(!anchor.count)anchor={};
    }
}
} // namespace
bool client_audio_load(ClientAudio **out,assets::AssetServer *server,const char *config){
    if(!out||*out||!server||!config)return false;
    auto *a=static_cast<ClientAudio *>(calloc(1,sizeof(ClientAudio)));if(!a)return false;*out=a;a->assets=server;
    if(assets::asset_register(server,{decode,nullptr,nullptr,nullptr,&tag},&a->definition_type)!=assets::ASSET_OK||
       !request(server,a->definition_type,config,&a->definition_handle))return false;
    const auto *d=static_cast<const Definition *>(assets::asset_get(server,a->definition_handle,a->definition_type));
    if(!d)return false;
    a->event_count=d->event_count;a->voices=d->max_voices;a->stride=d->stride_m;a->zone_count=d->zone_count;
    a->sample_rate=d->sample_rate;a->scratch_frames=d->scratch_frames;a->group_count=d->group_count+1;
    a->groups=static_cast<GroupState *>(calloc(a->group_count,sizeof(GroupState)));
    if(!a->groups)return false;
    a->groups[0].def.gain=1;a->groups[0].def.max_voices=a->voices;strcpy(a->groups[0].def.id,"default");
    for(uint32_t i=0;i<a->group_count;++i)a->groups[i].min_scale=1;
    for(uint32_t i=0;i<d->group_count;++i)a->groups[i+1].def=d->groups[i];
    for(uint32_t i=0;i<d->event_count;++i)a->clip_count+=d->events[i].count;
    a->clip_count+=2*d->zone_count;
    a->zones=static_cast<Zone *>(calloc(a->zone_count,sizeof(Zone)));
    a->events=static_cast<LoadedEvent *>(calloc(a->event_count,sizeof(LoadedEvent)));
    a->clips=static_cast<LoadedClip *>(calloc(a->clip_count,sizeof(LoadedClip)));
    a->mix=static_cast<float *>(malloc(size_t(2)*a->scratch_frames*sizeof(float)));
    if(!a->events||!a->clips||!a->mix||!a->zones)return false;
    const float master=d->master;
    const size_t budget=size_t(d->pcm_budget_mib)*1024*1024;
    uint32_t first=0;
    for(uint32_t i=0;i<d->event_count;++i){
        const auto &src=d->events[i];auto &dst=a->events[i];
        memcpy(dst.key,src.key,sizeof(dst.key));dst.event=src.event;dst.gain=src.gain;
        dst.reference_distance=src.reference_distance;dst.max_distance=src.max_distance;dst.group=src.group;
        dst.resource=any_resource;dst.first=first;dst.count=src.count;
        for(uint32_t j=0;j<src.count;++j){
            memcpy(a->clips[first].path,src.clips[j].path,sizeof(LoadedClip::path));
            a->clips[first++].gain=src.clips[j].gain;
        }
    }
    for(uint32_t i=0;i<d->zone_count;++i){
        auto &z=a->zones[i];z.definition=d->zones[i];z.definition.meshes=nullptr;
        if(z.definition.mesh_count){
            z.meshes=static_cast<PathDef *>(malloc(size_t(z.definition.mesh_count)*sizeof(PathDef)));
            if(!z.meshes)return false;
            memcpy(z.meshes,d->zones[i].meshes,size_t(z.definition.mesh_count)*sizeof(PathDef));
            z.definition.meshes=z.meshes;
        }
        z.layers=strcmp(z.definition.day_clip,z.definition.night_clip)?2u:1u;
        z.first_emitter=a->persistent;a->persistent+=z.layers*z.definition.max_sources;
        z.day_clip=first;a->clips[first].gain=1;memcpy(a->clips[first++].path,z.definition.day_clip,sizeof(LoadedClip::path));
        z.night_clip=first;a->clips[first].gain=1;memcpy(a->clips[first++].path,z.definition.night_clip,sizeof(LoadedClip::path));
    }
    // No borrowed asset pointer survives registry mutation/pump.
    d=nullptr;
    a->mixer=audio::audio_create({a->sample_rate,a->clip_count,a->voices,a->scratch_frames,budget,a->group_count});
    if(!a->mixer||!audio::audio_set_master_gain(a->mixer,master)||
       assets::asset_register(server,audio::wav_asset_loader(a->mixer),&a->clip_type)!=assets::ASSET_OK)return false;
    for(uint32_t i=0;i<a->group_count;++i){
        const auto &g=a->groups[i].def;
        if(!audio::audio_set_bus_gain(a->mixer,i,g.gain)||
           (g.budget>0&&!audio::audio_set_bus_peak_budget(a->mixer,i,g.budget,g.release_seconds)))return false;
    }
    for(uint32_t i=0;i<a->clip_count;++i)if(!request(server,a->clip_type,a->clips[i].path,&a->clips[i].handle)){
        fprintf(stderr,"Audio asset unavailable: %s\n",a->clips[i].path);return false;
    }
    return true;
}
uint32_t client_audio_entity_capacity(const ClientAudio *a){return a?a->voices:0;}
bool client_audio_attach(ClientAudio *a,World *world,Logistics *log,ecs::EcsEntity camera,bool device,const EconomyDefinitions *economy){
    if(!a||!world||!world->ecs||!log||a->world||!a->mixer||!camera.generation)return false;
    a->world=world;a->logistics=log;a->listener=camera;a->economy=economy;
    for(uint32_t i=0;i<a->event_count;++i)if(a->events[i].key[0]&&
       !content_find_resource(*world->content,a->events[i].key,&a->events[i].resource)){
        fprintf(stderr,"Audio resource unknown: %s\n",a->events[i].key);return false;
    }
    a->actors=static_cast<ActorAudio *>(calloc(world->max_entities,sizeof(ActorAudio)));
    a->depletion_generations=static_cast<uint32_t *>(calloc(world->max_entities,sizeof(uint32_t)));
    a->emitters=static_cast<Emitter *>(calloc(a->voices,sizeof(Emitter)));
    if(!a->actors||!a->depletion_generations||!a->emitters||!build_surface(a)||
       audio::audio_register_components(world->ecs,world->scene,&a->ids)!=ecs::ECS_OK||
       ecs::ecs_add(world->ecs,camera,a->ids.listener,nullptr)!=ecs::ECS_OK)return false;
    a->system=audio::audio_system_create(world->ecs,a->mixer,a->ids,a->voices,a->assets,a->clip_type);
    if(!a->system)return false;
    for(uint32_t i=0;i<a->voices;++i)
        if(ecs::ecs_spawn(world->ecs,{&a->ids.source,1},&a->emitters[i].entity)!=ecs::ECS_OK)return false;
    if(device){a->stats.device=audio::audio_open_device(a->mixer);if(!a->stats.device)fprintf(stderr,"Audio device unavailable; silent mixer active.\n");}
    for(uint32_t i=0;i<a->zone_count;++i)if(!create_zone(a,a->zones[i]))return false;
    return client_audio_environment(a,0,0,0,0);
}
bool client_audio_tick(ClientAudio *a,uint64_t dt,AudioAudible audible,void *context,bool motion_steps){
    if(!a||!a->world||!a->system||!dt)return false;
    auto *w=a->world;const uint64_t tick=logistics_tick_id(a->logistics);
    const ecs::EcsComponent types[]{w->scene.local,w->actor};ecs::EcsQuery query{};
    if(ecs::ecs_query_begin(w->ecs,{types,2},{},&query)!=ecs::ECS_OK)return false;
    ecs::EcsBatch batch{};ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t as{},ts{};
        const auto *units=static_cast<const Actor *>(ecs::ecs_batch_column(&batch,w->actor,&as));
        const auto *positions=static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch,w->scene.local,&ts));
        if(!units||!positions||as!=sizeof(Actor)||ts!=sizeof(scene::Transform))return false;
        for(uint32_t i=0;i<batch.count;++i){
            const auto entity=batch.entities[i];if(entity.index>=w->max_entities||units[i].definition>=w->content->actor_count)return false;
            auto &state=a->actors[entity.index];const auto pos=positions[i].translation;
            const bool fresh=state.generation!=entity.generation;
            if(fresh){state={};state.generation=entity.generation;state.position=pos;}
            const bool heard=units[i].hp>0&&(!audible||audible(context,pos.x,pos.z));
            if(state.motion_tick!=tick){
                const double moved=hypot(double(pos.x)-state.position.x,double(pos.z)-state.position.z);
                const double max_step=double(w->content->actors[units[i].definition].speed)*double(dt)*1e-9;
                state.pending_distance=moved>0&&moved<=max_step+1e-4?moved:0;
                if(motion_steps&&state.pending_distance>0){
                    state.stride+=state.pending_distance;
                    if(state.stride>=a->stride){
                        state.stride=fmod(state.stride,a->stride);
                        if(heard&&!footfall(a,entity,state,pos))return false;
                    }
                }else if(moved>max_step+1e-4)state.stride=0;
                if(motion_steps){state.footfall_tick=tick;state.pending_distance=0;}
                state.position=pos;
                state.motion_tick=tick;
            }
            LogisticsTask task{};
            if(!tick||state.commit_tick==tick||!logistics_task(a->logistics,entity,&task)||
               task.resource>=w->content->resource_count||task.commit.tick!=tick||
               !task.commit.amount||task.commit.kind==LOGISTICS_COMMIT_NONE)continue;
            state.commit_tick=tick;
            Event event=EVENT_COUNT;
            if(task.commit.kind==LOGISTICS_COMMIT_EXTRACT)event=EXTRACT;
            else if(task.commit.kind==LOGISTICS_COMMIT_PICKUP)event=PICKUP;
            else if(task.commit.kind==LOGISTICS_COMMIT_DROP)event=DROP;
            if(event==EVENT_COUNT)return false;
            if(heard){
                if(event==EXTRACT)++a->stats.extractions;
                if(event==PICKUP)++a->stats.pickups;
                if(event==DROP)++a->stats.drops;
                const auto *source=event==EXTRACT?transform(a,task.deposit):nullptr;
                if(!emit(a,event,task.resource,source?source->translation:pos,variation(entity.index,++state.serial)))return false;
            }
            if(task.commit.depleted&&event==EXTRACT&&task.deposit.index<w->max_entities&&
               a->depletion_generations[task.deposit.index]!=task.deposit.generation){
                a->depletion_generations[task.deposit.index]=task.deposit.generation;
                retire_object(a,task.deposit_index);
                if(heard){
                    const auto *source=transform(a,task.deposit);++a->stats.depletions;
                    if(!emit(a,DEPLETED,task.resource,source?source->translation:pos,variation(entity.index,++state.serial)))return false;
                }
            }
        }
    }
    return status==ecs::ECS_END;
}
bool client_audio_footfalls(ClientAudio *a,AudioFootfallProbe probe,void *probe_context,AudioAudible audible,void *context){
    if(!a||!a->world||!probe)return false;
    auto *w=a->world;const uint64_t tick=logistics_tick_id(a->logistics);
    if(!tick)return true;
    const ecs::EcsComponent types[]{w->scene.local,w->actor};ecs::EcsQuery query{};
    if(ecs::ecs_query_begin(w->ecs,{types,2},{},&query)!=ecs::ECS_OK)return false;
    ecs::EcsBatch batch{};ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t as{},ts{};
        const auto *actors=static_cast<const Actor *>(ecs::ecs_batch_column(&batch,w->actor,&as));
        const auto *positions=static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch,w->scene.local,&ts));
        if(!actors||!positions||as!=sizeof(Actor)||ts!=sizeof(scene::Transform))return false;
        for(uint32_t i=0;i<batch.count;++i){
            const auto entity=batch.entities[i];if(entity.index>=w->max_entities)return false;
            auto &state=a->actors[entity.index];
            if(state.generation!=entity.generation||state.footfall_tick==tick)continue;
            state.footfall_tick=tick;
            const double moved=state.pending_distance;state.pending_distance=0;
            if(!(actors[i].hp>0)||!(moved>0))continue;
            uint32_t steps{};
            if(!probe(probe_context,entity,&steps)){
                state.stride+=moved;
                if(state.stride>=a->stride){
                    const double crossings=floor(state.stride/a->stride);
                    steps=crossings>=UINT32_MAX?UINT32_MAX:uint32_t(crossings);
                    state.stride=fmod(state.stride,a->stride);
                }
            }
            const auto pos=positions[i].translation;
            if(!steps||(audible&&!audible(context,pos.x,pos.z)))continue;
            // Normal fixed ticks cross at most one marker. A deliberately
            // large tick can cross many; do not generate unbounded voices.
            const uint32_t capacity=a->voices-a->persistent;
            const uint32_t play=steps<capacity?steps:capacity;
            a->stats.dropped+=steps-play;
            for(uint32_t j=0;j<play;++j)if(!footfall(a,entity,state,pos))return false;
        }
    }
    return status==ecs::ECS_END;
}
bool client_audio_environment(ClientAudio *a,float night,float rain,float wind,double seconds){
    if(!a||!a->world||!isfinite(night)||!isfinite(rain)||!isfinite(wind)||!isfinite(seconds)||
       night<0||night>1||rain<0||rain>1||wind<0||wind>1||seconds<0)return false;
    const auto *listener=transform(a,a->listener);if(!listener)return false;
    a->stats.environment_gain[0]=a->stats.environment_gain[1]=0;
    a->stats.recorded_rain_gain=a->stats.recorded_wind_gain=a->stats.recorded_water_gain=0;
    for(uint32_t i=0;i<a->zone_count;++i)
        if(!update_zone(a,a->zones[i],listener->translation,night,rain,wind,seconds))return false;
    return true;
}
bool client_audio_frame(ClientAudio *a,double seconds){
    if(!a||!a->system||!isfinite(seconds)||seconds<0)return false;
    if(!audio::audio_system_update(a->system,a->listener))return false;
    if(!a->stats.device){
        // Offline progress uses fixed scratch, bounded at one real second.
        a->mix_fraction+=fmin(seconds,1.)*a->sample_rate;
        size_t frames=size_t(a->mix_fraction);a->mix_fraction-=frames;
        const size_t count=frames;double energy=0;
        while(frames){const size_t n=frames>a->scratch_frames?a->scratch_frames:frames;
            if(!audio::audio_mix(a->mixer,a->mix,n))return false;
            if(a->capture&&!a->capture(a->capture_context,a->mix,n))return false;
            for(uint32_t bus=0;bus<a->group_count;++bus){
                audio::AudioBusMixStats measured{};
                if(!audio::audio_bus_mix_stats(a->mixer,bus,&measured))return false;
                auto &group=a->groups[bus];
                group.max_peak=fmaxf(group.max_peak,measured.predicted_peak);
                group.min_scale=fminf(group.min_scale,measured.scale);
                if(measured.voices>group.max_voices)group.max_voices=measured.voices;
            }
            for(size_t i=0;i<2*n;++i){
                if(!isfinite(a->mix[i]))return false;
                a->stats.mixed_peak=fmaxf(a->stats.mixed_peak,fabsf(a->mix[i]));
                energy+=double(a->mix[i])*a->mix[i];
            }
            a->stats.mixed_frames+=n;frames-=n;
        }
        if(count)a->stats.frame_rms=float(sqrt(energy/(2*count)));
        audio::AudioMixStats mix_stats{};
        if(!audio::audio_mix_stats(a->mixer,&mix_stats))return false;
        a->stats.preclip_peak=mix_stats.preclip_peak;a->stats.clipped_samples=mix_stats.clipped_samples;
    }
    a->stats.playing=audio::audio_system_stats(a->system).playing;
    return true;
}
bool client_audio_capture(ClientAudio *a,AudioPcmSink sink,void *context){
    if(!a||!a->system||a->stats.device)return false;
    a->capture=sink;a->capture_context=context;return true;
}
uint32_t client_audio_sample_rate(const ClientAudio *a){return a?a->sample_rate:0;}
ClientAudioStats client_audio_stats(const ClientAudio *a){return a?a->stats:ClientAudioStats{};}
uint32_t client_audio_group_count(const ClientAudio *a){return a?a->group_count:0;}
bool client_audio_group_stats(const ClientAudio *a,uint32_t index,ClientAudioGroupStats *out){
    if(!a||!out||index>=a->group_count)return false;
    const auto &g=a->groups[index];*out={};
    memcpy(out->id,g.def.id,sizeof(out->id));out->peak_bound=g.max_peak;out->min_scale=g.min_scale;
    out->max_voices=g.max_voices;out->limited=g.limited;return true;
}

void client_audio_detach(ClientAudio *a){
    if(!a)return;
    audio::audio_system_destroy(a->system);a->system=nullptr;
    if(a->mixer)audio::audio_close_device(a->mixer);
    a->stats.device=false;a->world=nullptr;a->logistics=nullptr;
}
void client_audio_destroy(ClientAudio *a){
    if(!a)return;
    audio::audio_destroy(a->mixer);
    for(uint32_t i=0;a->zones&&i<a->zone_count;++i){
        free(a->zones[i].meshes);free(a->zones[i].anchors);free(a->zones[i].slots);free(a->zones[i].desired);
    }
    free(a->groups);free(a->zones);free(a->events);free(a->clips);free(a->emitters);free(a->actors);free(a->depletion_generations);free(a->surface);free(a->mix);free(a);
}
} // namespace veingine::examples::veinbash
