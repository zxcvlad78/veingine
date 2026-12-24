-- Test-only selection; never replaces shipped Scarred Roads or base roles.
data.mods[#data.mods+1]={key="jointed_visual",name="Jointed body visual regression",version={major=2,minor=2,patch=0},
 dependencies={},conflicts={},overrides={scenario="mods/jointed_visual/scenario.lua",match="mods/jointed_visual/match.lua",
 visuals="mods/jointed_visual/visuals.lua",client="mods/jointed_visual/client.lua"},
 schemas={"mods/jointed_visual/anatomy.schema"}}
