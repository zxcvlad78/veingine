-- Four independent authored starts and finite deposits.
local costs={} for i=1,20*20 do costs[i]=1 end
return {version=3,prefabs={
{id="timber",components={identity={name="Timber"},item_mass={unit_mass=1}}},
{id="worker",components={identity={name="Worker"},mesh={key="worker.mesh"},health={hp=90},
 motion={speed=4,radius=.2},vision={sight=16},inventory_capacity={units=2,mass_kg=10}}},
{id="hall",components={identity={name="Hall"},mesh={key="hall.mesh"},health={hp=100},
 footprint={width=1,depth=1},vision={sight=8},inventory_capacity={units=50,mass_kg=100},
 interaction_access={offset_x=2,offset_z=0,range=1.1}}}},
 map={columns=20,rows=20,cell_size=1,costs=costs,starts={{id="west",building="hall",x=-5.5,z=-5.5},{id="east",building="hall",x=5.5,z=-5.5},{id="north",building="hall",x=-5.5,z=5.5},{id="south",building="hall",x=5.5,z=5.5}}}}
