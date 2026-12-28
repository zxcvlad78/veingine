-- Test-only real 3-compartment physical actor, no change to shipping data.
local packs={roadwarden_headwear=true,roadwarden_torso=true,roadwarden_legs=true}
for _,p in ipairs(data.prefabs) do
 if p.id=="roadwarden" then
  p.components.inventory_capacity=nil
  p.components.physical_inventory={}
  p.components.body_lift={max_kg=80}
 elseif packs[p.id] then
  p.components.instance_item={}
  p.components.durability={current=80,maximum=100}
  p.components.inventory_capacity={units=16,mass_kg=20}
  p.components.storage_grid={width=4,height=4}
  p.components.storage_footprint={width=2,height=2,max_stack=1,rotatable=false}
 elseif p.id=="roadwarden_boots" then
  p.components.instance_item={}
  p.components.storage_footprint={width=1,height=2,max_stack=1,rotatable=false}
 end
end
