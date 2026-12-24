-- Appended to the shared jointed test anatomy source by its test-stage builder.
for _,p in ipairs(data.prefabs) do
 if p.id=="roadwarden" then p.components.attack_damage_profile={key="maul"}
 elseif p.id=="ash_wolf" then p.components.attack_damage_profile={key="claw_cut"} end
end
