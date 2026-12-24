-- Ashbound porters of the Cinder Covenant carry supplies between ruined settlements.
-- Reuse the original human art; their gameplay difference is carrying capacity.
data.prefabs[#data.prefabs+1]={id="ashbound_cord",components={
 identity={name="Ashbound cord"},item_mass={unit_mass=.6}}}
data.prefabs[#data.prefabs+1]={id="ashbound_porter",components={
 identity={name="Ashbound porter"},inventory_capacity={units=24,mass_kg=72},
 health={hp=90},motion={speed=1.30,radius=.45},vision={sight=14},
 attack={damage=7,reach=1.05,period_ns=1250000000,impact_ns=700000000},
 appearance={race="human",scale_min=.95,scale_max=1.06},
 ["ashbound.member"]={}}}
