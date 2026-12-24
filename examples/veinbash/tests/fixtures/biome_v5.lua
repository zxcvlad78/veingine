-- Test-only supplemental author script; the fixture runner supplies the exact
-- shipped shared_prefabs(), dimensions and existing native source prefix.
-- Never loaded from production catalog. V1–V4 scenario bytes remain intact.
local seed,version=...
local four=false
local starts={{id="west_basin",building="hearth",x=-23,z=8},{id="east_rise",building="hearth",x=23,z=-8}}
if four then starts={
 {id="west_north",building="hearth",x=-35,z=-25},{id="west_south",building="hearth",x=-35,z=25},
 {id="east_north",building="hearth",x=35,z=-25},{id="east_south",building="hearth",x=35,z=25}}
end
local function gather(prefab,scale,yaw,resource,quantity,work,range,tool)
 return {prefab=prefab,scale=scale,yaw=yaw,harvest={resource=resource,quantity=quantity,work_ns=work,interact_range=range,required_tool=tool}}
end
local trees={
 gather("forest_spruce",.83,-.8,"timber",23,1800000000,2.8,"axe"),
 gather("forest_spruce",1.04,1.3,"timber",45,1800000000,2.8,"axe"),
 gather("forest_pine",.87,-1.7,"timber",26,1800000000,2.8,"axe"),
 gather("forest_pine",1.16,2.8,"timber",62,1800000000,2.8,"axe"),
 gather("stone_outcrop",1,.7,"stone",80,2200000000,3,"pickaxe"),
 gather("forest_shrub",1.1,2.5,"fiber",4,1600000000,2.8)
}
local low={
 gather("forest_grass",.72,.4,"fiber",1,1000000000,2.8),
 gather("forest_grass",1.35,2.2,"fiber",1,1000000000,2.8),
 gather("forest_shrub",.8,-.8,"fiber",2,1600000000,2.8)
}
return {version=3,prefabs=shared_prefabs(),map=seeded_map{
 version=version,seed=seed,columns=columns,rows=rows,cell_size=cell_size,
 max_gradient=.85,relief=3,noise_cells=16,clearing_cells=18,
 terrace_cells=5,terrace_fade_cells=3,tree_clear_cells=12,road_reserve_cells=3,shore_tree_margin_cells=6,
 slot_cells=6,resource_radius_cells=35,terrain_cost=2,path_width=2.8,path_cost=1,
 river={center_x=columns*.5,crossing_z=rows*.5+4,span_cells=12,lane_cells=4,bank_cells=1,meander_cells=4,period_cells=28,fade_cells=10,water_level=-1.1,bed_depth=1.0,deck_height=-.45,natural_half_cells=4.5,natural_bank_cells=4,width_variation_cells=.7,transition_cells=8},
 starts=starts,resource_templates={
 gather("forest_pine",1,0,"timber",40,1800000000,2.8,"axe"),
 gather("iron_outcrop",1,0,"iron",120,2300000000,3,"pickaxe"),
 gather("stone_outcrop",1,0,"stone",180,2200000000,3,"pickaxe"),
 gather("forest_shrub",1,0,"fiber",3,1200000000,2.8)
 },vegetation_templates=trees,groundcover={step_cells=2,clear_cells=7,templates=low},
 -- Habitat values are normalized [0,65535] min/max/linear fade.
 -- Four existing native PBR terrain slots: ash / soil / moss / stone.
 -- These illustrative profiles overlap; changing names isn't a runtime branch.
 biomes={moisture_cells=24,temperature_cells=32,temperature_lapse=12000,shore_moisture_bonus=15000,surface_strength=192,profiles={
  {moisture={30000,48000,13000},temperature={6000,60000,12000},elevation={5000,52000,24000},
   weight=65535,layers={8,43,188,16},vegetation_percent=86,groundcover_percent=64,
   vegetation_weights={7,7,5,4,0,2},groundcover_weights={4,6,2}},
  {moisture={0,29000,14000},temperature={18000,65535,18000},elevation={10000,65535,22000},
   weight=65535,layers={72,35,8,140},vegetation_percent=40,groundcover_percent=14,
   vegetation_weights={0,0,2,1,7,1},groundcover_weights={3,0,2}},
  {moisture={47000,65535,17000},temperature={0,48000,18000},elevation={0,34000,32000},
   weight=65535,layers={16,160,70,9},vegetation_percent=38,groundcover_percent=80,
   vegetation_weights={1,0,0,0,0,5},groundcover_weights={6,4,7}},
  -- Low uniform transition meadow ensures all authored climates are
  -- explicitly covered, not a native hidden fallback.
  {moisture={0,65535,0},temperature={0,65535,0},elevation={0,65535,0},
   weight=4096,layers={30,95,118,12},vegetation_percent=35,groundcover_percent=38,
   vegetation_weights={1,2,1,2,1,3},groundcover_weights={5,3,2}}
 }}
}}
