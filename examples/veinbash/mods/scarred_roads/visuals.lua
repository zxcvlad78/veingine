-- Only Scarred Roads' real equipped finite supports acquire their fitted mesh.
-- Profiles are authored identities; no native branch or alternate inventory.
local material="scarred_ashwood_armature"
data.materials[#data.materials+1]={
 id=material,albedo="mods/scarred_roads/assets/textures/ashwood_armature_albedo.tex",orm="mods/scarred_roads/assets/textures/ashwood_armature_orm.tex",
 normal="mods/scarred_roads/assets/textures/ashwood_armature_normal.tex",emissive_map="",team_mask="",
 metallic=1,roughness=1,ao=1,normal_scale=.75,team_strength=0,emissive={0,0,0}
}
local fits={
 {profile="armored_carrier",rig="roadwarden"},
 {profile="field_salvager",rig="salvager"}
}
for _,fit in ipairs(fits) do
 local profile=nil
 for _,entry in ipairs(data.actor_rigs) do
  if entry.id==fit.profile then profile=entry;break end
 end
 assert(profile and profile.wearables,"ashwood fitted visual profile missing")
 for _,side in ipairs({"left","right"}) do
  local stem="mods/scarred_roads/assets/models/"..fit.rig.."_ashwood_"..side.."_armature"
  local mesh=stem..".skmesh"
  profile.wearables[#profile.wearables+1]={slot=side.."_arm_support",resource="ashwood_"..side.."_armature",mesh=mesh}
  -- 48px displays the actual carved/buckled detail; distant pieces retain
  -- outer slats and leather-ring silhouette with far fewer triangles.
  data.bindings[#data.bindings+1]={mesh=mesh,material=material,lods={
   {mesh=mesh,min_pixels=48},
   {mesh=stem.."_lod1.skmesh",min_pixels=18},
   {mesh=stem.."_lod2.skmesh",min_pixels=0}
  }}
 end
end
