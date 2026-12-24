for _,p in ipairs(data.prefabs) do
 if p.id=="roadwarden" or p.id=="salvager" then p.components["jointed.human"]={} end
end
