-- Test map uses the same authored visible assets, not a local fake projection.
local base
for _,entry in ipairs(data.maps) do
 if entry.key=="reach_of_the_fallen_shoregroves" then base=entry;break end
end
assert(base)
-- Explicit declared role references; restricted author Lua has no pairs().
local roles=base.sources
local sources={scenario="mods/mobility_graphical/scenario.lua",match="mods/mobility_graphical/match.lua",
 economy="mods/mobility_graphical/economy.lua",visuals=roles.visuals,environment=roles.environment,client=roles.client,audio=roles.audio,impact_fx=roles.impact_fx}
data.maps[#data.maps+1]={key="mobility_graphical",name="Physical mobility proof",sources=sources,generation={version=4,seed=0}}
