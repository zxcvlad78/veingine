-- Same exact joint schema and typed damage catalog; deterministic test target
-- is a nonfatal hand, not a fictional random seed or forced injury.
for _,part in ipairs(data.anatomies[1].parts) do part.hit_weight=part.field=="right_hand" and 1000000 or 1 end
data.inventory_instances=16
data.spawns={
 {owner="covenant",definition="roadwarden",x=-31,z=15},
 {owner="wayfarers",definition="ash_wolf",x=-32,z=15},
 {owner="wayfarers",definition="ash_wolf",x=-30,z=15},
 {owner="covenant",definition="roadwarden",x=-31,z=12},
 {owner="wayfarers",definition="roadwarden",x=-29,z=12}
}
data.armor={budget_kib=128,profiles={
 {key="outer_coat",component="jointed.human",slot="torso",anchor="torso",layer=0,
  regions={{field="right_hand",coverage=1}},responses={{type="blunt",attenuation=.25,wear=1},{type="sever",attenuation=.5,wear=1}}},
 {key="inner_sleeve",component="jointed.human",slot="inner_torso",anchor="torso",layer=1,
  regions={{field="right_hand",coverage=1}},responses={{type="blunt",attenuation=.5,wear=1},{type="sever",attenuation=.5,wear=1}}}
}}
