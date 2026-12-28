local unique={roadwarden_headwear=true,roadwarden_torso=true,roadwarden_legs=true,roadwarden_boots=true}
for _,layout in ipairs(data.equipment_layouts) do
 if layout.prefab=="roadwarden" then
  for _,slot in ipairs(layout.slots) do
   slot.initial=nil
   if slot.id=="held" then slot.grip={units=4,mass_kg=10} end
  end
 end
end
for i=#data.recipes,1,-1 do
 local recipe=data.recipes[i]
 for _,output in ipairs(recipe.outputs) do
  if unique[output.resource] then table.remove(data.recipes,i);break end
 end
end
