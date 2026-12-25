-- Original named pigment/normal/ORM maps, shared by physical soil and deck.
local texture="mods/typed_anatomy/assets/textures/stain_"
data.materials[#data.materials+1]={id="fixture_stain",albedo=texture.."albedo.tex",orm=texture.."orm.tex",normal=texture.."normal.tex",
 emissive_map="",team_mask="",metallic=0,roughness=1,ao=1,normal_scale=.65,team_strength=0,emissive={0,0,0}}
local styles={}
for _, surface in ipairs({"soil","deck"}) do
 styles[#styles+1]={fluid="fixture_fluid",surface=surface,material="fixture_stain",wet={1,.94,.92},dry={.68,.76,.62},wet_roughness=.38,dry_roughness=1}
end
data.surface_stains={visible_limit=16,dirty_limit=64,wet_steps=8,budget_kib=256,styles=styles}
