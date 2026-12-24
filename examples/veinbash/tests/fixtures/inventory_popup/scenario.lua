-- Test-only one actual authored unique item in the real starting wardrobe.
for _,p in ipairs(data.prefabs) do
 if p.id=="roadwarden_headwear" then
  p.components.instance_item={};p.components.durability={current=80,maximum=100}
 end
end
