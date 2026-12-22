# LuaJIT modding API v2

The game uses the LuaJIT 2.1 C API. Native C++ remains authoritative for simulation, rendering and validation. Mods are explicit, local scripts, in load order.

```sh
./build/rts --mod mods/ember_order.lua
# multiple mods:
./build/rts --mod first.lua --mod second.lua
```

## Loading

- `rts.api_version`: 2. Version 1 was superseded before release; migrate effect kind burn/shield/slow to status and condition to requires_status.
- `rts.skill{ id, points, mana, cooldown, range, radius, target, requires, effects }` registers a new skill. `requires` is an ordered array of previously registered skill IDs.
- `rts.override_skill{ ... }` replaces an existing skill definition preserving its ID/index. Earlier prerequisites only; no cycles.
- `rts.rules{ health, mana, points, armor, active_slots, regen }` sets starting match combat rules. Existing skill prices cannot exceed mana.
- `rts.spawn{owner, x, z}` adds a unit to a passable free cell and returns its stable ID. A new owner needs a visual resource in the selected map.
- `rts.tile(x, z, walkable)` changes passability at an unoccupied cell.
- `rts.on_tick(function(tick) ... end)` registers a fixed-tick callback.

Status definitions are data: `rts.status{ id, mechanic, harmful, indicator }`. Mechanics are the native scalar operations "absorb_damage", "periodic_damage", "movement_interval". IDs are arbitrary; registering a new status does not need a C++ change. 
Effects: damage, heal, status, cleanse. Effect fields: kind, amount, duration (ticks); optional status ID for status application, optional requires_status ID for conditional effects. Cleanse removes statuses declared harmful, not particular named effects. Target: "ally", "enemy", "self". Range and radius use current grid cells. Cooldown and duration are simulation ticks.

## Fixed-tick scripts

- `rts.units()`: ordered snapshot; id, owner, x, z, health, mana, points, alive.
- `rts.move(owner, unit_id, x, z)`.
- `rts.learn(owner, unit_id, skill_id)`.
- `rts.cast(owner, unit_id, skill_id, x, z)`.

Commands use native ownership and simulation checks, not unvalidated direct mutation. Scripts run before each simulation tick; all callbacks complete before their commands are submitted. If a callback errors, staged commands are discarded and the match stops with the error. A failed load leaves map and rules unchanged.

## Current safety/performance boundaries

Only selected Lua libraries are opened. No FFI, OS, file/network API, package/require, dynamic code loading, bytecode, unordered pairs, random or debug API. Each VM has a 16 MiB allocation cap, instruction budget 200,000 per callback, bounded registration and commands. JIT compilation is deliberately disabled in these restricted VMs to let count hooks work; it does not affect the native rendering or simulation. LuaJIT is not an OS-level security boundary; run only trusted mods until further audit.

The example mod adds Ember Nova and scripted opponent behavior. The current diagnostic UI only exposes skill indices 1–9 directly; the general skill tree/key binding UI, archetypes, more native primitives, event subscriptions, resource packs, dependency/version manifests and networked determinism verification remain future work.

References: [LuaJIT C API](https://luajit.org/ext_c_api.html), [Lua 5.1 manual](https://www.lua.org/manual/5.1/manual.html).
