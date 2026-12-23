-- Test scenario content, not final lore or balance. Stable keys are used for
-- reference resolution; start sites are suggested valid initial positions.
local columns, rows, cell_size = 60, 45, 4
local costs = {}
for i=1,columns*rows do costs[i]=1 end
-- Broken central ridge: a traversable gap and a higher-cost approach.
for z=10,34 do
  if z < 20 or z > 22 then costs[31 + z*columns] = 0 end
end
for z=19,23 do costs[30 + z*columns]=2 end
return {
  version=3,prefabs={{id="wood",components={identity={name="Timber"},item_mass={unit_mass=5}}},
{id="stone",components={identity={name="Stone"},item_mass={unit_mass=12}}},
{id="iron_ore",components={identity={name="Iron ore"},item_mass={unit_mass=8}}},
{id="laborer",components={identity={name="Laborer"},mesh={key="models/laborer.mesh"},health={hp=90},motion={speed=3.2,radius=0.45}}},
{id="guard",components={identity={name="Guard"},mesh={key="models/guard.mesh"},health={hp=140},motion={speed=3.0,radius=0.55}}},
{id="hall",components={identity={name="Settlement hall"},mesh={key="models/hall.mesh"},health={hp=800},footprint={width=8,depth=8}}},
{id="storehouse",components={identity={name="Storehouse"},mesh={key="models/storehouse.mesh"},health={hp=450},footprint={width=5,depth=4}}}},
  map = {
    columns = columns,
    rows = rows,
    cell_size = cell_size,
    costs = costs,
    starts = {
      { id = "north_west", building = "hall", x = -75, z = -45 },
      { id = "south_east", building = "hall", x = 75, z = 45 }
    }
  }
}
