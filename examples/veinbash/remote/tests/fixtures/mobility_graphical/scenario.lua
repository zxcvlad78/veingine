for _,p in ipairs(data.prefabs) do
 if p.id=="roadwarden" then p.components.locomotion_profile={key="overloaded"} end
 if p.id=="salvager" then p.components.locomotion_profile={key="carrier"} end
end
