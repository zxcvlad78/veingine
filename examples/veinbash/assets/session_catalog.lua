-- Authored and generated sessions use one scenario/prefab source. Seed and
-- generator version are explicit map contract data, not an alternate map.
local sources={scenario="veinbash.lua",match="match.lua",economy="economy.lua",visuals="visuals.lua",
               environment="environment.lua",client="client.lua",audio="audio.lua",impact_fx="impact_fx.lua"}
session_catalog {
 version=1,
 maps={
  {key="reach_of_the_fallen",name="Reach of the Fallen",sources=sources},
  {key="reach_of_the_fallen_procedural",name="Reach of the Fallen (procedural)",sources=sources,
   generation={version=1,seed=987123}},
  {key="reach_of_the_fallen_river",name="Reach of the Fallen (riverlands)",sources=sources,
   generation={version=2,seed=987123}},
  {key="reach_of_the_fallen_riverlands",name="Reach of the Fallen (wooded riverlands)",sources=sources,
   generation={version=3,seed=987123}},
  {key="reach_of_the_fallen_shoregroves",name="Reach of the Fallen (shore groves)",sources=sources,
   generation={version=4,seed=987123}}
 },
 mods={}
}
