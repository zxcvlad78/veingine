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
 font="DejaVuSans.ttf", ruin_mesh="models/ruin.mesh",
 camera_height=34,camera_pitch=1.02,camera_fov=.90,min_height=12,max_height=70,
 camera_speed=17,zoom_step=.15,drag_threshold=7,pick_radius=13,
 window_width=1280,window_height=800,hud_height=136,map_side=110,header_height=38,
 tick_hz=60,frame_hz=60,max_catchup=4,route_count=8,flow_budget_mib=16,terrain_budget_mib=16,
 inventory_stacks=512,inventory_terms=32,inventory_budget_mib=8,economy_budget_mib=4,
 shadow_resolution=2048,shadow_extent=96,shadow_depth=180,shadow_bias=.0012,shadow_pcf=1,terrain_texture_cells=2,
 exposure=1.08,ao_radius=1.1,ao_strength=.72,ao_bias=.035,ao_samples=12,
 sun_rotation={-.4,.3,.12,.85},sky={.19,.25,.34},bounce={.10,.07,.045},rim={.32,.42,.55},fog={.08,.105,.15},
 rim_strength=.055,rim_power=4,fog_density=.006,fog_falloff=.065,fog_base=0,
 workers=2,job_grain=256,job_min_items=1024,job_min_cost=65536,estimated_move_cost=64,
 input={"A","D","W","S","H","F","X"},
 colors={
  clear={.037,.048,.061},light={.99,.86,.69},ambient={.16,.19,.22},
  ground={.155,.188,.161},rough={.23,.215,.18},blocked={.25,.27,.25},
  ui_panel={.045,.065,.076},ui_accent={.78,.65,.38},ui_text={.84,.87,.80},
  ui_muted={.39,.53,.52},ui_warning={.95,.36,.25}
 }
}
