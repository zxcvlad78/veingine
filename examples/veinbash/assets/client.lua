-- Local view, rendering and input only. Match authority lives in match.lua.
client_config{
 title="VEINBASH | Reach of the Fallen",
 scenario_title="Reach of the Fallen",
 -- Local-only developer console. No network or authoritative simulation callbacks.
 console={enabled=true,local_eval=true,input="`",title="Developer console",
  hint="Tab: complete | Up/Down: history | Ctrl+Z/Y: edit undo/redo | Esc: close",prompt="> ",panel_alpha=0.98,
  line_bytes=2048,history_entries=32,scrollback_rows=24,commands=64,fields=16,
  edit_history={records=64,bytes=16384},
  lua_memory_kib=1024,lua_source_bytes=1024,lua_instructions=100000,lua_references=16,schema_source_bytes=16384,custom={
   {key="about",help="About Veinbash",source="console/about.lua"},
   {key="inspect",help="Format a typed local identity and label",source="console/inspect.lua",schema="console/inspect.txt"}},
  height_percent=65,padding=14,gap=5,row_height=25,input_height=34,font_size=18,field_padding=4,field_border=1,
  debug={enabled=true,title="Runtime diagnostics",close="Close",help="Toggle the live runtime diagnostic popup",
   unavailable="Not sampled",local_match="Local match; no network transport",
   labels={"Frame interval","CPU draw path","Color pass","Shadow pass","UI stream","Simulation","Authority / presentation ECS","AssetServer","Jobs","Network","GPU timing"},
   width_percent=62,max_width=780,margin=10,padding=12,gap=3,row_height=26,font_size=16,border_width=1,refresh_ms=250}},
 -- Retained local inventory panel. Layout is view-only; permissions and
 -- exact item identities remain on the match authority.
 inventory_popup={input="I",open="Inventory [I]",title="Inventory",close="Close",equip="Equip",
  unequip="Unequip",hint="Drag to an empty slot; drag worn gear to carried",carried="Carried",equipment="Equipment",empty="Empty",
  width_percent=85,max_width=780,storage_max_width=480,storage_max_height=360,height_percent=65,max_height=550,padding=18,gap=6,row_height=42,font_size=17,frame_border=12,drag_threshold=6,drag_preview_size=36,drag_target_percent=12},
 -- Retained main menu: dimensions in logical pixels, width as viewport percent.
 menu={title="VEINBASH",background="ui/menu_backdrop.tex",start="Singleplayer",settings="Settings",connect="Connect (Local)",exit="Exit",
  connect_title="Connect to server",address_label="Address",port_label="Port",connect_scope="Local development or remote TLS with a private seat ticket.",
  connect_invalid="Enter IP or localhost and port 1-65535. Remote requires TLS and seat ticket.",connect_mods="Selected content is currently supported only in local play.",connect_failed="Connection failed. Check address, port, map, seed and credentials.",connect_button="Connect",connect_host="127.0.0.1",connect_height=460,width_percent=88,max_width=720,height=550,
  padding=34,frame_border=14,gap=12,title_height=70,map_height=40,button_height=66,title_font=52,map_font=25,button_font=29,
  settings_title="Settings",foreground_label="Foreground FPS",background_label="Background FPS",
  volume_label="Master volume",fullscreen_label="Fullscreen",apply_label="Apply",cancel_label="Cancel",
  settings_height=540,settings_row_height=48,settings_font=23,settings_step=5,volume_step=10,
  settings_help={delay_ms=450,font=18,padding=10,border=1,spacing=6,
   foreground="Render frame limit while focused.\nLower it to reduce GPU load.",
   background="Render limit while unfocused.\nCannot exceed the foreground limit.",
   volume="Master output volume for all recorded sounds.\nZero mutes sound without pausing the match.",
   fullscreen="Toggle fullscreen mode.\nChanges take effect only after Apply."}},
 session_menu={maps="Maps",mods="Mods",back="Back",launch="Launch",previous="Previous",next="Next",empty="No installed mods",
  selected="[Selected]",enabled="[Enabled]",required="[Required]",disabled="[Disabled]",seed_label="Map seed",seed_invalid="Enter an integer from 0 to 4294967295",
  result={"Ready","Invalid selection","Missing dependency","Version mismatch","Conflicting mods","Dependency cycle","Conflicting source overrides","Selection limit"},
  height=600,rows=3,title_height=42,tabs_height=40,row_height=40,nav_height=36,status_height=32,font=20,status_font=16},
 saves={directory="saves",load="Load save",title="Saved games",empty="No saved games",
  help="Select a save for the chosen map, mods and seed.",failed="Cannot load saved game. Check content, map, seed or file integrity.",
  file_mib=64,scratch_mib=64,rows=1000000,slots=256},
 local_player="covenant",
 player_colors={{id="covenant",tint={.18,.56,1}},{id="wayfarers",tint={1,.16,.075}}},
 font="DejaVuSerifCondensed.ttf",
 hud_art={
  atlas="ui/chronicle.tex",columns=8,rows=8,tile_size=128,padding=2,
  -- original stone/brass frame and action icon atlas, see assets/ui/README.md
  frame={0,1,2,3,4,5,6,7},
  population=25,fallback=31,
  -- Deliberate authored resource pins; gear remains in actual inventory.
  top_resources={"timber","stone","iron","fiber","plank","iron_ingot"},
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
 window_width=1280,window_height=800,hud_height=192,map_side=164,header_height=44,
 -- Optional adaptive HUD, physical pixel bounds and authored label thresholds.
 hud_presentation={command_width_percent=28,command_max_px=64,command_columns=8,command_label_min_px=44,portrait_max_px=134,clock_width=138,population_width=84,resource_cell_width=104,help_width=400,help_font=16},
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
