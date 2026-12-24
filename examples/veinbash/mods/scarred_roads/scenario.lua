-- Existing human and canid prefabs opt in by component, not a native race ID.
for _,p in ipairs(data.prefabs) do
 if p.id=="roadwarden" or p.id=="salvager" then p.components["scarred.human"]={}
 elseif p.id=="ash_wolf" then p.components["scarred.canid"]={} end
end

-- Identical wooden armatures are physical stock; no bootstrap grants.
for _,side in ipairs({"left","right"}) do
 data.prefabs[#data.prefabs+1]={id="ashwood_"..side.."_armature",components={
  identity={name="Ashwood "..side.." armature"},item_mass={unit_mass=.9}}}
 data.prefabs[#data.prefabs+1]={id="ashwood_"..side.."_prosthesis",components={
  identity={name="Ashwood "..side.." prosthesis"},item_mass={unit_mass=1.6}}}
end
