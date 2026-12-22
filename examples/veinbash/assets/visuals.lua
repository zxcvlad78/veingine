-- Original Veinbash materials. Base/emissive are sRGB; ORM/normal/mask linear.
-- ORM factors multiply authored maps. Team colour is provided by affiliation.
visual_config {
    materials = {
        {id="ground", albedo="textures/vein_ground_albedo.tex", orm="textures/vein_ground_orm.tex",
         normal="textures/vein_ground_normal.tex", emissive_map="", team_mask="",
         metallic=1, roughness=1, ao=1, normal_scale=.6, team_strength=0, emissive={0,0,0}},
        {id="surface", albedo="textures/vein_surface_albedo.tex", orm="textures/vein_surface_orm.tex",
         normal="textures/vein_surface_normal.tex", emissive_map="", team_mask="textures/vein_surface_team.tex",
         metallic=1, roughness=1, ao=1, normal_scale=.75, team_strength=.85, emissive={0,0,0}}
    },
    bindings = {
        {mesh="models/deadwood.mesh", material="surface"},
        {mesh="models/hearth.mesh", material="surface"},
        {mesh="models/ore_pile.mesh", material="surface"},
        {mesh="models/roadwarden.mesh", material="surface"},
        {mesh="models/ruin.mesh", material="surface"},
        {mesh="models/salvager.mesh", material="surface"}
    },
    deposit_models = {
        {resource="iron", mesh="models/ore_pile.mesh"},
        {resource="timber", mesh="models/deadwood.mesh"}
    },
    terrain_material="ground"
}
