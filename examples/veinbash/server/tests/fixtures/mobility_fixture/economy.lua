for _,p in ipairs(data.equipment_layouts) do
 if p.prefab=="roadwarden" then p.slots[#p.slots+1]={id="gait_brace",items={"gait_brace"},initial="gait_brace"} end
end
