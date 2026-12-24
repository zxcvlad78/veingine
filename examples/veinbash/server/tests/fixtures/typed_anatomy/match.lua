-- Appended to the same exact joint hierarchy fixture, not a second schema.
data.damage={
 types={
  {key="blunt",vitality=.25,tissue=1,joint=0},
  {key="sever",vitality=.5,tissue=0,joint=1}
 },
 profiles={
  {key="maul",terms={{type="blunt",share=1000000}}},
  {key="claw_cut",terms={{type="sever",share=1000000}}}
 }
}
-- Isolated opposing pairs use existing clear base deployment points; no
-- unrelated crowd/HQ blocks an attack in this damage-specific regression.
data.spawns={
 {owner="covenant",definition="roadwarden",x=-31,z=15},
 {owner="wayfarers",definition="roadwarden",x=-29,z=15},
 {owner="covenant",definition="salvager",x=-31,z=13},
 {owner="wayfarers",definition="ash_wolf",x=-32,z=13}
}
