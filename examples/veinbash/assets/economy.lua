-- Finite initial deposits and workshop recipes, authored independently of
-- Content v2. Integer quantities; all times ns; positions/ranges in metres.
return {
 version=1,
 tools={{resource="axe"},{resource="pickaxe"}},
 actors={
  {actor="roadwarden",capacity_units=12,capacity_kg=40,equipped_tool="pickaxe"},
  {actor="salvager",capacity_units=16,capacity_kg=52,equipped_tool="axe"}
 },
 buildings={
  {building="hearth",capacity_units=500,capacity_kg=1800,access_x=0,access_z=6,interact_range=1.5}
 },
 deposits={
  {id="basin_timber",resource="timber",required_tool="axe",quantity=240,work_ns=1800000000,x=-31,z=7,interact_range=1.7},
  {id="basin_iron",resource="iron",required_tool="pickaxe",quantity=120,work_ns=2300000000,x=-17,z=13,interact_range=1.7},
  {id="rise_timber",resource="timber",required_tool="axe",quantity=170,work_ns=1800000000,x=31,z=-7,interact_range=1.7},
  {id="rise_iron",resource="iron",required_tool="pickaxe",quantity=90,work_ns=2300000000,x=17,z=-13,interact_range=1.7}
 },
 -- This playable scenario contains no production facility yet. Recipes are
 -- tested against real workshop definitions in the headless economy fixture.
 recipes={}
}
