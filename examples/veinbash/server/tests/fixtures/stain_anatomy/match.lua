-- Test-only gameplay-unit release, not measured biological fluid quantities.
-- Only the explicitly authored head tissue/joint has this fluid capability.
for _,part in ipairs(data.anatomies[1].parts) do
 if part.field=="head" then part.fluid={key="fixture_fluid",ul_per_tissue=16,cut_ul=40} end
end
for _,kind in ipairs(data.damage.types) do
 if kind.key=="sever" then kind.release_joint=1 end
end
data.surface_stains={fluids={"fixture_fluid"},surfaces={"soil","deck","water"},ground="soil",deck="deck",water="water",
 subcells=4,max_marks=16,budget_kib=128,
 rules={{fluid="fixture_fluid",surface="soil",capacity_ul=100,dry_ns_per_ul=10000000,wash_rain_ns_per_ul=20000000},
        {fluid="fixture_fluid",surface="deck",capacity_ul=100,dry_ns_per_ul=10000000,wash_rain_ns_per_ul=20000000}}}
