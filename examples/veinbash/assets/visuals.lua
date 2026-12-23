-- Original Veinbash materials. Base/emissive are sRGB; ORM/normal/mask linear.
-- ORM factors multiply authored maps. Team colour is provided by affiliation.
-- Same compatible chest bind and material atlas, validated across both rigs.
local cargo = {
    {resource="timber",mesh="models/cargo_timber.skmesh"},
    {resource="iron",mesh="models/cargo_iron.skmesh"},
    {resource="stone",mesh="models/cargo_stone.skmesh"},
    {resource="plank",mesh="models/cargo_plank.skmesh"},
    {resource="iron_ingot",mesh="models/cargo_iron_ingot.skmesh"}
}
local cargo_min,cargo_max={-.452,.839,-.485},{.442,1.645,.210}
visual_config {
    materials = {
        {id="ground", albedo="",orm="",normal="",emissive_map="",team_mask="",
         metallic=1,roughness=1,ao=1,normal_scale=.7,team_strength=0,emissive={0,0,0},
         layers={
           albedo="textures/vein_terrain_albedo.texarray",orm="textures/vein_terrain_orm.texarray",normal="textures/vein_terrain_normal.texarray",
           world_uv=true,fallback_layer=2,relief_width=.3,relief_strength=.40,
           path_control={layer=2,pixels_per_metre=5,edge_fade=1.2,strength=1},
           noise_frequency=.11,noise_strength=.45,macro_frequency=.043,macro_strength=.23,
           -- Array order authored by terrain material export: ash, soil, moss, stone.
           rules={
             {height_min=-10,height_max=-2.3,height_width=1.1,slope_min=0,slope_max=.22,slope_width=.10,uv_scale=.25,weight=.65},
             {height_min=-3,height_max=.5,height_width=1.2,slope_min=0,slope_max=.32,slope_width=.12,uv_scale=.25,weight=.22},
             {height_min=-1.9,height_max=5.8,height_width=1.5,slope_min=0,slope_max=.2,slope_width=.13,uv_scale=.25,weight=1},
             {height_min=.6,height_max=14,height_width=1.9,slope_min=.13,slope_max=1,slope_width=.12,uv_scale=.25,weight=.8}
           }
         }},
        {id="surface", albedo="textures/vein_surface_albedo.tex", orm="textures/vein_surface_orm.tex",
         normal="textures/vein_surface_normal.tex", emissive_map="", team_mask="textures/vein_surface_team.tex",
         metallic=1, roughness=1, ao=1, normal_scale=.75, team_strength=.85, emissive={0,0,0}},
        {id="water",albedo="textures/vein_water_albedo.tex",orm="textures/vein_water_orm.tex",
         normal="textures/vein_water_normal.tex",emissive_map="",team_mask="",metallic=1,
         roughness=1,ao=1,normal_scale=.7,team_strength=0,emissive={0,0,0},
         normal_flow={scale_a=14,scale_b=23,u_a=.014,v_a=.048,u_b=-.009,v_b=.031,mix=.38},environment_specular=.8},
        {id="forest",albedo="textures/vein_forest_albedo.tex",orm="textures/vein_forest_orm.tex",normal="textures/vein_forest_normal.tex",emissive_map="",team_mask="",metallic=1,roughness=1,ao=1,normal_scale=.7,team_strength=0,emissive={0,0,0},alpha_cutoff=.36,double_sided=true}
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
        {mesh="models/roadwarden_pickaxe.skmesh", material="surface"},
        {mesh="models/roadwarden_axe.skmesh",material="surface"},
        {mesh="models/salvager_pickaxe.skmesh",material="surface"},
        {mesh="models/cargo_timber.skmesh",material="surface"},
        {mesh="models/cargo_iron.skmesh",material="surface"},
        {mesh="models/cargo_stone.skmesh",material="surface"},
        {mesh="models/cargo_plank.skmesh",material="surface"},
        {mesh="models/cargo_iron_ingot.skmesh",material="surface"},
        {mesh="models/ruin.mesh", material="surface"},
        {mesh="models/salvager_rigged.skmesh",material="surface",lods={
           {mesh="models/salvager_rigged.skmesh",min_pixels=100},
           {mesh="models/salvager_rigged_lod1.skmesh",min_pixels=42},
           {mesh="models/salvager_rigged_lod2.skmesh",min_pixels=0}}},
        {mesh="models/salvager_axe.skmesh", material="surface"},
        {mesh="models/stone_cluster.mesh", material="surface"},
        {mesh="models/broken_timber.mesh", material="surface"},
        {mesh="models/dry_tuft.mesh", material="surface"},
        {mesh="models/forest_spruce.mesh",material="forest",lods={
           {mesh="models/forest_spruce.mesh",min_pixels=340},
           {mesh="models/forest_spruce_lod1.mesh",min_pixels=170},
           {mesh="models/forest_spruce_lod2.mesh",min_pixels=0}}},
        {mesh="models/forest_pine.mesh",material="forest",lods={
           {mesh="models/forest_pine.mesh",min_pixels=340},
           {mesh="models/forest_pine_lod1.mesh",min_pixels=170},
           {mesh="models/forest_pine_lod2.mesh",min_pixels=0}}},
        {mesh="models/forest_grass_dense.mesh",material="forest"},
        {mesh="models/deposit_ore_outcrop.mesh",material="surface"},
        {mesh="models/deposit_stone_outcrop.mesh",material="surface"},
        {mesh="models/rock_ridge.mesh",material="surface"}
    },
    deposit_models = {
        {resource="iron", mesh="models/deposit_ore_outcrop.mesh"},
        {resource="timber", mesh="models/deadwood.mesh"},
        {resource="stone", mesh="models/deposit_stone_outcrop.mesh"}
    },
    -- Low, non-blocking decoration authored beside paths and away from the
    -- main foundations; actual collision/nav obstacles remain in the map.
    scenery = {
      {mesh="models/stone_cluster.mesh",x=-28.4,z=4.2,scale=.85,yaw=.4},
      {mesh="models/stone_cluster.mesh",x=-26.9,z=6.2,scale=.7,yaw=2.4},
      {mesh="models/broken_timber.mesh",x=-20.8,z=3.7,scale=.9,yaw=1.2},
      {mesh="models/dry_tuft.mesh",x=-27.4,z=9.0,scale=.8,yaw=.8},
      {mesh="models/dry_tuft.mesh",x=-28.0,z=9.7,scale=1.05,yaw=2.4},
      {mesh="models/dry_tuft.mesh",x=-27.7,z=10.4,scale=.55,yaw=1.7},
      {mesh="models/stone_cluster.mesh",x=-20.3,z=12.8,scale=.7,yaw=-1.3},
      {mesh="models/broken_timber.mesh",x=-18.2,z=9.7,scale=.85,yaw=1.9},
      {mesh="models/dry_tuft.mesh",x=-18.9,z=8.6,scale=1.2,yaw=-2.2},
      {mesh="models/dry_tuft.mesh",x=-17.8,z=8.2,scale=.75,yaw=.9},
      {mesh="models/stone_cluster.mesh",x=-12.0,z=6.2,scale=1.0,yaw=2.9},
      {mesh="models/broken_timber.mesh",x=-9.2,z=7.8,scale=.75,yaw=-.8},
      {mesh="models/dry_tuft.mesh",x=-10.3,z=8.2,scale=.8,yaw=.3},
      {mesh="models/stone_cluster.mesh",x=-3.3,z=3.8,scale=1.0,yaw=-.5},
      {mesh="models/dry_tuft.mesh",x=-4.1,z=4.7,scale=.7,yaw=2.2},
      {mesh="models/broken_timber.mesh",x=-2.6,z=9.5,scale=.8,yaw=-2.1},
      {mesh="models/stone_cluster.mesh",x=5.8,z=3.9,scale=.9,yaw=1.7},
      {mesh="models/dry_tuft.mesh",x=7.1,z=4.4,scale=.85,yaw=-.9},
      {mesh="models/dry_tuft.mesh",x=7.5,z=5.1,scale=.65,yaw=.5},
      {mesh="models/broken_timber.mesh",x=12.1,z=-4.1,scale=.9,yaw=1.4},
      {mesh="models/stone_cluster.mesh",x=18.0,z=-6.2,scale=1.0,yaw=-1.7},
      {mesh="models/dry_tuft.mesh",x=18.8,z=-5.4,scale=.9,yaw=2.4},
      {mesh="models/dry_tuft.mesh",x=18.8,z=-4.8,scale=.7,yaw=.4},
      {mesh="models/stone_cluster.mesh",x=27.8,z=-9.8,scale=.8,yaw=-1.4},
      {mesh="models/broken_timber.mesh",x=29.2,z=-10.1,scale=.7,yaw=.9},
      {mesh="models/dry_tuft.mesh",x=30.2,z=-12.1,scale=1.1,yaw=-2.6},
      {mesh="models/dry_tuft.mesh",x=31.3,z=-11.8,scale=.65,yaw=.8},
      {mesh="models/stone_cluster.mesh",x=-38,z=-12.7,scale=.9,yaw=2.0},
      {mesh="models/dry_tuft.mesh",x=-34.2,z=-15.3,scale=.75,yaw=2.5},
      {mesh="models/stone_cluster.mesh",x=-42.1,z=10.2,scale=1.0,yaw=-.2},
      {mesh="models/broken_timber.mesh",x=-40.4,z=11.2,scale=.9,yaw=-.7}
    },
    actor_rigs={
      -- Bounds union of actual sampled body+tool over rest and all walk
      -- poses, padded 5mm for linear palette interpolation; no bind-pose cull.
      {mesh="models/roadwarden_rigged.skmesh",rig="models/roadwarden_rigged.rig",
       idle_clip=1,move_clip=2,move_speed=1.18433,transition_seconds=.16,forward_yaw=0,turn_speed=9,
       bounds_min={-.522,.003,-.441},bounds_max={.818,2.016,.568},
       equipment={{resource="pickaxe",mesh="models/roadwarden_pickaxe.skmesh"},{resource="axe",mesh="models/roadwarden_axe.skmesh"}},
       cargo=cargo,cargo_bounds_min=cargo_min,cargo_bounds_max=cargo_max},
      {mesh="models/salvager_rigged.skmesh",rig="models/salvager_rigged.rig",
       idle_clip=1,move_clip=2,move_speed=1.105,transition_seconds=.16,forward_yaw=0,turn_speed=9,
       bounds_min={-.431,.002,-.412},bounds_max={.727,1.861,.530},
       equipment={{resource="axe",mesh="models/salvager_axe.skmesh"},{resource="pickaxe",mesh="models/salvager_pickaxe.skmesh"}},
       cargo=cargo,cargo_bounds_min=cargo_min,cargo_bounds_max=cargo_max}
    },
    water={material="water",depth_range=1.8,shallow={1,.98,.87},deep={.50,.70,.65},minimap={.10,.24,.22}},
    bridges={{mesh="models/bridge.mesh",span=12,lane=4}},
    construction_sites={
      {building="sawmill",mesh="models/construction_site.mesh"},
      {building="smelter",mesh="models/construction_site.mesh"}
    },
    terrain_material="ground"
}
