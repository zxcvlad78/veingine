#include "content/client_config.hpp"
#include "content/text.hpp"
#include "content/match_config.hpp"
#include "content/content.hpp"
#include "content/lua_read.hpp"
#include "veingine/net/socket.hpp"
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
constexpr const char *action_keys[]{"ui.move","ui.stop","ui.build","ui.recipe","ui.start_recipe","ui.train","ui.start_train","ui.cancel_train","ui.tool","ui.equip","ui.haul","ui.retry","ui.found","ui.cargo","ui.center","ui.attack","ui.gather","ui.construct","ui.focus","ui.cancel_recipe"};
static_assert(sizeof(action_keys)/sizeof(*action_keys)==HUD_ACTION_COUNT);
}
const char *hud_action_key(HudAction action){return action<HUD_ACTION_COUNT?action_keys[action]:nullptr;}
bool hud_action_find(const char *key,HudAction *out){
    if(!key||!out)return false;
    for(uint32_t i=0;i<HUD_ACTION_COUNT;++i)if(!strcmp(action_keys[i],key)){*out=HudAction(i);return true;}
    return false;
}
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
void parse_settings_help(lua_State *l,int menu,SettingsHelp &help){
    lua_read::field(l,menu,"settings_help");
    if(lua_isnil(l,-1)){lua_pop(l,1);return;}
    require(l,lua_istable(l,-1),"settings help");
    const int t=lua_gettop(l);
    lua_read::keys(l,t,{"foreground","background","volume","fullscreen","delay_ms","font","padding","border","spacing"});
    const char *names[]{"foreground","background","volume","fullscreen"};
    char *values[]{help.foreground,help.background,help.volume,help.fullscreen};
    for(unsigned i=0;i<sizeof(names)/sizeof(*names);++i){
        string(l,t,names[i],values[i],sizeof(help.foreground));
        // Existing content UTF-8 validator rejects controls; an explicit
        // newline is the only permitted separator in a multiline hint.
        const char *start=values[i];
        for(const char *p=start;;++p)if(!*p||*p=='\n'){
            require(l,text_valid(start,size_t(p-start)),names[i]);
            if(!*p)break;
            start=p+1;
        }
    }
    help.delay_ms=integer(l,t,"delay_ms",0,5000);
    help.font=integer(l,t,"font",12,32);
    help.padding=integer(l,t,"padding",0,32);
    help.border=integer(l,t,"border",0,8);
    help.spacing=integer(l,t,"spacing",0,32);
    help.present=true;lua_pop(l,1);
}
void parse_hud_art(lua_State *l,Parse &p,HudArt &art){
    lua_read::field(l,1,"hud_art");require(l,lua_istable(l,-1),"HUD art");
    const int t=lua_gettop(l);
    lua_read::keys(l,t,{"atlas","columns","rows","tile_size","padding","frame","population","fallback","resources","actors","buildings","top_resources"});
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
    read_tiles("frame",art.frame,HUD_FRAME_COUNT);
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
    lua_read::field(l,t,"top_resources");
    const bool has_top=!lua_isnil(l,-1);lua_pop(l,1);
    if(has_top){
        const auto count=array(l,t,"top_resources",max_array_size<HudResourcePin>());
        auto *pins=static_cast<HudResourcePin *>(assets::asset_allocate(p.arena,size_t(count)*sizeof(HudResourcePin),alignof(HudResourcePin)));
        require(l,!count||pins,"top resource pin budget");
        for(uint32_t i=0;i<count;++i){
            lua_rawgeti(l,-1,int(i+1));
            lua_read::string_at(l,-1,pins[i].key,sizeof(pins[i].key),"top resource key");lua_pop(l,1);
            require(l,*pins[i].key&&text_valid(pins[i].key,strlen(pins[i].key)),"top resource key");
            for(uint32_t j=0;j<i;++j)require(l,strcmp(pins[j].key,pins[i].key)!=0,"duplicate top resource key");
        }
        lua_pop(l,1);art.top_resources=pins;art.top_resource_count=count;
    }
    lua_pop(l,1);
}
void parse_actions(lua_State *l,ClientConfig &c){
    c.action_count=array(l,1,"actions",HUD_ACTION_COUNT);
    const uint32_t max=c.hud_art.columns*c.hud_art.rows-1;
    bool seen[HUD_ACTION_COUNT]{};
    for(uint32_t i=0;i<c.action_count;++i){
        lua_rawgeti(l,-1,int(i+1));require(l,lua_istable(l,-1),"UI action metadata");
        const int t=lua_gettop(l);lua_read::keys(l,t,{"key","label","help","hint","keyboard","tile"});
        char key[64]{};string(l,t,"key",key,sizeof(key));HudAction action{};
        require(l,hud_action_find(key,&action)&&!seen[action],"unknown or duplicate UI action key");
        seen[action]=true;c.action_order[i]=action;auto &meta=c.actions[action];meta.present=true;
        string(l,t,"label",meta.label,sizeof(meta.label));string(l,t,"help",meta.help,sizeof(meta.help));
        string(l,t,"hint",meta.hint,sizeof(meta.hint));meta.tile=integer(l,t,"tile",0,max);
        lua_read::field(l,t,"keyboard");require(l,lua_isboolean(l,-1),"UI action keyboard flag");meta.keyboard=lua_toboolean(l,-1);lua_pop(l,1);
        if(meta.keyboard)for(uint32_t j=0;j<i;++j){const auto &other=c.actions[c.action_order[j]];
            require(l,!other.keyboard||strcmp(other.hint,meta.hint),"duplicate UI action hotkey");}
        lua_pop(l,1);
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
void parse_shadow_cascades(lua_State *l,ClientShadowCascades &c){
    lua_read::field(l,1,"shadow_cascades");
    if(lua_isnil(l,-1)){lua_pop(l,1);return;}
    require(l,lua_istable(l,-1),"shadow_cascades table");
    const int table=lua_gettop(l);
    lua_read::keys(l,table,{"target_distance_ratios","caster_extension","margin","stabilize","receiver_plane","transition_fraction"});
    c.count=array(l,table,"target_distance_ratios",client_shadow_cascade_limit);
    require(l,c.count>=2,"shadow_cascades requires at least two splits");
    float previous=0;
    for(uint32_t i=0;i<c.count;++i){
        lua_rawgeti(l,-1,int(i+1));
        const double value=lua_tonumber(l,-1);
        require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(value)&&value>0&&value<=FLT_MAX,
                "invalid shadow cascade ratio");
        const float narrowed=float(value);
        require(l,narrowed>previous,"shadow cascade ratios must strictly increase");
        c.target_distance_ratios[i]=previous=narrowed;
        lua_pop(l,1);
    }
    lua_pop(l,1);
    c.caster_extension=lua_read::real(l,table,"caster_extension",0,10000);
    c.margin=lua_read::real(l,table,"margin",0,10000);
    lua_read::field(l,table,"stabilize");
    require(l,lua_isboolean(l,-1),"shadow cascade stabilize must be boolean");
    c.stabilize=lua_toboolean(l,-1)!=0;
    lua_pop(l,1);
    lua_read::field(l,table,"receiver_plane");
    if(!lua_isnil(l,-1)){
        require(l,lua_istable(l,-1),"shadow receiver plane table");
        const int rt=lua_gettop(l);
        lua_read::keys(l,rt,{"world_bias","max_correction"});
        c.receiver_plane.world_bias=lua_read::real(l,rt,"world_bias",0,10000);
        c.receiver_plane.max_correction=lua_read::real(l,rt,"max_correction",0,10000);
        c.receiver_plane.enabled=true;
    }
    lua_pop(l,1);
    lua_read::field(l,table,"transition_fraction");
    if(!lua_isnil(l,-1)){
        const double fraction=lua_tonumber(l,-1);
        require(l,lua_type(l,-1)==LUA_TNUMBER&&isfinite(fraction)&&fraction>=0&&fraction<.5&&
                   float(fraction)<.5f&&(fraction==0||float(fraction)>0),
                "shadow cascade transition fraction must be in [0,0.5)");
        c.transition_fraction=float(fraction);
    }
    lua_pop(l,2);
}
int parse(lua_State *l) {
    auto &p = *static_cast<Parse *>(script::script_native_context(l));
    require(l, !p.assigned && lua_istable(l, 1), "one client_config table required");
    auto &c = *p.out;
    lua_read::keys(l,1,{"title","scenario_title","font","console","inventory_popup","menu","session_menu","saves","hud_art","hud_presentation","cursor_art","portrait","local_player","player_colors",
        "input","actions","group_input","edge_pan_pixels","order_marker_seconds","placement_snap_radius","placement_grid_radius","selection_ring_padding","selection_ring_width",
        "snap_toggle_input","placement_snap_enabled","camera_pitch","camera_fov","min_height","max_height","camera_height","camera_speed","zoom_step","drag_threshold","pick_radius",
        "shadow_extent","shadow_caster_margin","shadow_depth","shadow_bias","shadow_cascades","exposure","sun_intensity","ao_radius","ao_strength","ao_bias","fog_memory_darkness",
        "rim_strength","rim_power","fog_density","fog_falloff","fog_base","group_double_click_ms","window_width","window_height","hud_height","map_side","header_height",
        "frame_hz","background_frame_hz","max_catchup","presentation","shadow_resolution","shadow_pcf","ao_samples","terrain_texture_cells","colors","sun_rotation","sky","bounce","rim","fog"});
    string(l, 1, "title", c.title, sizeof(c.title));
    string(l, 1, "scenario_title", c.scenario_title, sizeof(c.scenario_title));
    string(l, 1, "font", c.font, sizeof(c.font));
    lua_read::field(l,1,"inventory_popup");
    if(!lua_isnil(l,-1)){
        require(l,lua_istable(l,-1),"inventory popup configuration");const int t=lua_gettop(l);auto &v=c.inventory_popup;
        lua_read::keys(l,t,{"input","open","title","close","equip","unequip","hint","carried","equipment","empty","width_percent","max_width","height_percent","max_height","padding","gap","row_height","font_size","frame_border","storage_max_width","storage_max_height","drag_threshold","drag_preview_size","drag_target_percent","physical"});
#define INV_TEXT(k) string(l,t,#k,v.k,sizeof(v.k));require(l,*v.k&&text_valid(v.k,strlen(v.k)),"inventory popup label")
        INV_TEXT(input);INV_TEXT(open);INV_TEXT(title);INV_TEXT(close);INV_TEXT(equip);INV_TEXT(unequip);INV_TEXT(hint);INV_TEXT(carried);INV_TEXT(equipment);INV_TEXT(empty);
#undef INV_TEXT
#define INV_INT(k,lo,hi) v.k=integer(l,t,#k,lo,hi)
        INV_INT(width_percent,40,100);INV_INT(max_width,320,1920);INV_INT(height_percent,50,100);INV_INT(max_height,320,1080);
        INV_INT(padding,8,32);INV_INT(gap,2,12);INV_INT(row_height,24,64);INV_INT(font_size,12,24);INV_INT(frame_border,4,24);INV_INT(storage_max_width,320,1920);INV_INT(storage_max_height,320,1080);INV_INT(drag_threshold,1,32);INV_INT(drag_preview_size,16,96);INV_INT(drag_target_percent,1,50);
#undef INV_INT
        lua_read::field(l,t,"physical");
        if(!lua_isnil(l,-1)){
            require(l,lua_istable(l,-1),"physical inventory popup configuration");const int pt=lua_gettop(l);auto &physical=v.physical;
            lua_read::keys(l,pt,{"vicinity","read_only","body_load","capacity","portrait_size","grid","inspect","corpse","layout"});
#define PHYSICAL_TEXT(k) string(l,pt,#k,physical.k,sizeof(physical.k));require(l,*physical.k&&text_valid(physical.k,strlen(physical.k)),"physical inventory label")
            PHYSICAL_TEXT(vicinity);PHYSICAL_TEXT(read_only);PHYSICAL_TEXT(body_load);PHYSICAL_TEXT(capacity);
            lua_read::field(l,pt,"corpse");const bool corpse_label=!lua_isnil(l,-1);lua_pop(l,1);
            if(corpse_label){PHYSICAL_TEXT(corpse);}
#undef PHYSICAL_TEXT
            physical.portrait_size=integer(l,pt,"portrait_size",32,256);
            require(l,physical.portrait_size<=v.max_height-4*v.row_height-2*v.padding-5*v.gap,"physical portrait layout budget");physical.present=true;
            lua_read::field(l,pt,"layout");
            if(!lua_isnil(l,-1)){
                require(l,lua_istable(l,-1),"physical three-pane layout configuration");
                const int lt=lua_gettop(l);auto &q=physical.layout;
                lua_read::keys(l,lt,{"character","no_storage","all","ground","bodies","storage","vicinity_weight","character_weight","equipment_weight","slot_columns","slot_min_width","slot_height","slot_icon","slot_visible_rows"});
#define LAYOUT_TEXT(k) string(l,lt,#k,q.k,sizeof(q.k));require(l,*q.k&&text_valid(q.k,strlen(q.k)),"physical layout label")
                LAYOUT_TEXT(character);LAYOUT_TEXT(no_storage);LAYOUT_TEXT(all);LAYOUT_TEXT(ground);LAYOUT_TEXT(bodies);LAYOUT_TEXT(storage);
#undef LAYOUT_TEXT
                q.vicinity_weight=integer(l,lt,"vicinity_weight",1,16);q.character_weight=integer(l,lt,"character_weight",1,16);q.equipment_weight=integer(l,lt,"equipment_weight",1,16);
                q.slot_columns=integer(l,lt,"slot_columns",1,12);q.slot_min_width=integer(l,lt,"slot_min_width",40,160);
                q.slot_height=integer(l,lt,"slot_height",v.row_height,144);q.slot_icon=integer(l,lt,"slot_icon",20,q.slot_min_width);
                q.slot_visible_rows=integer(l,lt,"slot_visible_rows",1,8);
                require(l,q.slot_icon+v.font_size+2*v.gap<=q.slot_height&&q.slot_icon+v.gap<=q.slot_min_width,"physical equipment card layout");
                q.present=true;
            }
            lua_pop(l,1);
            lua_read::field(l,pt,"inspect");
            if(!lua_isnil(l,-1)){
                require(l,lua_istable(l,-1),"physical inspection configuration");const int it=lua_gettop(l);auto &inspect=physical.inspect;
                lua_read::keys(l,it,{"target_width","target_height","refresh_hz","display_height","min_vicinity_rows","yaw","pitch","margin"});
                inspect.target_width=integer(l,it,"target_width",64,512);inspect.target_height=integer(l,it,"target_height",64,512);
                inspect.refresh_hz=integer(l,it,"refresh_hz",1,60);inspect.display_height=integer(l,it,"display_height",64,physical.layout.present?512:384);
                inspect.min_vicinity_rows=integer(l,it,"min_vicinity_rows",1,4);
                inspect.yaw=lua_read::real(l,it,"yaw",-3.141593f,3.141593f);inspect.pitch=lua_read::real(l,it,"pitch",-1.2f,1.2f);
                inspect.margin=lua_read::real(l,it,"margin",1,2);inspect.present=true;
                require(l,portrait_inspection_valid(inspect)&&
                    (physical.layout.present||uint64_t(inspect.display_height)+uint64_t(5+inspect.min_vicinity_rows)*v.row_height+2*v.padding+6*v.gap<=v.max_height),
                    "physical inspection layout budget");
            }
            lua_pop(l,1);
            lua_read::field(l,pt,"grid");
            if(!lua_isnil(l,-1)){
                require(l,lua_istable(l,-1),"physical grid popup configuration");const int gt=lua_gettop(l);auto &grid=physical.grid;
                lua_read::keys(l,gt,{"heading","unavailable","hint","rotate_input","fits","blocked","max_cells","cell_px","min_cell_px","height_percent","quantity"});
#define GRID_TEXT(k) string(l,gt,#k,grid.k,sizeof(grid.k));require(l,*grid.k&&text_valid(grid.k,strlen(grid.k)),"grid inventory label")
                GRID_TEXT(heading);GRID_TEXT(unavailable);GRID_TEXT(hint);GRID_TEXT(rotate_input);GRID_TEXT(fits);GRID_TEXT(blocked);
#undef GRID_TEXT
                grid.max_cells=integer(l,gt,"max_cells",1,256);grid.cell_px=integer(l,gt,"cell_px",20,96);grid.min_cell_px=integer(l,gt,"min_cell_px",16,grid.cell_px);grid.height_percent=integer(l,gt,"height_percent",50,100);
                lua_read::field(l,gt,"quantity");
                if(!lua_isnil(l,-1)){
                    require(l,lua_istable(l,-1),"physical grid quantity configuration");const int qt=lua_gettop(l);auto &q=grid.quantity;
                    lua_read::keys(l,qt,{"input","title","confirm","cancel","invalid","width"});
#define QUANTITY_TEXT(k) string(l,qt,#k,q.k,sizeof(q.k));require(l,*q.k&&text_valid(q.k,strlen(q.k)),"grid quantity label")
                    QUANTITY_TEXT(input);QUANTITY_TEXT(title);QUANTITY_TEXT(confirm);QUANTITY_TEXT(cancel);QUANTITY_TEXT(invalid);
#undef QUANTITY_TEXT
                    q.width=integer(l,qt,"width",160,v.max_width);
                    const uint32_t minimum_height=uint32_t(client_min_window_height)*grid.height_percent/100;
                    const uint32_t dialog_height=4*v.row_height+3*v.gap+4*v.padding;
                    require(l,dialog_height<=v.max_height&&dialog_height<=minimum_height,"grid quantity layout budget");
                    q.present=true;
                }
                lua_pop(l,1);
                grid.present=true;
            }
            lua_pop(l,1);
            if(physical.layout.present){
                const auto &q=physical.layout;
                const uint32_t minimum_width=uint32_t(client_min_window_width)*v.width_percent/100;
                const uint32_t minimum_height=uint32_t(client_min_window_height)*(physical.grid.present?physical.grid.height_percent:v.height_percent)/100;
                const uint32_t width=minimum_width<v.max_width?minimum_width:v.max_width;
                const uint32_t height=minimum_height<v.max_height?minimum_height:v.max_height;
                const uint32_t weights=q.vicinity_weight+q.character_weight+q.equipment_weight;
                require(l,physical.inspect.present&&physical.grid.present&&width>2*v.padding+4*v.gap&&
                    uint64_t(width-2*v.padding-4*v.gap)*q.equipment_weight>=uint64_t(q.slot_min_width)*weights&&
                    uint64_t(width-2*v.padding-4*v.gap)*q.vicinity_weight>=uint64_t(q.slot_min_width)*weights&&
                    uint64_t(width-2*v.padding-4*v.gap)*q.character_weight>=uint64_t(q.slot_min_width)*weights&&
                    height>2*v.padding+4*v.row_height+4*v.gap+q.slot_height,"physical three-pane viewport budget");
            }
        }
        lua_pop(l,1);
        require(l,v.row_height>=v.font_size+4&&v.max_height>=6*v.row_height+2*v.padding+5*v.gap,"inventory popup layout budget");v.present=true;
    }
    lua_pop(l,1);
    lua_read::field(l,1,"menu");require(l,lua_istable(l,-1),"main menu");
    const int menu=lua_gettop(l);
    lua_read::keys(l,menu,{"title","start","exit","settings","connect","connect_title","address_label","port_label","connect_scope","connect_invalid","connect_mods","connect_failed","connect_button","connect_host","connect_height","background","settings_title","foreground_label","background_label","volume_label","fullscreen_label","apply_label","cancel_label","settings_height","settings_row_height","settings_font","settings_step","volume_step","settings_help","width_percent","max_width","height","padding","frame_border","gap","title_height","map_height","button_height","title_font","map_font","button_font"});
    string(l,menu,"title",c.menu.title,sizeof(c.menu.title));string(l,menu,"start",c.menu.start,sizeof(c.menu.start));string(l,menu,"exit",c.menu.exit,sizeof(c.menu.exit));
    #define MENU_LABEL(k) string(l,menu,#k,c.menu.k,sizeof(c.menu.k));require(l,*c.menu.k,"empty menu label")
    require(l,*c.menu.title&&*c.menu.start&&*c.menu.exit,"empty menu label");
    // Missing path intentionally means an unillustrated custom menu.
    lua_read::field(l,menu,"background");
    if(!lua_isnil(l,-1)){
        lua_read::string_at(l,-1,c.menu.background,sizeof(c.menu.background),"menu background path");
        require(l,path_valid(c.menu.background,strlen(c.menu.background)),"invalid menu background path");
    }
    lua_pop(l,1);
    MENU_LABEL(settings);MENU_LABEL(connect);MENU_LABEL(connect_title);MENU_LABEL(address_label);MENU_LABEL(port_label);
    MENU_LABEL(connect_scope);MENU_LABEL(connect_invalid);MENU_LABEL(connect_mods);MENU_LABEL(connect_failed);MENU_LABEL(connect_button);MENU_LABEL(connect_host);MENU_LABEL(settings_title);MENU_LABEL(foreground_label);MENU_LABEL(background_label);
    MENU_LABEL(volume_label);MENU_LABEL(fullscreen_label);MENU_LABEL(apply_label);MENU_LABEL(cancel_label);
#undef MENU_LABEL
#define M(k,lo,hi) c.menu.k=integer(l,menu,#k,lo,hi)
    M(width_percent,40,100);M(max_width,320,960);M(height,160,640);
    M(padding,0,96);M(frame_border,1,48);M(gap,0,64);M(title_height,32,120);M(map_height,24,80);M(button_height,32,100);
    M(title_font,12,72);M(map_font,12,40);M(button_font,12,48);
    M(settings_height,280,640);M(connect_height,280,640);M(settings_row_height,28,64);M(settings_font,12,32);
    M(settings_step,1,20);M(volume_step,1,25);
    parse_settings_help(l,menu,c.menu.settings_help);
#undef M
    net::NetAddress endpoint{};
    require(l,net::net_tcp_endpoint(&endpoint,c.menu.connect_host,1,false).status==net::net_ok&&2*c.menu.frame_border<=c.menu.padding&&2*c.menu.padding+5*c.menu.gap+c.menu.title_height+c.menu.map_height+4*c.menu.button_height<=c.menu.height&&
              2*c.menu.padding+4*c.menu.gap+c.menu.title_height+4*c.menu.settings_row_height<=c.menu.connect_height&&
              2*c.menu.padding+6*c.menu.gap+c.menu.title_height+6*c.menu.settings_row_height<=c.menu.settings_height&&
              c.menu.settings_font<=c.menu.settings_row_height&&
              2*c.menu.padding< c.menu.max_width&&2*c.menu.padding<960*c.menu.width_percent/100&&
              c.menu.title_font<=c.menu.title_height&&c.menu.map_font<=c.menu.map_height&&c.menu.button_font<=c.menu.button_height,
              "menu content exceeds minimum viewport");
    lua_pop(l,1);
    lua_read::field(l,1,"session_menu");require(l,lua_istable(l,-1),"session menu");
    const int session=lua_gettop(l);auto &style=c.session_menu;
    lua_read::keys(l,session,{"maps","mods","back","launch","previous","next","empty","selected","enabled","required","disabled",
        "result","height","rows","title_height","tabs_height","row_height","nav_height","status_height","font","status_font","seed_label","seed_invalid"});
#define SL(k) string(l,session,#k,style.k,sizeof(style.k));require(l,*style.k,"empty session menu label")
    SL(maps);SL(mods);SL(back);SL(launch);SL(previous);SL(next);SL(empty);SL(selected);SL(enabled);SL(required);SL(disabled);SL(seed_label);SL(seed_invalid);
#undef SL
    lua_read::field(l,session,"result");require(l,lua_istable(l,-1)&&lua_objlen(l,-1)==SESSION_RESOLVE_LIMIT+1,"session result labels");
    lua_read::dense_array(l,lua_gettop(l),SESSION_RESOLVE_LIMIT+1,LUA_TSTRING);
    for(uint32_t i=0;i<=SESSION_RESOLVE_LIMIT;++i){
        lua_rawgeti(l,-1,int(i+1));lua_read::string_at(l,-1,style.result[i],sizeof(style.result[i]),"session result label");
        require(l,text_valid(style.result[i],strlen(style.result[i])),"invalid session result text");lua_pop(l,1);
    }
    lua_pop(l,1);
#define S(k,lo,hi) style.k=integer(l,session,#k,lo,hi)
    S(height,240,640);S(rows,1,16);S(title_height,24,80);S(tabs_height,24,80);S(row_height,24,80);
    S(nav_height,24,80);S(status_height,20,80);S(font,12,40);S(status_font,12,32);
#undef S
    require(l,2*c.menu.padding+(style.rows+5)*c.menu.gap+style.title_height+style.tabs_height+(style.rows+1)*style.row_height+
        2*style.nav_height+style.status_height<=style.height&&c.menu.map_font<=style.title_height&&style.font<=style.tabs_height&&
        style.font<=style.row_height&&style.font<=style.nav_height&&style.status_font<=style.status_height,"session menu exceeds minimum viewport");
    lua_pop(l,1);
    lua_read::field(l,1,"saves");
    if(!lua_isnil(l,-1)){
        require(l,lua_istable(l,-1),"save settings");const int saves=lua_gettop(l);auto &v=c.saves;
        lua_read::keys(l,saves,{"directory","load","title","empty","help","failed","file_mib","scratch_mib","rows","slots"});
#define SAVE_LABEL(k) string(l,saves,#k,v.k,sizeof(v.k));require(l,*v.k,"empty save label")
        SAVE_LABEL(directory);SAVE_LABEL(load);SAVE_LABEL(title);SAVE_LABEL(empty);SAVE_LABEL(help);SAVE_LABEL(failed);
#undef SAVE_LABEL
        for(const char *p=v.directory;*p;++p)require(l,(*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='-',"invalid save directory name");
        v.file_mib=integer(l,saves,"file_mib",1,1024);v.scratch_mib=integer(l,saves,"scratch_mib",1,1024);
        v.rows=integer(l,saves,"rows",1,10000000);v.slots=integer(l,saves,"slots",1,4096);v.enabled=true;
        require(l,2*c.menu.padding+(style.rows+6)*c.menu.gap+style.title_height+style.tabs_height+(style.rows+1)*style.row_height+
                    3*style.nav_height+style.status_height<=style.height,"save action does not fit session menu");
    }
    lua_pop(l,1);
    lua_read::field(l,1,"console");require(l,lua_istable(l,-1),"console configuration");
    const int console=lua_gettop(l);
    lua_read::keys(l,console,{"enabled","local_eval","input","title","hint","prompt","panel_alpha","line_bytes","history_entries","scrollback_rows","commands","fields",
        "lua_memory_kib","lua_source_bytes","lua_instructions","lua_references","schema_source_bytes","custom","height_percent","padding","gap","row_height","input_height","font_size","field_padding","field_border","debug","edit_history"});
    auto &con=c.console;
    string(l,console,"input",con.input,sizeof(con.input));string(l,console,"title",con.title,sizeof(con.title));string(l,console,"hint",con.hint,sizeof(con.hint));string(l,console,"prompt",con.prompt,sizeof(con.prompt));
    con.panel_alpha=lua_read::real(l,console,"panel_alpha",0.5f,1.f);
    require(l,text_valid(con.input,strlen(con.input))&&text_valid(con.title,strlen(con.title))&&text_valid(con.hint,strlen(con.hint))&&text_valid(con.prompt,strlen(con.prompt)),"console text/input");
    lua_read::field(l,console,"enabled");require(l,lua_isboolean(l,-1),"console enabled");con.enabled=lua_toboolean(l,-1);lua_pop(l,1);
    lua_read::field(l,console,"local_eval");require(l,lua_isboolean(l,-1),"console local eval");con.local_eval=lua_toboolean(l,-1);lua_pop(l,1);
#define CON(k,lo,hi) con.k=integer(l,console,#k,lo,hi)
    CON(line_bytes,64,4096);CON(history_entries,1,128);CON(scrollback_rows,2,64);CON(commands,5,256);CON(fields,1,64);
    CON(lua_memory_kib,128,8192);CON(lua_source_bytes,64,4096);CON(lua_instructions,1000,1000000);CON(lua_references,1,128);CON(schema_source_bytes,64,1024*1024);
    CON(height_percent,30,90);CON(padding,0,40);CON(gap,0,16);CON(row_height,16,40);CON(input_height,24,64);CON(font_size,12,24);CON(field_padding,0,12);CON(field_border,1,4);
#undef CON
    lua_read::field(l,console,"edit_history");
    if(!lua_isnil(l,-1)){
        require(l,lua_istable(l,-1),"console edit history table");
        const int history=lua_gettop(l);
        lua_read::keys(l,history,{"records","bytes"});
        con.edit_history_records=integer(l,history,"records",1,1024);
        con.edit_history_bytes=integer(l,history,"bytes",1,1024*1024);
    }
    lua_pop(l,1);
    require(l,con.row_height>=con.font_size&&con.input_height>=con.font_size+2*con.field_padding&&
              2*con.padding+con.input_height+2*con.row_height+3*con.gap<640*con.height_percent/100,
              "console layout too small");
    require(l,!con.local_eval||con.enabled,"local eval requires enabled console");
    con.custom_count=array(l,console,"custom",con.lua_references);
    require(l,con.custom_count<=con.commands&&(!con.custom_count||con.enabled),"console custom command budget");
    auto *custom=con.custom_count?static_cast<ConsoleCommandAsset *>(assets::asset_allocate(p.arena,size_t(con.custom_count)*sizeof(ConsoleCommandAsset),alignof(ConsoleCommandAsset))):nullptr;
    require(l,!con.custom_count||custom,"console command allocation");
    for(uint32_t i=0;i<con.custom_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int entry=lua_gettop(l);
        lua_read::keys(l,entry,{"key","help","source","schema"});
        auto &out=custom[i];
        string(l,entry,"key",out.key,sizeof(out.key));string(l,entry,"help",out.help,sizeof(out.help));string(l,entry,"source",out.source,sizeof(out.source));
        lua_read::field(l,entry,"schema");
        if(!lua_isnil(l,-1)){
            lua_read::string_at(l,-1,out.schema_path,sizeof(out.schema_path),"console argument schema path");
            require(l,path_valid(out.schema_path,strlen(out.schema_path)),"invalid console argument schema path");
        }else out.schema_path[0]=0;
        lua_pop(l,1);
        require(l,lua_read::key_valid(out.key,strlen(out.key))&&!strchr(out.key,':')&&text_valid(out.help,strlen(out.help))&&path_valid(out.source,strlen(out.source)),"console command descriptor");
        for(uint32_t j=0;j<i;++j)require(l,strcmp(out.key,custom[j].key)!=0,"duplicate console command");
        lua_pop(l,1);
    }
    con.custom=custom;lua_pop(l,1);
    lua_read::field(l,console,"debug");require(l,lua_istable(l,-1),"debug popup configuration");
    const int debug=lua_gettop(l);auto &dbg=con.debug;
    lua_read::keys(l,debug,{"enabled","title","close","help","unavailable","local_match","labels","width_percent","max_width",
                            "margin","padding","gap","row_height","font_size","border_width","refresh_ms"});
    lua_read::field(l,debug,"enabled");require(l,lua_isboolean(l,-1),"debug enabled");dbg.enabled=lua_toboolean(l,-1);lua_pop(l,1);
    require(l,!dbg.enabled||con.enabled,"debug requires console");
    string(l,debug,"title",dbg.title,sizeof(dbg.title));string(l,debug,"close",dbg.close,sizeof(dbg.close));
    string(l,debug,"help",dbg.help,sizeof(dbg.help));string(l,debug,"unavailable",dbg.unavailable,sizeof(dbg.unavailable));
    string(l,debug,"local_match",dbg.local_match,sizeof(dbg.local_match));
    const char *debug_texts[]{dbg.title,dbg.close,dbg.help,dbg.unavailable,dbg.local_match};
    for(auto *v:debug_texts)require(l,text_valid(v,strlen(v)),"debug text");
    require(l,array(l,debug,"labels",DEBUG_METRIC_COUNT)==DEBUG_METRIC_COUNT,"debug metric labels");
    for(uint32_t i=0;i<DEBUG_METRIC_COUNT;++i){
        lua_rawgeti(l,-1,int(i+1));lua_read::string_at(l,-1,dbg.labels[i],sizeof(dbg.labels[i]),"debug label");
        require(l,text_valid(dbg.labels[i],strlen(dbg.labels[i])),"debug label text");lua_pop(l,1);
    }
    lua_pop(l,1);
#define DBG(k,lo,hi) dbg.k=integer(l,debug,#k,lo,hi)
    DBG(width_percent,30,90);DBG(max_width,320,960);DBG(margin,0,40);DBG(padding,0,40);
    DBG(gap,0,12);DBG(row_height,16,40);DBG(font_size,12,24);DBG(border_width,1,4);DBG(refresh_ms,100,2000);
#undef DBG
    require(l,dbg.row_height>=dbg.font_size+2*dbg.border_width&&
       uint64_t(dbg.row_height)*(DEBUG_METRIC_COUNT+2)+uint64_t(dbg.gap)*(DEBUG_METRIC_COUNT+1)+2ull*dbg.padding+dbg.margin<=640,
       "debug layout too tall");
    lua_pop(l,1);
    lua_pop(l,1);
    parse_hud_art(l,p,c.hud_art);
    parse_actions(l,c);
    parse_cursor_art(l,p,c.cursor_art);
    parse_portrait(l,c.portrait);
    string(l,1,"local_player",c.local_player_id,sizeof(c.local_player_id));
    require(l,lua_read::key_valid(c.local_player_id,strlen(c.local_player_id)),"invalid local player id");
    c.color_count=array(l,1,"player_colors",max_array_size<ClientPlayerColor>());
    auto *colors=static_cast<ClientPlayerColor *>(assets::asset_allocate(p.arena,size_t(c.color_count)*sizeof(ClientPlayerColor),alignof(ClientPlayerColor)));
    require(l,c.color_count&&colors,"player color budget");
    for(uint32_t i=0;i<c.color_count;++i){
        lua_rawgeti(l,-1,int(i+1));const int t=lua_gettop(l);
        lua_read::keys(l,t,{"id","tint"});
        string(l,t,"id",colors[i].id,sizeof(colors[i].id));require(l,lua_read::key_valid(colors[i].id,strlen(colors[i].id)),"invalid player color id");
        rgb(l,t,"tint",colors[i].tint);lua_pop(l,1);
    }
    lua_pop(l,1);
    qsort(colors,c.color_count,sizeof(*colors),[](const void *a,const void *b){return strcmp(static_cast<const ClientPlayerColor *>(a)->id,static_cast<const ClientPlayerColor *>(b)->id);});
    for(uint32_t i=1;i<c.color_count;++i)require(l,strcmp(colors[i-1].id,colors[i].id),"duplicate player color");
    c.player_colors=colors;
    require(l, array(l, 1, "input", INPUT_CONTROL_COUNT) == INPUT_CONTROL_COUNT, "input control keys required");
    for (unsigned i = 0; i < INPUT_CONTROL_COUNT; ++i) {
        lua_rawgeti(l, -1, int(i + 1));
        lua_read::string_at(l, -1, c.input[i], sizeof(c.input[i]),"invalid client string");
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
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
    I(group_double_click_ms,100,1000);
    I(window_width, client_min_window_width, 3840);
    I(window_height, client_min_window_height, 2160);
    I(hud_height, 120, 240);
    I(map_side, 64, c.hud_height - 24);
    I(header_height, 30, 80);
    lua_read::field(l,1,"hud_presentation");
    if(!lua_isnil(l,-1)){
        require(l,lua_istable(l,-1),"HUD presentation configuration");const int t=lua_gettop(l);auto &q=c.hud_presentation;
        lua_read::keys(l,t,{"command_width_percent","command_max_px","command_columns","command_label_min_px","portrait_max_px","clock_width","population_width","resource_cell_width","help_width","help_font"});
        q.command_width_percent=integer(l,t,"command_width_percent",20,34);
        q.command_max_px=integer(l,t,"command_max_px",32,96);
        q.command_columns=integer(l,t,"command_columns",6,10);
        q.command_label_min_px=integer(l,t,"command_label_min_px",32,q.command_max_px);
        q.portrait_max_px=integer(l,t,"portrait_max_px",48,180);
        q.clock_width=integer(l,t,"clock_width",96,180);
        q.population_width=integer(l,t,"population_width",64,120);
        q.resource_cell_width=integer(l,t,"resource_cell_width",64,144);
        q.help_width=integer(l,t,"help_width",240,600);q.help_font=integer(l,t,"help_font",12,22);
        require(l,c.hud_height>=160&&c.header_height>=36,"HUD presentation minimum height");
        q.present=true;
    }
    lua_pop(l,1);
    I(frame_hz,minimum_foreground_fps,maximum_foreground_fps);I(background_frame_hz,1,c.frame_hz);I(max_catchup,1,8);
    lua_read::field(l,1,"presentation");
    require(l,lua_istable(l,-1),"presentation ECS limits");
    const int view=lua_gettop(l);
    lua_read::keys(l,view,{"max_entities","max_components","max_archetypes"});
    c.presentation_limits.max_entities=uint32_t(integer(l,view,"max_entities",1,10000000));
    c.presentation_limits.max_components=uint32_t(integer(l,view,"max_components",1,65536));
    c.presentation_limits.max_archetypes=uint32_t(integer(l,view,"max_archetypes",1,65536));
    lua_pop(l,1);

    I(shadow_resolution, 128, 8192); I(shadow_pcf,0,4); I(ao_samples,0,32); I(terrain_texture_cells,1,128);
    parse_shadow_cascades(l,c.shadow_cascades);
#undef I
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
uint32_t client_ground_capacity(const MatchConfig &match,const Content &content){
    if(!content.physical_inventory_profile)return 0;
    const uint64_t count=uint64_t(match.inventory.max_instances)+match.inventory.max_ground_stacks;
    return uint32_t(count<match.world.ecs.max_entities?count:match.world.ecs.max_entities);
}
bool client_presentation_config(const ClientConfig &view,const MatchConfig &match,const Content &content,
                                PresentationAssetCounts assets,ecs::EcsConfig *out){
    const auto limits=view.presentation_limits;
    if(!out||!limits.max_entities||!limits.max_components||!limits.max_archetypes||
       !assets.actor_entities||(content.object_count&&!content.objects))return false;
    // Every actor owns at most this many actual proxy/body/attachment entities.
    // Product fits uint64_t; reject early against the authored view ceiling
    // before adding the independent categories.
    uint64_t required=uint64_t(actor_body_limit(match.actors))*assets.actor_entities;
    if(required>limits.max_entities)return false;
    // Resource-bearing objects are represented by deposit roots, not another
    // map-object proxy. The remaining authored objects each bind one root.
    for(uint32_t i=0;i<content.object_count;++i)required+=content.objects[i].resource==nullptr;
    // construction_remaining is a lifetime quota (decremented on placement,
    // not returned on completion). At most one HQ root per match player.
    required+=uint64_t(assets.deposits)+match.construction_limit+match.player_count+
        assets.scenery+assets.bridges+uint64_t(assets.water)+assets.audio_emitters;
    constexpr uint32_t terrain_entities=1,camera_entities=1,light_entities=1;
    required+=client_ground_capacity(match,content);
    required+=terrain_entities+camera_entities+light_entities+uint64_t(match.stains.fluid_count!=0); // one optional visible stain snapshot
    if(required>limits.max_entities)return false;
    *out={uint32_t(required),limits.max_components,limits.max_archetypes};
    return true;
}
bool client_pacing_valid(uint32_t foreground,uint32_t background,uint32_t max_catchup,uint64_t step_ns){
    if(!foreground||!background||background>foreground||!max_catchup||!step_ns||step_ns>UINT64_MAX/max_catchup)return false;
    constexpr uint64_t ns_per_second=1000000000;
    const uint64_t slow_period=(ns_per_second+background-1)/background;
    return slow_period<=step_ns*max_catchup;
}
bool client_pacing_valid(const ClientConfig &view,const MatchConfig &match){
    return client_pacing_valid(view.frame_hz,view.background_frame_hz,view.max_catchup,match.step_ns);
}
bool client_view_bind(const ClientConfig &view,const MatchConfig &match,uint32_t *out){
    if(!out||!view.player_colors||!match.players||view.color_count!=match.player_count)return false;
    uint32_t local=UINT32_MAX;
    for(uint32_t i=0;i<match.player_count;++i){
        if(strcmp(view.player_colors[i].id,match.players[i].id))return false;
        if(!strcmp(view.local_player_id,match.players[i].id))local=i;
    }
    if(local==UINT32_MAX)return false;
    *out=local;return true;
}
} // namespace veingine::examples::veinbash
