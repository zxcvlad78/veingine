-- Appended to the exact shared jointed test fixture. A real authored bald
-- appearance avoids independent hair geometry masking body-only evidence.
for _,spawn in ipairs(data.spawns) do
 if spawn.owner=="covenant" and (spawn.definition=="roadwarden" or spawn.definition=="salvager") then
  spawn.appearance={{group="hair",choice="bald"}}
 end
end
