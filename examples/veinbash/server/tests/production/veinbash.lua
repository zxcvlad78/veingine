-- Minimal authored finite-world production chain, actual two-seat TCP.
local costs={} for i=1,32*24 do costs[i]=1 end
return {version=3,prefabs={
{id="timber",components={identity={name="Timber"},item_mass={unit_mass=1}}},
{id="plank",components={identity={name="Plank"},item_mass={unit_mass=1}}},
{id="worker",components={identity={name="Worker"},mesh={key="worker.mesh"},health={hp=90},
 motion={speed=4,radius=.2},vision={sight=8},inventory_capacity={units=2,mass_kg=10}}},
{id="hall",components={identity={name="Hall"},mesh={key="hall.mesh"},health={hp=100},
 footprint={width=1,depth=1},vision={sight=8},inventory_capacity={units=50,mass_kg=100},
 interaction_access={offset_x=2,offset_z=0,range=1.1}}},
{id="camp",components={identity={name="Camp"},mesh={key="camp.mesh"},health={hp=100},
 footprint={width=1,depth=1},vision={sight=8},inventory_capacity={units=20,mass_kg=50},
 interaction_access={offset_x=1,offset_z=0,range=1.1}}}},
 map={columns=32,rows=24,cell_size=1,costs=costs,
 starts={{id="west",building="hall",x=-12.5,z=-3.5},{id="east",building="hall",x=12.5,z=-3.5}}}}
