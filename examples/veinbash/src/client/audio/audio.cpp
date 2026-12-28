#include "simulation/match/match.hpp"
#include "client/audio/audio.hpp"
#include "client/assets/startup.hpp"
#include "client/audio/definition.hpp"
#include "content/content.hpp"
#include "simulation/world/path_cells.hpp"
#include "veingine/audio/asset.hpp"

#include "veingine/audio/device.hpp"
#include "veingine/audio/system.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <SDL3/SDL.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using namespace audio_detail;
struct GroupState {GroupDef def;float max_peak,min_scale;uint32_t max_voices;uint64_t limited;};
constexpr uint32_t any_resource=UINT32_MAX;
struct LoadedEvent {
    char key[64];
    Event event;
    float gain,reference_distance,max_distance;
    uint32_t resource,first,count,group;
};
struct LoadedClip { assets::AssetHandle handle;float gain; };
struct ActorAudio {
    uint32_t generation,serial;
    scene::Vec3 position;
    double stride,pending_distance;
    uint64_t commit_tick,footfall_tick,motion_tick;
};
struct Emitter { ecs::EcsEntity entity; uint32_t revision; bool reserved; };
struct Anchor { double x,y,z;uint32_t count; };
struct ZoneSlot {uint32_t anchor;float fade;bool selected;};
struct Zone {
    ZoneDef definition;
    Anchor *anchors;
    ZoneSlot *slots;
    uint32_t *desired;double *distances;
    scene::Vec3 last_listener;bool selection_valid;
    uint32_t columns,rows,first_emitter,day_clip,night_clip,layers;
    float group_m,climate[2];
};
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
    const World *world;
    const Logistics *logistics;
    ecs::EcsWorld *presentation;
    scene::SceneComponents presentation_scene;
    scene::Vec3 *object_anchors;
    bool listener_bound;
    ecs::EcsEntity listener;
    LoadedEvent *events;
    LoadedClip *clips;
    uint32_t event_count,clip_count,voices,sample_rate,scratch_frames;
    float stride,authored_master;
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
        const auto *source=static_cast<const audio::AudioSource *>(ecs::ecs_get_const(a->presentation,slot.entity,a->ids.source));
        const auto *state=static_cast<const audio::AudioPlayback *>(ecs::ecs_get_const(a->presentation,slot.entity,a->ids.playback));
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
    auto *source=static_cast<audio::AudioSource *>(ecs::ecs_get(a->presentation,slot.entity,a->ids.source));
    auto *transform=static_cast<scene::Transform *>(ecs::ecs_get(a->presentation,slot.entity,a->presentation_scene.local));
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
    for(uint32_t i=0;i<z.definition.mesh_count;++i)if(!strcmp(mesh,z.definition.meshes[i].path))return true;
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
    if(size_t(z.definition.max_sources)>SIZE_MAX/sizeof(double))return false;
    z.distances=static_cast<double *>(malloc(size_t(z.definition.max_sources)*sizeof(double)));
    if(!z.anchors||!z.slots||!z.desired||!z.distances)return false;
    if(z.definition.kind==ZONE_OBJECTS){
        for(uint32_t i=0;i<c.object_count;++i){
            const auto &object=c.objects[i];if(!bound_mesh(z,map_object_mesh(c,object)))continue;
            if(object.resource){
                const auto e=world_map_object(*a->world,i);uint64_t quantity{};
                if(!inventory_deposit_remaining(logistics_inventory(const_cast<Logistics *>(a->logistics)),e,&quantity))return false;
                if(!quantity){if(e.index>=a->world->max_entities)return false;a->depletion_generations[e.index]=e.generation;continue;}
            }
            const auto &position=a->object_anchors[i];
            if(!add_anchor(a,z,position.x,position.y,position.z))return false;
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
            auto *source=static_cast<audio::AudioSource *>(ecs::ecs_get(a->presentation,slot.entity,a->ids.source));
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
    const float intensity=def.driver==ZONE_RAIN?rain:def.driver==ZONE_WIND?wind:1;
    const float weather=(1-rain*def.rain_mask)*(1+wind*def.wind_boost)*intensity;
    const float climate[]{def.day_gain*(1-night)*weather,def.night_gain*night*weather};
    // A listener move cannot restart the weather envelope. It is shared by
    // all local slots and independent of cluster membership.
    for(uint32_t j=0;j<2;++j)z.climate[j]+=(climate[j]-z.climate[j])*factor;
    if(!z.selection_valid||listener.x!=z.last_listener.x||listener.y!=z.last_listener.y||listener.z!=z.last_listener.z){
        z.last_listener=listener;z.selection_valid=true;++a->stats.zone_searches;
        // Evaluate each occupied cluster exactly once. A sorted bounded nearest
        // list keeps ties in original stable anchor-index order; no heap or
        // allocation in frame path. Stationary listener and unchanged sources
        // reuse the assigned slots while climate continues smoothing below.
        for(uint32_t i=0;i<count;++i){z.desired[i]=UINT32_MAX;z.distances[i]=INFINITY;}
        const uint32_t anchors=z.columns*z.rows;
        for(uint32_t k=0;k<anchors;++k){
            const auto &anchor=z.anchors[k];if(!anchor.count)continue;
            const double dx=anchor.x/anchor.count-listener.x,dz=anchor.z/anchor.count-listener.z;
            const double dy=anchor.y/anchor.count+def.height_m-listener.y;
            const double d=dx*dx+dy*dy+dz*dz;++a->stats.zone_distance_tests;
            if(!(d<z.distances[count-1]))continue;
            uint32_t i=count-1;
            while(i&&d<z.distances[i-1]){z.distances[i]=z.distances[i-1];z.desired[i]=z.desired[i-1];--i;}
            z.distances[i]=d;z.desired[i]=k;
        }
        for(uint32_t i=0;i<count;++i){
            auto &slot=z.slots[i];slot.selected=false;
            if(slot.anchor==UINT32_MAX)continue;
            for(uint32_t j=0;j<count;++j)if(z.desired[j]==slot.anchor){
                slot.selected=true;z.desired[j]=UINT32_MAX;break;
            }
        }
        for(uint32_t i=0;i<count;++i){
            auto &slot=z.slots[i];if(slot.selected)continue;
            // Reuse a departing voice immediately, preserving recorded phase.
            for(uint32_t j=0;j<count;++j)if(z.desired[j]!=UINT32_MAX){
                slot.anchor=z.desired[j];z.desired[j]=UINT32_MAX;slot.selected=true;break;
            }
        }
    }
    for(uint32_t i=0;i<count;++i){
        auto &slot=z.slots[i];
        if(slot.selected)slot.fade=1;
        else if(slot.anchor!=UINT32_MAX){
            // Only a genuinely removed source without any replacement (e.g.
            // the last tree cut down) fades over the landscape envelope.
            slot.fade*=1-factor;
            if(slot.fade<.005f){slot.fade=0;slot.anchor=UINT32_MAX;}
        }
        scene::Vec3 pos{};
        if(slot.anchor!=UINT32_MAX){
            const auto &anchor=z.anchors[slot.anchor];
            if(anchor.count)pos={float(anchor.x/anchor.count),float(anchor.y/anchor.count)+def.height_m,float(anchor.z/anchor.count)};
        }
        const float gains[]{z.climate[0]*slot.fade,z.climate[1]*slot.fade};
        for(uint32_t j=0;j<z.layers;++j){
            auto &emitter=a->emitters[z.first_emitter+z.layers*i+j];
            auto *source=static_cast<audio::AudioSource *>(ecs::ecs_get(a->presentation,emitter.entity,a->ids.source));
            auto *tr=static_cast<scene::Transform *>(ecs::ecs_get(a->presentation,emitter.entity,a->presentation_scene.local));
            if(!source||!tr)return false;
            // Do not move an old depleted source to the origin while fading.
            if(slot.anchor!=UINT32_MAX&&z.anchors[slot.anchor].count)tr->translation=pos;
            const float target=fminf(1,z.layers==1?gains[0]+gains[1]:gains[j]);
            // The mixer ramps positional coefficients over a short PCM
            // interval; do not apply a second multi-second volume fade.
            source->volume=slot.anchor!=UINT32_MAX?target:0;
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
    const auto &position=a->object_anchors[index];
    for(uint32_t i=0;i<a->zone_count;++i){
        auto &z=a->zones[i];if(!bound_mesh(z,map_object_mesh(*a->world->content,object)))continue;
        const uint32_t k=anchor_index(a,z,position.x,position.z);if(k==UINT32_MAX)continue;
        auto &anchor=z.anchors[k];if(!anchor.count)continue;
        anchor.x-=position.x;anchor.y-=position.y;anchor.z-=position.z;--anchor.count;z.selection_valid=false;
        if(!anchor.count)anchor={};
    }
}
} // namespace
bool client_audio_load(ClientAudio **out,assets::AssetServer *server,const char *config){
    if(!out||*out||!server||!config)return false;
    auto *a=static_cast<ClientAudio *>(calloc(1,sizeof(ClientAudio)));if(!a)return false;*out=a;a->assets=server;
    if(assets::asset_register(server,definition_loader(),&a->definition_type)!=assets::ASSET_OK||
       !request_ready(server,a->definition_type,config,&a->definition_handle))return false;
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
    const float master=d->master;a->authored_master=master;
    const uint32_t ramp_frames=(a->sample_rate*d->gain_ramp_ms+999)/1000;
    const size_t budget=size_t(d->pcm_budget_mib)*1024*1024;
    auto *paths=static_cast<PathDef *>(calloc(a->clip_count,sizeof(PathDef)));
    if(!paths)return false;
    uint32_t first=0;
    for(uint32_t i=0;i<d->event_count;++i){
        const auto &src=d->events[i];auto &dst=a->events[i];
        memcpy(dst.key,src.key,sizeof(dst.key));dst.event=src.event;dst.gain=src.gain;
        dst.reference_distance=src.reference_distance;dst.max_distance=src.max_distance;dst.group=src.group;
        dst.resource=any_resource;dst.first=first;dst.count=src.count;
        for(uint32_t j=0;j<src.count;++j){
            memcpy(paths[first].path,src.clips[j].path,sizeof(PathDef::path));
            a->clips[first++].gain=src.clips[j].gain;
        }
    }
    for(uint32_t i=0;i<d->zone_count;++i){
        auto &z=a->zones[i];z.definition=d->zones[i];z.definition.meshes=nullptr;
        if(z.definition.mesh_count){
            auto *meshes=static_cast<PathDef *>(malloc(size_t(z.definition.mesh_count)*sizeof(PathDef)));
            if(!meshes){free(paths);return false;}
            memcpy(meshes,d->zones[i].meshes,size_t(z.definition.mesh_count)*sizeof(PathDef));
            z.definition.meshes=meshes;
        }
        z.layers=strcmp(z.definition.day_clip,z.definition.night_clip)?2u:1u;
        z.first_emitter=a->persistent;a->persistent+=z.layers*z.definition.max_sources;
        z.day_clip=first;a->clips[first].gain=1;memcpy(paths[first++].path,z.definition.day_clip,sizeof(PathDef::path));
        z.night_clip=first;a->clips[first].gain=1;memcpy(paths[first++].path,z.definition.night_clip,sizeof(PathDef::path));
    }
    // All runtime bindings are now owned. Reclaim the parsed definition and
    // discard startup-only clip paths after PCM handles are resolved.
    d=nullptr;
    bool ok=assets::asset_release(server,a->definition_handle)==assets::ASSET_OK;
    a->definition_handle={};
    if(ok)a->mixer=audio::audio_create({a->sample_rate,a->clip_count,a->voices,a->scratch_frames,budget,a->group_count,ramp_frames});
    ok=ok&&a->mixer&&audio::audio_set_master_gain(a->mixer,master)&&
       assets::asset_register(server,audio::wav_asset_loader(a->mixer),&a->clip_type)==assets::ASSET_OK;
    for(uint32_t i=0;ok&&i<a->group_count;++i){
        const auto &g=a->groups[i].def;
        ok=audio::audio_set_bus_gain(a->mixer,i,g.gain)&&
           (g.budget<=0||audio::audio_set_bus_peak_budget(a->mixer,i,g.budget,g.release_seconds));
    }
    if(ok){
        auto *requests=static_cast<StartupAssetRequest *>(calloc(a->clip_count,sizeof(StartupAssetRequest)));
        ok=requests!=nullptr;
        if(ok){
            for(uint32_t i=0;i<a->clip_count;++i)requests[i]={a->clip_type,paths[i].path};
            // PCM decode retains the full source plus expanded samples until
            // owner finalization copies them into the mixer. Do not speculatively
            // stage more clips than actual decoders; one worker stays serial.
            ok=request_ready_group(server,requests,a->clip_count,startup_timeout_ms,assets::asset_worker_count(server));
            if(ok)for(uint32_t i=0;i<a->clip_count;++i)a->clips[i].handle=requests[i].handle;
        }
        free(requests);
    }
    free(paths);
    return ok;
}
bool client_audio_master_percent(ClientAudio *a,uint32_t percent){
    return a&&a->mixer&&percent<=100&&audio::audio_set_master_gain(a->mixer,a->authored_master*(float(percent)/100));
}
uint32_t client_audio_entity_capacity(const ClientAudio *a){return a?a->voices:0;}
bool client_audio_attach(ClientAudio *a,const World *world,const Logistics *log,
                         ecs::EcsWorld *presentation,const scene::SceneComponents &scene_ids,
                         ecs::EcsEntity camera,bool device,const EconomyDefinitions *economy){
    if(!a||!world||!world->ecs||!log||a->world||!a->mixer||!camera.generation||
       !presentation||presentation==world->ecs||!scene::scene_components_valid(presentation,scene_ids)||
       !ecs::ecs_get_const(presentation,camera,scene_ids.local))return false;
    a->world=world;a->logistics=log;a->listener=camera;a->economy=economy;
    a->presentation=presentation;a->presentation_scene=scene_ids;
    for(uint32_t i=0;i<a->event_count;++i)if(a->events[i].key[0]&&
       !content_find_resource(*world->content,a->events[i].key,&a->events[i].resource)){
        fprintf(stderr,"Audio resource unknown: %s\n",a->events[i].key);return false;
    }
    a->actors=static_cast<ActorAudio *>(calloc(world->max_entities,sizeof(ActorAudio)));
    a->depletion_generations=static_cast<uint32_t *>(calloc(world->max_entities,sizeof(uint32_t)));
    a->emitters=static_cast<Emitter *>(calloc(a->voices,sizeof(Emitter)));
    if(!a->actors||!a->depletion_generations||!a->emitters||!build_surface(a)||
       audio::audio_register_components(presentation,scene_ids,&a->ids)!=ecs::ECS_OK||
       ecs::ecs_add(presentation,camera,a->ids.listener,nullptr)!=ecs::ECS_OK)return false;
    a->listener_bound=true;
    a->system=audio::audio_system_create(presentation,a->mixer,a->ids,a->voices,a->assets,a->clip_type);
    if(!a->system)return false;
    for(uint32_t i=0;i<a->voices;++i)
        if(ecs::ecs_spawn(presentation,{&a->ids.source,1},&a->emitters[i].entity)!=ecs::ECS_OK)return false;
    const auto object_count=world->content->object_count;
    if(object_count&&size_t(object_count)>size_t(PTRDIFF_MAX)/sizeof(*a->object_anchors))return false;
    a->object_anchors=static_cast<scene::Vec3 *>(calloc(object_count,sizeof(*a->object_anchors)));
    if(object_count&&!a->object_anchors)return false;
    // Store the exact contributor once so depletion subtracts the same position,
    // even if its authoritative root transform subsequently changes.
    for(uint32_t i=0;i<object_count;++i){
        const auto *source=transform(a,world_map_object(*world,i));
        if(!source)return false;
        a->object_anchors[i]=source->translation;
    }
    if(device){a->stats.device=audio::audio_open_device(a->mixer);if(!a->stats.device)fprintf(stderr,"Audio device unavailable; silent mixer active.\n");}
    for(uint32_t i=0;i<a->zone_count;++i)if(!create_zone(a,a->zones[i]))return false;
    return client_audio_environment(a,0,0,0,0);
}
bool client_audio_tick(ClientAudio *a,uint64_t dt,AudioAudible audible,void *context,bool motion_steps,const MatchRuntime *match){
    if(!a||!a->world||!a->system||!dt)return false;
    auto *w=a->world;const uint64_t tick=logistics_tick_id(a->logistics);
    auto emit_commit=[&](ecs::EcsEntity entity,scene::Vec3 pos,bool heard){
        if(entity.index>=w->max_entities)return false;
        auto &state=a->actors[entity.index];
        if(state.generation!=entity.generation){state={};state.generation=entity.generation;state.position=pos;}
        LogisticsTask task{};
        if(!tick||state.commit_tick==tick||!match_observed_logistics(match,a->logistics,entity,&task)||
           task.resource>=w->content->resource_count||task.commit.tick!=tick||
           !task.commit.amount||task.commit.kind==LOGISTICS_COMMIT_NONE)return true;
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
        return true;
    };
    const ecs::EcsComponent types[]{w->scene.local,w->motion};ecs::EcsQuery query{};
    if(ecs::ecs_query_begin(w->ecs,{types,2},{&w->corpse,1},&query)!=ecs::ECS_OK)return false;
    ecs::EcsBatch batch{};ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t ts{};
        const auto *positions=static_cast<const scene::Transform *>(ecs::ecs_batch_column_const(&batch,w->scene.local,&ts));
        size_t hs{},ms{};const auto *health=static_cast<const Health *>(ecs::ecs_batch_column_const(&batch,w->health,&hs));
        const auto *motion=static_cast<const Motion *>(ecs::ecs_batch_column_const(&batch,w->motion,&ms));
        if(!positions||!motion||(health&&hs!=sizeof(Health))||ms!=sizeof(Motion)||ts!=sizeof(scene::Transform))return false;
        for(uint32_t i=0;i<batch.count;++i){
            const auto entity=batch.entities[i];if(entity.index>=w->max_entities)return false;
            auto &state=a->actors[entity.index];const auto pos=positions[i].translation;
            const bool fresh=state.generation!=entity.generation;
            if(fresh){state={};state.generation=entity.generation;state.position=pos;}
            const bool heard=(!health||health[i].hp>0)&&(!audible||audible(context,pos.x,pos.z));
            if(state.motion_tick!=tick){
                const double moved=hypot(double(pos.x)-state.position.x,double(pos.z)-state.position.z);
                const double max_step=double(motion[i].speed)*double(dt)*1e-9;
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
            if(!match&&!emit_commit(entity,pos,heard))return false;
        }
    }
    if(status!=ecs::ECS_END)return false;
    if(match){
        if(&match->world!=w)return false;
        // A committed physical extraction/drop remains an event if the
        // actor subsequently died in the same fixed interval.
        for(uint32_t i=0;i<match->frame_count;++i){
            const auto entity=match->frames[i].actor;
            const auto *pos=transform(a,entity);if(!pos)continue;
            if(!emit_commit(entity,pos->translation,!audible||audible(context,pos->translation.x,pos->translation.z)))return false;
        }
    }
    return true;
}
bool client_audio_footfalls(ClientAudio *a,AudioFootfallProbe probe,void *probe_context,AudioAudible audible,void *context){
    if(!a||!a->world||!probe)return false;
    auto *w=a->world;const uint64_t tick=logistics_tick_id(a->logistics);
    if(!tick)return true;
    const ecs::EcsComponent types[]{w->scene.local,w->motion};ecs::EcsQuery query{};
    if(ecs::ecs_query_begin(w->ecs,{types,2},{},&query)!=ecs::ECS_OK)return false;
    ecs::EcsBatch batch{};ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t ts{};
        const auto *positions=static_cast<const scene::Transform *>(ecs::ecs_batch_column_const(&batch,w->scene.local,&ts));
        if(!positions||ts!=sizeof(scene::Transform))return false;
        for(uint32_t i=0;i<batch.count;++i){
            const auto entity=batch.entities[i];if(entity.index>=w->max_entities)return false;
            auto &state=a->actors[entity.index];
            if(state.generation!=entity.generation||state.footfall_tick==tick)continue;
            state.footfall_tick=tick;
            const double moved=state.pending_distance;state.pending_distance=0;
            if(!world_alive(*w,entity)||!(moved>0))continue;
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
    const auto *listener=static_cast<const scene::Transform *>(
        ecs::ecs_get_const(a->presentation,a->listener,a->presentation_scene.local));
    if(!listener)return false;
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
    if(a->presentation){
        for(uint32_t i=0;a->emitters&&i<a->voices;++i)
            if(a->emitters[i].entity.generation)ecs::ecs_despawn(a->presentation,a->emitters[i].entity);
        if(a->listener_bound&&ecs::ecs_has(a->presentation,a->listener,a->ids.listener))
            ecs::ecs_remove(a->presentation,a->listener,a->ids.listener);
    }
    a->stats.device=false;a->world=nullptr;a->logistics=nullptr;a->presentation=nullptr;a->listener_bound=false;
}
void client_audio_destroy(ClientAudio *a){
    if(!a)return;
    audio::audio_destroy(a->mixer);
    for(uint32_t i=0;a->zones&&i<a->zone_count;++i){
        free(const_cast<PathDef *>(a->zones[i].definition.meshes));free(a->zones[i].anchors);free(a->zones[i].slots);free(a->zones[i].desired);free(a->zones[i].distances);
    }
    free(a->groups);free(a->zones);free(a->events);free(a->clips);free(a->emitters);free(a->actors);free(a->depletion_generations);free(a->object_anchors);free(a->surface);free(a->mix);free(a);
}
} // namespace veingine::examples::veinbash
