-- Unique production is not supported by the commodity recipe transaction.
-- This fixture only tests inventory bootstrap and exact equipment identity.
for i=#data.recipes,1,-1 do
 if data.recipes[i].id=="craft_roadwarden_headwear" then table.remove(data.recipes,i) end
end
