-- Original Veinbash materials. Base/emissive are sRGB; ORM/normal/mask linear.
-- ORM factors multiply authored maps. Team colour is provided by affiliation.
-- Original attachment shape has distinct native bind-space exports per rig.
local function cargo(profile)
    return {
        {resource="timber",mesh="models/"..profile.."_cargo_timber.skmesh",corpse_ground_offset=.436567},
        {resource="iron",mesh="models/"..profile.."_cargo_iron.skmesh",corpse_ground_offset=.189799},
        {resource="stone",mesh="models/"..profile.."_cargo_stone.skmesh",corpse_ground_offset=.206813},
        {resource="plank",mesh="models/"..profile.."_cargo_plank.skmesh",corpse_ground_offset=.413709},
        {resource="iron_ingot",mesh="models/"..profile.."_cargo_iron_ingot.skmesh",corpse_ground_offset=.220000}
    }
end
local function cargo_binding(profile,key)
    return {mesh="models/"..profile.."_cargo_"..key..".skmesh",material="surface"}
end
local cargo_bounds={
    roadwarden={min={-.625624,.739442,-.610919}, max={.596964,1.645449,.407472}},
    salvager={min={-.622493,.667733,-.609248}, max={.594164,1.553049,.397194}}
}
-- Each clothing layer is an independent original rigged asset, not a baked
-- body surface. Same fitted skeleton/LOD transition as the matching base.
local function wardrobe_binding(profile,piece)
  local base="models/"..profile.."_"..piece
  return {mesh=base..".skmesh",material="surface",lods={
    {mesh=base..".skmesh",min_pixels=100},
    {mesh=base.."_lod1.skmesh",min_pixels=42},
    {mesh=base.."_lod2.skmesh",min_pixels=0}}}
end
local function wardrobe(profile)
  local result={}
  for _,part in ipairs({{"torso","torso"},{"legs","legs"},{"feet","boots"},{"head","headwear"}}) do
    local item=profile.."_"..part[2]
    result[#result+1]={slot=part[1],resource=item,mesh="models/"..item..".skmesh"}
  end
  -- Authored held slot uses the same rig and actual item as every layer.
  result[#result+1]={slot="held",resource="axe",work_clip=3,work_contact=.58,mesh="models/"..profile.."_axe.skmesh"}
  result[#result+1]={slot="held",resource="pickaxe",work_clip=4,work_contact=.62,mesh="models/"..profile.."_pickaxe.skmesh"}
  return result
end
-- Intrinsic hair is not inventory. Helmet/hood occlusion derives from the
-- equipped head slot. Bare choice has no cosmetic mesh at all.
local function hair(profile)
  local base="models/"..profile.."_hair_"
  return {{id="hair",hidden_by_slot="head",choices={
    {id="bald"},{id="cropped",mesh=base.."cropped.skmesh"},
    {id="long",mesh=base.."long.skmesh"}}}}
end
-- Shared original atlas; each vegetation scale has its own authored root and
-- maximum displacement in model metres. The same wind deforms color/shadow.
local function forest_material(id,bend)
  return {id=id,albedo="textures/vein_forest_albedo.tex",orm="textures/vein_forest_orm.tex",normal="textures/vein_forest_normal.tex",
    emissive_map="",team_mask="",metallic=1,roughness=1,ao=1,normal_scale=.7,team_strength=0,emissive={0,0,0},alpha_cutoff=.36,double_sided=true,bend=bend}
end
visual_config {
    materials = {
        {id="ground", albedo="",orm="",normal="",emissive_map="",team_mask="",
         metallic=1,roughness=1,ao=1,normal_scale=.7,team_strength=0,emissive={0,0,0},
         layers={
           albedo="textures/vein_terrain_albedo.texarray",orm="textures/vein_terrain_orm.texarray",normal="textures/vein_terrain_normal.texarray",
           world_uv=true,fallback_layer=2,relief_width=.3,relief_strength=.40,
           path_control={layer=2,pixels_per_metre=5,edge_fade=1.2,edge_variation=.50,noise_frequency=.65,strength=1},
           shore_control={soil_layer=2,rock_layer=4,width_metres=4,height_fade_metres=1.35,rock_slope_min=.035,rock_slope_max=.22,edge_variation=.7,noise_frequency=.45},
           noise_frequency=.11,noise_strength=.45,macro_frequency=.043,macro_strength=.23,
           -- World-anchored aperiodic PBR patch offsets/rotations. One lookup
           -- in patch interiors; blend only near boundaries. No new map mesh.
           patch={metres=1.65,overlap=.16,seed=21731,layers={1,2,3,4}},
           -- Array order authored by terrain material export: ash, soil, moss, stone.
           rules={
             {height_min=-10,height_max=-2.3,height_width=1.1,slope_min=0,slope_max=.22,slope_width=.10,uv_scale=.25,weight=.65},
             {height_min=-3,height_max=.5,height_width=1.2,slope_min=0,slope_max=.32,slope_width=.12,uv_scale=.5,weight=.22},
             {height_min=-1.9,height_max=5.8,height_width=1.5,slope_min=0,slope_max=.2,slope_width=.13,uv_scale=.25,weight=1},
             {height_min=.6,height_max=14,height_width=1.9,slope_min=.13,slope_max=1,slope_width=.12,uv_scale=.25,weight=.8}
           }
         }},
        {id="surface", albedo="textures/vein_surface_albedo.tex", orm="textures/vein_surface_orm.tex",
         normal="textures/vein_surface_normal.tex", emissive_map="", team_mask="textures/vein_surface_team.tex",
         metallic=1, roughness=1, ao=1, normal_scale=.75, team_strength=1, emissive={0,0,0}},
        {id="ash_wolf_fur",albedo="textures/ash_wolf_albedo.tex",orm="textures/ash_wolf_orm.tex",normal="textures/ash_wolf_normal.tex",
         emissive_map="",team_mask="",metallic=1,roughness=1,ao=1,normal_scale=.75,team_strength=0,emissive={0,0,0}},
        {id="water",albedo="textures/vein_water_albedo.tex",orm="textures/vein_water_orm.tex",
         normal="textures/vein_water_normal.tex",emissive_map="",team_mask="",metallic=1,
         roughness=1,ao=1,normal_scale=.8,team_strength=0,emissive={0,0,0},environment_specular=.14,
         -- Original albedo and ORM stay unchanged; slow seamless normal drift.
         normal_flow={scale_a=1,scale_b=1.35,u_a=.0003,v_a=-.0045,u_b=-.0002,v_b=-.0075,mix=.30}},
        forest_material("forest_tree",{amplitude=.18,base=.55,height=6.9,frequency=.065,rate=.32,x=.88,z=.47}),
        forest_material("forest_grass",{amplitude=.075,base=.022,height=.287,frequency=.065,rate=.32,x=.88,z=.47}),
        forest_material("forest_shrub",{amplitude=.10,base=.055,height=.733,frequency=.065,rate=.32,x=.88,z=.47})
    },
    bindings = {
        {mesh="models/bridge.mesh", material="surface"},
        {mesh="models/sawmill.mesh",material="surface"},
        {mesh="models/smelter.mesh",material="surface"},
        {mesh="models/construction_site.mesh",material="surface"},
        {mesh="models/deadwood.mesh", material="surface"},
        {mesh="models/hearth.mesh", material="surface"},
        {mesh="models/ore_pile.mesh", material="surface"},
        {mesh="models/roadwarden_rigged.skmesh",material="surface",lods={
           {mesh="models/roadwarden_rigged.skmesh",min_pixels=100},
           {mesh="models/roadwarden_rigged_lod1.skmesh",min_pixels=42},
           {mesh="models/roadwarden_rigged_lod2.skmesh",min_pixels=0}}},
        wardrobe_binding("roadwarden","torso"),wardrobe_binding("roadwarden","legs"),
        wardrobe_binding("roadwarden","boots"),wardrobe_binding("roadwarden","headwear"),
        {mesh="models/roadwarden_hair_cropped.skmesh",material="surface"},
        {mesh="models/roadwarden_hair_long.skmesh",material="surface"},
        {mesh="models/roadwarden_pickaxe.skmesh", material="surface"},
        {mesh="models/roadwarden_axe.skmesh",material="surface"},
        {mesh="models/salvager_pickaxe.skmesh",material="surface"},
        cargo_binding("roadwarden","timber"),cargo_binding("salvager","timber"),
        cargo_binding("roadwarden","iron"),cargo_binding("salvager","iron"),
        cargo_binding("roadwarden","stone"),cargo_binding("salvager","stone"),
        cargo_binding("roadwarden","plank"),cargo_binding("salvager","plank"),
        cargo_binding("roadwarden","iron_ingot"),cargo_binding("salvager","iron_ingot"),
        {mesh="models/ruin.mesh", material="surface"},
        {mesh="models/salvager_rigged.skmesh",material="surface",lods={
           {mesh="models/salvager_rigged.skmesh",min_pixels=100},
           {mesh="models/salvager_rigged_lod1.skmesh",min_pixels=42},
           {mesh="models/salvager_rigged_lod2.skmesh",min_pixels=0}}},
        wardrobe_binding("salvager","torso"),wardrobe_binding("salvager","legs"),
        wardrobe_binding("salvager","boots"),wardrobe_binding("salvager","headwear"),
        {mesh="models/salvager_hair_cropped.skmesh",material="surface"},
        {mesh="models/salvager_hair_long.skmesh",material="surface"},
        {mesh="models/ash_wolf.skmesh",material="ash_wolf_fur",lods={
           {mesh="models/ash_wolf.skmesh",min_pixels=100},
           {mesh="models/ash_wolf_lod1.skmesh",min_pixels=42},
           {mesh="models/ash_wolf_lod2.skmesh",min_pixels=0}}},
        {mesh="models/salvager_axe.skmesh", material="surface"},
        {mesh="models/stone_cluster.mesh", material="surface"},
        {mesh="models/broken_timber.mesh", material="surface"},
        {mesh="models/dry_tuft.mesh", material="surface"},
        {mesh="models/forest_spruce.mesh",material="forest_tree",lods={
           {mesh="models/forest_spruce.mesh",min_pixels=340},
           {mesh="models/forest_spruce_lod1.mesh",min_pixels=170},
           {mesh="models/forest_spruce_lod2.mesh",min_pixels=0}}},
        {mesh="models/forest_pine.mesh",material="forest_tree",lods={
           {mesh="models/forest_pine.mesh",min_pixels=340},
           {mesh="models/forest_pine_lod1.mesh",min_pixels=170},
           {mesh="models/forest_pine_lod2.mesh",min_pixels=0}}},
        {mesh="models/forest_grass_dense.mesh",material="forest_grass",lods={
           {mesh="models/forest_grass_dense.mesh",min_pixels=95},
           {mesh="models/forest_grass_dense_lod1.mesh",min_pixels=35},
           {mesh="models/forest_grass_dense_lod2.mesh",min_pixels=0}}},
        {mesh="models/forest_shrub.mesh",material="forest_shrub",lods={
           {mesh="models/forest_shrub.mesh",min_pixels=110},
           {mesh="models/forest_shrub_lod1.mesh",min_pixels=45},
           {mesh="models/forest_shrub_lod2.mesh",min_pixels=0}}},
        {mesh="models/deposit_ore_outcrop.mesh",material="surface"},
        {mesh="models/deposit_stone_outcrop.mesh",material="surface"},
        {mesh="models/rock_ridge.mesh",material="surface"}
    },
    deposit_models = {
        {resource="iron", mesh="models/deposit_ore_outcrop.mesh"},
        {resource="timber", mesh="models/deadwood.mesh"},
        {resource="stone", mesh="models/deposit_stone_outcrop.mesh"}
    },
    scenery = {},
    -- Client-side references; several prefabs may reuse a single authored profile.
    actor_profile_refs={
        {prefab="roadwarden",profile="armored_carrier"},
        {prefab="salvager",profile="field_salvager"},
        {prefab="ash_wolf",profile="ash_canid"}
    },
    actor_rigs={
      -- Padded union of sampled base+wardrobe+tools+LOD over every authored pose, not bind-pose cull.
      {id="armored_carrier",mesh="models/roadwarden_rigged.skmesh",rig="models/roadwarden_rigged.rig",
       idle_clip=1,move_clip=2,construct_clip=5,handle_clip=6,attack_clip=7,move_speed=1.18433,transition_seconds=.16,forward_yaw=0,turn_speed=9,
       -- Baked stance-contact markers (frames 0 and 16 of 32 Hz walk).
       -- Handling guides: load at shoulder/harness .81, unload at grounded reach .43.
       footfall_phases={0,.5},pickup_contact=.81,drop_contact=.43,
       bounds_min={-.652,-.005,-.509},bounds_max={.854,2.383,1.108},
       wearables=wardrobe("roadwarden"),cosmetics=hair("roadwarden"),
       -- Static side-fall from authored idle frame 0, measured -minX over weighted meshes/LODs.
       corpse_pose={clip=1,time=0,roll=math.pi/2,offset=.467},
       cargo=cargo("roadwarden"),
       cargo_bounds_min=cargo_bounds.roadwarden.min,cargo_bounds_max=cargo_bounds.roadwarden.max},
      {id="field_salvager",mesh="models/salvager_rigged.skmesh",rig="models/salvager_rigged.rig",
       idle_clip=1,move_clip=2,construct_clip=5,handle_clip=6,attack_clip=7,move_speed=1.105,transition_seconds=.16,forward_yaw=0,turn_speed=9,
       -- Baked stance-contact markers (frames 0 and 16 of 32 Hz walk).
       -- Handling guides: load at shoulder/harness .81, unload at grounded reach .43.
       footfall_phases={0,.5},pickup_contact=.81,drop_contact=.43,
       bounds_min={-.609,-.005,-.475},bounds_max={.797,2.224,1.034},
       wearables=wardrobe("salvager"),cosmetics=hair("salvager"),
       -- Body/worn gear measured at idle frame 0, actual cargo offset is independent.
       corpse_pose={clip=1,time=0,roll=math.pi/2,offset=.3893},
       cargo=cargo("salvager"),
       cargo_bounds_min=cargo_bounds.salvager.min,cargo_bounds_max=cargo_bounds.salvager.max},
      -- Original 27-joint quadruped rig: no reuse of human work clips or
      -- equipment. Four actual stance contacts, 2/3 metre per second nominal.
      {id="ash_canid",mesh="models/ash_wolf.skmesh",rig="models/ash_wolf.rig",
       idle_clip=1,move_clip=2,attack_clip=3,move_speed=.666667,transition_seconds=.12,forward_yaw=0,turn_speed=9,
       corpse_pose={clip=1,time=0,roll=math.pi/2,offset=.2281},
       footfall_phases={0,.25,.5,.75},bounds_min={-.259,-.008,-.990},bounds_max={.265,1.132,1.016},
       cargo={}}
    },
    water={material="water",depth_range=1.8,shallow={1,.98,.85},deep={.28,.48,.9},minimap={.10,.28,.48}},
    bridges={{mesh="models/bridge.mesh",span=12,lane=4}},
    construction_sites={
      {building="sawmill",mesh="models/construction_site.mesh"},
      {building="smelter",mesh="models/construction_site.mesh"}
    },
    terrain_material="ground"
}
