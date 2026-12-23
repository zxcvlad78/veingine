#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::examples::veinbash::audio_detail {
enum Event : uint8_t { FOOTSTEP,FOOTSTEP_PATH,FOOTSTEP_GROUND,FOOTSTEP_BRIDGE,EXTRACT,PICKUP,DROP,DEPLETED,EVENT_COUNT };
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
struct ClipDef { char path[256];float gain; };
struct GroupDef {char id[64];float gain,budget,release_seconds;uint32_t max_voices;};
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
    uint32_t gain_ramp_ms;
    const EventDef *events;
    const ZoneDef *zones;
    uint32_t zone_count,group_count;
    const GroupDef *groups;
};
assets::AssetLoader definition_loader();
} // namespace veingine::examples::veinbash::audio_detail
