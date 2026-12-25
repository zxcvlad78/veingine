-- The two original local fighters die in the committed injury fixture.
-- Retain a genuine local observer near the encounter so the stain stays visible
-- through ordinary fog-of-war, without overriding visibility or using reveal.
data.spawns[#data.spawns+1]={owner="covenant",definition="ash_wolf",x=-35,z=13}
-- The visual proof uses the actual authored west road segment (-27,14)
-- rather than tall grass; no terrain/foliage removal or visibility bypass.
data.spawns[3].x=-26; data.spawns[3].z=14
data.spawns[4].x=-27; data.spawns[4].z=14
