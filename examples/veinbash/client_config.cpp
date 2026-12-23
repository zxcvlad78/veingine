#include "client_config.hpp"
#include "client_visuals.hpp"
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
constexpr size_t source_limit = 64 * 1024;
// Lua 5.1 indexed array access uses int; arena and VM budgets bound memory.
// This is an API/address-space limit, not a fixed number of game definitions.
template <typename T> constexpr uint32_t max_array_size() {
    return SIZE_MAX / sizeof(T) < size_t(INT_MAX) ? uint32_t(SIZE_MAX / sizeof(T)) : uint32_t(INT_MAX);
}
struct Parse {
    assets::AssetArena *arena;
    ClientConfig *out;
    bool assigned;
};
void require(lua_State *l, bool ok, const char *label) {
    if (!ok)
        luaL_error(l, "%s", label);
}
float number(lua_State *l, int table, const char *key, float lower, float upper) {
    lua_getfield(l, table, key);
    double value = lua_tonumber(l, -1);
    require(l, lua_type(l, -1) == LUA_TNUMBER && isfinite(value) && value >= lower && value <= upper, key);
    lua_pop(l, 1);
    return float(value);
}
uint32_t integer(lua_State *l, int table, const char *key, uint32_t lo, uint32_t hi) {
    lua_getfield(l, table, key);
    const double value = lua_tonumber(l, -1);
    require(l,
            lua_type(l, -1) == LUA_TNUMBER && isfinite(value) && value >= lo && value <= hi &&
                value == floor(value),
            key);
    lua_pop(l, 1);
    return uint32_t(value);
}
void string_at(lua_State *l, int index, char *dst, size_t cap) {
    require(l, lua_type(l, index) == LUA_TSTRING, "invalid client string");
    size_t n{};
    const char *v = lua_tolstring(l, index, &n);
    require(l, lua_type(l, index) == LUA_TSTRING && v && n && n < cap && !memchr(v, 0, n),
            "invalid client string");
    memcpy(dst, v, n);
    dst[n] = 0;
}
void string(lua_State *l, int t, const char *key, char *dst, size_t cap) {
    lua_getfield(l, t, key);
    string_at(l, -1, dst, cap);
    lua_pop(l, 1);
}
uint32_t array(lua_State *l, int t, const char *key, uint32_t max) {
    lua_getfield(l, t, key);
    require(l, lua_istable(l, -1) && lua_objlen(l, -1) <= max, key);
    const uint32_t size = uint32_t(lua_objlen(l, -1));
    const int index = lua_gettop(l);
    uint32_t seen = 0;
    lua_pushnil(l);
    while (lua_next(l, index)) {
        const double k = lua_tonumber(l, -2);
        require(l, lua_type(l, -2) == LUA_TNUMBER && isfinite(k) && k >= 1 && k <= size && k == floor(k),
                key);
        ++seen;
        lua_pop(l, 1);
    }
    require(l, seen == size, key);
    return size;
}
void rgb(lua_State *l, int t, const char *key, float out[3],float upper=1) {
    require(l, array(l, t, key, 3) == 3, key);
    for (int i = 0; i < 3; ++i) {
        lua_rawgeti(l, -1, i + 1);
        const double v = lua_tonumber(l, -1);
        require(l, lua_type(l, -1) == LUA_TNUMBER && isfinite(v) && v >= 0 && v <= upper, key);
        out[i] = float(v);
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
}
void parse_hud_art(lua_State *l,Parse &p,HudArt &art){
    lua_getfield(l,1,"hud_art");require(l,lua_istable(l,-1),"HUD art");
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
    lua_getfield(l,1,"cursor_art");require(l,lua_istable(l,-1),"cursor art");
    const int t=lua_gettop(l);
    art.hot_x=integer(l,t,"hot_x",0,255);art.hot_y=integer(l,t,"hot_y",0,255);
    require(l,array(l,t,"paths",CURSOR_COUNT)==CURSOR_COUNT,"cursor paths");
    for(uint32_t i=0;i<CURSOR_COUNT;++i){
        lua_rawgeti(l,-1,int(i+1));string_at(l,-1,art.paths[i],sizeof(art.paths[i]));lua_pop(l,1);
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
    lua_getfield(l,1,"portrait");require(l,lua_istable(l,-1),"portrait settings");
    const int t=lua_gettop(l);
    s.size=integer(l,t,"size",64,512);s.refresh_hz=integer(l,t,"refresh_hz",1,60);
    s.vertical_fov=number(l,t,"vertical_fov",.1f,1.5f);s.yaw=number(l,t,"yaw",-3.141593f,3.141593f);
    s.pitch=number(l,t,"pitch",-1.2f,1.2f);s.actor_center=number(l,t,"actor_center",.5f,1);
    s.actor_span=number(l,t,"actor_span",.2f,1);s.building_margin=number(l,t,"building_margin",1,4);
    s.key_yaw_offset=number(l,t,"key_yaw_offset",-3.141593f,3.141593f);s.key_elevation=number(l,t,"key_elevation",0,1.5f);
    s.exposure=number(l,t,"exposure",.05f,16);s.rim_strength=number(l,t,"rim_strength",0,1);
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
        lua_getfield(l, t, "controlled");
        require(l, lua_type(l, -1) == LUA_TBOOLEAN, "player controlled flag");
        player.controlled = lua_toboolean(l, -1);
        lua_pop(l, 1);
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
    require(l, array(l, 1, "input", 8) == 8, "eight control keys required");
    for (int i = 0; i < 8; ++i) {
        lua_rawgeti(l, -1, i + 1);
        string_at(l, -1, c.input[i], sizeof(c.input[i]));
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    require(l,array(l,1,"production_input",PRODUCTION_CONTROL_COUNT)==PRODUCTION_CONTROL_COUNT,"production control keys required");
    for(unsigned i=0;i<PRODUCTION_CONTROL_COUNT;++i){
        lua_rawgeti(l,-1,i+1);string_at(l,-1,c.production_input[i],sizeof(c.production_input[i]));lua_pop(l,1);
    }
    lua_pop(l,1);
    c.group_count=array(l,1,"group_input",max_control_groups);
    require(l,c.group_count>0,"control groups required");
    for(uint32_t i=0;i<c.group_count;++i){
        lua_rawgeti(l,-1,int(i+1));string_at(l,-1,c.group_input[i],sizeof(c.group_input[i]));lua_pop(l,1);
        for(uint32_t j=0;j<i;++j)require(l,strcmp(c.group_input[i],c.group_input[j])!=0,"duplicate control group");
    }
    lua_pop(l,1);
#define N(k, lo, hi) c.k = number(l, 1, #k, lo, hi)
    N(edge_pan_pixels,0,64);
    N(order_marker_seconds,.1f,10);
    N(detour_near_metres,.1f,16); N(detour_max_metres,c.detour_near_metres,16);
    N(placement_snap_radius,0,20); N(placement_grid_radius,1,20); N(selection_ring_padding,0,2); N(selection_ring_width,1,8);
    string(l,1,"snap_toggle_input",c.snap_toggle_input,sizeof(c.snap_toggle_input));
    lua_getfield(l,1,"placement_snap_enabled");require(l,lua_isboolean(l,-1),"placement snap flag");c.placement_snap_enabled=lua_toboolean(l,-1);lua_pop(l,1);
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
    lua_getfield(l, 1, "colors");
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
        s.x = number(l, t, "x", -1e6f, 1e6f);
        s.z = number(l, t, "z", -1e6f, 1e6f);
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
// Visual definitions use the same validated Lua primitives as the view config,
// but publish a separate immutable asset and no renderer handles.
struct VisualParse { assets::AssetArena *arena; VisualConfig *out; bool assigned; };
void optional_path(lua_State *l,int table,const char *key,char *dst,size_t cap) {
    lua_getfield(l,table,key);
    size_t n{}; require(l,lua_type(l,-1)==LUA_TSTRING,key);
    const char *v=lua_tolstring(l,-1,&n);
    require(l,v&&n<cap&&!memchr(v,0,n),key);
    memcpy(dst,v,n);dst[n]=0;lua_pop(l,1);
}
bool find_material(const VisualConfig &c,const char *key,uint32_t *out) {
    uint32_t lo=0,hi=c.material_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.materials[mid].id,key)<0)lo=mid+1;else hi=mid;}
    if(lo==c.material_count||strcmp(c.materials[lo].id,key))return false;
    *out=lo;return true;
}
int parse_visuals(lua_State *l) {
    auto &p=*static_cast<VisualParse *>(script::script_native_context(l));
    require(l,!p.assigned&&lua_istable(l,1),"one visual_config table required");
    auto &c=*p.out;
    c.material_count=array(l,1,"materials",max_array_size<VisualMaterialDef>());
    require(l,c.material_count>0,"empty material list");
    auto *materials=static_cast<VisualMaterialDef *>(assets::asset_allocate(p.arena,size_t(c.material_count)*sizeof(VisualMaterialDef),alignof(VisualMaterialDef)));
    require(l,materials,"material budget");
    for(uint32_t i=0;i<c.material_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"material table");const int t=lua_gettop(l);
        auto &m=materials[i];m={};string(l,t,"id",m.id,sizeof(m.id));
        optional_path(l,t,"albedo",m.albedo,sizeof(m.albedo));optional_path(l,t,"orm",m.orm,sizeof(m.orm));
        optional_path(l,t,"normal",m.normal,sizeof(m.normal));
        lua_getfield(l,t,"layers");
        if(lua_isnil(l,-1))require(l,*m.albedo&&*m.orm&&*m.normal,"Veinbash requires albedo, ORM and normal maps");
        else {
            require(l,lua_istable(l,-1)&&!*m.albedo&&!*m.orm&&!*m.normal,"layer maps are exclusive");
            const int lt=lua_gettop(l);auto &b=m.layered;b.enabled=true;
            string(l,lt,"albedo",b.albedo,sizeof(b.albedo));string(l,lt,"orm",b.orm,sizeof(b.orm));string(l,lt,"normal",b.normal,sizeof(b.normal));
            lua_getfield(l,lt,"world_uv");require(l,lua_isboolean(l,-1),"world_uv");b.world_uv=lua_toboolean(l,-1);lua_pop(l,1);
            b.fallback_layer=integer(l,lt,"fallback_layer",1,4)-1;
            lua_getfield(l,lt,"path_control");
            if(!lua_isnil(l,-1)){
                require(l,lua_istable(l,-1),"path control table");const int pt=lua_gettop(l);
                b.path_control=true;b.path_layer=integer(l,pt,"layer",1,4)-1;
                b.control_density=number(l,pt,"pixels_per_metre",.1f,64);
                b.path_fade=number(l,pt,"edge_fade",.01f,100);b.control_strength=number(l,pt,"strength",.001f,1);
                lua_getfield(l,pt,"edge_variation");const bool variation=!lua_isnil(l,-1);lua_pop(l,1);
                if(variation){
                    b.path_edge_variation=number(l,pt,"edge_variation",0,b.path_fade*.5f);
                    b.path_noise_frequency=number(l,pt,"noise_frequency",.01f,10);
                }
            }
            lua_pop(l,1);
#define L(k,lo,hi) b.k=number(l,lt,#k,lo,hi)
            L(relief_width,.001f,1);L(relief_strength,0,1);L(noise_frequency,0,100);L(noise_strength,0,1);L(macro_frequency,0,100);L(macro_strength,0,1);
#undef L
            lua_getfield(l,lt,"patch");
            if(!lua_isnil(l,-1)){
                require(l,lua_istable(l,-1)&&b.world_uv,"patch tiling requires world UV");
                const int pt=lua_gettop(l);
                b.patch_metres=number(l,pt,"metres",.01f,10000);
                b.patch_overlap=number(l,pt,"overlap",.001f,b.patch_metres*.5f);
                require(l,b.patch_overlap<b.patch_metres*.5f,"patch overlap must be less than half size");
                b.patch_seed=integer(l,pt,"seed",0,UINT32_MAX);
                const uint32_t count=array(l,pt,"layers",4);require(l,count>0,"patch layer list");
                for(uint32_t j=0;j<count;++j){
                    lua_rawgeti(l,-1,int(j+1));const double x=lua_tonumber(l,-1);
                    require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(x)&&x>=1&&x<=4&&floor(x)==x,"patch layer index");
                    const uint32_t bit=1u<<(uint32_t(x)-1);
                    require(l,!(b.patch_mask&bit),"duplicate patch layer");b.patch_mask|=bit;lua_pop(l,1);
                }
                lua_pop(l,1);
            }
            lua_pop(l,1);
            require(l,array(l,lt,"rules",4)==4,"four authored layer rules required");
            for(int j=0;j<4;++j){
                lua_rawgeti(l,-1,j+1);require(l,lua_istable(l,-1),"layer rule");const int rt=lua_gettop(l);auto &r=b.rules[j];
#define R(k,lo,hi) r.k=number(l,rt,#k,lo,hi)
                R(height_min,-100000,100000);R(height_max,r.height_min,100000);R(height_width,.001f,100000);
                R(slope_min,0,1);R(slope_max,r.slope_min,1);R(slope_width,.001f,1);R(uv_scale,.00001f,100);R(weight,0,1);
#undef R
                lua_pop(l,1);
            }
            lua_pop(l,1);
        }
        lua_pop(l,1);optional_path(l,t,"emissive_map",m.emissive_map,sizeof(m.emissive_map));
        optional_path(l,t,"team_mask",m.team_mask,sizeof(m.team_mask));
        m.metallic=number(l,t,"metallic",0,1);m.roughness=number(l,t,"roughness",0,1);m.ao=number(l,t,"ao",0,1);
        m.normal_scale=number(l,t,"normal_scale",0,1);m.team_strength=number(l,t,"team_strength",0,1);
        lua_getfield(l,t,"alpha_cutoff");
        if(!lua_isnil(l,-1)){const double v=lua_tonumber(l,-1);require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(v)&&v>=0&&v<=1,"alpha cutoff");m.alpha_cutoff=float(v);}
        lua_pop(l,1);lua_getfield(l,t,"double_sided");
        if(!lua_isnil(l,-1)){require(l,lua_isboolean(l,-1),"double_sided");m.double_sided=lua_toboolean(l,-1);}
        lua_pop(l,1);require(l,!m.layered.enabled||m.alpha_cutoff==0,"layered alpha cutout unsupported");
        lua_getfield(l,t,"environment_specular");
        if(!lua_isnil(l,-1)){const double v=lua_tonumber(l,-1);require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(v)&&v>=0&&v<=1,"environment_specular");m.environment_specular=float(v);}
        lua_pop(l,1);lua_getfield(l,t,"normal_flow");
        if(!lua_isnil(l,-1)){
            require(l,lua_istable(l,-1)&&!m.layered.enabled&&*m.normal,"normal flow requires single normal map");
            const int nt=lua_gettop(l);
            m.normal_scale_a=number(l,nt,"scale_a",.001f,1024);m.normal_scale_b=number(l,nt,"scale_b",.001f,1024);
            m.normal_rate_a[0]=number(l,nt,"u_a",-10,10);m.normal_rate_a[1]=number(l,nt,"v_a",-10,10);
            m.normal_rate_b[0]=number(l,nt,"u_b",-10,10);m.normal_rate_b[1]=number(l,nt,"v_b",-10,10);
            m.normal_mix=number(l,nt,"mix",0,1);
        }
        lua_pop(l,1);lua_getfield(l,t,"bend");
        if(!lua_isnil(l,-1)){
            require(l,lua_istable(l,-1),"bend table");const int bt=lua_gettop(l);
            m.bend_amplitude=number(l,bt,"amplitude",.0001f,100);
            m.bend_base=number(l,bt,"base",-100,100);
            m.bend_height=number(l,bt,"height",.001f,100);
            m.bend_frequency=number(l,bt,"frequency",0,10);
            m.bend_rate=number(l,bt,"rate",-10,10);
            m.bend_direction[0]=number(l,bt,"x",-1,1);m.bend_direction[1]=number(l,bt,"z",-1,1);
            require(l,m.bend_direction[0]!=0||m.bend_direction[1]!=0,"nonzero bend direction");
        }
        lua_pop(l,1);
        require(l,array(l,t,"emissive",3)==3,"emissive vector");
        for(int j=0;j<3;++j){lua_rawgeti(l,-1,j+1);double v=lua_tonumber(l,-1);
            require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(v)&&v>=0&&v<=FLT_MAX,"emissive");m.emissive[j]=float(v);lua_pop(l,1);}
        lua_pop(l,2);
    }
    lua_pop(l,1);
    qsort(materials,c.material_count,sizeof(VisualMaterialDef),[](const void *a,const void *b){return strcmp(static_cast<const VisualMaterialDef *>(a)->id,static_cast<const VisualMaterialDef *>(b)->id);});
    for(uint32_t i=1;i<c.material_count;++i)require(l,strcmp(materials[i-1].id,materials[i].id)!=0,"duplicate material id");
    c.materials=materials;
    char terrain[128]{};string(l,1,"terrain_material",terrain,sizeof(terrain));
    require(l,find_material(c,terrain,&c.terrain_material),"unknown terrain material");
    lua_getfield(l,1,"water");
    if(!lua_isnil(l,-1)){
        require(l,lua_istable(l,-1),"water visual table");const int wt=lua_gettop(l);
        char material[128]{};string(l,wt,"material",material,sizeof(material));
        require(l,find_material(c,material,&c.water.material),"unknown water material");
        c.water.style.depth_range=number(l,wt,"depth_range",.001f,10000);
        rgb(l,wt,"shallow",c.water.style.shallow);rgb(l,wt,"deep",c.water.style.deep);
        rgb(l,wt,"minimap",c.water.minimap);c.water.enabled=true;
    }
    lua_pop(l,1);
    c.binding_count=array(l,1,"bindings",max_array_size<VisualBinding>());
    require(l,c.binding_count>0,"empty mesh bindings");
    auto *bindings=static_cast<VisualBinding *>(assets::asset_allocate(p.arena,size_t(c.binding_count)*sizeof(VisualBinding),alignof(VisualBinding)));
    require(l,bindings,"binding budget");
    for(uint32_t i=0;i<c.binding_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"binding table");const int t=lua_gettop(l);
        auto &b=bindings[i];b={};string(l,t,"mesh",b.mesh,sizeof(b.mesh));char id[128]{};
        string(l,t,"material",id,sizeof(id));require(l,find_material(c,id,&b.material),"unknown material binding");
        lua_getfield(l,t,"lods");const bool has_lods=!lua_isnil(l,-1);lua_pop(l,1);
        if(has_lods){
            b.lod_count=array(l,t,"lods",max_array_size<VisualLodLevel>());
            require(l,b.lod_count>=2,"LOD list needs base and reduced mesh");
            auto *levels=static_cast<VisualLodLevel *>(assets::asset_allocate(p.arena,size_t(b.lod_count)*sizeof(VisualLodLevel),alignof(VisualLodLevel)));
            require(l,levels,"LOD list budget");b.lods=levels;
            for(uint32_t j=0;j<b.lod_count;++j){
                lua_rawgeti(l,-1,int(j+1));require(l,lua_istable(l,-1),"LOD level table");const int lt=lua_gettop(l);
                auto &level=levels[j];level={};string(l,lt,"mesh",level.mesh,sizeof(level.mesh));
                level.min_pixels=number(l,lt,"min_pixels",0,FLT_MAX);
                require(l,j+1==b.lod_count?level.min_pixels==0:level.min_pixels>0,"last LOD threshold must be zero");
                require(l,j?level.min_pixels<levels[j-1].min_pixels:!strcmp(level.mesh,b.mesh),"LOD thresholds descending; first mesh matches binding");
                for(uint32_t k=0;k<j;++k)require(l,strcmp(level.mesh,levels[k].mesh)!=0,"duplicate LOD mesh");
                lua_pop(l,1);
            }
            lua_pop(l,1);
        }
        lua_pop(l,1);
    }
    lua_pop(l,1);
    qsort(bindings,c.binding_count,sizeof(VisualBinding),[](const void *a,const void *b){return strcmp(static_cast<const VisualBinding *>(a)->mesh,static_cast<const VisualBinding *>(b)->mesh);});
    for(uint32_t i=1;i<c.binding_count;++i)require(l,strcmp(bindings[i-1].mesh,bindings[i].mesh)!=0,"duplicate mesh binding");
    c.bindings=bindings;
    lua_getfield(l,1,"construction_sites");const bool sites=!lua_isnil(l,-1);lua_pop(l,1);
    if(sites){
        c.site_count=array(l,1,"construction_sites",max_array_size<VisualConstructionSite>());
        auto *items=static_cast<VisualConstructionSite *>(assets::asset_allocate(p.arena,size_t(c.site_count)*sizeof(VisualConstructionSite),alignof(VisualConstructionSite)));
        require(l,!c.site_count||items,"construction visuals budget");c.sites=items;
        for(uint32_t i=0;i<c.site_count;++i){
            lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"construction visual");const int t=lua_gettop(l);
            auto &b=items[i];b={};string(l,t,"building",b.building,sizeof(b.building));string(l,t,"mesh",b.mesh,sizeof(b.mesh));
            uint32_t material{};require(l,visual_find_material(c,b.mesh,&material),"missing construction site mesh binding");lua_pop(l,1);
        }
        lua_pop(l,1);
        if(c.site_count)qsort(items,c.site_count,sizeof(VisualConstructionSite),[](const void *a,const void *b){return strcmp(static_cast<const VisualConstructionSite *>(a)->building,static_cast<const VisualConstructionSite *>(b)->building);});
        for(uint32_t i=1;i<c.site_count;++i)require(l,strcmp(items[i-1].building,items[i].building)!=0,"duplicate construction visual");
    }
    lua_getfield(l,1,"bridges");const bool bridge_visuals=!lua_isnil(l,-1);lua_pop(l,1);
    if(bridge_visuals){
        c.bridge_count=array(l,1,"bridges",max_array_size<VisualBridge>());
        auto *items=static_cast<VisualBridge *>(assets::asset_allocate(p.arena,size_t(c.bridge_count)*sizeof(VisualBridge),alignof(VisualBridge)));
        require(l,!c.bridge_count||items,"bridge visual budget");c.bridges=items;
        for(uint32_t i=0;i<c.bridge_count;++i){
            lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"bridge visual");const int t=lua_gettop(l);
            auto &b=items[i];b={};string(l,t,"mesh",b.mesh,sizeof(b.mesh));
            b.span=number(l,t,"span",.001f,10000);b.lane=number(l,t,"lane",.001f,10000);
            uint32_t material{};require(l,visual_find_material(c,b.mesh,&material),"missing bridge mesh binding");
            lua_pop(l,1);
        }
        lua_pop(l,1);
    }
    c.deposit_model_count=array(l,1,"deposit_models",max_array_size<VisualDepositModel>());
    auto *models=static_cast<VisualDepositModel *>(assets::asset_allocate(p.arena,size_t(c.deposit_model_count)*sizeof(VisualDepositModel),alignof(VisualDepositModel)));
    require(l,!c.deposit_model_count||models,"deposit model budget");
    for(uint32_t i=0;i<c.deposit_model_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"deposit model table");
        const int t=lua_gettop(l);auto &m=models[i];m={};
        string(l,t,"resource",m.resource,sizeof(m.resource));string(l,t,"mesh",m.mesh,sizeof(m.mesh));
        uint32_t material{};require(l,visual_find_material(c,m.mesh,&material),"deposit mesh binding missing");lua_pop(l,1);
    }
    lua_pop(l,1);
    if(c.deposit_model_count)qsort(models,c.deposit_model_count,sizeof(VisualDepositModel),[](const void *a,const void *b){return strcmp(static_cast<const VisualDepositModel *>(a)->resource,static_cast<const VisualDepositModel *>(b)->resource);});
    for(uint32_t i=1;i<c.deposit_model_count;++i)require(l,strcmp(models[i-1].resource,models[i].resource)!=0,"duplicate deposit resource model");
    c.deposit_models=models;
    c.scenery_count=array(l,1,"scenery",max_array_size<VisualScenery>());
    auto *scenery=static_cast<VisualScenery *>(assets::asset_allocate(p.arena,size_t(c.scenery_count)*sizeof(VisualScenery),alignof(VisualScenery)));
    require(l,!c.scenery_count||scenery,"scenery budget");
    for(uint32_t i=0;i<c.scenery_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"scenery table");
        const int t=lua_gettop(l);auto &s=scenery[i];s={};
        string(l,t,"mesh",s.mesh,sizeof(s.mesh));uint32_t m{};
        require(l,visual_find_material(c,s.mesh,&m),"missing scenery binding");
        s.x=number(l,t,"x",-FLT_MAX,FLT_MAX);s.z=number(l,t,"z",-FLT_MAX,FLT_MAX);
        s.scale=number(l,t,"scale",.01f,100);s.yaw=number(l,t,"yaw",-6.283186f,6.283186f);lua_pop(l,1);
    }
    lua_pop(l,1);c.scenery=scenery;
    c.actor_rig_count=array(l,1,"actor_rigs",max_array_size<VisualActorRig>());
    auto *rigs=static_cast<VisualActorRig *>(assets::asset_allocate(p.arena,size_t(c.actor_rig_count)*sizeof(VisualActorRig),alignof(VisualActorRig)));
    require(l,!c.actor_rig_count||rigs,"actor rig budget");
    for(uint32_t i=0;i<c.actor_rig_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"actor rig table");const int t=lua_gettop(l);
        auto &r=rigs[i];r={};
        string(l,t,"mesh",r.mesh,sizeof(r.mesh));string(l,t,"rig",r.rig,sizeof(r.rig));uint32_t m{};
        require(l,visual_find_material(c,r.mesh,&m),"missing rig mesh binding");
        r.idle_clip=integer(l,t,"idle_clip",1,INT_MAX)-1;r.move_clip=integer(l,t,"move_clip",1,INT_MAX)-1;
        r.construct_clip=integer(l,t,"construct_clip",1,INT_MAX)-1;r.handle_clip=integer(l,t,"handle_clip",1,INT_MAX)-1;
        r.attack_clip=integer(l,t,"attack_clip",1,INT_MAX)-1;
        r.move_speed=number(l,t,"move_speed",.01f,100);r.transition_seconds=number(l,t,"transition_seconds",0,2);
        r.forward_yaw=number(l,t,"forward_yaw",-6.283186f,6.283186f);
        r.turn_speed=number(l,t,"turn_speed",.01f,100);
        r.pickup_contact=number(l,t,"pickup_contact",.001f,.999f);
        r.drop_contact=number(l,t,"drop_contact",.001f,.999f);
        r.footfall_count=array(l,t,"footfall_phases",max_array_size<float>());
        require(l,r.footfall_count>0,"authored walk contact markers");
        auto *phases=static_cast<float *>(assets::asset_allocate(p.arena,size_t(r.footfall_count)*sizeof(float),alignof(float)));
        require(l,phases,"walk contact budget");
        for(uint32_t j=0;j<r.footfall_count;++j){
            lua_rawgeti(l,-1,int(j+1));const double value=lua_tonumber(l,-1);
            require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(value)&&value>=0&&value<1,"walk contact phase");
            phases[j]=float(value);
            require(l,phases[j]<1&&(!j||phases[j]>phases[j-1]),"ordered unique walk contacts");
            lua_pop(l,1);
        }
        lua_pop(l,1);r.footfall_phases=phases;
        const char *keys[]{"bounds_min","bounds_max"};float *dest[]{r.bounds_min,r.bounds_max};
        for(unsigned j=0;j<2;++j){
            require(l,array(l,t,keys[j],3)==3,"rig bounds");
            for(int k=0;k<3;++k){lua_rawgeti(l,-1,k+1);const double v=lua_tonumber(l,-1);
                require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(v)&&fabs(v)<=FLT_MAX,"rig bounds value");
                dest[j][k]=float(v);lua_pop(l,1);}
            lua_pop(l,1);
        }
        for(unsigned j=0;j<3;++j)require(l,r.bounds_min[j]<=r.bounds_max[j],"invalid rig bounds");
        const char *attachment_keys[]{"equipment","cargo"};
        uint32_t *counts[]{&r.equipment_count,&r.cargo_count};
        const VisualEquipmentDef **dest_items[]{&r.equipment,&r.cargo};
        for(unsigned slot=0;slot<2;++slot){
            const uint32_t count=array(l,t,attachment_keys[slot],max_array_size<VisualEquipmentDef>());
            auto *items=static_cast<VisualEquipmentDef *>(assets::asset_allocate(p.arena,size_t(count)*sizeof(VisualEquipmentDef),alignof(VisualEquipmentDef)));
            require(l,!count||items,"attachment budget");
            for(uint32_t j=0;j<count;++j){
                lua_rawgeti(l,-1,int(j+1));require(l,lua_istable(l,-1),"attachment visual");
                const int it=lua_gettop(l);auto &e=items[j];e={};
                string(l,it,"resource",e.resource,sizeof(e.resource));string(l,it,"mesh",e.mesh,sizeof(e.mesh));
                require(l,visual_find_material(c,e.mesh,&m),"missing attachment mesh binding");
                if(slot==0){
                    e.work_clip=integer(l,it,"work_clip",1,INT_MAX)-1;
                    e.work_contact=number(l,it,"work_contact",.001f,.999f);
                }
                lua_pop(l,1);
            }
            lua_pop(l,1);
            if(count)qsort(items,count,sizeof(VisualEquipmentDef),[](const void *a,const void *b){return strcmp(static_cast<const VisualEquipmentDef *>(a)->resource,static_cast<const VisualEquipmentDef *>(b)->resource);});
            for(uint32_t j=1;j<count;++j)require(l,strcmp(items[j-1].resource,items[j].resource)!=0,"duplicate attachment resource");
            *counts[slot]=count;*dest_items[slot]=items;
        }
        if(r.cargo_count){
            const char *bounds_keys[]{"cargo_bounds_min","cargo_bounds_max"};
            float *bounds_dest[]{r.cargo_bounds_min,r.cargo_bounds_max};
            for(unsigned j=0;j<2;++j){
                require(l,array(l,t,bounds_keys[j],3)==3,"cargo bounds");
                for(unsigned k=0;k<3;++k){lua_rawgeti(l,-1,int(k+1));const double value=lua_tonumber(l,-1);
                    require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(value)&&fabs(value)<=FLT_MAX,"cargo bounds value");
                    bounds_dest[j][k]=float(value);lua_pop(l,1);}
                lua_pop(l,1);
            }
            for(unsigned j=0;j<3;++j)require(l,r.cargo_bounds_min[j]<=r.cargo_bounds_max[j],"invalid cargo bounds");
        }
        lua_pop(l,1);
    }
    lua_pop(l,1);if(c.actor_rig_count)qsort(rigs,c.actor_rig_count,sizeof(VisualActorRig),[](const void *a,const void *b){return strcmp(static_cast<const VisualActorRig *>(a)->mesh,static_cast<const VisualActorRig *>(b)->mesh);});
    for(uint32_t i=1;i<c.actor_rig_count;++i)require(l,strcmp(rigs[i-1].mesh,rigs[i].mesh)!=0,"duplicate actor rig mesh");
    c.actor_rigs=rigs;p.assigned=true;return 0;
}
assets::AssetError decode_visuals(const assets::AssetInput &in,assets::AssetArena *arena,void *,void **out) {
    if(!in.bytes||!in.size||in.size>source_limit)return {assets::ASSET_DECODE,0};
    auto *v=static_cast<VisualConfig *>(assets::asset_allocate(arena,sizeof(VisualConfig),alignof(VisualConfig)));
    if(!v)return {assets::asset_allocation_status(arena),0};
    *v={};VisualParse p{arena,v,false};char error[256]{};
    auto *vm=script::script_create({8*1024*1024,source_limit,1000000},error,sizeof(error));
    const bool ok=vm&&script::script_register(vm,nullptr,"visual_config",parse_visuals,&p,error,sizeof(error))==script::SCRIPT_OK&&
        script::script_load(vm,in.path,reinterpret_cast<const char *>(in.bytes),in.size,error,sizeof(error))==script::SCRIPT_OK&&p.assigned;
    script::script_destroy(vm);
    if(!ok){fprintf(stderr,"Visual config: %s\n",error);return {assets::ASSET_DECODE,0};}
    *out=v;return {assets::ASSET_OK,0};
}
} // namespace
assets::AssetLoader client_config_loader() { return {decode, nullptr, nullptr, nullptr}; }
assets::AssetLoader visual_config_loader() { return {decode_visuals,nullptr,nullptr,nullptr}; }
const VisualActorRig *visual_find_actor_rig(const VisualConfig &c,const char *mesh) {
    if(!mesh)return nullptr;
    uint32_t lo=0,hi=c.actor_rig_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.actor_rigs[mid].mesh,mesh)<0)lo=mid+1;else hi=mid;}
    return lo<c.actor_rig_count&&!strcmp(c.actor_rigs[lo].mesh,mesh)?c.actor_rigs+lo:nullptr;
}
const char *visual_find_deposit_model(const VisualConfig &c,const char *resource) {
    if(!resource)return nullptr;
    uint32_t lo=0,hi=c.deposit_model_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.deposit_models[mid].resource,resource)<0)lo=mid+1;else hi=mid;}
    return lo<c.deposit_model_count&&!strcmp(c.deposit_models[lo].resource,resource)?c.deposit_models[lo].mesh:nullptr;
}
bool visual_find_binding(const VisualConfig &c,const char *mesh,uint32_t *out) {
    if(!mesh||!out)return false;
    uint32_t lo=0,hi=c.binding_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.bindings[mid].mesh,mesh)<0)lo=mid+1;else hi=mid;}
    if(lo==c.binding_count||strcmp(c.bindings[lo].mesh,mesh))return false;
    *out=lo;return true;
}
bool visual_find_material(const VisualConfig &c,const char *mesh,uint32_t *out) {
    uint32_t index{};if(!out||!visual_find_binding(c,mesh,&index))return false;
    *out=c.bindings[index].material;return true;
}
} // namespace veingine::examples::veinbash
