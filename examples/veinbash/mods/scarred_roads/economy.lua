-- Craft an external wooden support from finite timber and plant fiber.
-- Distinct left/right items make the existing equip selector unambiguous.
for _,side in ipairs({"left","right"}) do
 local item="ashwood_"..side.."_armature"
 local replacement="ashwood_"..side.."_prosthesis"
 data.recipes[#data.recipes+1]={id="craft_"..item,building="hearth",duration_ns=4500000000,
  inputs={{resource="timber",quantity=1},{resource="fiber",quantity=1}},
  outputs={{resource=item,quantity=1}}}
 data.recipes[#data.recipes+1]={id="craft_"..replacement,building="hearth",duration_ns=8000000000,
  inputs={{resource="timber",quantity=3},{resource="fiber",quantity=1}},
  outputs={{resource=replacement,quantity=1}}}
 for _,layout in ipairs(data.equipment_layouts) do
  if layout.prefab=="roadwarden" or layout.prefab=="salvager" then
   layout.slots[#layout.slots+1]={id=side.."_arm_support",items={item,replacement}}
  end
 end
end
