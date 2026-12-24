-- Existing compatible native body triangles, split exactly once per region.
-- Wardrobe bindings remain ordinary intact assets; no biological item gate.
local fits={{profile="armored_carrier",rig="roadwarden"},{profile="field_salvager",rig="salvager"}}
local path="mods/jointed_visual/assets/models/"
local fields={"neck","head"}
for _,side in ipairs({"left","right"}) do
 for _,part in ipairs({"upper_arm","forearm","hand","thigh","shin","foot"}) do fields[#fields+1]=side.."_"..part end
end
for _,fit in ipairs(fits) do
 local profile=nil
 for _,entry in ipairs(data.actor_rigs) do if entry.id==fit.profile then profile=entry;break end end
 assert(profile,"jointed test rig missing")
 local source,index=nil,nil
 for i,binding in ipairs(data.bindings) do if binding.mesh==profile.mesh then source,index=binding,i;break end end
 assert(source and source.lods and #source.lods>0,"original native body binding missing")
 local function binding(part)
  local base=path..fit.rig.."_rigged_"..part
  local result={mesh=base..".skmesh",material=source.material,lods={}}
  for i,level in ipairs(source.lods) do
   local suffix=i==1 and "" or "_lod"..(i-1)
   result.lods[i]={mesh=base..suffix..".skmesh",min_pixels=level.min_pixels}
  end
  return result
 end
 local core=binding("joint_core");data.bindings[index]=core;profile.mesh=core.mesh
 profile.sections={}
 for _,field in ipairs(fields) do
  local part=binding((field=="left_forearm" or field=="right_forearm") and field.."_only" or field)
  data.bindings[#data.bindings+1]=part
  profile.sections[#profile.sections+1]={component="jointed.human",field=field,present=part.mesh}
 end
end
