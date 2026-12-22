# Veinbash

Multiplayer/singleplayer dark fantasy 3D RTS on Veingine. [Design](DESIGN.md), [graphics standard](GRAPHICS_STYLE.md), [roadmap](ROADMAP.md), [progress](PROGRESS.md).

Status: functional first 3D RTS client and shared game simulation. It loads authored data through AssetServer/LuaJIT, starts the scenario, lets the local player place a headquarters, select an actor or a group and issue real movement orders. Map uses authored terrain costs and blocker geometry, shared flow fields, batched actor spawn, ownership checks and swept non-overlap. Finite resource extraction and storage logistics are simulated, and the visible client uses shared textured PBR materials, PCF shadows, HDR/ACES tone mapping, height/distance fog and depth-based SSAO. The actual triangulated heightfield controls slope passability, foundations, movement elevation and cursor rays; four authored terrain layers blend by rendered geometry height/slope/noise and micro-relief. The forest scenario adds authored static object footprints and road segments, with shared instanced needle/grass meshes, alpha-cutout shadows and a road control map baked from the same world data as movement costs. This is not a finished game or final art: small authored map, visible edge at wide zoom, first two original rigged characters with walk/idle and actual separate equipped tools, no advanced animation/combat, crowd steering or multiplayer game sessions yet. Test scenarios under `tests/fixtures/` contain test values and references only, not production balance or art.

Run the aggregate build:

```sh
cmake --build build --target veinbash_client -j2
build/examples/veinbash/veinbash_client
```

Left click to place HQ at the start; click/drag-select actors; right click to move or gather from a labelled finite resource site. Workers need equipped tools and automatically deliver actual cargo to your headquarters; full storage pauses the order. The current playable map has no smelting/workshop building yet. WASD pan, mouse wheel zoom, H suggested start, F focus, X stop. Controls and view/simulation configuration are authored in `assets/client.lua`. `frame_hz=60` caps actual draw starts including diagnostic runs, independently of `tick_hz=60` and VSync; `background_frame_hz=20` limits inactive windows and minimized windows skip GPU drawing. For additional thermal headroom lower the frame limits (background must not exceed foreground). The build copies the file next to the executable under `assets/`. `--smoke` runs deterministic input/placement/selection/movement and real GPU pixel readback; `--capture path.bmp` writes an actual frame. Editable Blender/GIMP authoring files and reproducible export instructions: [art/material pipeline](docs/art-material-pass.md). The supplied scenario is a small initial map, not an accepted art/scale benchmark. Mesh LOD sets are authored in `assets/visuals.lua` as descending pixel-size thresholds ending at zero; color and shadow use the same selected mesh. Masked albedo mips preserve alpha coverage approximately. Actual side-by-side GPU comparisons: [30 m](docs/screenshots/lod-comparison-30m.png), [50 m (LOD)](docs/screenshots/lod-50m.png), [70 m](docs/screenshots/lod-comparison-70m.png). See [current character QA](docs/screenshots/people-qa.png), [actual moving poses](docs/screenshots/people-walking-sheet.png), [current forest QA at 30 m](docs/screenshots/forest-30m.png), [50 m](docs/screenshots/forest-50m.png), [70 m](docs/screenshots/forest-70m.png), and [terrain material source](docs/terrain-materials.md).

For deterministic GPU smoke with pass timing run veinbash_client --smoke --profile. For a supervised visible diagnostic, `--smoke --visible-smoke` opens a window and accepts quit/minimize to stop the run; it does not accept arbitrary gameplay input. A user-stopped run is not visual QA acceptance. Never use this as a thermal safety guarantee. To capture a different RTS altitude after the actual order and delivery append --capture-height 70 --capture frame.bmp. These profiling queries are not created in normal play.

Standalone build:

```sh
cmake -S examples/veinbash -B /tmp/veinbash -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build /tmp/veinbash -j2
ctest --test-dir /tmp/veinbash --output-on-failure
/tmp/veinbash/veinbash_client
```

For independent headless builds use `-DVEINBASH_CLIENT=OFF -DVEINGINE_GPU_TESTS=OFF`.

Game code is separate from all engine modules. `content` owns validation of game definition schema and registers a custom resource type with AssetServer, which owns IO/queues/arena and publication. `world` owns authoritative game ECS operations; it borrows immutable validated content with explicit lifetime. A borrowed AssetServer payload is only valid during a read-only phase; the current tests freeze the server until world teardown. Runtime will resolve stable handles on appropriate phase boundaries instead of retaining raw views across reload/pump.

No gameplay type-count constants; resource/actor/building/start definitions are sorted by validated stable keys and packed into immutable arrays with a single string pool. Runtime instances store dense indices, not strings. Lua describes the definitions; the loader executes it in a bounded restricted VM. A new mechanic may require a new system or schema, but existing types can be extended in data without a C++ dispatch by name. No direct production input file reader in Veinbash bypasses AssetServer; the UI font atlas is built synchronously from a confined raw byte asset and releases the source before the world borrows the frozen resource view. The version-2 schema is intentionally confined to the first features: not yet a full race, ability, recipe, item or scripting API.

The independent 100k synthetic core scale benchmark is documented in [loop_jobs](../loop_jobs/README.md); it is not a measure of game simulation or FPS.

Movement regression: `build/examples/veinbash/veinbash_movement_test` checks real orders and navigation around obstacles; `--scale 100000` runs ten fixed ticks on 100k actual actor entities with serial and parallel state equality. Current terrain is flat, raster blockage is conservative, and congestion is resolved by stopping conflicts rather than advanced steering. Neither this test nor the engine-only benchmark represents a complete game frame. See PROGRESS.md.
