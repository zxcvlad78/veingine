-- Authoritative match setup, independent of view, renderer, audio or input.
local spawn={}
for i=0,3 do
 spawn[#spawn+1]={owner="covenant",definition="roadwarden",x=-31+i*2,z=15}
 spawn[#spawn+1]={owner="covenant",definition="salvager",x=-31-i*2,z=13}
 spawn[#spawn+1]={owner="wayfarers",definition="roadwarden",x=25+i*2,z=-13}
end
-- One explicit appearance sample and a distinct quadruped using its own rig.
spawn[1].body_scale=1.04
spawn[1].appearance={{group="hair",choice="long"}}
spawn[#spawn+1]={owner="wayfarers",definition="ash_wolf",x=24,z=-13,body_scale=1.08}
match_config{
 players={
  {id="covenant",start="west_basin",place_at_start=false},
  {id="wayfarers",start="east_rise",place_at_start=true}
 },
 spawns=spawn,
 -- Named intrinsic appearance choices; renderer binds art to these IDs, not
 -- vice versa. Canonical order is lexical for groups and choices.
 appearances={{race="human",groups={{id="hair",choices={"bald","cropped","long"}}}}},
 tick_hz=60,max_entities=4096,max_components=64,max_archetypes=96,
 route_count=8,flow_budget_mib=16,terrain_budget_mib=16,identity_budget_mib=4,fog_budget_mib=8,
 detour_near_metres=4,detour_max_metres=8,
 order_queue_capacity=8,order_queue_budget_mib=2,inventory_stacks=512,
 inventory_terms=32,inventory_budget_mib=8,economy_budget_mib=4,
 construction_limit=64,actor_limit=128,body_limit=512,corpse_loot_range=1.5,
 workers=2,job_grain=256,job_min_items=1024,job_min_cost=65536,estimated_move_cost=64
}
