# Veinbash

Multiplayer/singleplayer dark fantasy 3D RTS on Veingine. [Design](DESIGN.md), [graphics standard](GRAPHICS_STYLE.md), [roadmap](ROADMAP.md), [progress](PROGRESS.md).

Status: functional first 3D RTS client and shared game simulation. It loads authored data through AssetServer/LuaJIT, starts the scenario, lets the local player place a headquarters, select an actor or a group and issue real movement orders. Map uses authored terrain costs and blocker geometry, shared flow fields, batched actor spawn, ownership checks and swept non-overlap. Finite resource extraction and storage logistics are simulated, and the visible client uses shared textured PBR materials, PCF shadows, HDR/ACES tone mapping, height/distance fog and depth-based SSAO. The actual triangulated heightfield controls slope passability, foundations, movement elevation and cursor rays; four authored terrain layers blend by rendered geometry height/slope/noise and micro-relief. The forest scenario adds authored static object footprints and road segments, with shared instanced needle/grass meshes, alpha-cutout shadows and a road control map baked from the same world data as movement costs. This is not a finished game or final art: small authored map, visible edge at wide zoom, first two original rigged characters with walk/idle and actual separate equipped tools, no advanced animation/combat, crowd steering or multiplayer game sessions yet. Test scenarios under `tests/fixtures/` contain test values and references only, not production balance or art.

Run the aggregate build:

```sh
cmake --build build --target veinbash_client -j2
build/examples/veinbash/veinbash_client
```

**First launch:** Click the bright Found HQ command or press Return to found your headquarters at the validated suggested site; H centers it. Alternatively choose any green placement footprint with the mouse (red explains the real rejection). Then click/drag-select actors; right click to move or gather from a labelled finite resource site. The textured HUD uses the real top HQ inventory, minimap, actor/building portraits and health, context-sensitive clickable command grid, and a distinct scrollable inventory pane that renders real stacks and mass. Hover an icon for help; click a warehouse item to select hauling cargo (tool items also choose equipment), click Order or Haul then a world target; existing keyboard shortcuts remain. The real inventory pane does not fabricate empty gear slots or item instances. Original texture atlas and reproducible art source: [assets/ui/README.md](assets/ui/README.md). Workers need equipped tools and automatically deliver actual cargo to your headquarters; full storage pauses the order. The playable map now supports actual construction sites, a timber workshop and iron smelter, stone mining, timed production and physical hauling. B cycles authored constructible types; click a valid footprint. Select the site to direct future gathering there, then select workers and RMB a resource deposit. With all materials supplied, RMB the site with a worker selected to assign construction labor. Select a finished workshop, R cycle recipes, T start. Select a source building, V cycle actual available cargo, select a worker then Ctrl+RMB the destination building to physically haul that stock. X cancels the worker order without deleting cargo. L retries a paused logistics order, preserving the counted load and remaining quantity. Short congestion may recover automatically within the authored wait budget. All controls are authored in client.lua. At a finished headquarters, N cycles data-driven training choices, M starts/retries, C cancels. Training requires real input stock and elapsed work; a blocked access point or full actor limit pauses completion without consuming materials. Newly trained workers start unarmed. Craft an axe/pickaxe with actual planks and iron ingots at HQ using R/T. Select the supply building, Q chooses an authored tool, select the worker and RMB that finished building to approach its actual access point; E equips one owned tool from the warehouse or switches to one already carried. Stop/cancel outstanding logistics before equipping. No free inventory is added. A carried material bundle is visible on the actor's chest-bound backpack/harness according to the dominant actual inventory mass; it hides on unloading, independent of order state. This is representative cargo art, not yet one mesh per unit or physical extra-item storage. A training order is not yet a simulation of a pre-existing neutral population, monetary transactions or skill XP. Full inventory/equipment slots and advanced production remain future work. WASD pan, mouse wheel zoom, H suggested start, F focus, X stop. Controls and view/simulation configuration are authored in `assets/client.lua`. `frame_hz=60` caps actual draw starts including diagnostic runs, independently of `tick_hz=60` and VSync; `background_frame_hz=20` limits inactive windows and minimized windows skip GPU drawing. For additional thermal headroom lower the frame limits (background must not exceed foreground). The build copies the file next to the executable under `assets/`. `--smoke` runs deterministic input/placement/selection/movement and real GPU pixel readback; `--capture path.bmp` writes an actual frame. Editable Blender/GIMP authoring files and reproducible export instructions: [art/material pipeline](docs/art-material-pass.md). The supplied scenario is a small initial map, not an accepted art/scale benchmark. Mesh LOD sets are authored in `assets/visuals.lua` as descending pixel-size thresholds ending at zero; color and shadow use the same selected mesh. Masked albedo mips preserve alpha coverage approximately. Actual side-by-side GPU comparisons: [30 m](docs/screenshots/lod-comparison-30m.png), [50 m (LOD)](docs/screenshots/lod-50m.png), [70 m](docs/screenshots/lod-comparison-70m.png). See [current character QA](docs/screenshots/people-qa.png), [actual moving poses](docs/screenshots/people-walking-sheet.png), [current forest QA at 30 m](docs/screenshots/forest-30m.png), [50 m](docs/screenshots/forest-50m.png), [70 m](docs/screenshots/forest-70m.png), and [terrain material source](docs/terrain-materials.md).

For deterministic GPU smoke with pass timing run veinbash_client --smoke --profile. Add `--production-smoke` to exercise real material delivery, construction and recipes, then capture the finished facilities. `--recruitment-smoke` extends this through actual output hauling, HQ tool crafting and recruitment, then actual tool transfer; `--cargo-capture cargo.bmp` captures the loaded worker during the real gather cycle. `--ui-capture initial.bmp` captures the founding UI, while actual command-grid clicks and warehouse item/equipment clicks are exercised by the full recruitment diagnostic. For a supervised visible diagnostic, `--smoke --visible-smoke` opens a window and accepts quit/minimize to stop the run; it does not accept arbitrary gameplay input. A user-stopped run is not visual QA acceptance. Never use this as a thermal safety guarantee. To capture a different RTS altitude after the actual order and delivery append --capture-height 70 --capture frame.bmp. These profiling queries are not created in normal play.

Standalone build:

```sh
cmake -S examples/veinbash -B /tmp/veinbash -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=OFF
cmake --build /tmp/veinbash -j2
ctest --test-dir /tmp/veinbash --output-on-failure
/tmp/veinbash/veinbash_client
```

On the owner PC, do not run unattended GPU diagnostics. Use the independent cloud renderer for automated real-frame checks (not for GTX performance); a supervised visible test must retain the 60 FPS cap. For independent headless builds use `-DVEINBASH_CLIENT=OFF -DVEINGINE_GPU_TESTS=OFF`.

Game code is separate from all engine modules. `content` owns validation of game definition schema and registers a custom resource type with AssetServer, which owns IO/queues/arena and publication. `world` owns authoritative game ECS operations; it borrows immutable validated content with explicit lifetime. A borrowed AssetServer payload is only valid during a read-only phase; the current tests freeze the server until world teardown. Runtime will resolve stable handles on appropriate phase boundaries instead of retaining raw views across reload/pump.

No gameplay type-count constants; resource/actor/building/start definitions are sorted by validated stable keys and packed into immutable arrays with a single string pool. Runtime instances store dense indices, not strings. Lua describes the definitions; the loader executes it in a bounded restricted VM. A new mechanic may require a new system or schema, but existing types can be extended in data without a C++ dispatch by name. No direct production input file reader in Veinbash bypasses AssetServer; the UI font atlas is built synchronously from a confined raw byte asset and releases the source before the world borrows the frozen resource view. The version-2 schema is intentionally confined to the first features: not yet a full race, ability, recipe, item or scripting API.

The independent 100k synthetic core scale benchmark is documented in [loop_jobs](../loop_jobs/README.md); it is not a measure of game simulation or FPS.

Movement regression: `build/examples/veinbash/veinbash_movement_test` checks real orders and navigation around obstacles; `--scale 100000` runs ten fixed ticks on 100k actual actor entities with serial and parallel state equality. Current terrain uses the real heightfield, raster blockage is conservative, and congestion is resolved by stopping conflicts rather than advanced steering. Neither this test nor the engine-only benchmark represents a complete game frame. See PROGRESS.md.

Fog of war: each actor/building definition can author a `sight` distance in
metres (zero disables that source). Each player owns a terrain-cell visibility
map: unknown, remembered terrain, current vision. `fog_memory_darkness` controls
remembered terrain dimming; `fog_budget_mib` caps simulation allocation. Moving
people reveal new ground; foreign actors/buildings, their attached visuals,
resource quantities and minimap markers are hidden without current sight.
Initial version is radial coverage on the terrain grid; terrain/obstacle LOS
and server-side network replication filtering are not implemented yet.

### Unit controls
- Left click selects a unit/building, drag selects a group; Shift-click toggles
  an individual, Ctrl-click or double-click selects visible units of that type.
- Ctrl + authored number key (default 1–0) assigns a control group; key recalls,
  Shift-key recalls additively, double-press focuses its center. Assigned group
  chips and per-member portraits are clickable, Shift-click removes one.
- Right-click ground/mapped coordinates to move selected units. Groups receive
  distinct reachable formation slots on shared navigation, not one exact point.
  Clicks on obstacles select nearby accessible ground; stopping and new accepted
  orders release prior assignments. Exact access routes remain for logistics.
- Left-click/drag minimap pans; right-click orders selected units. WASD/edge
  moves camera; wheel zooms toward cursor. Esc cancels target/choice mode first.
- Build, Recipe, Train, Tool buttons open direct icon-based lists of actual
  definitions. Choose a building then a green site. Choose an available
  recipe/worker and use Produce/Recruit. Inventory still reflects actual stock.
- Workers targeting the same access circle share anchor routing and reserve
  legal distinct positions. If no access slot is free they physically queue
  outside the target (and previous access circle), then retry; completed
  workers clear the access when a real egress is available. Cargo and stock
  are unchanged while waiting. Explicit movement/stop overrides egress.
- Separate game diagnostic `--smoke --crowd-smoke`: three authored local
  workers, shared source/HQ, real orders, per-tick conservation and physical
  delivery, no manual parking. Run GPU diagnostics only under the normal
  supervised/capped hardware-safety policy.
