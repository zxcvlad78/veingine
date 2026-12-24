-- Bind harvested plant fiber around a timber core. No grants/initial stock.
data.recipes[#data.recipes+1]={id="ashbound_twist_cord",building="hearth",duration_ns=3500000000,
 inputs={{resource="fiber",quantity=3},{resource="timber",quantity=1}},
 outputs={{resource="ashbound_cord",quantity=1}}}
data.recruitments[#data.recruitments+1]={id="ashbound_train_porter",building="hearth",actor="ashbound_porter",duration_ns=6500000000,
 inputs={{resource="ashbound_cord",quantity=1},{resource="timber",quantity=2}}}
-- The existing field-salvager wardrobe/tool compatibility, but no free gear.
for _,layout in ipairs(data.equipment_layouts) do
 if layout.prefab=="salvager" then
  local slots={}
  for _,slot in ipairs(layout.slots) do
   slots[#slots+1]={id=slot.id,items=slot.items}
  end
  data.equipment_layouts[#data.equipment_layouts+1]={prefab="ashbound_porter",slots=slots}
  break
 end
end
