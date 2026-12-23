-- Finite initial deposits and workshop recipes, authored independently of
-- Content v2. Integer quantities; all times ns; positions/ranges in metres.
return {
 version=1,
 -- Allow short continuous congestion to clear before pausing a real order.
 blocked_retry_ns=2000000000,
 tools={{resource="axe"},{resource="pickaxe"}},
 actors={
  {actor="roadwarden",capacity_units=12,capacity_kg=40,equipped_tool="pickaxe"},
  {actor="salvager",capacity_units=16,capacity_kg=52,equipped_tool="axe"}
 },
 buildings={
  {building="hearth",capacity_units=500,capacity_kg=1800,access_x=0,access_z=6,interact_range=1.5},
  {building="sawmill",capacity_units=120,capacity_kg=500,access_x=0,access_z=6,interact_range=1.7,
   construction={duration_ns=10000000000,inputs={{resource="timber",quantity=12},{resource="stone",quantity=4}}}},
  {building="smelter",capacity_units=120,capacity_kg=650,access_x=0,access_z=6,interact_range=1.7,
   construction={duration_ns=15000000000,inputs={{resource="stone",quantity=16},{resource="timber",quantity=6},{resource="iron",quantity=4}}}}
 },
 deposits={
  {id="basin_timber",resource="timber",required_tool="axe",quantity=240,work_ns=1800000000,x=-31,z=7,interact_range=1.7},
  {id="basin_iron",resource="iron",required_tool="pickaxe",quantity=120,work_ns=2300000000,x=-17,z=13,interact_range=1.7},
  {id="rise_timber",resource="timber",required_tool="axe",quantity=170,work_ns=1800000000,x=31,z=-7,interact_range=1.7},
  {id="rise_iron",resource="iron",required_tool="pickaxe",quantity=90,work_ns=2300000000,x=17,z=-13,interact_range=1.7},
  {id="basin_stone",resource="stone",required_tool="pickaxe",quantity=180,work_ns=2200000000,x=-13,z=17,interact_range=1.7},
  {id="rise_stone",resource="stone",required_tool="pickaxe",quantity=150,work_ns=2200000000,x=27,z=-15,interact_range=1.7}
 },
 recipes={
  {id="saw_planks",building="sawmill",duration_ns=4000000000,
   inputs={{resource="timber",quantity=2}},outputs={{resource="plank",quantity=4}}},
  {id="smelt_iron",building="smelter",duration_ns=7000000000,
   inputs={{resource="iron",quantity=3},{resource="timber",quantity=1}},outputs={{resource="iron_ingot",quantity=2}}},
  {id="craft_axe",building="hearth",duration_ns=5500000000,
   inputs={{resource="plank",quantity=1},{resource="iron_ingot",quantity=1}},outputs={{resource="axe",quantity=1}}},
  {id="craft_pickaxe",building="hearth",duration_ns=7000000000,
   inputs={{resource="plank",quantity=1},{resource="iron_ingot",quantity=1}},outputs={{resource="pickaxe",quantity=1}}}
 },
 recruitments={
  {id="train_roadwarden",building="hearth",actor="roadwarden",duration_ns=9000000000,
   inputs={{resource="timber",quantity=2},{resource="stone",quantity=2},{resource="plank",quantity=1}}},
  {id="train_salvager",building="hearth",actor="salvager",duration_ns=7000000000,
   inputs={{resource="timber",quantity=2},{resource="plank",quantity=1}}}
 }
}
