-- Client-only view, initial deployment and controls. Stable keys resolve the
-- actual simulation definitions from veinbash.lua; no duplicate game rules.
local spawn={}
for i=0,3 do
 spawn[#spawn+1]={owner="covenant",definition="roadwarden",x=-31+i*2,z=15}
 spawn[#spawn+1]={owner="covenant",definition="salvager",x=-31-i*2,z=13}
 spawn[#spawn+1]={owner="wayfarers",definition="roadwarden",x=25+i*2,z=-13}
end
-- One explicit appearance sample and a distinct quadruped using its own rig.
spawn[1].body_scale=1.04
spawn[1].appearance={{group="hair",choice="long"}}
spawn[#spawn+1]={owner="wayfarers",definition="ash_wolf",x=24,z=-13,body_scale=1.08}
client_config{
 title="VEINBASH | Reach of the Fallen",
 scenario_title="Reach of the Fallen",
 players={
  -- High-chroma affiliation on the existing cloth/banner mask, not a
  -- uniform body tint: cool blue against warm vermilion at RTS distance.
  {id="covenant",start="west_basin",tint={.18,.56,1},controlled=true,place_at_start=false},
  {id="wayfarers",start="east_rise",tint={1,.16,.075},controlled=false,place_at_start=true}
 },
 spawns=spawn,
 font="DejaVuSerifCondensed.ttf",
 hud_art={
  atlas="ui/chronicle.tex",columns=8,rows=8,tile_size=128,padding=2,
  -- original stone/brass frame and action icon atlas, see assets/ui/README.md
  frame={0,1,2,3,4,5,6,7},
  actions={8,9,10,11,12,13,12,14,15,16,17,18,19,17,34,36,15,10,34},
  population=25,fallback=31,
  resources={{key="timber",tile=20},{key="stone",tile=21},{key="iron",tile=22},{key="plank",tile=23},
   {key="iron_ingot",tile=24},{key="axe",tile=26},{key="pickaxe",tile=27},{key="fiber",tile=35}},
  actors={{key="roadwarden",tile=29},{key="salvager",tile=30}},
  buildings={{key="hearth",tile=28},{key="sawmill",tile=32},{key="smelter",tile=33}}
 },
 cursor_art={paths={"ui/cursors/default.tex","ui/cursors/move.tex","ui/cursors/gather.tex","ui/cursors/gather_wood.tex","ui/cursors/gather_ore.tex","ui/cursors/construct.tex","ui/cursors/haul.tex","ui/cursors/inspect.tex","ui/cursors/invalid.tex","ui/cursors/attack.tex"},hot_x=5,hot_y=4,tools={{key="axe",tile=3},{key="pickaxe",tile=4}}},
 -- Live portrait: dimensions in pixels, rates in Hz and angles in radians.
 portrait={size=192,refresh_hz=24,vertical_fov=.62,yaw=.22,pitch=.04,actor_center=.67,actor_span=.34,building_margin=1.15,key_yaw_offset=-.55,key_elevation=.64,
  background={.018,.027,.039},exposure=1,light={2.2,1.8,1.4},ambient={.10,.10,.12},sky={.25,.33,.42},ground={.14,.095,.06},rim={.38,.55,.72},rim_strength=.16},
 camera_height=25,camera_pitch=1.04,camera_fov=.82,min_height=12,max_height=70,
 camera_speed=17,zoom_step=.15,edge_pan_pixels=10,order_marker_seconds=1.4,detour_near_metres=4,detour_max_metres=8,placement_snap_radius=6,placement_grid_radius=8,selection_ring_padding=.30,selection_ring_width=2.5,snap_toggle_input="G",placement_snap_enabled=true,group_double_click_ms=300,group_input={"1","2","3","4","5","6","7","8","9","0"},drag_threshold=7,pick_radius=13,
 window_width=1280,window_height=800,hud_height=208,map_side=180,header_height=46,
 -- Simulation ticks and maximum render FPS are independent.
 tick_hz=60,frame_hz=60,background_frame_hz=20,max_catchup=4,route_count=8,flow_budget_mib=16,terrain_budget_mib=16,fog_budget_mib=8,fog_memory_darkness=.64,
 order_queue_capacity=8,order_queue_budget_mib=2,inventory_stacks=512,inventory_terms=32,inventory_budget_mib=8,economy_budget_mib=4,construction_limit=64,actor_limit=128,
 shadow_resolution=2048,shadow_extent=96,shadow_caster_margin=18,shadow_depth=180,shadow_bias=.00065,shadow_pcf=1,terrain_texture_cells=2,
 exposure=.90,sun_intensity=2.3,ao_radius=1.1,ao_strength=.72,ao_bias=.035,ao_samples=12,
 sun_rotation={-.4,.3,.12,.85},sky={.14,.20,.27},bounce={.075,.055,.034},rim={.32,.42,.55},fog={.10,.125,.15},
 rim_strength=.04,rim_power=4,fog_density=.0045,fog_falloff=.065,fog_base=0,
 workers=2,job_grain=256,job_min_items=1024,job_min_cost=65536,estimated_move_cost=64,
 input={"Left","Right","Up","Down","H","F","S","Return"},
 production_input={"B","R","T","V","N","M","C","Q","E","L","A","W","D"},
 colors={
  clear={.037,.048,.061},light={.99,.91,.77},ambient={.09,.12,.15},
  ground={.23,.33,.23},rough={.35,.31,.22},blocked={.20,.20,.19},
  ui_panel={.045,.065,.076},ui_accent={.78,.65,.38},ui_text={.84,.87,.80},
  ui_muted={.39,.53,.52},ui_valid={.35,.95,.53},ui_warning={.95,.36,.25},map_path={.61,.48,.30},map_obstacle={.08,.20,.10}
 }
}
