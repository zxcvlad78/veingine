-- Original Veinbash scenario. Content schema v3, no renderer-specific fields.
-- Scenario dimensions and world-space obstacle authoring (metres).
local columns, rows, cell_size = 144, 112, 1
-- One continuous water datum and one grid-aligned crossing authored in the
-- scenario. The deck is a separate surface; the channel remains beneath it.
local water_level=-1.9
local crossing={x=0,z=4,half_length=6,half_width=2,height=-.5,cost=1}
local function smooth(t)
 t=math.max(0,math.min(1,t))
 return t*t*(3-2*t)
end
-- Narrow meanders open into shallow bays. Ease into a straight reach at the
-- bridge, so its banks have exact shared edge heights across the deck.
local function river_shape(z)
 local dz=z-crossing.z
 local away=smooth((math.abs(dz)-4)/12)
 local center=crossing.x+away*(7*math.sin(dz*.068)+4*math.sin(dz*.160))
 local half=4.5+away*(-.9+.55*math.sin(z*.11)+.4*math.cos(z*.21))
 local bank=1.5+away*(1.9+.45*math.sin(z*.09))
 return center,half,bank,away
end
local function bank_clear(x,z,margin)
 local center,half=river_shape(z)
 return math.abs(x-center)>half+margin
end
local bridge={
 x0=(crossing.x-crossing.half_length)/cell_size+columns*.5,
 x1=(crossing.x+crossing.half_length)/cell_size+columns*.5,
 z0=(crossing.z-crossing.half_width)/cell_size+rows*.5,
 z1=(crossing.z+crossing.half_width)/cell_size+rows*.5,
 height=crossing.height,cost=crossing.cost,along_x=true
}
-- Cost is traversal effort, not an art-type ID. Authored paths reduce it.
local costs={}
for i=1,columns*rows do costs[i]=2 end
local paths={}
local function path(points,width)
 for i=1,#points-1 do
  local a,b=points[i],points[i+1]
  paths[#paths+1]={x0=a[1],z0=a[2],x1=b[1],z1=b[2],width=width,cost=1}
 end
end
-- Connected, gently bending roads; the identical segments affect actual
-- navigation and the terrain layer-control mask at startup.
path({{-63,9},{-49,10},{-37,7},{-31,10},{-27,14},{-22,14},{-17,10},{-12,7},
      {crossing.x-9,crossing.z},{crossing.x-crossing.half_length,crossing.z},
      {crossing.x+crossing.half_length,crossing.z},{crossing.x+9,crossing.z},
      {15,-1},{20,-3},{26,-3},{31,-7},{36,-7},{51,-10},{66,-7}},3.8)
path({{-27,14},{-28,16},{-31,20},{-38,29},{-40,41}},2.8)
path({{-22,14},{-17,13},{-14,18},{-19,28},{-16,39},{-18,44}},2.7)
path({{-31,7},{-36,2},{-43,-7},{-47,-20},{-54,-37}},2.5)
path({{26,-3},{29,-15},{33,-26},{43,-39}},2.8)

-- Cache author-side segment bounds once; preserve the exact capsule test,
-- source road records, RNG and placement order.
local path_bounds={}
for i,p in ipairs(paths) do
 local vx,vz=p.x1-p.x0,p.z1-p.z0
 path_bounds[i]={math.min(p.x0,p.x1),math.max(p.x0,p.x1),math.min(p.z0,p.z1),math.max(p.z0,p.z1),vx,vz,vx*vx+vz*vz}
end
local function path_clear(x,z,clearance)
 for i,p in ipairs(paths) do
  local radius=p.width*.5+clearance
  local b=path_bounds[i]
  if x>=b[1]-radius and x<=b[2]+radius and z>=b[3]-radius and z<=b[4]+radius then
   local vx,vz=b[5],b[6]
   local px,pz=x-p.x0,z-p.z0
   local t=math.max(0,math.min(1,(px*vx+pz*vz)/b[7]))
   if (px-t*vx)^2+(pz-t*vz)^2<radius*radius then return false end
  end
 end
 return true
end
-- Original forest composition, seed and density belong to this scenario.
-- These are authoring parameters, not engine-coded species or placement rules.
local forest_patches={
 {x=-49,z=-7,rx=21,rz=26}, {x=-47,z=28,rx=21,rz=21},
 {x=-41,z=1,rx=13,rz=12}, {x=-24,z=-8,rx=14,rz=10}, {x=-7,z=15,rx=13,rz=15},
 {x=-25,z=-28,rx=27,rz=19},{x=-4,z=-17,rx=17,rz=18},
 {x=-5,z=28,rx=24,rz=23}, {x=22,z=28,rx=21,rz=21},
 {x=51,z=11,rx=23,rz=26}, {x=45,z=-37,rx=24,rz=17},
 {x=6,z=-42,rx=29,rz=14},{x=-58,z=-43,rx=15,rz=14}
}
local clearings={{x=-23,z=8,rx=20,rz=18},{x=23,z=-8,rx=20,rz=18},{x=-33,z=15,rx=9,rz=5}}
-- Natural broken-rock glades preserve the exposed formations and work
-- ground, leaving canopy gaps around the actual finite resource objects.
-- Exposed ridge footprint and working glade share one authored record.
local ridges={
 {x=-38.5,z=-5.5,rx=7,rz=7,scale=1.05,yaw=.20,foot=4.10,quantity=240,range=4.5},
 {x=-42.5,z=24.5,rx=7,rz=7,scale=1.15,yaw=-.65,foot=4.50,quantity=320,range=4.8},
 {x=16.5,z=18.5,rx=6.5,rz=6.5,scale=.90,yaw=1.15,foot=3.55,quantity=160,range=4.2},
 {x=37.5,z=-20.5,rx=7,rz=7,scale=1.05,yaw=.65,foot=4.10,quantity=240,range=4.5}
}
local outcrops={
 {x=-17,z=13,rx=4.5,rz=4.5,prefab="iron_outcrop",resource="iron",quantity=120,work_ns=2300000000},
 {x=17,z=-13,rx=4.5,rz=4.5,prefab="iron_outcrop",resource="iron",quantity=90,work_ns=2300000000},
 {x=-13,z=17,rx=4.5,rz=4.5,prefab="stone_outcrop",resource="stone",quantity=180,work_ns=2200000000},
 {x=27,z=-15,rx=4.5,rz=4.5,prefab="stone_outcrop",resource="stone",quantity=150,work_ns=2200000000}
}
local function inside(x,z,p)
 return ((x-p.x)/p.rx)^2+((z-p.z)/p.rz)^2<1
end
local seed=987123
local function random()
 seed=(seed*48271)%2147483647
 return seed/2147483647
end
-- Shared native placement compositions. Individual physical measurements
-- below replace the default Footprint using the same native descriptor;
-- visual scale never rounds those independently authored final metres.
local map_prefabs={
 {id="forest_grass",components={mesh={key="models/forest_grass_dense.mesh"}}},
 {id="forest_shrub",components={mesh={key="models/forest_shrub.mesh"}}},
 {id="forest_spruce",components={mesh={key="models/forest_spruce.mesh"},footprint={width=1.0,depth=1.0}}},
 {id="forest_pine",components={mesh={key="models/forest_pine.mesh"},footprint={width=1.2,depth=1.2}}},
 {id="rock_ridge",components={mesh={key="models/rock_ridge.mesh"},footprint={width=3.866,depth=3.866}}},
 {id="iron_outcrop",components={mesh={key="models/deposit_ore_outcrop.mesh"},footprint={width=1.5,depth=1.5}}},
 {id="stone_outcrop",components={mesh={key="models/deposit_stone_outcrop.mesh"},footprint={width=1.5,depth=1.5}}}
}
-- Component compositions, independently discoverable by gameplay systems.
local function shared_prefabs()
local prefabs={
  {id="timber",components={cargo_visible={},identity={name="Timber"},item_mass={unit_mass=4.8}}},
  {id="fiber",components={identity={name="Plant fiber"},item_mass={unit_mass=.1}}},
  {id="stone",components={cargo_visible={},identity={name="Darkstone"},item_mass={unit_mass=12}}},
  {id="iron",components={cargo_visible={},identity={name="Iron ore"},item_mass={unit_mass=7.8}}},
  {id="axe",components={identity={name="Wood axe"},item_mass={unit_mass=1.6}}},
  {id="pickaxe",components={identity={name="Pickaxe"},item_mass={unit_mass=3.1}}},
  {id="plank",components={cargo_visible={},identity={name="Sawn plank"},item_mass={unit_mass=2.4}}},
  {id="iron_ingot",components={cargo_visible={},identity={name="Iron ingot"},item_mass={unit_mass=10}}},
  -- Real wardrobe items (kg per independent garment).
  {id="roadwarden_torso",components={identity={name="Warden coat"},item_mass={unit_mass=2.8}}},
  {id="roadwarden_legs",components={identity={name="Warden trousers"},item_mass={unit_mass=1.3}}},
  {id="roadwarden_boots",components={identity={name="Warden boots"},item_mass={unit_mass=1.6}}},
  {id="roadwarden_headwear",components={identity={name="Warden helmet"},item_mass={unit_mass=1.1}}},
  {id="salvager_torso",components={identity={name="Salvager tunic"},item_mass={unit_mass=.9}}},
  {id="salvager_legs",components={identity={name="Salvager trousers"},item_mass={unit_mass=.7}}},
  {id="salvager_boots",components={identity={name="Salvager boots"},item_mass={unit_mass=1.2}}},
  {id="salvager_headwear",components={identity={name="Salvager hood"},item_mass={unit_mass=.25}}},
  {id="roadwarden",components={inventory_capacity={units=12,mass_kg=40},identity={name="Roadwarden"},health={hp=120},motion={speed=1.42,radius=.55},vision={sight=18},attack={damage=12,reach=1.2,period_ns=1250000000,impact_ns=700000000},appearance={race="human",scale_min=.96,scale_max=1.07}}},
  {id="salvager",components={inventory_capacity={units=16,mass_kg=52},identity={name="Salvager"},health={hp=85},motion={speed=1.55,radius=.45},vision={sight=16},attack={damage=9,reach=1.05,period_ns=1250000000,impact_ns=700000000},appearance={race="human",scale_min=.95,scale_max=1.06}}},
  -- Body-circle approximation, not the protruding tail/pose bounds.
  -- Original jaw strike cycle 1s, closure .60s.
  {id="ash_wolf",components={identity={name="Ash Wolf"},health={hp=74},motion={speed=.95,radius=.34},vision={sight=20},attack={damage=8,reach=.42,period_ns=1000000000,impact_ns=600000000},appearance={race="wolf",scale_min=.90,scale_max=1.14}}},
  {id="hearth",components={inventory_capacity={units=500,mass_kg=1800},interaction_access={offset_x=0,offset_z=6,range=1.5},identity={name="Cinder Hearth"},mesh={key="models/hearth.mesh"},health={hp=780},vision={sight=26},footprint={width=6,depth=6,foundation_max_height_delta=.05}}},
  {id="sawmill",components={inventory_capacity={units=120,mass_kg=500},interaction_access={offset_x=0,offset_z=6,range=1.7},identity={name="Timber Workshop"},mesh={key="models/sawmill.mesh"},health={hp=420},vision={sight=12},footprint={width=6,depth=6,foundation_max_height_delta=.3}}},
  {id="smelter",components={inventory_capacity={units=120,mass_kg=650},interaction_access={offset_x=0,offset_z=6,range=1.7},identity={name="Iron Smelter"},mesh={key="models/smelter.mesh"},health={hp=560},vision={sight=12},footprint={width=6,depth=6,foundation_max_height_delta=.3}}}}
for _,p in ipairs(map_prefabs) do prefabs[#prefabs+1]=p end
return prefabs
end
-- An explicit seed selects the real native map constructor using the same
-- prefab catalog, finite harvest schema and normal terrain pipeline.
do local requested_seed,requested_version=...
if requested_seed~=nil then
 local cluster=requested_version==4
 local natural=requested_version==3 or cluster
 local wet=requested_version==2 or natural
 local river=natural and {center_x=columns*.5,crossing_z=rows*.5+4,span_cells=12,lane_cells=4,bank_cells=1,meander_cells=4,period_cells=28,fade_cells=10,water_level=-1.1,bed_depth=1.0,deck_height=-.45,natural_half_cells=4.5,natural_bank_cells=4,width_variation_cells=.7,transition_cells=8} or wet and {center_x=columns*.5,crossing_z=rows*.5+4,span_cells=12,lane_cells=4,bank_cells=1,meander_cells=3,period_cells=24,fade_cells=8,water_level=-2.4,bed_depth=1.5,deck_height=0} or nil
 local function woodland_tree(prefab,scale,yaw,quantity)
  return {prefab=prefab,scale=scale,yaw=yaw,harvest={resource="timber",quantity=quantity,work_ns=1800000000,interact_range=2.8,required_tool="axe"}}
 end
 local woodland=natural and {
  {prefab="forest_shrub",scale=1.1,yaw=2.5,harvest={resource="fiber",quantity=4,work_ns=1600000000,interact_range=2.8}},
  woodland_tree("forest_spruce",.83,-.8,23),woodland_tree("forest_spruce",1.04,1.3,45),
  woodland_tree("forest_spruce",1.19,2.4,67),woodland_tree("forest_pine",.87,-1.7,26),
  woodland_tree("forest_pine",1.0,.2,40),woodland_tree("forest_pine",1.16,2.8,62)
 } or nil
 local groundcover=natural and {step_cells=2,clear_cells=7,density_percent=47,shore_density_percent=cluster and 82 or nil,shore_band_cells=cluster and 3 or nil,cluster_variation_percent=cluster and 35 or nil,templates={
  {prefab="forest_grass",scale=.72,yaw=.4,harvest={resource="fiber",quantity=1,work_ns=1000000000,interact_range=2.8}},
  {prefab="forest_grass",scale=1.15,yaw=-1.4,harvest={resource="fiber",quantity=1,work_ns=1000000000,interact_range=2.8}},
  {prefab="forest_grass",scale=1.35,yaw=2.2,harvest={resource="fiber",quantity=1,work_ns=1000000000,interact_range=2.8}},
  {prefab="forest_shrub",scale=.8,yaw=-.8,harvest={resource="fiber",quantity=2,work_ns=1600000000,interact_range=2.8}}
 }} or nil
 return {version=3,prefabs=shared_prefabs(),map=seeded_map{
  version=requested_version,river=river,groundcover=groundcover,terrace_cells=natural and 5 or nil,terrace_fade_cells=natural and 3 or nil,biome_variation_percent=natural and 35 or nil,tree_clear_cells=cluster and 12 or nil,road_reserve_cells=cluster and 3 or nil,shore_tree_margin_cells=cluster and 6 or nil,
  seed=requested_seed,columns=columns,rows=rows,cell_size=cell_size,
  max_gradient=.85,relief=natural and 3 or 2,noise_cells=16,clearing_cells=18,
  slot_cells=wet and 6 or 7,resource_radius_cells=35,terrain_cost=2,path_width=cluster and 2.8 or 3.8,path_cost=1,
  vegetation_percent=natural and 88 or wet and 72 or 55,
  starts={{id="west_basin",building="hearth",x=-23,z=8},{id="east_rise",building="hearth",x=23,z=-8}},
  resource_templates={
   {prefab="forest_pine",scale=1,yaw=0,harvest={resource="timber",quantity=40,work_ns=1800000000,interact_range=2.8,required_tool="axe"}},
   {prefab="iron_outcrop",scale=1,yaw=0,harvest={resource="iron",quantity=120,work_ns=2300000000,interact_range=3,required_tool="pickaxe"}},
   {prefab="stone_outcrop",scale=1,yaw=0,harvest={resource="stone",quantity=180,work_ns=2200000000,interact_range=3,required_tool="pickaxe"}},
   {prefab="forest_shrub",scale=1,yaw=0,harvest={resource="fiber",quantity=3,work_ns=1200000000,interact_range=2.8}}
  },
  vegetation_templates=woodland or {
   {prefab="forest_grass",scale=1,yaw=0,harvest={resource="fiber",quantity=1,work_ns=1200000000,interact_range=2.8}},
   {prefab="forest_spruce",scale=1,yaw=0,harvest={resource="timber",quantity=40,work_ns=1800000000,interact_range=2.8,required_tool="axe"}},
   {prefab="forest_pine",scale=1,yaw=0,harvest={resource="timber",quantity=40,work_ns=1800000000,interact_range=2.8,required_tool="axe"}}
  }
 }}
end end
local map_prefab_by_id={}
for _,p in ipairs(map_prefabs) do map_prefab_by_id[p.id]=p end
local objects={}
local function object(prefab,x,z,scale,yaw,foot,resource,quantity,work,range,tool)
 local o={prefab=prefab,x=x,z=z,scale=scale,yaw=yaw,
  harvest={resource=resource,quantity=quantity,work_ns=work,interact_range=range,required_tool=tool}}
 if foot then o.components={footprint={width=foot,depth=foot}} end
 objects[#objects+1]=o
end
local function placement_footprint(o)
 local override=o.components and o.components.footprint
 if override then return override.width,override.depth end
 local default=map_prefab_by_id[o.prefab].components.footprint
 if not default then return 0,0 end
 return default.width*o.scale,default.depth*o.scale
end
-- Distinct dense crowns frame the clearing. Only root/trunk footprint blocks;
-- canopy extends above the actual navigable terrain.
local tree_step=4.4
for gz=-52,52,tree_step do for gx=-68,68,tree_step do
 local x,z=gx+(random()-.5)*1.7,gz+(random()-.5)*1.7
 local wooded=false
 for _,p in ipairs(forest_patches) do if inside(x,z,p) then wooded=true;break end end
 for _,p in ipairs(clearings) do if inside(x,z,p) then wooded=false;break end end
 if wooded then for _,p in ipairs(ridges) do if inside(x,z,p) then wooded=false;break end end end
 if wooded then for _,p in ipairs(outcrops) do if inside(x,z,p) then wooded=false;break end end end
 if wooded and bank_clear(x,z,2.4) and path_clear(x,z,1.8) and random()<.88 then
  local scale=.83+random()*.42
  local spruce=random()<.64
  object(spruce and "forest_spruce" or "forest_pine",
         x,z,scale,(random()*2-1)*math.pi,(spruce and 1.0 or 1.2)*scale,"timber",math.floor(40*scale^3),1800000000,2.8,"axe")
 end
end end
-- Low visual grass tufts in irregular dense banks along the roads and around
-- the forest edge. They are intentionally nonblocking, unlike trunks.
local grass_patches={
 {x=-37,z=-3,rx=17,rz=12},{x=-34,z=17,rx=17,rz=13},
 {x=-9,z=6,rx=15,rz=16},{x=-9,z=24,rx=15,rz=15},
 {x=15,z=-4,rx=17,rz=11},{x=33,z=-5,rx=16,rz=15},
 {x=-23,z=-9,rx=19,rz=10}
}
local grass_step=.95
for gz=-24,36,grass_step do for gx=-52,48,grass_step do
 local x,z=gx+(random()-.5)*.8,gz+(random()-.5)*.8
 local visible=false
 for _,p in ipairs(grass_patches) do if inside(x,z,p) then visible=true;break end end
 if visible and bank_clear(x,z,.55) and path_clear(x,z,-.05) and random()<.68 and
    not (math.abs(x+23)<3.8 and math.abs(z-8)<3.8) and
    not (math.abs(x-23)<3.8 and math.abs(z+8)<3.8) then
  -- Slightly broader overlapping crowns preserve the exact same harvest locations and stock.
  object("forest_grass",x,z,.72+random()*.70,(random()*2-1)*math.pi,nil,"fiber",1,1000000000,1.2)
 end
end end
-- Major rock formations: visually chunky terrain landmarks. Full conservative
-- footprint is authored from native bounds (diameter 3.866 m), not passable art.
for _,o in ipairs(ridges) do
 object("rock_ridge",o.x,o.z,o.scale,o.yaw,o.foot,"stone",o.quantity,2200000000,o.range,"pickaxe")
end
-- Standing trees near settlements replace the former disconnected timber
-- pile. Each is a single rooted harvest entity with finite physical stock.
object("forest_pine",-33,6,1.12,.28,1.344,"timber",56,1800000000,2.8,"axe")
object("forest_spruce",33,-5,1.15,-.42,1.15,"timber",60,1800000000,2.8,"axe")
-- Exposed mineral seams: the matching native outcrop is the resource entity.
for _,o in ipairs(outcrops) do
 object(o.prefab,o.x,o.z,1,0,nil,o.resource,o.quantity,o.work_ns,2.8,"pickaxe")
end
-- Woodland shrubs have an actual small woody silhouette and finite plant
-- fibre stock. These hand-placed candidates are appended after all previous
-- object generation; they do not consume the existing placement RNG.
local shrubs={
 {-47,-14,.92,.35},{-42,-11,1.08,-1.2},{-38,-1,.86,.72},{-45,3,.94,2.1},
 {-38,13,1.03,-.9},{-36,20,.89,.45},{-32,26,.76,-2.3},{-43,30,1.00,1.3},
 {-29,-15,.88,1.4},{-25,-11,1.05,-.8},{-19,-7,.89,2.3},{-14,-14,1.00,-.5},
 {-12,-3,.85,.7},{-5,-11,.93,2.5},{-8,20,.95,-2.1},{-6,32,1.02,1.9},
 {-18,24,.92,.8},{-22,32,.84,-1.6},{-31,34,1.08,.7},{-37,33,.88,-.5},
 {12,20,.92,1.6},{20,26,.86,-.4},{28,18,1.03,.4},{32,11,.84,-1.15},
 {40,4,.93,1.2},{46,1,1.07,2.35},{38,-4,.79,-.56},{37,-12,.93,.6},
 {30,-24,1.06,2.51},{21,-23,.87,-1.2},{12,-24,.91,.35},{17,11,.82,-.7},
 {45,-17,.95,.8},{46,-27,.90,-2},{28,-31,1.02,1.4},{38,26,.94,-.5},
 {-48,-18,.86,-.68},{-34,-21,1.01,2.8},{-15,-22,.91,-1.1},{-29,3,.80,.6},
}
for _,p in ipairs(shrubs) do
 local x,z,scale,yaw=p[1],p[2],p[3],p[4]
 local radius=scale -- metre conservative canopy envelope; no blocking footprint.
 local open=bank_clear(x,z,radius) and path_clear(x,z,radius) and
    not (math.abs(x+23)<6 and math.abs(z-8)<6) and
    not (math.abs(x-23)<6 and math.abs(z+8)<6)
 if open then for _,o in ipairs(objects) do
  local width,depth=placement_footprint(o)
  if width>0 and math.abs(x-o.x)<width*.5+radius and math.abs(z-o.z)<depth*.5+radius then
   open=false;break
  end
 end end
 if open then
  object("forest_shrub",x,z,scale,yaw,nil,"fiber",3,1600000000,1.5)
 end
end
-- Authored world elevations in metres at shared vertices. Broad ridges and
-- basins; smooth transition around settlement platforms. No renderer-only hills.
local hills={
 {x=-14,z=-15,rx=25,rz=20,h=3.0},
 {x=2,z=6,rx=21,rz=25,h=4.8},
 {x=26,z=18,rx=24,rz=19,h=2.8},
 {x=-34,z=-6,rx=16,rz=19,h=-.95},
 {x=33,z=-25,rx=22,rz=14,h=2.3},
 {x=-5,z=29,rx=22,rz=12,h=2.0},
 {x=-53,z=22,rx=24,rz=28,h=4.5},
 {x=51,z=13,rx=26,rz=25,h=3.0},
 {x=-42,z=-33,rx=29,rz=19,h=4.2},
 {x=17,z=47,rx=36,rz=22,h=3.5},
 {x=16,z=-45,rx=40,rz=21,h=2.8},
 {x=-63,z=-27,rx=11,rz=18,h=5.1},
 {x=42,z=34,rx=10,rz=17,h=5.2},
 {x=56,z=35,rx=15,rz=12,h=3.0},
 {x=-28,z=44,rx=14,rz=10,h=2.5}
}
-- Broad natural settlement shelves support several foundations and their
-- service lanes. Fade into hills over the transition distance and into dry
-- banks only; the original water/bridge cross-section remains authoritative.
local starts_height={{x=-23,z=8,h=-.65,flat=16,fade=8,bank_fade=4},{x=23,z=-8,h=.6,flat=16,fade=8,bank_fade=4}}
local heights={}
-- Raster rows share the same river cross-section and hill Z contribution.
-- Preserve authored hill order and equations, but skip a hill entirely when
-- its Z term already reaches one. Smaller cells no longer repeat the same
-- trigonometry and longitudinal divisions at every vertex.
local row_hills,row_q,row_start_z={},{},{}
for z=0,rows do
 local wz=(z-rows*.5)*cell_size
 local center,half,bank,away=river_shape(wz)
 local bed=water_level-1.6-.18*math.sin(wz*.17)
 local bank_height=crossing.height+away*(.30*math.sin(wz*.14)-.18*math.cos(wz*.08))
 local ez=math.abs(wz-crossing.z)
 local count=0
 for _,b in ipairs(hills) do
  local q=((wz-b.z)/b.rz)^2
  if q<1 then count=count+1;row_hills[count]=b;row_q[count]=q end
 end
 for i,site in ipairs(starts_height) do row_start_z[i]=(wz-site.z)^2 end
 for x=0,columns do
 local wx=(x-columns*.5)*cell_size
 local h=-.7
 for i=1,count do
  local b=row_hills[i]
  local q=((wx-b.x)/b.rx)^2+row_q[i]
  if q<1 then h=h+b.h*(1-q)^2 end
 end
 -- Original hills are cut by a continuously curved valley. The bed gently
 -- deepens from the shoreline, while a second blend joins the high ground.
 -- Outside the valley the terrain is untouched.
 local distance=math.abs(wx-center)
 if distance<half then
  h=bed+(water_level-bed)*smooth(distance/half)
 elseif distance<half+bank then
  h=water_level+(bank_height-water_level)*smooth((distance-half)/bank)
 elseif distance<half+bank+8 then
  local t=smooth((distance-half-bank)/8)
  h=bank_height+(h-bank_height)*t
 end
 -- Dry, level end approaches meet the deck without steps, preserving the
 -- submerged channel between them. Fade the approach terrace outside the
 -- shared grid edges in both axes; river geometry beneath deck stays intact.
 local ex=math.abs(wx-crossing.x)
 if ex>=crossing.half_length and ex<crossing.half_length+10 and ez<crossing.half_width+6 then
  local t=(1-smooth((ex-crossing.half_length-4)/6))*(1-smooth((ez-crossing.half_width)/6))
  h=h+(crossing.height-h)*t
 end
 for i,site in ipairs(starts_height) do
  local r2=(wx-site.x)^2+row_start_z[i]
  if r2<(site.flat+site.fade)^2 then
   local r=math.sqrt(r2)
   local blend=(1-smooth((r-site.flat)/site.fade))*smooth((distance-half-bank)/site.bank_fade)
   h=h+(site.h-h)*blend
  end
 end
 heights[#heights+1]=h
end end
return {
 version=3,prefabs=shared_prefabs(),
 map={
  columns=columns,rows=rows,cell_size=cell_size,costs=costs,heights=heights,max_gradient=.85,
  water_level=water_level,bridges={bridge},objects=objects,paths=paths,
  starts={
   {id="west_basin",building="hearth",x=-23,z=8},
   {id="east_rise",building="hearth",x=23,z=-8}
  }
 }
}
