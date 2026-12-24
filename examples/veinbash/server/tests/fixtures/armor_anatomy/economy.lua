for _,layout in ipairs(data.equipment_layouts) do
 if layout.prefab=="roadwarden" then
  layout.slots[#layout.slots+1]={id="inner_torso",items={"fixture_inner_sleeve"},initial="fixture_inner_sleeve"}
 end
end
-- Commodity production may not create physical unique items.
for i=#data.recipes,1,-1 do if data.recipes[i].id=="craft_roadwarden_torso" then table.remove(data.recipes,i) end end
