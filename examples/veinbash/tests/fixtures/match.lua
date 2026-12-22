-- Test scenario content, not final lore or balance. Stable keys are used for
-- reference resolution; start sites are suggested valid initial positions.
return {
  version = 1,
  resources = {
    { id = "wood", name = "Timber", unit_mass = 5 },
    { id = "stone", name = "Stone", unit_mass = 12 },
    { id = "iron_ore", name = "Iron ore", unit_mass = 8 }
  },
  actors = {
    { id = "laborer", name = "Laborer", mesh = "models/laborer.mesh", hp = 90, speed = 3.2, radius = 0.45 },
    { id = "guard", name = "Guard", mesh = "models/guard.mesh", hp = 140, speed = 3.0, radius = 0.55 }
  },
  buildings = {
    { id = "hall", name = "Settlement hall", mesh = "models/hall.mesh", hp = 800, width = 8, depth = 8 },
    { id = "storehouse", name = "Storehouse", mesh = "models/storehouse.mesh", hp = 450, width = 5, depth = 4 }
  },
  map = {
    width = 240,
    depth = 180,
    starts = {
      { id = "north_west", building = "hall", x = -75, z = -45 },
      { id = "south_east", building = "hall", x = 75, z = 45 }
    }
  }
}
