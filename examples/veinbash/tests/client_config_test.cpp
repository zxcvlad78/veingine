#include "content/client_config.hpp"
#include "content/match_config.hpp"
#include "veingine/loop/core.hpp"
#include "client/input/camera_scroll.hpp"
#include "content/client_visuals.hpp"
#include "content/prefab.hpp"
#include "content/content.hpp"
#include "presentation/world.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "asset_wait.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v = veingine::examples::veinbash;
namespace a = veingine::assets;
static void check(bool valid,const char *label) {
    if(!valid){fprintf(stderr,"Veinbash client configuration: %s\n",label);exit(1);}
}
int main(int argc,char **argv){
    check(argc==3,"config root/key arguments");
    using v::client::camera_scroll;
    auto pan=camera_scroll(false,true,true,false,false,0,0,1280,800,10);
    check(pan.x>0&&pan.z<0&&fabsf(hypotf(pan.x,pan.z)-1)<1e-6f,"arrow diagonal normalized");
    pan=camera_scroll(false,false,false,false,true,1279,799,1280,800,10);
    check(pan.x>0&&pan.z>0&&fabsf(hypotf(pan.x,pan.z)-1)<1e-6f,"screen corner edge pan");
    pan=camera_scroll(true,false,false,false,true,1279,400,1280,800,10);
    check(pan.x==-1&&pan.z==0,"arrow overrides opposite edge");
    pan=camera_scroll(false,false,false,false,false,1279,799,1280,800,10);
    check(pan.x==0&&pan.z==0,"no edge during drag/focus loss");
    pan=camera_scroll(false,false,false,false,true,-1,50,1280,800,10);
    check(pan.x==0&&pan.z==0,"pointer outside window does not pan");
    auto *server=a::asset_server_create({argv[1],3,2,1,1,1024,64*1024,4*1024*1024,4096});
    a::AssetTypeId type{};a::AssetHandle handle{};a::AssetInfo info{};
    check(server&&a::asset_register(server,v::client_config_loader(),&type)==a::ASSET_OK &&
          a::asset_request(server,type,argv[2],0,&handle)==a::ASSET_OK &&
          veinbash_test::wait_asset(server,handle,&info,5000) && info.state==a::ASSET_READY,
          "authored client configuration through AssetServer");
    const auto *c=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
    check(c&&c->color_count&&c->local_player_id[0]&&c->hud_art.columns>0,"validated dynamic definitions");
    check(c->menu.background[0],"authored menu background asset path");
    check(c->console.edit_history_records&&c->console.edit_history_bytes,"authored optional console edit history budget");
    check(c->hud_presentation.present&&c->hud_presentation.command_max_px>=c->hud_presentation.command_label_min_px&&
        c->frame_hz==60&&c->background_frame_hz==20,"shipped adaptive HUD and unchanged frame caps");
    check(c->hud_art.top_resource_count&&c->hud_art.top_resources&&c->hud_art.top_resources[0].key[0],"authored top resource pins");
    check(c->menu.settings_help.present&&c->menu.settings_help.foreground[0]&&c->menu.settings_help.background[0]&&
          c->menu.settings_help.volume[0]&&c->menu.settings_help.fullscreen[0],"authored settings tooltips");
    check(c->frame_hz>=20&&c->background_frame_hz>0&&c->background_frame_hz<=c->frame_hz,"validated frame limits");
    check(v::portrait_settings_valid(c->portrait),"validated authored portrait settings");
    check(!strcmp(c->input[v::CAMERA_LEFT],"Left")&&!strcmp(c->input[v::CAMERA_RIGHT],"Right")&&
        !strcmp(c->input[v::CAMERA_UP],"Up")&&!strcmp(c->input[v::CAMERA_DOWN],"Down")&&
        !strcmp(c->actions[v::HUD_MOVE].hint,"W")&&!strcmp(c->actions[v::HUD_ATTACK].hint,"A")&&
        !strcmp(c->actions[v::HUD_STOP].hint,"S")&&!strcmp(c->actions[v::HUD_GATHER].hint,"D"),
        "authored arrows for camera, WASD for orders");
    v::MatchPlayerDef players[]{{"covenant","west",false},{"wayfarers","east",true}};
    v::MatchConfig match{};match.players=players;match.player_count=2;
    uint32_t local{};check(v::client_view_bind(*c,match,&local)&&local==0,"local view binds unique authored match owner");
    // Exact view accounting is independent of the authoritative entity cap.
    const v::MapObject objects[]{{"stone",0,0,0,1,1,1},{"tree",0,0,0,1,1,1,"wood"},{"ruin",0,0,0,1,1,1}};
    v::Content content{};content.objects=objects;content.object_count=3;
    match.actors.max_actors=10;match.actors.max_bodies=12;match.construction_limit=3;match.world.ecs.max_entities=4096;
    const v::PresentationAssetCounts counts{7,4,5,2,8,true};
    veingine::ecs::EcsConfig view{};
    check(c->presentation_limits.max_entities>0&&c->presentation_limits.max_components>0&&
          c->presentation_limits.max_archetypes>0&&
          v::client_presentation_config(*c,match,content,counts,&view)&&view.max_entities==114&&
          view.max_components==c->presentation_limits.max_components&&view.max_archetypes==c->presentation_limits.max_archetypes,
          "actual authored view limits, retained body and loaded-art quota bound");
    match.world.ecs.max_entities=1000000;
    check(v::client_presentation_config(*c,match,content,counts,&view)&&view.max_entities==114,
          "unrelated authority capacity does not reserve view ECS rows");
    auto limited=*c;limited.presentation_limits.max_entities=113;
    const veingine::ecs::EcsConfig sentinel{11,22,33};view=sentinel;
    check(!v::client_presentation_config(limited,match,content,counts,&view)&&
          view.max_entities==sentinel.max_entities&&view.max_components==sentinel.max_components&&
          view.max_archetypes==sentinel.max_archetypes,"insufficient view ceiling rejected transactionally");
    limited.presentation_limits.max_entities=114;
    auto huge=counts;huge.actor_entities=UINT32_MAX;
    check(v::client_presentation_config(limited,match,content,counts,&view)&&view.max_entities==114&&
          !v::client_presentation_config(limited,match,content,huge,&view)&&view.max_entities==114,
          "exact capacity accepted, excessive descendant count rejected");
    // Insufficient native component/signature capacity fails within the view,
    // leaving the actual authority live and unchanged.
    namespace e=veingine::ecs;namespace scene=veingine::scene;
    auto *authority=e::ecs_create({32,16,16});scene::SceneComponents authority_ids{};
    e::EcsEntity root{};v::PresentationWorld presented{};
    check(authority&&scene::scene_register(authority,&authority_ids)==e::ECS_OK&&
          e::ecs_spawn(authority,{&authority_ids.local,1},&root)==e::ECS_OK,"authority capacity fixture");
    const auto before=e::ecs_stats(authority);
    check(!v::presentation_create(&presented,authority,authority_ids,{4,1,16})&&!presented.ecs&&
          v::presentation_create(&presented,authority,authority_ids,{4,16,1}),"independent component/signature limits");
    e::EcsEntity proxy{};
    check(v::presentation_bind(presented,root,&proxy)!=e::ECS_OK&&!proxy.generation,"view signature exhausted without authority changes");
    v::presentation_destroy(&presented);
    check(v::presentation_create(&presented,authority,authority_ids,{4,16,16})&&
          presented.retired_capacity==4&&presented.authority_capacity==32&&
          v::presentation_bind(presented,root,&proxy)==e::ECS_OK,"compact retired snapshot; full authority lookup");
    v::presentation_destroy(&presented);
    const auto after=e::ecs_stats(authority);
    check(e::ecs_alive(authority,root)&&before.entities==after.entities&&before.components==after.components&&
          before.archetypes==after.archetypes&&before.allocated_bytes==after.allocated_bytes,
          "view budget success/failure never mutates authority");
    e::ecs_destroy(authority);
    // Measure real allocations of the same view bootstrap against the prior
    // authority-capacity-derived formula, not a guessed bytes-per-entity.
    match.world.ecs.max_entities=4096;
    authority=e::ecs_create({match.world.ecs.max_entities,16,16});
    check(authority&&scene::scene_register(authority,&authority_ids)==e::ECS_OK,"budget measurement authority");
    const uint32_t previous=match.world.ecs.max_entities+(counts.actor_entities-1)*v::actor_body_limit(match.actors)+
        counts.scenery+counts.bridges+uint32_t(counts.water)+counts.audio_emitters+3;
    const e::EcsConfig previous_config{previous,view.max_components,view.max_archetypes};
    auto measure=[&](e::EcsConfig cfg){
        check(v::presentation_create(&presented,authority,authority_ids,cfg),"measure actual view bootstrap");
        const size_t bytes=e::ecs_stats(presented.ecs).allocated_bytes+scene::hierarchy_stats(presented.hierarchy).allocated_bytes+
            size_t(presented.authority_capacity+presented.retired_capacity)*sizeof(v::PresentationLink);
        v::presentation_destroy(&presented);return bytes;
    };
    const size_t baseline_bytes=measure(previous_config),compact_bytes=measure(view);
    printf("Presentation capacity fixture: %u -> %u entities, %zu -> %zu requested bytes (ECS/hierarchy/link storage)\n",
        previous,view.max_entities,baseline_bytes,compact_bytes);
    check(compact_bytes<baseline_bytes,"actual bounded view bootstrap allocates less requested storage");
    e::ecs_destroy(authority);
    match.step_ns=1000000000ULL/60;
    v::ClientConfig pacing=*c;pacing.frame_hz=60;pacing.background_frame_hz=20;pacing.max_catchup=4;
    check(v::client_pacing_valid(pacing,match),"60/20/4 exact integer-ns pacing accepted");
    auto dropped=[&](uint32_t frames_per_second){
        veingine::loop::LoopState state{};const uint64_t frame=(1000000000ULL+frames_per_second-1)/frames_per_second;
        check(veingine::loop::loop_init(&state,{match.step_ns,match.step_ns*pacing.max_catchup,pacing.max_catchup,0},0)==veingine::loop::LOOP_OK,"pacing loop init");
        for(uint64_t i=1;i<=frames_per_second;++i)check(veingine::loop::loop_frame(&state,i*frame,{})==veingine::loop::LOOP_OK,"nominal background frame");
        return state.stats;
    };
    const auto accepted=dropped(20);
    check(accepted.dropped_ns==0&&accepted.ticks==60,"actual loop no dropped time at accepted pacing");
    pacing.background_frame_hz=10;
    const auto rejected=dropped(10);
    check(!v::client_pacing_valid(pacing,match)&&rejected.dropped_ns>0&&rejected.ticks==40,"actual loop demonstrates rejected 60/10/4 pacing");
    pacing.background_frame_hz=15;
    check(!v::client_pacing_valid(pacing,match),"rounded nanoseconds must fit exact catch-up budget");
    pacing.background_frame_hz=20;pacing.max_catchup=0;
    check(!v::client_pacing_valid(pacing,match),"invalid zero catch-up rejected");
    players[0].id="missing";check(!v::client_view_bind(*c,match,&local),"unknown color binding rejected");
    check(a::asset_release(server,handle)==a::ASSET_OK,"release configuration");
    // Use real Lua schema, including an independently authored three-player fixture.
    const char prefix[]=R"LUA(
local players={{id='north',tint={1,0,0}},{id='west',tint={0,1,0}},{id='east',tint={0,0,1}}}
local conf={title='Test',scenario_title='Test',console={enabled=true,local_eval=false,input='`',title='Console',hint='Close',prompt='> ',panel_alpha=.98,line_bytes=256,history_entries=8,scrollback_rows=8,commands=16,fields=4,lua_memory_kib=512,lua_source_bytes=256,lua_instructions=10000,lua_references=4,schema_source_bytes=8192,custom={},height_percent=50,padding=10,gap=4,row_height=22,input_height=30,font_size=16,field_padding=4,field_border=1,debug={enabled=true,title='Debug',close='Close',help='Toggle',unavailable='N/A',local_match='Local',labels={'Frame','CPU','Color','Shadow','UI','Sim','ECS','Assets','Jobs','Network','GPU'},width_percent=60,max_width=700,margin=10,padding=12,gap=3,row_height=26,font_size=16,border_width=1,refresh_ms=250}},menu={title='Example',start='Begin',settings='Options',connect='Connect',connect_title='Connect local',address_label='Address',port_label='Port',connect_scope='Localhost only',connect_invalid='Invalid address or port',connect_mods='Selected mods unsupported',connect_failed='Connection failed, retry',connect_button='Connect',connect_host='localhost',connect_height=440,exit='Leave',width_percent=70,max_width=600,height=470,padding=24,frame_border=12,gap=12,title_height=64,map_height=32,button_height=58,title_font=44,map_font=24,button_font=28,settings_title='Options',foreground_label='FPS',background_label='Background',volume_label='Volume',fullscreen_label='Fullscreen',apply_label='Apply',cancel_label='Cancel',settings_height=470,settings_row_height=44,settings_font=20,settings_step=5,volume_step=10},session_menu={maps="Maps",mods="Mods",back="Back",launch="Launch",previous="Previous",next="Next",empty="No installed mods",   selected="[Selected]",enabled="[Enabled]",required="[Required]",disabled="[Disabled]",seed_label="Map seed",seed_invalid="Enter an integer from 0 to 4294967295",   result={"Ready","Invalid selection","Missing dependency","Version mismatch","Conflicting mods","Dependency cycle","Conflicting source overrides","Selection limit"},   height=600,rows=3,title_height=42,tabs_height=40,row_height=40,nav_height=36,status_height=32,font=20,status_font=16},local_player='west',player_colors=players,font='a.ttf',cursor_art={paths={"ui/cursors/default.tex","ui/cursors/move.tex","ui/cursors/gather.tex","ui/cursors/gather_wood.tex","ui/cursors/gather_ore.tex","ui/cursors/construct.tex","ui/cursors/haul.tex","ui/cursors/inspect.tex","ui/cursors/invalid.tex","ui/cursors/attack.tex"},hot_x=5,hot_y=4,tools={{key="axe",tile=3},{key="pickaxe",tile=4}}},hud_art={atlas='ui.tex',columns=8,rows=8,tile_size=128,padding=2,frame={0,1,2,3,4,5,6,7},population=25,fallback=31,resources={{key='example',tile=20}},actors={},buildings={}},
 portrait={size=192,refresh_hz=24,vertical_fov=.62,yaw=.22,pitch=.04,actor_center=.73,actor_span=.48,building_margin=1.15,key_yaw_offset=-.55,key_elevation=.64,background={.018,.027,.039},exposure=1,light={2.2,1.8,1.4},ambient={.10,.10,.12},sky={.25,.33,.42},ground={.14,.095,.06},rim={.38,.55,.72},rim_strength=.16},
 camera_height=18,camera_pitch=1.02,camera_fov=.90,min_height=6,max_height=48,camera_speed=17,zoom_step=.15,edge_pan_pixels=10,order_marker_seconds=1.4,placement_snap_radius=6,placement_grid_radius=8,selection_ring_padding=.30,selection_ring_width=2.5,snap_toggle_input="G",placement_snap_enabled=true,group_double_click_ms=300,group_input={"1","2","3","4","5","6","7","8","9","0"},
 drag_threshold=7,pick_radius=13,window_width=1280,window_height=800,hud_height=136,map_side=110,header_height=38,
 frame_hz=60,background_frame_hz=20,max_catchup=4,fog_memory_darkness=.64,
 presentation={max_entities=8192,max_components=64,max_archetypes=192},
 shadow_resolution=1024,shadow_extent=96,shadow_caster_margin=18,shadow_depth=180,shadow_bias=.0012,shadow_pcf=1,terrain_texture_cells=2,
 exposure=1.05,sun_intensity=1,ao_radius=1.1,ao_strength=.65,ao_bias=.035,ao_samples=12,
 sun_rotation={-.4,.3,.12,.85},sky={.24,.32,.43},bounce={.13,.09,.055},rim={.37,.48,.65},fog={.16,.19,.23},
 rim_strength=.09,rim_power=4,fog_density=.009,fog_falloff=.065,fog_base=0,
 input={'Left','Right','Up','Down'},
 actions={
  {key="ui.move",label="Move",help="Move eligible units to ground. Shift+RMB queues.",hint="W",keyboard=true,tile=8},
  {key="ui.stop",label="Stop",help="Stop selected workers; carried stock is preserved.",hint="S",keyboard=true,tile=9},
  {key="ui.build",label="Build",help="Choose a building type, click a valid site.",hint="B",keyboard=true,tile=10},
  {key="ui.recipe",label="Recipe",help="Choose real recipes at the selected finished workshop.",hint="R",keyboard=true,tile=11},
  {key="ui.start_recipe",label="Produce",help="Start the selected material recipe.",hint="T",keyboard=true,tile=12},
  {key="ui.train",label="Train",help="Choose a worker type at the selected training facility.",hint="N",keyboard=true,tile=13},
  {key="ui.start_train",label="Recruit",help="Train a new worker from actual materials.",hint="M",keyboard=true,tile=12},
  {key="ui.cancel_train",label="Cancel",help="Cancel training; unused materials remain.",hint="C",keyboard=true,tile=14},
  {key="ui.tool",label="Tool",help="Cycle authored tools for physical equipment.",hint="Q",keyboard=true,tile=15},
  {key="ui.equip",label="Equip",help="Equip the selected carried item, or take it at the warehouse access.",hint="E",keyboard=true,tile=16},
  {key="ui.haul",label="Haul",help="One eligible unit hauls the chosen finite source stock.",hint="Ctrl",keyboard=false,tile=17},
  {key="ui.retry",label="Retry",help="Resume a paused logistics order with its existing cargo.",hint="L",keyboard=true,tile=18},
  {key="ui.found",label="Found",help="Found your headquarters at the suggested valid site.",hint="Return",keyboard=true,tile=19},
  {key="ui.cargo",label="Cargo",help="Cycle the actual available resource in the source.",hint="V",keyboard=true,tile=17},
  {key="ui.center",label="Center",help="Center camera on the suggested headquarters site.",hint="H",keyboard=true,tile=34},
  {key="ui.attack",label="Attack",help="Attack a visible enemy; right-click also uses context.",hint="A",keyboard=true,tile=36},
  {key="ui.gather",label="Gather",help="Gather from a resource matching each equipped tool. Shift queues.",hint="D",keyboard=true,tile=15},
  {key="ui.construct",label="Construct",help="Assign one eligible worker to an owned unfinished site.",hint="RMB",keyboard=false,tile=10},
  {key="ui.focus",label="Focus",help="Center camera on the selection.",hint="F",keyboard=true,tile=34},
  {key="ui.cancel_recipe",label="Cancel production",help="Cancel the current recipe.",hint="Click",keyboard=false,tile=14}
 },colors={clear={0,0,0},light={1,1,1},ambient={1,1,1},ground={0,0,0},
 rough={0,0,0},blocked={0,0,0},ui_panel={0,0,0},ui_accent={1,1,1},ui_text={1,1,1},ui_muted={0,0,0},ui_valid={0,1,0},ui_warning={1,0,0},map_path={.5,.4,.3},map_obstacle={.1,.2,.1}}}
)LUA";
    char source[16384]{};
    const char cascade_profile[]=R"LUA(
conf.shadow_resolution=1024
conf.shadow_cascades={target_distance_ratios={.65,1.4,2.1},caster_extension=24,margin=3,stabilize=true}
)LUA";
    const char *cascade_variants[]{
        "client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={.5,1}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={.5,1,1.5,2}; client_config(conf)",
        "conf.shadow_cascades=nil; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={1}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={1,2,3,4,5}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={1,1}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={1,1.00000000001}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={2,1}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={0,1}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={1,1/0}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={1,0/0}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={1,'2'}; client_config(conf)",
        "conf.shadow_cascades.target_distance_ratios={[1]=1,[3]=3}; client_config(conf)",
        "conf.shadow_cascades.margin=-1; client_config(conf)",
        "conf.shadow_cascades.caster_extension=-1; client_config(conf)",
        "conf.shadow_cascades.stabilize=1; client_config(conf)",
        "conf.shadow_cascades.extra=true; client_config(conf)",
        "conf.shadow_cascades=true; client_config(conf)"
    };
    for(uint32_t i=0;i<sizeof(cascade_variants)/sizeof(*cascade_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s%s",prefix,cascade_profile,cascade_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"shadow config fixture source");
        check(a::asset_request_memory(server,type,"shadow_profile.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"shadow config fixture completion");
        if(i<4){
            const auto *profile=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            const uint32_t expected[]{3,2,4,0};
            check(profile&&profile->shadow_cascades.count==expected[i]&&profile->shadow_resolution==1024&&!profile->shadow_cascades.receiver_plane.enabled,
                  "authored cascades or absent single path");
            if(!i)check(profile->shadow_cascades.target_distance_ratios[2]==2.1f&&
                profile->shadow_cascades.caster_extension==24&&profile->shadow_cascades.margin==3&&
                profile->shadow_cascades.stabilize,"exact authored cascade fields");
        }else check(info.state==a::ASSET_FAILED,"invalid shadow cascade configuration refused");
        check(a::asset_release(server,handle)==a::ASSET_OK,"shadow config fixture release");
    }
    const char *plane_variants[]{
        "conf.shadow_cascades.receiver_plane={world_bias=.02,max_correction=.35}; client_config(conf)",
        "conf.shadow_cascades.receiver_plane={world_bias=0,max_correction=0}; client_config(conf)",
        "conf.shadow_cascades.receiver_plane={world_bias=-1,max_correction=.3}; client_config(conf)",
        "conf.shadow_cascades.receiver_plane={world_bias=.02,max_correction=-1}; client_config(conf)",
        "conf.shadow_cascades.receiver_plane={world_bias=.02,max_correction=1/0}; client_config(conf)",
        "conf.shadow_cascades.receiver_plane={world_bias='0.02',max_correction=.3}; client_config(conf)",
        "conf.shadow_cascades.receiver_plane={world_bias=.02}; client_config(conf)",
        "conf.shadow_cascades.receiver_plane={world_bias=.02,max_correction=.3,extra=1}; client_config(conf)",
        "conf.shadow_cascades.receiver_plane=true; client_config(conf)"
    };
    for(uint32_t i=0;i<sizeof(plane_variants)/sizeof(*plane_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s%s",prefix,cascade_profile,plane_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"receiver plane fixture source");
        check(a::asset_request_memory(server,type,"receiver_plane.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"receiver plane fixture completion");
        if(i<2){
            const auto *profile=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(profile&&profile->shadow_cascades.receiver_plane.enabled&&
                  profile->shadow_cascades.receiver_plane.world_bias==(i?0.f:.02f)&&
                  profile->shadow_cascades.receiver_plane.max_correction==(i?0.f:.35f),"authored physical receiver plane values");
        }else check(info.state==a::ASSET_FAILED,"invalid receiver plane rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"receiver plane fixture release");
    }
    const char *transition_variants[]{
        "client_config(conf)",
        "conf.shadow_cascades.transition_fraction=0; client_config(conf)",
        "conf.shadow_cascades.transition_fraction=.15; client_config(conf)",
        "conf.shadow_cascades.transition_fraction=.499; client_config(conf)",
        "conf.shadow_cascades.transition_fraction=-.1; client_config(conf)",
        "conf.shadow_cascades.transition_fraction=.5; client_config(conf)",
        "conf.shadow_cascades.transition_fraction=.499999999999; client_config(conf)",
        "conf.shadow_cascades.transition_fraction=1/0; client_config(conf)",
        "conf.shadow_cascades.transition_fraction=0/0; client_config(conf)",
        "conf.shadow_cascades.transition_fraction='0.15'; client_config(conf)",
        "conf.shadow_cascades.transition_fraction=1e-100; client_config(conf)"
    };
    const float expected_transition[]{0,0,.15f,.499f};
    for(uint32_t i=0;i<sizeof(transition_variants)/sizeof(*transition_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s%s",prefix,cascade_profile,transition_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"transition config fixture source");
        check(a::asset_request_memory(server,type,"transition_profile.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"transition config fixture completion");
        if(i<sizeof(expected_transition)/sizeof(*expected_transition)){
            const auto *profile=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(profile&&profile->shadow_cascades.transition_fraction==expected_transition[i],"exact optional transition fraction");
        }else check(info.state==a::ASSET_FAILED,"invalid transition rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"transition config fixture release");
    }
    const char hud_profile[]=R"LUA(
conf.hud_height=192
conf.map_side=164
conf.hud_presentation={command_width_percent=28,command_max_px=64,command_columns=8,command_label_min_px=44,portrait_max_px=134,clock_width=138,population_width=84,resource_cell_width=104,help_width=400,help_font=16}
)LUA";
    const char *hud_variants[]{"client_config(conf)","conf.hud_presentation.command_width_percent=99; client_config(conf)",
        "conf.hud_presentation.command_label_min_px=96; client_config(conf)",
        "conf.hud_presentation.command_columns=0; client_config(conf)","conf.hud_height=136; conf.map_side=110; client_config(conf)",
        "conf.hud_presentation.extra=1; client_config(conf)"};
    for(uint32_t i=0;i<sizeof(hud_variants)/sizeof(*hud_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s%s",prefix,hud_profile,hud_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"HUD fixture source");
        check(a::asset_request_memory(server,type,"hud_profile.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"HUD fixture completion");
        if(!i){const auto *profile=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(profile&&profile->hud_presentation.present&&profile->hud_presentation.command_columns==8&&profile->hud_height==192,"adaptive profile parsed");
        }else check(info.state==a::ASSET_FAILED,"invalid HUD presentation refused");
        check(a::asset_release(server,handle)==a::ASSET_OK,"HUD fixture release");
    }
    const char *edit_history_variants[]{
        "client_config(conf)",
        "conf.console.edit_history={records=32,bytes=8192}; client_config(conf)",
        "conf.console.edit_history=true; client_config(conf)",
        "conf.console.edit_history={records=0,bytes=8192}; client_config(conf)",
        "conf.console.edit_history={records=32}; client_config(conf)",
        "conf.console.edit_history={records=1025,bytes=8192}; client_config(conf)",
        "conf.console.edit_history={records=32,bytes=1048577}; client_config(conf)",
        "conf.console.edit_history={records=32,bytes=8192,extra=1}; client_config(conf)"
    };
    for(uint32_t i=0;i<sizeof(edit_history_variants)/sizeof(*edit_history_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s",prefix,edit_history_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"edit history fixture source");
        check(a::asset_request_memory(server,type,"edit_history.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"edit history asset completion");
        if(i<2){
            const auto *profile=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(profile&&profile->console.edit_history_records==(i?32u:0u)&&
                  profile->console.edit_history_bytes==(i?8192u:0u),"optional or exact authored edit history budget");
        }else check(info.state==a::ASSET_FAILED,"invalid edit history budget rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"edit history fixture release");
    }
    const char *variants[]{"conf.menu.background='custom/menu.tex'; conf.menu.settings_help={foreground='A\\nB',background='C',volume='D',fullscreen='E',delay_ms=123,font=18,padding=7,border=2,spacing=3}; conf.hud_art.top_resources={'test_b','test_a'}; conf.frame_hz=30; conf.actions[1],conf.actions[2]=conf.actions[2],conf.actions[1]; conf.actions[2].label='Advance'; client_config(conf)","table.remove(conf.actions,10); client_config(conf)","table.remove(conf.actions,#conf.actions); client_config(conf)","conf.tick_hz=60; client_config(conf)",
        "conf.group_input={'1','1'}; client_config(conf)","conf.group_double_click_ms=0; client_config(conf)","conf.fog_memory_darkness=1.1; client_config(conf)","conf.fog_budget_mib=8; client_config(conf)","conf.frame_hz=61; client_config(conf)","conf.console=nil; client_config(conf)","conf.console.line_bytes=4097; client_config(conf)","conf.console.local_eval=1; client_config(conf)","conf.console.debug.labels[11]=nil; client_config(conf)","conf.console.debug.refresh_ms=0; client_config(conf)","conf.console.custom={{key='a',help='x',source='x.lua'},{key='a',help='y',source='y.lua'}}; client_config(conf)","conf.console.custom={{key='x',help='bad',source='../x.lua'}}; client_config(conf)","conf.console.schema_source_bytes=0; client_config(conf)","conf.console.custom={{key='x',help='bad',source='x.lua',schema='../x.txt'}}; client_config(conf)","conf.console.custom={{key='x',help='bad',source='x.lua',schema=true}}; client_config(conf)","conf.console.enabled=false; conf.console.local_eval=true; client_config(conf)","conf.frame_hz=0; client_config(conf)","conf.background_frame_hz=61; client_config(conf)",
        "conf.presentation=nil; client_config(conf)","conf.presentation.max_entities=0; client_config(conf)","conf.presentation.max_components=-1; client_config(conf)","conf.presentation.max_archetypes=65537; client_config(conf)","conf.presentation.max_entities=1.5; client_config(conf)","conf.presentation.extra=1; client_config(conf)",
        "conf.session_menu=nil; client_config(conf)","conf.session_menu.rows=16; client_config(conf)","conf.menu.background='../escape.tex'; client_config(conf)","conf.menu.background=true; client_config(conf)","conf.menu.background=''; client_config(conf)","conf.menu=nil; client_config(conf)","conf.menu.height=160; client_config(conf)","conf.menu.connect_host='example.org'; client_config(conf)","conf.menu.connect_height=280; client_config(conf)","conf.menu.frame_border=24; client_config(conf)","conf.menu.title_font=73; client_config(conf)","conf.menu.settings_step=0; client_config(conf)","conf.menu.settings_height=280; client_config(conf)","conf.menu.exit=''; client_config(conf)",
        "conf.menu.settings_help=true; client_config(conf)",
        "conf.menu.settings_help={}; client_config(conf)",
        "conf.menu.settings_help={foreground=string.char(255),background='B',volume='V',fullscreen='F',delay_ms=123,font=18,padding=7,border=2,spacing=3}; client_config(conf)",
        "conf.menu.settings_help={foreground='F',background='B',volume='V',fullscreen='F',delay_ms=5001,font=18,padding=7,border=2,spacing=3}; client_config(conf)",
        "conf.menu.settings_help={foreground='F',background='B',volume='',fullscreen='F',delay_ms=123,font=18,padding=7,border=2,spacing=3}; client_config(conf)",
        "conf.menu.settings_help={foreground='F',background='B',volume='V',fullscreen='F',delay_ms=123,font=18,padding=7,border=2,spacing=3,extra=1}; client_config(conf)",
        "conf.portrait=nil; client_config(conf)","conf.portrait.size=4096; client_config(conf)","conf.portrait.refresh_hz=0; client_config(conf)","conf.portrait.vertical_fov=0; client_config(conf)",
        "conf.portrait.actor_center=1; conf.portrait.actor_span=1; client_config(conf)","conf.portrait.light[1]=-1; client_config(conf)","conf.portrait.background[3]=2; client_config(conf)",
        "conf.hud_art.top_resources={'a','a'}; client_config(conf)","conf.hud_art.top_resources={''}; client_config(conf)","conf.actions[1].tile=100; client_config(conf)","conf.hud_art.padding=64; client_config(conf)","conf.hud_art.resources[2]=conf.hud_art.resources[1]; client_config(conf)",
        "conf.cursor_art.paths[10]=nil; client_config(conf)","conf.cursor_art.hot_x=-1; client_config(conf)","conf.cursor_art.tools[2]=conf.cursor_art.tools[1]; client_config(conf)","conf.cursor_art.tools[1].tile=8; client_config(conf)",
        "conf.spawns={}; client_config(conf)","conf.actor_limit=1; client_config(conf)","conf.actions[10]=nil; client_config(conf)",
        "conf.actions[1].key=conf.actions[2].key; client_config(conf)","conf.actions[1].key='unknown'; client_config(conf)","conf.actions[1].hint=conf.actions[2].hint; client_config(conf)","conf.actions[1].keyboard=3; client_config(conf)",
        "players.extra=players[1]; client_config(conf)","players[2]=nil; client_config(conf)",
        "conf.sun_rotation={0,0,0,0}; client_config(conf)","players[1].controlled=true; client_config(conf)","players[1].id=players[2].id; client_config(conf)"};
    for(unsigned i=0;i<sizeof(variants)/sizeof(*variants);++i){
        int n=snprintf(source,sizeof(source),"%s%s",prefix,variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"fixture source");
        check(a::asset_request_memory(server,type,"view_fixture.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"fixture asset completion");
        if(i==0){
            c=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(c&&c->hud_art.top_resource_count==2&&!strcmp(c->hud_art.top_resources[0].key,"test_b")&&!strcmp(c->hud_art.top_resources[1].key,"test_a")&&c->action_order[0]==v::HUD_STOP&&c->action_order[1]==v::HUD_MOVE&&
                  !strcmp(c->actions[v::HUD_MOVE].label,"Advance")&&!strcmp(c->menu.start,"Begin")&&!strcmp(c->menu.background,"custom/menu.tex")&&c->menu.max_width==600&&c->menu.settings_help.present&&c->menu.settings_help.delay_ms==123&&
                  c->menu.settings_help.padding==7&&!strcmp(c->menu.settings_help.foreground,"A\nB"),"stable action keys bind metadata regardless of authored row order");
            v::MatchPlayerDef authored[]{{"east","e",false},{"north","n",true},{"west","w",true}};
            v::MatchConfig config{};config.players=authored;config.player_count=3;
            uint32_t index{};check(c&&c->frame_hz==30&&c->background_frame_hz==20&&v::client_view_bind(*c,config,&index)&&index==2,"three arbitrary view owner tint bindings");

        }else if(i==1){
            c=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(c&&c->action_count==v::HUD_ACTION_COUNT-1&&!c->menu.background[0]&&!c->menu.settings_help.present&&!c->actions[v::HUD_EQUIP].present&&c->actions[v::HUD_MOVE].present,"authored action subset remains valid");
        }else if(i==2){
            c=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(c&&c->action_count==v::HUD_ACTION_COUNT-1&&!c->actions[v::HUD_CANCEL_RECIPE].present,"older view may omit local recipe cancel action");
        }else check(info.state==a::ASSET_FAILED&&!a::asset_get(server,handle,type),"invalid view config rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"fixture release");
    }
    const char inspection_fixture[]=R"LUA(
conf.inventory_popup={input='I',open='Inventory',title='Inventory',close='Close',equip='Equip',unequip='Unequip',hint='Drag',carried='Cargo',equipment='Equipment',empty='Empty',
 width_percent=94,max_width=1060,height_percent=90,max_height=680,padding=18,gap=6,row_height=42,font_size=17,frame_border=12,storage_max_width=480,storage_max_height=360,drag_threshold=6,drag_preview_size=36,drag_target_percent=12,
 physical={vicinity='Vicinity',read_only='Read only',body_load='Body load',capacity='Capacity',portrait_size=96,
 inspect={target_width=224,target_height=352,refresh_hz=15,display_height=300,min_vicinity_rows=1,yaw=.4,pitch=.12,margin=1.12}}}
)LUA";
    const char *inspection_variants[]{
        "conf.window_height=540; client_config(conf)",
        "conf.inventory_popup.physical.inspect=nil; client_config(conf)",
        "conf.inventory_popup.physical.inspect.target_width=513; client_config(conf)",
        "conf.inventory_popup.physical.inspect.target_height=0; client_config(conf)",
        "conf.inventory_popup.physical.inspect.refresh_hz=0; client_config(conf)",
        "conf.inventory_popup.physical.inspect.margin=.5; client_config(conf)",
        "conf.inventory_popup.physical.inspect.display_height=384; client_config(conf)",
        "conf.inventory_popup.physical.inspect.min_vicinity_rows=0; client_config(conf)",
        "conf.inventory_popup.physical.inspect.extra=true; client_config(conf)",
        "conf.window_height=539; client_config(conf)"};
    for(unsigned i=0;i<sizeof(inspection_variants)/sizeof(*inspection_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s%s",prefix,inspection_fixture,inspection_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"inspection fixture source");
        check(a::asset_request_memory(server,type,"inspection_fixture.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"inspection fixture completion");
        if(i<2){
            c=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(c&&c->inventory_popup.physical.present&&c->inventory_popup.physical.portrait_size==96,
                  "previous physical portrait compatibility");
            const auto &inspect=c->inventory_popup.physical.inspect;
            check(!i?(v::portrait_inspection_valid(inspect)&&inspect.target_width==224&&inspect.target_height==352&&inspect.refresh_hz==15&&
                  inspect.display_height==300&&c->window_height==540):!inspect.present,"opt-in bounded authored full-body inspection");
        }else check(info.state==a::ASSET_FAILED,"malformed inspection configuration rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"inspection fixture release");
    }
    const char quantity_fixture[]=R"LUA(
conf.inventory_popup.physical.grid={heading='Compartment',unavailable='Unavailable',hint='Drag',rotate_input='R',fits='Fits',blocked='Blocked',max_cells=32,cell_px=64,min_cell_px=24,height_percent=90,
 quantity={input='Left Shift',title='Move quantity',confirm='Move',cancel='Cancel',invalid='Invalid amount',width=360}}
)LUA";
    const char *quantity_variants[]{
        "client_config(conf)",
        "conf.inventory_popup.physical.grid.quantity=nil; client_config(conf)",
        "conf.inventory_popup.physical.grid.quantity.width=0; client_config(conf)",
        "conf.inventory_popup.physical.grid.quantity.width=1061; client_config(conf)",
        "conf.inventory_popup.physical.grid.quantity.input=''; client_config(conf)",
        "conf.inventory_popup.physical.grid.quantity.confirm=''; client_config(conf)",
        "conf.inventory_popup.physical.grid.quantity.extra=true; client_config(conf)",
        "conf.inventory_popup.row_height=64; conf.inventory_popup.physical.inspect=nil; conf.inventory_popup.physical.grid.height_percent=50; client_config(conf)"};
    for(unsigned i=0;i<sizeof(quantity_variants)/sizeof(*quantity_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s%s%s",prefix,inspection_fixture,quantity_fixture,quantity_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"quantity fixture source");
        check(a::asset_request_memory(server,type,"quantity_fixture.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"quantity fixture completion");
        if(i<2){
            c=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(c&&c->inventory_popup.physical.grid.present,"legacy grid remains valid");
            const auto &q=c->inventory_popup.physical.grid.quantity;
            check(!i?(q.present&&q.width==360&&!strcmp(q.input,"Left Shift")&&!strcmp(q.title,"Move quantity")):!q.present,
                  "opt-in authored quantity settings");
        }else check(info.state==a::ASSET_FAILED,"malformed quantity settings rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"quantity fixture release");
    }
    const char layout_fixture[]=R"LUA(
conf.inventory_popup.physical.layout={character='Character',no_storage='No container equipped',all='All',ground='Ground',bodies='Bodies',storage='Storage',
 vicinity_weight=3,character_weight=3,equipment_weight=5,slot_columns=4,slot_min_width=76,slot_height=80,slot_icon=48,slot_visible_rows=3}
conf.inventory_popup.physical.inspect.display_height=512
conf.inventory_popup.physical.grid.height_percent=96
)LUA";
    const char *layout_variants[]{
        "client_config(conf)",
        "conf.inventory_popup.physical.layout.slot_columns=0; client_config(conf)",
        "conf.inventory_popup.physical.layout.slot_icon=76; client_config(conf)",
        "conf.inventory_popup.physical.layout.vicinity_weight=1;conf.inventory_popup.physical.layout.character_weight=16;conf.inventory_popup.physical.layout.equipment_weight=16; client_config(conf)",
        "conf.inventory_popup.physical.layout.ground=''; client_config(conf)",
        "conf.inventory_popup.physical.layout.extra=true; client_config(conf)",
        "conf.inventory_popup.physical.inspect=nil; client_config(conf)",
        "conf.inventory_popup.physical.grid=nil; client_config(conf)",
        "conf.inventory_popup.physical.grid.height_percent=50; client_config(conf)"};
    for(unsigned i=0;i<sizeof(layout_variants)/sizeof(*layout_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s%s%s%s",prefix,inspection_fixture,quantity_fixture,layout_fixture,layout_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"three-pane fixture source");
        check(a::asset_request_memory(server,type,"physical_layout_fixture.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"three-pane fixture completion");
        if(!i){c=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(c&&c->inventory_popup.physical.layout.present&&c->inventory_popup.physical.layout.slot_columns==4&&
                  c->inventory_popup.physical.inspect.display_height==512&&!strcmp(c->inventory_popup.physical.layout.storage,"Storage"),
                  "valid optional physical three-pane layout and authored filter labels");
        }else check(info.state==a::ASSET_FAILED,"invalid three-pane layout rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"three-pane fixture release");
    }
    a::AssetTypeId visual_type{};
    check(a::asset_register(server,v::visual_config_loader(),&visual_type)==a::ASSET_OK,"register visual schema");
    const char visual_prefix[]=R"LUA(
local levels={{mesh="body.mesh",min_pixels=100},{mesh="body_mid.mesh",min_pixels=30},{mesh="body_low.mesh",min_pixels=0}}
local conf={materials={{id="surface",albedo="a.tex",orm="o.tex",normal="n.tex",emissive_map="",team_mask="",metallic=1,roughness=1,ao=1,
normal_scale=1,team_strength=0,emissive={0,0,0}}},bindings={{mesh="body.mesh",material="surface",lods=levels}},
deposit_models={},scenery={},actor_rigs={},terrain_material="surface"}
)LUA";
    const char *lod_variants[]{"visual_config(conf)","levels[1].mesh='wrong.mesh'; visual_config(conf)",
        "levels[2].min_pixels=100; visual_config(conf)","levels[3].min_pixels=1; visual_config(conf)",
        "levels[2].mesh=levels[1].mesh; visual_config(conf)","levels[2]=nil; visual_config(conf)"};
    for(unsigned i=0;i<sizeof(lod_variants)/sizeof(*lod_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s",visual_prefix,lod_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"visual fixture source");
        check(a::asset_request_memory(server,visual_type,"lod_fixture.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"LOD fixture completion");
        if(i==0){
            const auto *visual=static_cast<const v::VisualConfig *>(a::asset_get(server,handle,visual_type));
            check(visual&&visual->binding_count==1&&visual->bindings[0].lod_count==3&&
                  visual->bindings[0].lods[1].min_pixels==30,"arbitrary authored LOD thresholds");
        }else check(info.state==a::ASSET_FAILED,"malformed LOD table rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"LOD fixture release");
    }
    const char *hysteresis_variants[]{
        "visual_config(conf)","conf.bindings[1].lod_hysteresis=0; visual_config(conf)",
        "conf.bindings[1].lod_hysteresis=.2; visual_config(conf)",
        "conf.bindings[1].lod_hysteresis=-.1; visual_config(conf)",
        "conf.bindings[1].lod_hysteresis=1; visual_config(conf)",
        "conf.bindings[1].lod_hysteresis=1-2^-26; visual_config(conf)",
        "conf.bindings[1].lod_hysteresis=0/0; visual_config(conf)",
        "conf.bindings[1].lod_hysteresis='0.2'; visual_config(conf)",
        "conf.bindings[1].lod_hysteresis=true; visual_config(conf)",
        "conf.bindings[1].lods=nil; conf.bindings[1].lod_hysteresis=0; visual_config(conf)"};
    for(unsigned i=0;i<sizeof(hysteresis_variants)/sizeof(*hysteresis_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s",visual_prefix,hysteresis_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"hysteresis fixture source");
        check(a::asset_request_memory(server,visual_type,"lod_hysteresis_fixture.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"hysteresis fixture completion");
        if(i<3){
            const auto *visual=static_cast<const v::VisualConfig *>(a::asset_get(server,handle,visual_type));
            check(visual&&visual->binding_count==1&&visual->bindings[0].lod_hysteresis==(i==2?.2f:0.f),"authored optional valid hysteresis");
        }else check(info.state==a::ASSET_FAILED,"malformed or orphaned hysteresis rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"hysteresis fixture release");
    }
    const char *coverage_variants[]{
        "visual_config(conf)","conf.materials[1].alpha_blend=true; visual_config(conf)",
        "conf.materials[1].alpha_blend=false; visual_config(conf)",
        "conf.materials[1].alpha_blend=1; visual_config(conf)",
        "conf.materials[1].alpha_blend='true'; visual_config(conf)",
        "conf.materials[1].alpha_blend=true; conf.materials[1].alpha_cutoff=.5; visual_config(conf)"};
    for(unsigned i=0;i<sizeof(coverage_variants)/sizeof(*coverage_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s",visual_prefix,coverage_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"coverage fixture source");
        check(a::asset_request_memory(server,visual_type,"coverage_fixture.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"coverage fixture completion");
        if(i<3){const auto *visual=static_cast<const v::VisualConfig *>(a::asset_get(server,handle,visual_type));
            check(visual&&visual->materials[0].alpha_blend==(i==1),"authored optional blend mode, opaque default");}
        else check(info.state==a::ASSET_FAILED,"malformed or conflicting alpha coverage rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"coverage fixture release");
    }
    const char attachment_fixture[]=R"LUA(
conf.bindings[2]={mesh='tool.skmesh',material='surface'}
conf.bindings[3]={mesh='load.skmesh',material='surface'}
local rig={id='carry_profile',mesh='body.mesh',rig='body.rig',idle_clip=1,move_clip=2,construct_clip=5,handle_clip=6,attack_clip=7,move_speed=1,transition_seconds=.2,footfall_phases={0,.5},pickup_contact=.81,drop_contact=.43,
forward_yaw=0,turn_speed=1,bounds_min={-1,0,-1},bounds_max={1,2,1},
wearables={{slot='held',resource='tool',mesh='tool.skmesh',work_clip=3,work_contact=.58}},
cargo={{resource='ore',mesh='load.skmesh'}},cargo_bounds_min={-.5,.8,-.5},cargo_bounds_max={.5,1.8,.5}}
conf.actor_rigs={rig}
conf.actor_profile_refs={{prefab="carrier",profile=rig.id}}
)LUA";
    const char *attachments[]{"rig.cosmetics={{id='crest',hidden_by_slot='head',choices={{id='tall',mesh='tool.skmesh'},{id='bare'}}},{id='beard',choices={{id='yes',mesh='load.skmesh'},{id='no'}}}}; rig.footfall_phases={}; visual_config(conf)","rig.cargo[2]=rig.cargo[1]; visual_config(conf)",
        "rig.cargo[1].mesh='missing.skmesh'; visual_config(conf)",
        "rig.cargo_bounds_min={1,0,0}; visual_config(conf)",
        "rig.cargo_bounds_max=nil; visual_config(conf)",
        "rig.footfall_phases={.5,.5}; visual_config(conf)",
        "rig.footfall_phases={0,1}; visual_config(conf)",
        "rig.footfall_phases={.5,0}; visual_config(conf)",
        "rig.cosmetics={{id='a',choices={}}}; visual_config(conf)",
        "rig.cosmetics={{id='a',choices={{id='b',mesh='bad.skmesh'}}}}; visual_config(conf)",
        "rig.cosmetics={{id='a',choices={{id='b'},{id='b'}}}}; visual_config(conf)",
        "rig.pickup_contact=0; visual_config(conf)",
        "rig.wearables[1].work_contact=1; visual_config(conf)",
        "rig.id=nil; visual_config(conf)",
        "conf.actor_rigs[2]=rig; visual_config(conf)",
        "conf.actor_profile_refs[1].profile='missing'; visual_config(conf)",
        "conf.actor_profile_refs[2]=conf.actor_profile_refs[1]; visual_config(conf)"};
    for(unsigned i=0;i<sizeof(attachments)/sizeof(*attachments);++i){
        const int n=snprintf(source,sizeof(source),"%s%s%s",visual_prefix,attachment_fixture,attachments[i]);
        check(n>0&&size_t(n)<sizeof(source),"attachment fixture source");
        check(a::asset_request_memory(server,visual_type,"attachment_fixture.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"attachment fixture completion");
        if(i==0){
            const auto *v=static_cast<const veingine::examples::veinbash::VisualConfig *>(a::asset_get(server,handle,visual_type));
            check(v&&v->actor_rig_count==1&&v->actor_rigs[0].cargo_count==1&&
                  !strcmp(v->actor_rigs[0].cargo[0].resource,"ore"),"data-driven rig cargo binding");
            const auto &rig=v->actor_rigs[0];
            check(rig.cosmetic_count==2&&rig.cosmetic_combinations==4&&!strcmp(rig.cosmetics[0].id,"beard")&&!rig.footfall_count,"nonhuman optional contacts and sorted cosmetic groups");
            veingine::examples::veinbash::AppearanceOption beard[]{{"no"},{"yes"}},crest[]{{"bare"},{"tall"}};
            veingine::examples::veinbash::AppearanceGroup groups[]{{"beard",beard,2},{"crest",crest,2}};
            veingine::examples::veinbash::AppearanceLayout layout{"bird",groups,2,4};
            check(veingine::examples::veinbash::visual_appearance_matches(rig,&layout),"visual choice binding exactly matches authority");
            strcpy(crest[1].id,"missing");check(!veingine::examples::veinbash::visual_appearance_matches(rig,&layout),"wrong visual choice rejected");

        }else check(info.state==a::ASSET_FAILED,"malformed cargo mapping rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"attachment fixture release");
    }
    const char *fit_variants[]{
        "rig.wearables[1].fit_slot='torso'; rig.wearables[1].fits={{resource='z',mesh='load.skmesh'},{resource='a',mesh='tool.skmesh'}}; visual_config(conf)",
        "rig.wearables[1].fit_slot='torso'; visual_config(conf)",
        "rig.wearables[1].fits={{resource='a',mesh='tool.skmesh'}}; visual_config(conf)",
        "rig.wearables[1].fit_slot='held'; rig.wearables[1].fits={{resource='a',mesh='tool.skmesh'}}; visual_config(conf)",
        "rig.wearables[1].fit_slot='torso'; rig.wearables[1].fits={}; visual_config(conf)",
        "rig.wearables[1].fit_slot='torso'; rig.wearables[1].fits={{resource='a',mesh='tool.skmesh'},{resource='a',mesh='load.skmesh'}}; visual_config(conf)",
        "rig.wearables[1].fit_slot='torso'; rig.wearables[1].fits={{resource='a',mesh='unknown.skmesh'}}; visual_config(conf)",
        "rig.wearables[1].mesh=nil; rig.wearables[1].fit_slot='torso'; rig.wearables[1].fits={{resource='a',mesh='tool.skmesh'}}; visual_config(conf)"};
    for(unsigned i=0;i<sizeof(fit_variants)/sizeof(*fit_variants);++i){
        const int n=snprintf(source,sizeof(source),"%s%s%s",visual_prefix,attachment_fixture,fit_variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"wearable fit fixture source");
        check(a::asset_request_memory(server,visual_type,"wearable_fit.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"wearable fit fixture completion");
        if(!i){
            const auto *v=static_cast<const veingine::examples::veinbash::VisualConfig *>(a::asset_get(server,handle,visual_type));
            check(v&&v->actor_rig_count==1&&v->actor_rigs[0].wearable_count==1,"wearable fit config");
            const auto &w=v->actor_rigs[0].wearables[0];
            check(w.fit_count==2&&!strcmp(w.fit_slot,"torso")&&!strcmp(w.fits[0].resource,"a")&&
                  !strcmp(w.fits[1].mesh,"load.skmesh"),"authored wearable fit variants sorted");
        }else check(info.state==a::ASSET_FAILED,"malformed wearable fit rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"wearable fit fixture release");
    }
    const char shared_body_fixture[]=R"LUA(
local other={id="guard_profile",mesh=rig.mesh,rig=rig.rig,idle_clip=rig.idle_clip,move_clip=rig.move_clip,
  move_speed=2,transition_seconds=rig.transition_seconds,footfall_phases=rig.footfall_phases,
  forward_yaw=rig.forward_yaw,turn_speed=rig.turn_speed,bounds_min=rig.bounds_min,bounds_max=rig.bounds_max,
  cargo={},wearables={{slot="held",resource="ore",mesh="load.skmesh"}}}
conf.actor_rigs={other,rig}
conf.actor_profile_refs={{prefab="spare_carrier",profile=rig.id},{prefab="guard",profile=other.id},{prefab="carrier",profile=rig.id}}
visual_config(conf)
)LUA";
    {
        const int n=snprintf(source,sizeof(source),"%s%s%s",visual_prefix,attachment_fixture,shared_body_fixture);
        check(n>0&&size_t(n)<sizeof(source),"shared body profile fixture source");
        check(a::asset_request_memory(server,visual_type,"shared_body.lua",0,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000)&&info.state==a::ASSET_READY,"decode two profiles sharing geometry");
        const auto *visual=static_cast<const v::VisualConfig *>(a::asset_get(server,handle,visual_type));
        const v::PrefabDefinition carrier_prefab{"carrier",nullptr,0},guard_prefab{"guard",nullptr,0};
        const auto *carrier=visual?v::visual_find_actor_rig(*visual,carrier_prefab.id):nullptr;
        const auto *guard=visual?v::visual_find_actor_rig(*visual,guard_prefab.id):nullptr;
        const v::PrefabDefinition another_carrier{"spare_carrier",nullptr,0};
        const auto *same=visual?v::visual_find_actor_rig(*visual,another_carrier.id):nullptr;
        check(carrier&&guard&&same==carrier&&visual->actor_rig_count==2&&!strcmp(carrier->mesh,guard->mesh)&&carrier->move_speed==1&&guard->move_speed==2&&
              carrier->wearable_count==1&&guard->wearable_count==1&&!strcmp(carrier->wearables[0].resource,"tool")&&
              !strcmp(guard->wearables[0].resource,"ore")&&!v::visual_find_actor_rig(*visual,carrier->mesh),
              "prefab ID selects independent gait and gear, never shared body path");
        check(a::asset_release(server,handle)==a::ASSET_OK,"shared body fixture release");
    }
    check(a::asset_request(server,visual_type,"visuals.lua",0,&handle)==a::ASSET_OK&&
          veinbash_test::wait_asset(server,handle,&info,5000)&&info.state==a::ASSET_READY,"shipped visual config");
    const auto *visual=static_cast<const v::VisualConfig *>(a::asset_get(server,handle,visual_type));
    check(visual&&visual->water.enabled&&visual->water.material<visual->material_count&&
          visual->bridge_count>0&&
          visual->bridges[0].span>0&&visual->bridges[0].lane>0,"shipped water and bridge visual definitions");
    check(a::asset_release(server,handle)==a::ASSET_OK,"release shipped visuals");
    check(!a::asset_stats(server).payload_bytes,"all config arena storage reclaimed");
    a::asset_server_destroy(server);
    puts("Veinbash view config: authored N-player content and malformed input regressions passed.");
}
