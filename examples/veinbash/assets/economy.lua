-- Finite initial deposits and workshop recipes, authored independently of
-- Content v2. Integer quantities; all times ns; positions/ranges in metres.
return {
 version=1,
 -- Allow short continuous congestion to clear before pausing a real order.
 blocked_retry_ns=2000000000,
 -- Physical batch loading/unloading, one authored handling cycle.
 handling_ns=1000000000,
 tools={{resource="axe"},{resource="pickaxe"}},
 actors={
  -- Each bootstrap garment is a real quantity, reserved by an authored slot.
  -- Recruited actors receive only the empty layout and must acquire gear.
  {actor="roadwarden",capacity_units=12,capacity_kg=40,equipped_tool="pickaxe",slots={
   {id="torso",items={"roadwarden_torso"},initial="roadwarden_torso"},
   {id="legs",items={"roadwarden_legs"},initial="roadwarden_legs"},
   {id="feet",items={"roadwarden_boots"},initial="roadwarden_boots"},
   {id="head",items={"roadwarden_headwear"},initial="roadwarden_headwear"}}},
  {actor="salvager",capacity_units=16,capacity_kg=52,equipped_tool="axe",slots={
   {id="torso",items={"salvager_torso"},initial="salvager_torso"},
   {id="legs",items={"salvager_legs"},initial="salvager_legs"},
   {id="feet",items={"salvager_boots"},initial="salvager_boots"},
   {id="head",items={"salvager_headwear"},initial="salvager_headwear"}}},
  -- No fabricated pockets, tools or humanoid clothing on a wild quadruped.
  {actor="ash_wolf",capacity_units=0,capacity_kg=0}
 },
 buildings={
  {building="hearth",capacity_units=500,capacity_kg=1800,access_x=0,access_z=6,interact_range=1.5},
  {building="sawmill",capacity_units=120,capacity_kg=500,access_x=0,access_z=6,interact_range=1.7,
   construction={duration_ns=10000000000,inputs={{resource="timber",quantity=12},{resource="stone",quantity=4}}}},
  {building="smelter",capacity_units=120,capacity_kg=650,access_x=0,access_z=6,interact_range=1.7,
   construction={duration_ns=15000000000,inputs={{resource="stone",quantity=16},{resource="timber",quantity=6},{resource="iron",quantity=4}}}}
 },
 -- Harvest sources are authored on the actual map objects, not duplicated
 -- as standalone piles. Legacy non-object deposit list remains supported.
 deposits={},
 recipes={
  {id="saw_planks",building="sawmill",duration_ns=4000000000,
   inputs={{resource="timber",quantity=2}},outputs={{resource="plank",quantity=4}}},
  {id="smelt_iron",building="smelter",duration_ns=7000000000,
   inputs={{resource="iron",quantity=3},{resource="timber",quantity=1}},outputs={{resource="iron_ingot",quantity=2}}},
  {id="craft_axe",building="hearth",duration_ns=5500000000,
   inputs={{resource="plank",quantity=1},{resource="iron_ingot",quantity=1}},outputs={{resource="axe",quantity=1}}},
  {id="craft_pickaxe",building="hearth",duration_ns=7000000000,
   inputs={{resource="plank",quantity=1},{resource="iron_ingot",quantity=1}},outputs={{resource="pickaxe",quantity=1}}},
  -- Simple woven clothing and bound/forged protective pieces at the hearth.
  -- All garments require real materials and processing; recruits receive none.
  {id="craft_roadwarden_torso",building="hearth",duration_ns=12000000000,
   inputs={{resource="fiber",quantity=18},{resource="iron_ingot",quantity=1}},outputs={{resource="roadwarden_torso",quantity=1}}},
  {id="craft_roadwarden_legs",building="hearth",duration_ns=7000000000,
   inputs={{resource="fiber",quantity=14}},outputs={{resource="roadwarden_legs",quantity=1}}},
  {id="craft_roadwarden_boots",building="hearth",duration_ns=8000000000,
   inputs={{resource="fiber",quantity=12},{resource="plank",quantity=1}},outputs={{resource="roadwarden_boots",quantity=1}}},
  {id="craft_roadwarden_headwear",building="hearth",duration_ns=9000000000,
   inputs={{resource="fiber",quantity=5},{resource="iron_ingot",quantity=1}},outputs={{resource="roadwarden_headwear",quantity=1}}},
  {id="craft_salvager_torso",building="hearth",duration_ns=8000000000,
   inputs={{resource="fiber",quantity=12}},outputs={{resource="salvager_torso",quantity=1}}},
  {id="craft_salvager_legs",building="hearth",duration_ns=6500000000,
   inputs={{resource="fiber",quantity=10}},outputs={{resource="salvager_legs",quantity=1}}},
  {id="craft_salvager_boots",building="hearth",duration_ns=7000000000,
   inputs={{resource="fiber",quantity=9},{resource="plank",quantity=1}},outputs={{resource="salvager_boots",quantity=1}}},
  {id="craft_salvager_headwear",building="hearth",duration_ns=4500000000,
   inputs={{resource="fiber",quantity=4}},outputs={{resource="salvager_headwear",quantity=1}}}
 },
 recruitments={
  {id="train_roadwarden",building="hearth",actor="roadwarden",duration_ns=9000000000,
   inputs={{resource="timber",quantity=2},{resource="stone",quantity=2},{resource="plank",quantity=1}}},
  {id="train_salvager",building="hearth",actor="salvager",duration_ns=7000000000,
   inputs={{resource="timber",quantity=2},{resource="plank",quantity=1}}}
 }
}
