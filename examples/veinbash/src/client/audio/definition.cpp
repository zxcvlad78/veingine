#include "client/audio/definition.hpp"
#include "content/lua_read.hpp"
#include "veingine/script/native.hpp"
#include <stdio.h>

namespace veingine::examples::veinbash::audio_detail {
namespace {
using lua_read::require;
using lua_read::keys;
using lua_read::number;
using lua_read::integer;
constexpr const char *names[]{"footstep","footstep_path","footstep_ground","footstep_bridge","extract","pickup","drop","depleted"};
struct Parse {assets::AssetArena *arena;const assets::AssetInput *input;Definition *def;};
char tag;
bool present(lua_State *l,int t,const char *k){
    lua_read::field(l,t,k);const bool found=!lua_isnil(l,-1);lua_pop(l,1);return found;
}
uint32_t group(lua_State *l,int row,const Definition &d){
    lua_read::field(l,row,"group");
    if(lua_isnil(l,-1)){lua_pop(l,1);return 0;}
    char id[64]{};lua_read::string_at(l,-1,id,sizeof(id),"invalid audio string");lua_pop(l,1);
    for(uint32_t i=0;i<d.group_count;++i)if(!strcmp(d.groups[i].id,id))return i+1;
    require(l,false,"unknown audio group");return 0;
}
uint32_t array(lua_State *l,int t,const char *k){
    lua_read::field(l,t,k);require(l,lua_istable(l,-1),"expected audio array");
    const int list=lua_gettop(l);const size_t n=lua_objlen(l,list);
    require(l,n>0&&n<=1024,"audio array budget");
    return lua_read::dense_array(l,list,n);
}
template<typename T> T *allocate(lua_State *l,Parse &p,uint32_t n){
    auto *out=static_cast<T *>(assets::asset_allocate(p.arena,size_t(n)*sizeof(T),alignof(T)));
    require(l,out!=nullptr,"audio definition budget");memset(out,0,size_t(n)*sizeof(T));return out;
}
void parse(lua_State *l,void *opaque){
    auto &p=*static_cast<Parse *>(opaque);
    if(luaL_loadbufferx(l,reinterpret_cast<const char *>(p.input->bytes),p.input->size,"veinbash-audio","t"))lua_error(l);
    lua_call(l,0,1);const int t=lua_gettop(l);
    const char *const top[]{"version","sample_rate","max_voices","scratch_frames","pcm_budget_mib","master","stride_m","events","ambience","groups","gain_ramp_ms"};
    keys(l,t,top);require(l,integer(l,t,"version",1,1)==1,"version");
    auto *d=allocate<Definition>(l,p,1);p.def=d;
    d->sample_rate=integer(l,t,"sample_rate",8000,96000);
    d->max_voices=integer(l,t,"max_voices",1,128);
    d->scratch_frames=integer(l,t,"scratch_frames",64,8192);
    d->pcm_budget_mib=integer(l,t,"pcm_budget_mib",1,64);
    d->gain_ramp_ms=present(l,t,"gain_ramp_ms")?integer(l,t,"gain_ramp_ms",0,100):0;
    d->master=float(number(l,t,"master",0,1));d->stride_m=float(number(l,t,"stride_m",.1,3));
    if(present(l,t,"groups")){
        d->group_count=array(l,t,"groups");const int list=lua_gettop(l);
        require(l,d->group_count<=d->max_voices,"audio group budget");
        auto *groups=allocate<GroupDef>(l,p,d->group_count);d->groups=groups;
        for(uint32_t i=0;i<d->group_count;++i){
            lua_rawgeti(l,list,int(i+1));const int row=lua_gettop(l);
            const char *const fields[]{"id","gain","peak_budget","release_seconds","max_voices"};
            keys(l,row,fields);auto &g=groups[i];
            lua_read::field(l,row,"id");lua_read::string_at(l,-1,g.id,sizeof(g.id),"invalid audio string");lua_pop(l,1);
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
        lua_read::field(l,row,"event");lua_read::string_at(l,-1,name,sizeof(name),"invalid audio string");lua_pop(l,1);
        uint32_t id=0;while(id<EVENT_COUNT&&strcmp(name,names[id]))++id;
        require(l,id<EVENT_COUNT,"unknown audio event");e.event=Event(id);
        lua_read::field(l,row,"key");if(!lua_isnil(l,-1))lua_read::string_at(l,-1,e.key,sizeof(e.key),"invalid audio string");lua_pop(l,1);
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
                lua_read::field(l,item,"path");lua_read::string_at(l,-1,clip.path,sizeof(clip.path),"invalid audio string");lua_pop(l,1);
                clip.gain=float(number(l,item,"gain",0,1));
            }else lua_read::string_at(l,item,clip.path,sizeof(clip.path),"invalid audio string");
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
        lua_read::field(l,row,"kind");lua_read::string_at(l,-1,kind,sizeof(kind),"invalid audio string");lua_pop(l,1);
        require(l,!strcmp(kind,"objects")||!strcmp(kind,"water")||!strcmp(kind,"terrain"),"ambience geometry kind");
        z.kind=!strcmp(kind,"objects")?ZONE_OBJECTS:!strcmp(kind,"water")?ZONE_WATER:ZONE_TERRAIN;
        lua_read::field(l,row,"driver");lua_read::string_at(l,-1,kind,sizeof(kind),"invalid audio string");lua_pop(l,1);
        require(l,!strcmp(kind,"normal")||!strcmp(kind,"rain")||!strcmp(kind,"wind"),"ambience driver");
        z.driver=!strcmp(kind,"normal")?ZONE_NORMAL:!strcmp(kind,"rain")?ZONE_RAIN:ZONE_WIND;
        if(z.kind==ZONE_OBJECTS){
            z.mesh_count=array(l,row,"meshes");auto *meshes=allocate<PathDef>(l,p,z.mesh_count);z.meshes=meshes;
            for(uint32_t j=0;j<z.mesh_count;++j){
                lua_rawgeti(l,-1,int(j+1));lua_read::string_at(l,-1,meshes[j].path,sizeof(meshes[j].path),"invalid audio string");lua_pop(l,1);
                for(uint32_t k=0;k<j;++k)require(l,strcmp(meshes[k].path,meshes[j].path),"duplicate ambience mesh");
            }
            lua_pop(l,1);
        }else{lua_read::field(l,row,"meshes");require(l,lua_isnil(l,-1),"water zone has no mesh binding");lua_pop(l,1);}
        lua_read::field(l,row,"day_clip");lua_read::string_at(l,-1,z.day_clip,sizeof(z.day_clip),"invalid audio string");lua_pop(l,1);
        lua_read::field(l,row,"night_clip");lua_read::string_at(l,-1,z.night_clip,sizeof(z.night_clip),"invalid audio string");lua_pop(l,1);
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
} // namespace
assets::AssetLoader definition_loader() { return {decode,nullptr,nullptr,nullptr,&tag}; }
} // namespace veingine::examples::veinbash::audio_detail
