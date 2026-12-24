-- Test-only actual uniquely worn coat and inner sleeve, both anchored at
-- the torso, with deliberately small durability to observe break in one hit.
for _,p in ipairs(data.prefabs) do
 if p.id=="roadwarden_torso" then
  p.components.instance_item={};p.components.durability={current=2,maximum=2};p.components.armor_profile={key="outer_coat"}
 end
end
data.prefabs[#data.prefabs+1]={id="fixture_inner_sleeve",components={identity={name="Inner sleeve"},item_mass={unit_mass=.7},
 instance_item={},durability={current=3,maximum=3},armor_profile={key="inner_sleeve"}}}
