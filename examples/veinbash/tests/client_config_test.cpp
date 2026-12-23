#include "content/client_config.hpp"
#include "client/input/camera_scroll.hpp"
#include "content/client_visuals.hpp"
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
    check(c&&c->player_count&&c->local_player<c->player_count&&c->spawn_count&&c->actor_limit>=c->spawn_count&&c->hud_art.columns>0,"validated dynamic definitions");
    check(c->frame_hz>=20&&c->background_frame_hz>0&&c->background_frame_hz<=c->frame_hz,"validated frame limits");
    check(v::portrait_settings_valid(c->portrait),"validated authored portrait settings");
    check(!strcmp(c->input[v::CAMERA_LEFT],"Left")&&!strcmp(c->input[v::CAMERA_RIGHT],"Right")&&
        !strcmp(c->input[v::CAMERA_UP],"Up")&&!strcmp(c->input[v::CAMERA_DOWN],"Down")&&
        !strcmp(c->production_input[v::MOVE_CONTROL],"W")&&!strcmp(c->production_input[v::ATTACK_CONTROL],"A")&&
        !strcmp(c->input[v::STOP_CONTROL],"S")&&!strcmp(c->production_input[v::GATHER_CONTROL],"D"),
        "authored arrows for camera, WASD for orders");
    unsigned controlled=0;
    for(uint32_t i=0;i<c->player_count;++i) controlled+=c->players[i].controlled;
    check(controlled==1,"one local controlled player");
    for(uint32_t i=0;i<c->spawn_count;++i) check(c->spawns[i].owner<c->player_count,"spawn owner resolution");
    check(a::asset_release(server,handle)==a::ASSET_OK,"release configuration");
    // Use real Lua schema, including an independently authored three-player fixture.
    const char prefix[]=R"LUA(
local players={{id='north',start='n',tint={1,0,0},controlled=false,place_at_start=true},
{id='west',start='w',tint={0,1,0},controlled=true,place_at_start=false},
{id='east',start='e',tint={0,0,1},controlled=false,place_at_start=true}}
local conf={title='Test',scenario_title='Test',players=players,spawns={{owner='east',definition='unit',x=0,z=0},
 {owner='west',definition='unit',x=2,z=2}},font='a.ttf',cursor_art={paths={"ui/cursors/default.tex","ui/cursors/move.tex","ui/cursors/gather.tex","ui/cursors/gather_wood.tex","ui/cursors/gather_ore.tex","ui/cursors/construct.tex","ui/cursors/haul.tex","ui/cursors/inspect.tex","ui/cursors/invalid.tex","ui/cursors/attack.tex"},hot_x=5,hot_y=4,tools={{key="axe",tile=3},{key="pickaxe",tile=4}}},hud_art={atlas='ui.tex',columns=8,rows=8,tile_size=128,padding=2,frame={0,1,2,3,4,5,6,7},actions={8,9,10,11,12,13,12,14,15,16,17,18,19,17,34,36,15,10,34},population=25,fallback=31,resources={{key='example',tile=20}},actors={},buildings={}},
 portrait={size=192,refresh_hz=24,vertical_fov=.62,yaw=.22,pitch=.04,actor_center=.73,actor_span=.48,building_margin=1.15,key_yaw_offset=-.55,key_elevation=.64,background={.018,.027,.039},exposure=1,light={2.2,1.8,1.4},ambient={.10,.10,.12},sky={.25,.33,.42},ground={.14,.095,.06},rim={.38,.55,.72},rim_strength=.16},
 camera_height=18,camera_pitch=1.02,camera_fov=.90,min_height=6,max_height=48,camera_speed=17,zoom_step=.15,edge_pan_pixels=10,order_marker_seconds=1.4,detour_near_metres=4,detour_max_metres=8,placement_snap_radius=6,placement_grid_radius=8,selection_ring_padding=.30,selection_ring_width=2.5,snap_toggle_input="G",placement_snap_enabled=true,group_double_click_ms=300,group_input={"1","2","3","4","5","6","7","8","9","0"},
 drag_threshold=7,pick_radius=13,window_width=1280,window_height=800,hud_height=136,map_side=110,header_height=38,
 tick_hz=60,frame_hz=60,background_frame_hz=20,max_catchup=4,route_count=8,flow_budget_mib=16,terrain_budget_mib=16,fog_budget_mib=8,fog_memory_darkness=.64,
 order_queue_capacity=8,order_queue_budget_mib=2,inventory_stacks=512,inventory_terms=32,inventory_budget_mib=8,economy_budget_mib=4,construction_limit=8,actor_limit=24,
 shadow_resolution=1024,shadow_extent=96,shadow_caster_margin=18,shadow_depth=180,shadow_bias=.0012,shadow_pcf=1,terrain_texture_cells=2,
 exposure=1.05,sun_intensity=1,ao_radius=1.1,ao_strength=.65,ao_bias=.035,ao_samples=12,
 sun_rotation={-.4,.3,.12,.85},sky={.24,.32,.43},bounce={.13,.09,.055},rim={.37,.48,.65},fog={.16,.19,.23},
 rim_strength=.09,rim_power=4,fog_density=.009,fog_falloff=.065,fog_base=0,
 workers=2,job_grain=256,job_min_items=1024,job_min_cost=65536,estimated_move_cost=64,
 input={'Left','Right','Up','Down','H','F','S','Return'},production_input={'B','R','T','V','N','M','C','Q','E','L','A','W','D'},colors={clear={0,0,0},light={1,1,1},ambient={1,1,1},ground={0,0,0},
 rough={0,0,0},blocked={0,0,0},ui_panel={0,0,0},ui_accent={1,1,1},ui_text={1,1,1},ui_muted={0,0,0},ui_valid={0,1,0},ui_warning={1,0,0},map_path={.5,.4,.3},map_obstacle={.1,.2,.1}}}
)LUA";
    char source[8192]{};
    const char *variants[]{"conf.frame_hz=30; conf.spawns[1].body_scale=1.04; conf.spawns[1].appearance_seed=7; conf.spawns[1].appearance={{group='crest',choice='tall'}}; client_config(conf)","conf.tick_hz=60.000001; client_config(conf)",
        "conf.group_input={'1','1'}; client_config(conf)","conf.group_double_click_ms=0; client_config(conf)","conf.fog_memory_darkness=1.1; client_config(conf)","conf.fog_budget_mib=0; client_config(conf)","conf.frame_hz=0; client_config(conf)","conf.background_frame_hz=61; client_config(conf)",
        "conf.portrait=nil; client_config(conf)","conf.portrait.size=4096; client_config(conf)","conf.portrait.refresh_hz=0; client_config(conf)","conf.portrait.vertical_fov=0; client_config(conf)",
        "conf.portrait.actor_center=1; conf.portrait.actor_span=1; client_config(conf)","conf.portrait.light[1]=-1; client_config(conf)","conf.portrait.background[3]=2; client_config(conf)",
        "conf.hud_art.actions[1]=100; client_config(conf)","conf.hud_art.padding=64; client_config(conf)","conf.hud_art.resources[2]=conf.hud_art.resources[1]; client_config(conf)",
        "conf.cursor_art.paths[10]=nil; client_config(conf)","conf.cursor_art.hot_x=-1; client_config(conf)","conf.cursor_art.tools[2]=conf.cursor_art.tools[1]; client_config(conf)","conf.cursor_art.tools[1].tile=8; client_config(conf)",
        "conf.spawns[1].body_scale=0; client_config(conf)","conf.spawns[1].appearance={{group='a',choice='b'},{group='a',choice='c'}}; client_config(conf)","conf.actor_limit=1; client_config(conf)","conf.production_input[10]=nil; client_config(conf)",
        "players.extra=players[1]; client_config(conf)","players[2]=nil; client_config(conf)",
        "conf.sun_rotation={0,0,0,0}; client_config(conf)","conf.spawns[2].owner='unknown'; client_config(conf)","players[1].controlled=true; client_config(conf)","players[1].id=players[2].id; client_config(conf)"};
    for(unsigned i=0;i<sizeof(variants)/sizeof(*variants);++i){
        int n=snprintf(source,sizeof(source),"%s%s",prefix,variants[i]);
        check(n>0&&size_t(n)<sizeof(source),"fixture source");
        check(a::asset_request_memory(server,type,"view_fixture.lua",i,source,size_t(n),&handle)==a::ASSET_OK&&
              veinbash_test::wait_asset(server,handle,&info,5000),"fixture asset completion");
        if(i==0){
            c=static_cast<const v::ClientConfig *>(a::asset_get(server,handle,type));
            check(c&&c->frame_hz==30&&c->background_frame_hz==20&&c->player_count==3&&!strcmp(c->players[c->local_player].id,"west")&&
                  !strcmp(c->players[c->spawns[0].owner].id,"east")&&c->spawns[0].body_scale==1.04f&&c->spawns[0].appearance_seed==7&&
                  c->spawns[0].appearance_count==1&&!strcmp(c->spawns[0].appearance[0].choice,"tall"),"three arbitrary players and named spawn appearance");
        }else check(info.state==a::ASSET_FAILED&&!a::asset_get(server,handle,type),"invalid view config rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"fixture release");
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
    const char attachment_fixture[]=R"LUA(
conf.bindings[2]={mesh='tool.skmesh',material='surface'}
conf.bindings[3]={mesh='load.skmesh',material='surface'}
local rig={mesh='body.mesh',rig='body.rig',idle_clip=1,move_clip=2,construct_clip=5,handle_clip=6,attack_clip=7,move_speed=1,transition_seconds=.2,footfall_phases={0,.5},pickup_contact=.81,drop_contact=.43,
forward_yaw=0,turn_speed=1,bounds_min={-1,0,-1},bounds_max={1,2,1},
equipment={{resource='tool',mesh='tool.skmesh',work_clip=3,work_contact=.58}},
cargo={{resource='ore',mesh='load.skmesh'}},cargo_bounds_min={-.5,.8,-.5},cargo_bounds_max={.5,1.8,.5}}
conf.actor_rigs={rig}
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
        "rig.equipment[1].work_contact=1; visual_config(conf)"};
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
            veingine::examples::veinbash::AppearanceChoice options[]{{"beard","yes"},{"crest","tall"}};
            veingine::examples::veinbash::ClientSpawn spawn{};spawn.appearance=options;spawn.appearance_count=2;
            uint64_t code=0;check(veingine::examples::veinbash::visual_appearance_code(rig,spawn,&code)&&code==3,"named cosmetic choices encode exactly");
            strcpy(options[1].choice,"missing");check(!veingine::examples::veinbash::visual_appearance_code(rig,spawn,&code)&&code==3,"unknown cosmetic choice leaves output unchanged");
            spawn.appearance_count=0;check(veingine::examples::veinbash::visual_appearance_code(rig,spawn,&code)&&code==UINT64_MAX,"automatic seed-selected intrinsic appearance");
        }else check(info.state==a::ASSET_FAILED,"malformed cargo mapping rejected");
        check(a::asset_release(server,handle)==a::ASSET_OK,"attachment fixture release");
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
