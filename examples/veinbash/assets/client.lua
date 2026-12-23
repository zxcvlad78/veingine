-- Client-only view, initial deployment and controls. Stable keys resolve the
-- actual simulation definitions from veinbash.lua; no duplicate game rules.
local spawn={}
for i=0,3 do
 spawn[#spawn+1]={owner="covenant",definition="roadwarden",x=-31+i*2,z=15}
 spawn[#spawn+1]={owner="covenant",definition="salvager",x=-31-i*2,z=13}
 spawn[#spawn+1]={owner="wayfarers",definition="roadwarden",x=25+i*2,z=-13}
end
client_config{
 title="VEINBASH | Reach of the Fallen",
 scenario_title="Reach of the Fallen",
 players={
  {id="covenant",start="west_basin",tint={.68,.88,1},controlled=true},
  {id="wayfarers",start="east_rise",tint={1,.48,.33},controlled=false}
 },
 spawns=spawn,
 font="DejaVuSans.ttf",
 camera_height=30,camera_pitch=1.04,camera_fov=.82,min_height=12,max_height=70,
 camera_speed=17,zoom_step=.15,drag_threshold=7,pick_radius=13,
 window_width=1280,window_height=800,hud_height=136,map_side=110,header_height=38,
 -- Simulation ticks and maximum render FPS are independent.
 tick_hz=60,frame_hz=60,background_frame_hz=20,max_catchup=4,route_count=8,flow_budget_mib=16,terrain_budget_mib=16,
 inventory_stacks=512,inventory_terms=32,inventory_budget_mib=8,economy_budget_mib=4,construction_limit=64,actor_limit=128,
 shadow_resolution=2048,shadow_extent=96,shadow_depth=180,shadow_bias=.00065,shadow_pcf=1,terrain_texture_cells=2,
 exposure=.90,sun_intensity=2.7,ao_radius=1.1,ao_strength=.72,ao_bias=.035,ao_samples=12,
 sun_rotation={-.4,.3,.12,.85},sky={.14,.20,.27},bounce={.075,.055,.034},rim={.32,.42,.55},fog={.10,.125,.15},
 rim_strength=.04,rim_power=4,fog_density=.0045,fog_falloff=.065,fog_base=0,
 workers=2,job_grain=256,job_min_items=1024,job_min_cost=65536,estimated_move_cost=64,
 input={"A","D","W","S","H","F","X","Return"},
 production_input={"B","R","T","V","N","M","C","Q","E","L"},
 colors={
  clear={.037,.048,.061},light={.99,.91,.77},ambient={.09,.12,.15},
  ground={.155,.188,.161},rough={.23,.215,.18},blocked={.25,.27,.25},
  ui_panel={.045,.065,.076},ui_accent={.78,.65,.38},ui_text={.84,.87,.80},
  ui_muted={.39,.53,.52},ui_valid={.35,.95,.53},ui_warning={.95,.36,.25},map_path={.42,.34,.21},map_obstacle={.08,.16,.09}
 }
}
