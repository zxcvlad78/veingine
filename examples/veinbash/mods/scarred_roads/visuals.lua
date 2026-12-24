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
local local_models="mods/scarred_roads/assets/models/"
local function fitted_binding(stem)
 local mesh=local_models..stem..".skmesh"
 data.bindings[#data.bindings+1]={mesh=mesh,material=material,lods={
  {mesh=mesh,min_pixels=48},{mesh=local_models..stem.."_lod1.skmesh",min_pixels=18},
  {mesh=local_models..stem.."_lod2.skmesh",min_pixels=0}}}
 return mesh
end
-- Every authored native section carries the original source material and LOD
-- thresholds. A wholly partitioned wearable (boots) has no fabricated core.
local function partition(original,core,regions)
 local source,index=nil,nil
 for i,binding in ipairs(data.bindings) do
  if binding.mesh==original then source,index=binding,i;break end
 end
 assert(source and source.lods and #source.lods>0,"original native partition binding missing")
 local function part(stem)
  local base=local_models..stem
  local result={mesh=base..".skmesh",material=source.material,lods={}}
  for i,level in ipairs(source.lods) do
   local suffix=i==1 and "" or "_lod"..(i-1)
   result.lods[i]={mesh=base..suffix..".skmesh",min_pixels=level.min_pixels}
  end
  return result
 end
 local core_mesh=nil
 if core then
  local binding=part(core);data.bindings[index]=binding;core_mesh=binding.mesh
 else
  table.remove(data.bindings,index)
 end
 local meshes={}
 for _,region in ipairs(regions) do
  local binding=part(region.stem);data.bindings[#data.bindings+1]=binding;meshes[region.field]=binding.mesh
 end
 return core_mesh,meshes
end
local function wearable(profile,fit,slot,piece)
 for _,entry in ipairs(profile.wearables) do
  if entry.slot==slot and entry.resource==fit.rig.."_"..piece then return entry end
 end
 error("original wearable binding missing: "..slot)
end
local function region(side,kind,fit,part)
 return {field=side.."_"..kind,stem=fit.rig.."_"..part.."_"..side..(kind=="arm" and "_forearm" or "_lower_leg")}
end
for _,fit in ipairs(fits) do
 local profile=nil
 for _,entry in ipairs(data.actor_rigs) do
  if entry.id==fit.profile then profile=entry;break end
 end
 assert(profile and profile.wearables,"ashwood fitted visual profile missing")
 local sides={"left","right"}
 for _,side in ipairs(sides) do
  local mesh=fitted_binding(fit.rig.."_ashwood_"..side.."_armature")
  profile.wearables[#profile.wearables+1]={slot=side.."_arm_support",resource="ashwood_"..side.."_armature",mesh=mesh}
 end
 local body_regions={}
 for _,kind in ipairs({"arm","leg"}) do
  for _,side in ipairs(sides) do body_regions[#body_regions+1]=region(side,kind,fit,"rigged") end
 end
 local body_core,body=partition(profile.mesh,fit.rig.."_rigged_anatomy_core",body_regions)
 profile.mesh=body_core
 local torso=wearable(profile,fit,"torso","torso")
 local legs=wearable(profile,fit,"legs","legs")
 local boots=wearable(profile,fit,"feet","boots")
 local torso_core,sleeves=partition(torso.mesh,fit.rig.."_torso_anatomy_core",{region("left","arm",fit,"torso"),region("right","arm",fit,"torso")})
 torso.mesh=torso_core
 local legs_core,trousers=partition(legs.mesh,fit.rig.."_legs_anatomy_core",{region("left","leg",fit,"legs"),region("right","leg",fit,"legs")})
 legs.mesh=legs_core
 local boot_core,footwear=partition(boots.mesh,nil,{region("left","leg",fit,"boots"),region("right","leg",fit,"boots")})
 assert(not boot_core,"fully partitioned boots must not have a dummy core")
 boots.mesh=nil
 profile.sections={}
 local function section(field,present,slot,resource)
  profile.sections[#profile.sections+1]={component="scarred.human",field=field,present=present,slot=slot,resource=resource}
 end
 for _,side in ipairs(sides) do
  local arm=side.."_arm";local leg=side.."_leg"
  local stump=fitted_binding(fit.rig.."_"..side.."_stump_cuff")
  local replacement=fitted_binding(fit.rig.."_ashwood_"..side.."_prosthesis")
  local support=side.."_arm_support";local item="ashwood_"..side.."_prosthesis"
  profile.wearables[#profile.wearables+1]={slot=support,resource=item,mesh=replacement}
  profile.sections[#profile.sections+1]={component="scarred.human",field=arm,present=body[arm],missing=stump,
   cover_slot=support,cover_resource=item}
  section(arm,sleeves[arm],torso.slot,torso.resource)
  -- Actual leg loss has no authored replacement or leg equipment slot. A
  -- protective capped stump is presentation only, not a fictional item.
  local leg_stump=fitted_binding(fit.rig.."_"..side.."_leg_stump_cuff")
  profile.sections[#profile.sections+1]={component="scarred.human",field=leg,present=body[leg],missing=leg_stump}
  section(leg,trousers[leg],legs.slot,legs.resource)
  section(leg,footwear[leg],boots.slot,boots.resource)
 end
end
