local base={scenario="veinbash.lua",match="match.lua",economy="economy.lua",visuals="visuals.lua",environment="environment.lua",client="client.lua",audio="audio.lua",impact_fx="impact_fx.lua"}
local modded={scenario="schema_scenario.lua",match=base.match,economy=base.economy,visuals=base.visuals,environment=base.environment,client=base.client,audio=base.audio,impact_fx=base.impact_fx}
local schemas={"schema/skill.schema","schema/marker.schema"}
session_catalog {version=1,maps={
 {key="a_schema",name="Authored schema map",sources=modded,schemas=schemas},
 {key="b_mod",name="Mod-enabled map",sources=base}},
 mods={{key="test_mod",name="Schema fixture",version={major=1,minor=0,patch=0},dependencies={},conflicts={},overrides={scenario=modded.scenario},schemas=schemas}}}
