-- Local view, rendering and input only. Match authority lives in match.lua.
client_config{
 title="VEINBASH | Reach of the Fallen",
 scenario_title="Reach of the Fallen",
 -- Local-only developer console. No network or authoritative simulation callbacks.
 console={enabled=true,local_eval=true,input="`",title="Developer console",
  hint="Tab: completion  |  Up/Down: history  |  Esc: close",prompt="> ",panel_alpha=0.98,
  line_bytes=2048,history_entries=32,scrollback_rows=24,commands=64,fields=16,
  lua_memory_kib=1024,lua_source_bytes=1024,lua_instructions=100000,lua_references=16,custom={{key="about",help="About Veinbash",source="console/about.lua"}},
  height_percent=65,padding=14,gap=5,row_height=25,input_height=34,font_size=18,field_padding=4,field_border=1},
 -- Retained main menu: dimensions in logical pixels, width as viewport percent.
 menu={title="VEINBASH",background="ui/menu_backdrop.tex",start="Singleplayer",settings="Settings",exit="Exit",width_percent=88,max_width=720,height=470,
  padding=34,gap=12,title_height=70,map_height=40,button_height=66,title_font=52,map_font=25,button_font=29,
  settings_title="Settings",foreground_label="Foreground FPS",background_label="Background FPS",
  volume_label="Master volume",fullscreen_label="Fullscreen",apply_label="Apply",cancel_label="Cancel",
  settings_height=540,settings_row_height=48,settings_font=23,settings_step=5,volume_step=10},
 session_menu={maps="Maps",mods="Mods",back="Back",launch="Launch",previous="Previous",next="Next",empty="No installed mods",
  selected="[Selected]",enabled="[Enabled]",required="[Required]",disabled="[Disabled]",
  result={"Ready","Invalid selection","Missing dependency","Version mismatch","Conflicting mods","Dependency cycle","Conflicting source overrides","Selection limit"},
  height=600,rows=3,title_height=42,tabs_height=40,row_height=40,nav_height=36,status_height=32,font=20,status_font=16},
 local_player="covenant",
 player_colors={{id="covenant",tint={.18,.56,1}},{id="wayfarers",tint={1,.16,.075}}},
 font="DejaVuSerifCondensed.ttf",
 hud_art={
  atlas="ui/chronicle.tex",columns=8,rows=8,tile_size=128,padding=2,
  -- original stone/brass frame and action icon atlas, see assets/ui/README.md
  frame={0,1,2,3,4,5,6,7},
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
 camera_speed=17,zoom_step=.15,edge_pan_pixels=10,order_marker_seconds=1.4,placement_snap_radius=6,placement_grid_radius=8,selection_ring_padding=.30,selection_ring_width=2.5,snap_toggle_input="G",placement_snap_enabled=true,group_double_click_ms=300,group_input={"1","2","3","4","5","6","7","8","9","0"},drag_threshold=7,pick_radius=13,
 window_width=1280,window_height=800,hud_height=208,map_side=180,header_height=46,
 -- Simulation ticks and maximum render FPS are independent.
 frame_hz=60,background_frame_hz=20,max_catchup=4,fog_memory_darkness=.64,
 -- View-only allocation ceiling; actual entity capacity is resolved from the
 -- loaded map/art, lifetime construction quota and actor render descendants.
 -- Shipped scenario has ~2.4k resource roots, 512 live/retained bodies and 64 construction slots;
 -- the ceiling leaves room for authored art growth but never preallocates all 8192.
 presentation={max_entities=8192,max_components=64,max_archetypes=192},
 shadow_resolution=2048,shadow_extent=96,shadow_caster_margin=18,shadow_depth=180,shadow_bias=.00065,shadow_pcf=1,terrain_texture_cells=2,
 exposure=.90,sun_intensity=2.3,ao_radius=1.1,ao_strength=.72,ao_bias=.035,ao_samples=12,
 sun_rotation={-.4,.3,.12,.85},sky={.14,.20,.27},bounce={.075,.055,.034},rim={.32,.42,.55},fog={.10,.125,.15},
 rim_strength=.04,rim_power=4,fog_density=.0045,fog_falloff=.065,fog_base=0,
 input={"Left","Right","Up","Down"},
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
  {key="ui.focus",label="Focus",help="Center camera on the selection.",hint="F",keyboard=true,tile=34}
 },
 colors={
  clear={.037,.048,.061},light={.99,.91,.77},ambient={.09,.12,.15},
  ground={.23,.33,.23},rough={.35,.31,.22},blocked={.20,.20,.19},
  ui_panel={.045,.065,.076},ui_accent={.78,.65,.38},ui_text={.84,.87,.80},
  ui_muted={.39,.53,.52},ui_valid={.35,.95,.53},ui_warning={.95,.36,.25},map_path={.61,.48,.30},map_obstacle={.08,.20,.10}
 }
}
