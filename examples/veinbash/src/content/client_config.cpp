#include "content/client_config.hpp"
#include "content/lua_read.hpp"
#include <float.h>
#include "veingine/script/native.hpp"
#include <math.h>
#include <limits.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
namespace veingine::examples::veinbash {
namespace {
using lua_read::require;
using lua_read::integer;
using lua_read::max_array_size;
using lua_read::string;
using lua_read::array;
using lua_read::rgb;
constexpr size_t source_limit = 64 * 1024;
struct Parse {
    assets::AssetArena *arena;
    ClientConfig *out;
    bool assigned;
};
void parse_hud_art(lua_State *l,Parse &p,HudArt &art){
    lua_read::field(l,1,"hud_art");require(l,lua_istable(l,-1),"HUD art");
    const int t=lua_gettop(l);
    string(l,t,"atlas",art.atlas,sizeof(art.atlas));
    art.columns=integer(l,t,"columns",1,64);art.rows=integer(l,t,"rows",1,64);
    art.tile_size=integer(l,t,"tile_size",8,1024);art.padding=integer(l,t,"padding",0,(art.tile_size-1)/2);
    require(l,uint64_t(art.columns)*art.tile_size<=8192&&uint64_t(art.rows)*art.tile_size<=8192,"HUD atlas dimensions");
    const uint32_t max=art.columns*art.rows-1;
    auto read_tiles=[&](const char *key,uint32_t *slots,uint32_t count){
        require(l,array(l,t,key,count)==count,key);
        for(uint32_t i=0;i<count;++i){lua_rawgeti(l,-1,int(i+1));
            const double n=lua_tonumber(l,-1);
            require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(n)&&n>=0&&n<=max&&n==floor(n),"HUD tile index");
            slots[i]=uint32_t(n);lua_pop(l,1);}
        lua_pop(l,1);
    };
    read_tiles("frame",art.frame,HUD_FRAME_COUNT);read_tiles("actions",art.actions,HUD_ACTION_COUNT);
    art.population=integer(l,t,"population",0,max);art.fallback=integer(l,t,"fallback",0,max);
    const char *names[]{"resources","actors","buildings"};
    const HudIcon **lists[]{&art.resource_icons,&art.actor_icons,&art.building_icons};
    uint32_t *counts[]{&art.resource_count,&art.actor_count,&art.building_count};
    for(unsigned group=0;group<3;++group){
        const uint32_t count=array(l,t,names[group],max_array_size<HudIcon>());
        auto *items=static_cast<HudIcon *>(assets::asset_allocate(p.arena,size_t(count)*sizeof(HudIcon),alignof(HudIcon)));
        require(l,!count||items,"HUD icon budget");
        for(uint32_t i=0;i<count;++i){
            lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"HUD icon");
            const int it=lua_gettop(l);string(l,it,"key",items[i].key,sizeof(items[i].key));
            items[i].tile=integer(l,it,"tile",0,max);lua_pop(l,1);
        }
        lua_pop(l,1);if(count)qsort(items,count,sizeof(HudIcon),[](const void *a,const void *b){
            return strcmp(static_cast<const HudIcon *>(a)->key,static_cast<const HudIcon *>(b)->key);});
        for(uint32_t i=1;i<count;++i)require(l,strcmp(items[i-1].key,items[i].key)!=0,"duplicate HUD icon key");
        *lists[group]=items;*counts[group]=count;
    }
    lua_pop(l,1);
}
void parse_cursor_art(lua_State *l,Parse &p,CursorArt &art){
    lua_read::field(l,1,"cursor_art");require(l,lua_istable(l,-1),"cursor art");
    const int t=lua_gettop(l);
    art.hot_x=integer(l,t,"hot_x",0,255);art.hot_y=integer(l,t,"hot_y",0,255);
    require(l,array(l,t,"paths",CURSOR_COUNT)==CURSOR_COUNT,"cursor paths");
    for(uint32_t i=0;i<CURSOR_COUNT;++i){
        lua_rawgeti(l,-1,int(i+1));lua_read::string_at(l,-1,art.paths[i],sizeof(art.paths[i]),"invalid client string");lua_pop(l,1);
    }
    lua_pop(l,1);
    art.tool_count=array(l,t,"tools",max_array_size<HudIcon>());
    auto *items=static_cast<HudIcon *>(assets::asset_allocate(p.arena,size_t(art.tool_count)*sizeof(HudIcon),alignof(HudIcon)));
    require(l,!art.tool_count||items,"cursor tool budget");
    for(uint32_t i=0;i<art.tool_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"cursor tool");
        const int it=lua_gettop(l);string(l,it,"key",items[i].key,sizeof(items[i].key));
        items[i].tile=integer(l,it,"tile",CURSOR_GATHER,CURSOR_ORE);lua_pop(l,1);
        for(uint32_t j=0;j<i;++j)require(l,strcmp(items[i].key,items[j].key)!=0,"duplicate cursor tool");
    }
    art.tools=items;lua_pop(l,2);
}
void parse_portrait(lua_State *l,PortraitSettings &s){
    lua_read::field(l,1,"portrait");require(l,lua_istable(l,-1),"portrait settings");
    const int t=lua_gettop(l);
    s.size=integer(l,t,"size",64,512);s.refresh_hz=integer(l,t,"refresh_hz",1,60);
    s.vertical_fov=lua_read::real(l,t,"vertical_fov",.1f,1.5f);s.yaw=lua_read::real(l,t,"yaw",-3.141593f,3.141593f);
    s.pitch=lua_read::real(l,t,"pitch",-1.2f,1.2f);s.actor_center=lua_read::real(l,t,"actor_center",.5f,1);
    s.actor_span=lua_read::real(l,t,"actor_span",.2f,1);s.building_margin=lua_read::real(l,t,"building_margin",1,4);
    s.key_yaw_offset=lua_read::real(l,t,"key_yaw_offset",-3.141593f,3.141593f);s.key_elevation=lua_read::real(l,t,"key_elevation",0,1.5f);
    s.exposure=lua_read::real(l,t,"exposure",.05f,16);s.rim_strength=lua_read::real(l,t,"rim_strength",0,1);
    rgb(l,t,"background",s.background);rgb(l,t,"light",s.light,16);rgb(l,t,"ambient",s.ambient,16);
    rgb(l,t,"sky",s.sky,16);rgb(l,t,"ground",s.ground,16);rgb(l,t,"rim",s.rim,16);
    require(l,portrait_settings_valid(s),"portrait camera framing");
    lua_pop(l,1);
}
int parse(lua_State *l) {
    auto &p = *static_cast<Parse *>(script::script_native_context(l));
    require(l, !p.assigned && lua_istable(l, 1), "one client_config table required");
    auto &c = *p.out;
    string(l, 1, "title", c.title, sizeof(c.title));
    string(l, 1, "scenario_title", c.scenario_title, sizeof(c.scenario_title));
    string(l, 1, "font", c.font, sizeof(c.font));
    parse_hud_art(l,p,c.hud_art);
    parse_cursor_art(l,p,c.cursor_art);
    parse_portrait(l,c.portrait);
    c.player_count = array(l, 1, "players", max_array_size<ClientPlayer>());
    require(l, c.player_count > 0, "at least one player required");
    auto *players = static_cast<ClientPlayer *>(assets::asset_allocate(
        p.arena, size_t(c.player_count) * sizeof(ClientPlayer), alignof(ClientPlayer)));
    require(l, players != nullptr, "player budget exceeded");
    uint32_t local_count = 0;
    for (uint32_t i = 0; i < c.player_count; ++i) {
        lua_rawgeti(l, -1, int(i + 1));
        require(l, lua_istable(l, -1), "player table");
        int t = lua_gettop(l);
        auto &player = players[i];
        player = {};
        string(l, t, "id", player.id, sizeof(player.id));
        string(l, t, "start", player.start, sizeof(player.start));
        rgb(l, t, "tint", player.tint);
        lua_read::field(l, t, "controlled");
        require(l, lua_type(l, -1) == LUA_TBOOLEAN, "player controlled flag");
        player.controlled = lua_toboolean(l, -1);
        lua_pop(l, 1);
        lua_read::field(l,t,"place_at_start");
        require(l,lua_type(l,-1)==LUA_TBOOLEAN,"player initial placement policy");
        player.place_at_start=lua_toboolean(l,-1);
        lua_pop(l,1);
        if (player.controlled) ++local_count;
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    require(l, local_count == 1, "one locally controlled player required");
    qsort(players, c.player_count, sizeof(ClientPlayer), [](const void *a, const void *b) {
        return strcmp(static_cast<const ClientPlayer *>(a)->id, static_cast<const ClientPlayer *>(b)->id);
    });
    for (uint32_t i = 0; i < c.player_count; ++i) {
        if (i) require(l, strcmp(players[i-1].id, players[i].id) != 0, "duplicate player id");
        if (players[i].controlled) c.local_player = i;
    }
    c.players = players;
    require(l, array(l, 1, "input", INPUT_CONTROL_COUNT) == INPUT_CONTROL_COUNT, "input control keys required");
    for (unsigned i = 0; i < INPUT_CONTROL_COUNT; ++i) {
        lua_rawgeti(l, -1, int(i + 1));
        lua_read::string_at(l, -1, c.input[i], sizeof(c.input[i]),"invalid client string");
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    require(l,array(l,1,"production_input",PRODUCTION_CONTROL_COUNT)==PRODUCTION_CONTROL_COUNT,"production control keys required");
    for(unsigned i=0;i<PRODUCTION_CONTROL_COUNT;++i){
        lua_rawgeti(l,-1,i+1);lua_read::string_at(l,-1,c.production_input[i],sizeof(c.production_input[i]),"invalid client string");lua_pop(l,1);
    }
    lua_pop(l,1);
    c.group_count=array(l,1,"group_input",max_control_groups);
    require(l,c.group_count>0,"control groups required");
    for(uint32_t i=0;i<c.group_count;++i){
        lua_rawgeti(l,-1,int(i+1));lua_read::string_at(l,-1,c.group_input[i],sizeof(c.group_input[i]),"invalid client string");lua_pop(l,1);
        for(uint32_t j=0;j<i;++j)require(l,strcmp(c.group_input[i],c.group_input[j])!=0,"duplicate control group");
    }
    lua_pop(l,1);
#define N(k, lo, hi) c.k = lua_read::real(l, 1, #k, lo, hi)
    N(edge_pan_pixels,0,64);
    N(order_marker_seconds,.1f,10);
    N(detour_near_metres,.1f,16); N(detour_max_metres,c.detour_near_metres,16);
    N(placement_snap_radius,0,20); N(placement_grid_radius,1,20); N(selection_ring_padding,0,2); N(selection_ring_width,1,8);
    string(l,1,"snap_toggle_input",c.snap_toggle_input,sizeof(c.snap_toggle_input));
    lua_read::field(l,1,"placement_snap_enabled");require(l,lua_isboolean(l,-1),"placement snap flag");c.placement_snap_enabled=lua_toboolean(l,-1);lua_pop(l,1);
    N(camera_pitch, .45f, 1.5f);
    N(camera_fov, .35f, 1.5f);
    N(min_height, 1, 100);
    N(max_height, c.min_height, 500);
    N(camera_height, c.min_height, c.max_height);
    N(camera_speed, .1f, 100);
    N(zoom_step, .01f, 1);
    N(drag_threshold, 1, 100);
    N(pick_radius, 1, 100);
    N(shadow_extent, 1, 10000); N(shadow_caster_margin,0,c.shadow_extent*.5f);
    N(shadow_depth, 1, 10000);
    N(shadow_bias, 0, .1f);
    N(exposure,.01f,16); N(sun_intensity,0,32); N(ao_radius,.01f,100); N(ao_strength,0,1); N(ao_bias,0,c.ao_radius);
    N(fog_memory_darkness,0,1);
    N(rim_strength,0,1); N(rim_power,1,16); N(fog_density,0,1); N(fog_falloff,0,1); N(fog_base,-1000,1000);
#undef N
#define I(k, lo, hi) c.k = integer(l, 1, #k, lo, hi)
    I(group_double_click_ms,100,1000); I(order_queue_capacity,1,128); I(order_queue_budget_mib,1,256);
    I(window_width, 960, 3840);
    I(window_height, 640, 2160);
    I(hud_height, 120, 240);
    I(map_side, 64, c.hud_height - 24);
    I(header_height, 30, 80);
    I(tick_hz, 15, 240);
    I(frame_hz, 20, 240);
    I(background_frame_hz, 1, c.frame_hz);
    I(max_catchup, 1, 8);
    I(route_count, 1, 64);
    I(flow_budget_mib, 1, 64);
    I(terrain_budget_mib, 1, 64);
    I(fog_budget_mib,1,256);
    I(workers, 0, 3);
    I(job_grain, 1, 65536);
    I(job_min_items, 1, 1000000);
    I(job_min_cost, 1, 100000000);
    I(estimated_move_cost, 1, 1000000);
    I(inventory_stacks, 1, INT_MAX);
    I(inventory_terms, 1, INT_MAX);
    I(inventory_budget_mib, 1, 256);
    I(economy_budget_mib, 1, 256);
    I(construction_limit, 0, 4096); I(actor_limit,1,100000);
    I(shadow_resolution, 128, 8192); I(shadow_pcf,0,4); I(ao_samples,0,32); I(terrain_texture_cells,1,128);
#undef I
    require(l, uint64_t(c.route_count) * c.flow_budget_mib <= 256,
            "aggregate route budget exceeds client limit");
    lua_read::field(l, 1, "colors");
    require(l, lua_istable(l, -1), "colors");
    int color = lua_gettop(l);
#define RGB(k) rgb(l, color, #k, c.colors.k)
    RGB(clear);
    RGB(light);
    RGB(ambient);
    RGB(ground);
    RGB(rough);
    RGB(blocked);
    RGB(ui_panel);
    RGB(ui_accent);
    RGB(ui_text);
    RGB(ui_muted);
    RGB(ui_valid);
    RGB(ui_warning);
    RGB(map_path); RGB(map_obstacle);
#undef RGB
    lua_pop(l, 1);
    require(l,array(l,1,"sun_rotation",4)==4,"sun quaternion");
    double norm=0;
    for(int i=0;i<4;++i){
        lua_rawgeti(l,-1,i+1);const double v=lua_tonumber(l,-1);
        require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(v)&&fabs(v)<=1,"sun quaternion");
        c.sun_rotation[i]=float(v);norm+=v*v;lua_pop(l,1);
    }
    lua_pop(l,1);require(l,norm>0,"zero sun quaternion");
    for(float &v:c.sun_rotation)v=float(double(v)/sqrt(norm));
    rgb(l,1,"sky",c.sky); rgb(l,1,"bounce",c.bounce); rgb(l,1,"rim",c.rim); rgb(l,1,"fog",c.fog);
    c.spawn_count = array(l, 1, "spawns", max_array_size<ClientSpawn>());
    require(l, c.spawn_count > 0 && c.spawn_count <= c.actor_limit, "invalid initial deployment size");
    auto *spawns = static_cast<ClientSpawn *>(
        assets::asset_allocate(p.arena, size_t(c.spawn_count) * sizeof(ClientSpawn), alignof(ClientSpawn)));
    require(l, spawns != nullptr, "spawn budget exceeded");
    uint32_t local = 0;
    for (uint32_t i = 0; i < c.spawn_count; ++i) {
        lua_rawgeti(l, -1, int(i + 1));
        require(l, lua_istable(l, -1), "spawn table");
        int t = lua_gettop(l);
        auto &s = spawns[i];
        s = {};
        string(l, t, "definition", s.definition, sizeof(s.definition));
        char owner[128]{};
        string(l, t, "owner", owner, sizeof(owner));
        uint32_t lo = 0, hi = c.player_count;
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (strcmp(c.players[mid].id, owner) < 0) lo = mid + 1;
            else hi = mid;
        }
        require(l, lo < c.player_count && !strcmp(c.players[lo].id, owner), "unknown spawn owner");
        s.owner = lo;
        local += s.owner == c.local_player;
        s.x = lua_read::real(l, t, "x", -1e6f, 1e6f);
        s.z = lua_read::real(l, t, "z", -1e6f, 1e6f);
        lua_read::field(l,t,"body_scale");const bool has_scale=!lua_isnil(l,-1);lua_pop(l,1);
        if(has_scale)s.body_scale=lua_read::real(l,t,"body_scale",.000001f,FLT_MAX);
        lua_read::field(l,t,"appearance_seed");const bool has_seed=!lua_isnil(l,-1);lua_pop(l,1);
        if(has_seed)s.appearance_seed=integer(l,t,"appearance_seed",1,INT_MAX);
        lua_read::field(l,t,"appearance");const bool has_appearance=!lua_isnil(l,-1);lua_pop(l,1);
        if(has_appearance){
            s.appearance_count=array(l,t,"appearance",max_array_size<AppearanceChoice>());
            auto *choices=static_cast<AppearanceChoice *>(assets::asset_allocate(p.arena,size_t(s.appearance_count)*sizeof(AppearanceChoice),alignof(AppearanceChoice)));
            require(l,!s.appearance_count||choices,"appearance choice budget");s.appearance=choices;
            for(uint32_t j=0;j<s.appearance_count;++j){
                lua_rawgeti(l,-1,int(j+1));require(l,lua_istable(l,-1),"appearance choice table");const int at=lua_gettop(l);
                auto &choice=choices[j];choice={};string(l,at,"group",choice.group,sizeof(choice.group));
                string(l,at,"choice",choice.choice,sizeof(choice.choice));lua_pop(l,1);
            }
            lua_pop(l,1);
            if(s.appearance_count)qsort(choices,s.appearance_count,sizeof(AppearanceChoice),[](const void *a,const void *b){return strcmp(static_cast<const AppearanceChoice *>(a)->group,static_cast<const AppearanceChoice *>(b)->group);});
            for(uint32_t j=1;j<s.appearance_count;++j)require(l,strcmp(choices[j-1].group,choices[j].group),"duplicate appearance group");
        }
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    require(l, local > 0, "no local deployment");
    c.spawns = spawns;
    p.assigned = true;
    return 0;
}
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *, void **out) {
    if (!in.bytes || !in.size || in.size > source_limit)
        return {assets::ASSET_DECODE, 0};
    auto *c = static_cast<ClientConfig *>(
        assets::asset_allocate(arena, sizeof(ClientConfig), alignof(ClientConfig)));
    if (!c)
        return {assets::asset_allocation_status(arena), 0};
    *c = {};
    Parse p{arena, c, false};
    char error[256]{};
    auto *vm = script::script_create({8 * 1024 * 1024, source_limit, 1000000}, error, sizeof(error));
    bool ok = vm &&
              script::script_register(vm, nullptr, "client_config", parse, &p, error, sizeof(error)) ==
                  script::SCRIPT_OK &&
              script::script_load(vm, in.path, reinterpret_cast<const char *>(in.bytes), in.size, error,
                                  sizeof(error)) == script::SCRIPT_OK &&
              p.assigned;
    script::script_destroy(vm);
    if (!ok) {
        fprintf(stderr, "Client config: %s\n", error);
        return {assets::ASSET_DECODE, 0};
    }
    *out = c;
    return {assets::ASSET_OK, 0};
}
} // namespace
assets::AssetLoader client_config_loader() { return {decode, nullptr, nullptr, nullptr}; }
} // namespace veingine::examples::veinbash
