# ECS scene and rendering

`veingine::scene` is headless (depends on ECS and Schema). Transform is a POD TRS
(translation, quaternion XYZW, scale); it requires GlobalTransform and Parent.
Parent uses generational entity handles. Zero generation means a root.
Register once with scene_register, set Transform to authored values after
explicit spawn (ECS explicit components are byte-zeroed), or add an authored
Transform. Render camera/renderable/light dependencies use an identity TRS
default. GlobalTransform stores one common column-major matrix, used by both
2D and 3D. A 2D entity uses the XY plane.

Hierarchy update computes local matrices, resolves parents iteratively using
a bounded hash and ancestry stack, stages results and publishes after a
successful traversal. Invalid quaternions, invalid/stale/missing parents,
cycles and limits reject the whole update; there is no recursive call stack.
A flat scene skips parent lookup. Scratch allocated once, no frame allocation.
Run in ECS schedule after gameplay movement and before extraction; read local
and Parent, write GlobalTransform. No automatic dirty propagation yet.

`veingine::renderer2d` and `veingine::renderer3d` contain their own ECS rendering systems, not a second world or separate adapter module.
Uses the same SceneComponents supplied by caller. Register once:
- Sprite2D: size, local anchor, UV, tint, texture AssetHandle, painter order, blend.
  Camera2D component: zoom and logical viewport center, position/rotation from Transform. View2D is the low-level projection math descriptor.
- MeshRenderer: mesh/albedo AssetHandle, material tint, optional local bounds,
  animation frame pair/mix; Camera3D derives eye/-Z forward/+Y up from Transform; View3D is its derived math descriptor.
  DirectionalLight uses +Z direction, color and ambient. Optional sparse PointLight uses
  the same GlobalTransform position, world range and linear intensity.
- scene::Visibility: optional shared sparse false on the entity or any ancestor excludes from rendering. Despawn or
  remove a render component immediately excludes from next frame.

After hierarchy_update, renderer2d::render_draw or renderer3d::render_draw queries current entity
columns directly. Screen bounds/frustum culling; bounded scratch; an
already-ordered fast path and shared allocation-free sorting algorithms.
2D preserves total painter order with in-place unsigned 64-bit radix sort.
Default runs group adjacent same texture/blend; optional texture slots
combine distinct textures only within contiguous equal-blend runs. 3D groups compatible *opaque*
mesh/material/frame data into instanced draw calls. AssetServer is borrowed by each renderer; resolve typed handles at extraction. Missing assets are skipped and counted as unavailable. Resource ownership
remains explicit: meshes, textures, shaders, device/context, and shadow
targets must stay live. The caller binds target and configures 3D pass
(depth/viewport/culling); 2D backend establishes its own blend/culling state.
Camera/light entities chosen by the caller, no hidden active camera global.
GPU driver buffer growth is independently governed by low-level backend.
No retained game-object list, invisible fallback mesh, or content IDs.

Scope: the ECS scene and render paths include the shared PBR material system,
layered terrain, skinning and directional shadow paths. Low-level renderer
APIs stay available for custom tools/backends. Sorted source-over PBR transparency is supported with bounded ordered
submission (see below). Automatic dirty update and a render graph are not implied.

GPU test: real 3D camera + frustum + two triangle instances in one draw;
offscreen third skipped. Despawn/remove draw no pixels. Two overlapping
sprites from same texture render in painter order in one instanced draw,
offscreen third skipped, visibility toggling reveals underlying sprite.

See [AssetServer](assets.md) for native mesh/texture loading and tested hot reload without ECS rewrites.

## Contents

- [Large root-transform updates](#large-root-transform-updates)
- [ECS 2D submission benchmark](#ecs-2d-submission-benchmark)
  - [Total painter-key sorting](#total-painter-key-sorting)
  - [Optional bounded multiple-texture painter batches](#optional-bounded-multiple-texture-painter-batches)
- [ECS 3D per-instance appearance](#ecs-3d-per-instance-appearance)
- [Bounded 3D resource working set](#bounded-3d-resource-working-set)
- [Repeated render keys](#repeated-render-keys)
- [Frustum culling diagnostics](#frustum-culling-diagnostics)
- [Perspective and orthographic cameras](#perspective-and-orthographic-cameras)
- [Optional bounded PBR point sources (V285)](#optional-bounded-pbr-point-sources-v285)
- [Portable authored point lights (V286)](#portable-authored-point-lights-v286)
- [Optional tiled point-light lists (V287)](#optional-tiled-point-light-lists-v287)
- [Shared mesh LOD hysteresis](#shared-mesh-lod-hysteresis)
- [3D particle ordering](#3d-particle-ordering)
- [Optional cascaded directional shadow atlas](#optional-cascaded-directional-shadow-atlas)
- [Variable-duration atlas animation (optional renderer2d binding)](#variable-duration-atlas-animation-optional-renderer2d-binding)
  - [Portable authored sprite and atlas source binding](#portable-authored-sprite-and-atlas-source-binding)
  - [Portable skeletal animation and native skin projection](#portable-skeletal-animation-and-native-skin-projection)
  - [Skeletal playback read phase](#skeletal-playback-read-phase)

## Large root-transform updates

Hierarchy updates validate every local transform and parent relationship before publication. Root-only scenes stage matrices in contiguous storage and one publication range per nonempty ECS batch, then copy validated matrices per range. If parent relationships are present, staged batch metadata expands backwards into the existing per-node reservation before resolving ancestry. Exact identity quaternion (finite nonzero scalar, zero vector part) uses direct scale/translation. This preserves transactional error behavior, requires no runtime allocation and avoids redundant per-node metadata writes on common root-only scenes.

Reproduce the CPU micro-benchmark:

```sh
taskset -c 1 build/modules/scene/veingine_scene_test --benchmark
```

100,000 changing ECS transforms, GCC Release -O3, 10 warmups and 51 timed samples, pinned one core: p50/p95 before → after (ms): identity roots 3.837/4.334 → 1.142/1.848; rotated roots 4.081/4.536 → 3.561/3.781; 1% parented 6.147/6.988 → 5.924/6.453. Requested scratch 11,048,624 → 11,048,632 bytes. Multi-batch transactional/cycle regression verifies no partial publication. These are transform timings, not full game frames or GPU FPS.


## ECS 2D submission benchmark

The 2D renderer borrows the dense scene Parent column and a read-only
sparse Visibility view per archetype batch through the same visibility API
as 3D and directional shadow extraction. The view directly resolves exact
generational membership, short-circuits empty pools, and retains the
existing ancestor life/cycle checks and fail-closed malformed-composition
fallback. No additional per-node state or allocation. Visibility payload
changes to existing components remain visible within the structural borrow;
acquisition requires declared read access. See [ECS query borrowing](ecs.md). The last exact AssetHandle
(owner, slot, generation) is resolved at most once while consecutive sprites
use it. Both ready and unavailable results can be reused during that one
exclusive draw; the cache is discarded at frame end, not a second asset
manager. Texture reload/release and slot reuse therefore take effect on the
next draw. `RenderStats::texture_lookups` records actual AssetServer calls.

The 2D extraction uses `scene::transform_xy_plane` for the origin and scaled
XY basis. It validates the full finite affine matrix once, computes only the
six coordinates consumed by the renderer with binary64 intermediates, and
uses the existing finite narrowing policy (out-of-range values are infinities).
No unused Z projection, extra per-sprite state or allocation. The camera,
corner validation, culling, painter order, atlas, GPU slot and resource
lifetime rules are unchanged. Invalid arguments leave the projection output
untouched. Differential checks cover 20,000 arbitrary finite affine inputs
and extreme cancellation/overflow; seven actual SDL/Mesa raster captures
equal the previous path byte for byte.

Measured Release Cloud (100,000 actual projected planes, matched randomized
reflected/nonuniform rotations, 48 samples per mode after four warmups,
five counterbalanced runs): math path median 4.957 → 2.067 ms, p95
5.665 → 2.360 ms; identical XY values for every sample. Full 100,000-sprite
submission (one draw, 1/4/8/16 textures and matching slot budgets, five
paired processes, 20 measured frames after ten warmups) p50 respectively
40.932 → 38.078, 60.207 → 55.402, 60.590 → 58.694, 57.270 → 58.503 ms.
Software GL tail timings vary; 16-texture median did not improve, and none
of these is a 60 FPS or owner GPU claim. An experimental per-pass multi-texture
lookup cache reduced repeated 100,000 accesses to the number of distinct
textures but did not improve frame submission consistently; it was discarded
and the existing one-entry lookup retained.

Sorted painter keys index a permutation of the gathered instances. The 2D
system moves complete instance payloads around permutation cycles, using
one temporary and the now-unneeded key indices as progress markers. This
eliminates the second full instance array without changing painter order
or introducing per-frame allocations. Optional multi-texture batches
reuse the already-consumed key storage after the permutation.
At a capacity of 100,000 this reduces requested renderer2D scratch from
13,200,080 to 7,600,080 bytes (5.6 MB, 42.4%); excludes ECS storage and
GPU buffers.

Independent ECS benchmark using a real AssetServer atlas and SDL/OpenGL
offscreen readback:

```sh
cmake -S examples/renderer2d -B out/ecs2d -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build out/ecs2d --target veingine_ecs_scene2d -j1
./out/ecs2d/veingine_ecs_scene2d --sprites 100000 --frames 45 --size 512
./out/ecs2d/veingine_ecs_scene2d --sprites 100000 --frames 45 --size 512 --scrambled-order
```

The optional `--rgba path` records the actual bottom-up RGBA8 framebuffer.
Run GPU tests only with a permitted/safe display or software renderer.
Three interleaved before/after runs in Cloud llvmpipe of 100,000 same-atlas
visible sprites (45 measured frames, 10 warmups) showed median of run p50s
25.329 to 23.452 ms CPU submission before eliminating the sorted copy;
p95 varied notably between runs. With scrambled painter keys and varied
tints, eliminating the second array changed median submission p50 from
39.304 to 38.371 ms; p95 varied (45.997 to 47.558 ms median). Full
before/after raw readbacks of both sorted and scrambled 512x512 scenes
matched all 1,048,576 RGBA bytes, with one instanced draw. Actual texture
lookups fell from 100,000 to one for a single atlas. These are isolated
software-GL ECS sprite measurements, not owner GPU FPS or full RTS units.

### Total painter-key sorting

The ECS 2D query has a unique live entity index per row. The total order
is signed authored `Sprite2D::order` then ascending entity index, regardless
of archetype traversal or row migration. Pack the sign-bit-flipped order
into the high 32 bits and the entity index into the low 32 bits of an
unsigned key (computed, not stored). The shared radix distribution sorts in place; because these keys are unique there
are no equal-key ordering ambiguities. A sorted input skips all permutation
work. The algorithm uses at most eight byte levels with fixed 256-entry
counter arrays and a small-bucket comparison-sort fallback, without
a second N-element buffer. Sprite payload cycles and adjacent material
runs are unchanged; sorting never groups nonadjacent transparent sprites.

Actual 100,000 scrambled same-atlas ECS sprites, three interleaved runs
(45 measured frames, 10 warmups) on Cloud SDL/OpenGL llvmpipe:
baseline heap / candidate three-way grouping / retained unsigned64 radix
submit p50 medians 90.646 / 78.315 / 70.267 ms, p95 114.047 / 97.071 /
87.691 ms. Already ordered p50 51.953 / 51.249 / 51.277 ms, p95 62.600 /
66.992 / 70.590 ms (variable cloud, no sorted speed claim). Separate
temporary phase timestamps in two counterbalanced runs isolate actual sort
p50 18.313 / 17.429 ms before vs 4.042 / 3.917 ms after; already ordered
sort ~0.10–0.11 ms. Exact RGBA8 before/after, one draw/one texture lookup,
7,600,080 bytes of renderer scratch throughout. Not actual owner GPU or
full-game FPS, and 100k is not a 60Hz claim.
Actual 512 overlapping alpha/additive sprites on 3 real textures, including
signed extremes/ties, archetype migrations and live order changes, match
independent per-sprite ordered GL draws exactly; reversed order changes
3,136 actual pixels in each of two frames, 448/475 adjacent batches.

The independent benchmark also supports authored sparse and reflected,
nonuniformly scaled, rotated poses:

```sh
./out/ecs2d/veingine_ecs_scene2d --sprites 100000 --visible 1000 --mixed-pose --scrambled-order --frames 45 --rgba sparse.rgba
```

With 1,000 visible and 99,000 genuinely offscreen rows, finite signed-axis
comparison-only culling was tested as an alternative to min/max. Sparse
median submit 12.306→11.852 ms, but mixed dense median 76.570→86.050 ms.
The candidate was reverted; existing culling stays intact. The actual
mixed-frame checks and exact viewport/negative-axis boundary regressions
remain, including fail-closed invalid offscreen sprite/matrix checks.

### Optional bounded multiple-texture painter batches

`sprite_instance_batch_create(&batch, error, texture_slots)` takes an
explicit requested capacity (default 1). The ordinary batch has the
existing single-texture program, no slot program or byte-stream allocation.
A larger capacity is bounded by the uint8 slot range and both actual
GL_MAX_TEXTURE_IMAGE_UNITS and GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS; invalid
requests fail rather than silently clamp. All active textures are still
individual resident AssetServer-owned textures of the registered type,
with their own size/format/filter/mip state. No copied texture array,
dynamic bindless handle, new long-lived resource cache, or hidden renderer
asset ownership.

After total painter sort and payload permutation, the optional mode
partitions an equal-blend run at the first new texture that cannot fit.
It never moves an entity to join a texture group across another sprite
or blend change. The now-dead source index stores the slot temporarily;
forward compaction into that run's existing key bytes produces the exact
uint8 stream, without a second N allocation. The slot shader uses literal
constant-index sampler cases valid in GLSL 3.3, a flat integer attribute,
and explicit UV gradients computed before nonuniform selection (linear,
trilinear and nearest sampling remain texture-owned). The original
affine/UV/tint vertex shader math is shared. Single-texture blend runs
skip both optional shader and slot uploads. Extra fixed metadata is in
the batch object, not every sprite; the optional GPU byte buffer grows
to the largest multi-texture run using the ordinary bounded upload rule.
The low-level draw validates slot indices and counts before GL mutation,
clears foreign samplers on each used unit, returns to active texture 0
and disables the extra vertex attribute/blend/scissor. Like the previous
draw API, this is owned raster/binding state, not a save-and-restore of
all caller GL state.

Actual same-binary CPU submission in Cloud Mesa llvmpipe, 8 independently
resident textures, real overlapping alpha sprites, three interleaved
30-frame runs (10 warmups) of final single-texture vs optional 8-slot mode:
1000 sprites, 1000→1 draws, p50 14.673→0.600 ms, complete p50 18.549→7.178 ms;
10000 sprites, 10000→1 draws, p50 69.471→7.917 ms, complete p50
69.924→19.426 ms. No reduction in actual texture lookups (1000/10000),
no change to CPU scratch (76080/760080 bytes), GPU slot capacity 1000/10000
bytes respectively, exact full RGBA output. The 2-/4-slot budgets also
cut draw calls to 500/250 (1000) or 5000/2500 (10000). Real 32-slot
hardware-limit fixture passed with exact reference output. These are
specific actual software-GL workload timings, not owner GPU FPS or
a whole-game speed claim.

Independent actual GL test covers 512 overlapping mixed alpha/additive
sprites with signed/extreme/tied painter order, live ECS archetype/order
changes, budgets 2 and 3 (real draw runs match independently derived
contiguous groups). GPU references use one separate draw per sprite.
Mixed RGBA linear, sRGB trilinear and mask nearest textures at different
sizes, alpha/additive/opaque and ordinary draw after optional draw match
exact RGBA. Same-handle published reload changes real pixels; failed
reload preserves revision/pixels; stale generations and genuinely foreign
AssetServer handles are skipped. Invalid slot indices/budgets fail closed.
Default single-atlas bytes match previous 100k actual fixture.

```sh
./out/ecs2d/veingine_ecs_scene2d --sprites 10000 --textures 8 --overlap --slots 1 --frames 30 --rgba baseline.rgba
./out/ecs2d/veingine_ecs_scene2d --sprites 10000 --textures 8 --overlap --slots 8 --frames 30 --rgba slots.rgba
```

## ECS 3D per-instance appearance

Opaque and alpha-tested meshes with equal geometry, shared material, palette
and uniform frame state can share a draw even when tint or team color differs.
The ordinary transform and skin-instance layouts are unchanged. Only a group
with differing effective appearances uploads `InstanceAppearance3D` (28 bytes
per instance) into an optional mesh-owned GPU buffer; the transform staging
storage is reused after upload. A normal instance upload disables the previous
appearance attributes. Uniform batches do not allocate/upload this stream;
shadow batches retain the previous alpha-cutoff grouping. The appearance API
validates finite tint, normalized team colors and exact instance count; PBR
additionally rejects non-normalized tint. No transparent painter ordering is
promised by this opaque/alpha-test pass.

`RenderStats::appearance_instances` and `appearance_bytes` measure actual
uploads (not allocated GPU capacity). The independent real ECS microbenchmark:

```sh
cmake -S examples/renderer3d -B out/ecs3d -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build out/ecs3d --target veingine_ecs_scene3d -j1
./out/ecs3d/veingine_ecs_scene3d --instances 4096 --frames 45 --size 512
./out/ecs3d/veingine_ecs_scene3d --instances 4096 --frames 45 --size 512 --uniform
```

Optional `--rgba path` writes the actual RGBA8 framebuffer. Three interleaved
45-frame runs in Cloud SDL/OpenGL llvmpipe: median of run p50 submit values
16.377 → 1.625 ms for varied appearance (4096 → 1 draw), 1.528 → 1.545 ms for
uniform (one draw in both). Varied stream 114,688 bytes; CPU scratch
852,088 → 852,104 bytes (stats only). Both 512×512 images and both 64×64 PBR
alpha/team-color images were byte-identical to baseline. These figures are
not owner GPU measurements or whole-game FPS.

## Bounded 3D resource working set

Color, explicit-entity/portrait and shadow passes use the same frame-local
resource lookup and skin validation. One-entry mesh/legacy-albedo/palette
lookups include unavailable results and compare the complete handle tuple.
The material working set has an explicit `material_cache_entries` capacity
hint on `render_create` and `shadow_create` (zero/one = inline fallback,
otherwise clamped to `max_visible`). It reserves dense resolved material
slots and a compact half-full index once at renderer creation. Exact handle
checks on every hit distinguish foreign owners and recycled generations;
linear probing handles noncontiguous asset slots. A full working set uses an
inline fallback rather than limiting scene composition. The index is cleared
for each pass, so no successful or failed lookup survives AssetServer mutations
between draws. No heap operation occurs for the cache during drawing. The
color mesh key carries the already-validated material slot/generation instead
of a pointer without increasing the 64-bit per-instance scratch stride.
The Veinbash client obtains the capacity from its actual authored material
count for color, shadow and portrait passes, not a hardcoded material limit.

`RenderStats` reports actual mesh, legacy-albedo, material and palette
lookup calls plus material resolutions and texture/array resolver calls.
The latter counts dependency-resolution attempts (not GL binds or the
multiple internal AssetServer operations a typed texture resolver can use).
The material result includes invalid/unavailable states and derived UV
requirements, and is shared by color and shadow validation. It does not
replace the AssetServer or retain asset references across a frame.

Run the independent actual OpenGL ECS benchmark:

```sh
./out/ecs3d/veingine_ecs_scene3d --instances 100000 --frames 20 --size 512 --uniform --materials 8
./out/ecs3d/veingine_ecs_scene3d --instances 4096 --frames 45 --uniform --materials 8 --cache-entries 2
./out/ecs3d/veingine_ecs_scene3d --instances 4096 --frames 45 --uniform --legacy-texture
```

The PBR case alternates independently authored materials sharing three real
texture assets. The output reports counts and CPU submit/complete timings;
`--cache-entries` can deliberately exhaust the working-set capacity without
changing the image. Three paired Cloud SDL/OpenGL llvmpipe runs, 100,000
objects/eight materials: median of run p50 submit values 53.344 → 44.908 ms,
material resolutions 100,008 → 8, dependency requests 300,024 → 24, mesh
lookups 100,000 → 1; scratch increases 3,600 bytes (eight 440-byte resolved
slots, 64-byte lookup index, 16-byte storage metadata on this build). Actual
512×512 RGBA8 before/after matched exactly; this is not owner GPU or whole
match FPS. 4,096 legacy/shared-material timings stayed within small variation;
no universal speedup claim. All four 4,096-object cases and the undersized
working set reproduced the same pixels as their baseline.

## Repeated render keys

The 3D color, explicit-entity and shadow passes group their existing draw
keys with the algorithm module's in-place three-way introspective sort.
Equal keys are removed from further partition work, and already ordered
input is untouched. The smaller side is recursive, the larger side is a
loop, with heap-sort fallback at the depth limit. The record arrays,
instance payloads and allocation budgets are unchanged. Ordering within
equivalent keys remains unspecified, as with the previous unstable sort.
This is not a transparency sorter; 2D instead uses the total painter key
described in the ECS 2D section.

To exercise actual independently uploaded mesh/texture variants with
interleaved ECS instances, including the depth-only shadow target:

```sh
./out/ecs3d/veingine_ecs_scene3d --instances 100000 --variants 8 --legacy-texture --frames 45 --size 512 --rgba color.rgba
./out/ecs3d/veingine_ecs_scene3d --instances 100000 --variants 8 --legacy-texture --frames 45 --size 512 --shadow --depth shadow.f32
```

The example verifies every submitted instance and triangle, draw count,
appearance upload count, asset lookups and nonempty actual framebuffer
coverage. The optional capture is native RGBA8 or float32 depth, respectively.
The two distinct fixtures use the same ECS scene setup; PBR materials are
tested separately by the earlier `--materials` option.

## Frustum culling diagnostics

The renderer tests local mesh bounds against frustum planes, using the
transformed positive support vertex and double-precision conservative
roundoff bound. The common visibility function recognizes exact affine
structure and diagonal linear transforms once per box; zero homogeneous
products and diagonal cross-terms do not need evaluation. Non-affine
inputs retain the previous general calculation, and the same roundoff
test remains in all paths. The selected extent has the same absolute-max
value and single-NaN semantics without out-of-line libm calls. This does
not add ECS bounds components or cache transforms, and neither changes
asset lifetime nor weakens matrix/bounds validation.

The real ECS fixture can place an authored visible grid and remaining
objects beyond six clip planes. Mixed poses contain diagonal, rotated
and nonuniformly scaled transforms. Independently uploaded mesh/texture
resources remain interleaved as before:

```sh
./out/ecs3d/veingine_ecs_scene3d --instances 100000 --visible 1000 --variants 8 --legacy-texture --mixed-pose --profile-culling --frames 45 --size 512 --rgba visible.rgba
./out/ecs3d/veingine_ecs_scene3d --instances 100000 --visible 1000 --variants 8 --legacy-texture --mixed-pose --profile-culling --frames 45 --size 512 --shadow --depth visible.f32
```

Omit `--visible` for the whole grid and `--mixed-pose` for diagonal
transforms. The benchmark checks the submitted and culled entity counts,
triangles, draw batches, appearance streams and actual color/depth
coverage. `--profile-culling` copies the real committed ECS transforms
and borrows the resident mesh bounds while the fixture retains its leases,
outside the measured frame loop; it separately times invertibility
and visibility checks over those same objects. This optional diagnostic
memory is not production renderer scratch. Direct probe timings are
not full-frame timings; offscreen test geometry does not simulate game
logic or measure owner GPU performance.

## Perspective and orthographic cameras

Set the optional `Camera3D::orthographic_height` to a positive full vertical
span in world units. Zero (default) retains the perspective FOV in radians.
Aspect determines horizontal span; near/far are positive increasing world
depths for both modes. Negative, nonfinite or unrepresentable spans are
invalid. A camera is still an ECS component with the same required scene
transform; no second camera position or global active camera.

`render_camera_resolve` resolves the ECS transform and authored projection
into `View3D`. The latter may also be constructed explicitly for independent
viewports. `camera3d_projection` returns the projection-only matrix (e.g.
postprocessing); `camera3d_matrix` yields world-to-clip. Perspective picking
rays start at the eye; orthographic picking rays start on the near plane at
the selected pixel, all with parallel forward directions. `project3d` returns
coordinates and NDC depth (callers still test visibility/depth bounds).

Orthographic LOD measures affine projected interval widths and heights;
distance along the view axis does not shrink a mesh. Only camera span and
viewport dimensions change its scale. Near-plane crossing remains finest
detail even with hysteresis. Transparent ordering uses increasing clip Z
rather than the constant clip W. PBR uses parallel towards-eye direction,
and fog integrates from the perpendicular camera plane along each ray.
Low-level `lit_draw` callers using an orthographic camera pass the explicit
final `orthographic=true` parameter; the default is perspective, not guessed
from arbitrary projection matrices. Directional cascade fit uses constant
frustum cross-sections, including overlapping depth ranges and receiver/caster
bounds, and ground fitting intersects each actual picking ray.

The representation adds one float per camera component and view descriptor,
not per visible unit. No extra per-row allocation for LOD or transparency.
This is a development C++ API layout change (rebuild dependent code), not a
stable SDK binary ABI claim. Veinbash's existing authored camera and editor
controls remain perspective by default; no new game camera mode is enabled
until explicitly configured by its application.

## Shared mesh LOD hysteresis

`renderer3d::MeshLodSet` is an immutable authored shared descriptor, with
levels ordered highest-to-lowest detail, decreasing pixel thresholds and
final threshold zero. Use `lod_prepare` / `lod_update_prepared` to validate
and reuse the native mesh metadata until the AssetServer ready revision
changes, or `lod_update` for direct validation. Run after the hierarchy
and camera updates and before color and shadow rendering.

Optional `MeshLodSet::hysteresis` is a relative fraction in `[0,1)`;
zero (default) maintains the exact existing stateless policy. For example,
a level whose threshold is 100 pixels with hysteresis 0.1 is entered from
a lower-detail mesh at approximately 110 pixels, and retained while
shrinking until below approximately 90 pixels. The implementation uses
projected pixels divided by `1+hysteresis` or `1-hysteresis` and the
existing sorted threshold selection; direction is clamped so overlapping
bands cannot cause opposite-direction changes. Large size changes may
skip levels. Bounds crossing the near plane still select the finest.

The renderer's existing mesh handle is the retained level; no extra
per-entity component, persistent cache, or allocation. Initial/unknown
handles select statelessly. Repeated handles use the matching authored
level nearest the stateless target, ties finer. A zero policy or already
matching mesh avoids the retained-handle search. Invalid shared policy is
rejected before renderer writes. The selection applies to all passes and
`LodStats` counts actual selected levels/handle changes.

Veinbash exposes this opt-in policy as the authored binding field
`lod_hysteresis`; existing content remains zero-policy. Presentation
attachment updates preserve an existing valid selected level for the same
base/set instead of resetting to the high mesh every animation update.
This does not claim LOD synchronization of independently authored modular
geometry. For content usage see [Veinbash material/LOD guide](../examples/veinbash/docs/art-material-pass.md).
If an application requires parts to change as one group, it must share
that presentation decision. Both perspective and orthographic camera projections are supported.

## Optional cascaded directional shadow atlas

A directional daylight pass can render two to four camera-depth slices
instead of one authored light volume. Create the same `ShadowPass` with
the final `cascade_count` argument (default one). Its resolution is **per
square tile**; atlas dimensions are `cascade_count * resolution` by
`resolution`. The creating GL context checks texture and viewport limits.
The CPU mesh keys, transforms, instance staging and bounded material cache
are allocated once for the union of visible casters and reused; one
actual ECS traversal derives per-tile membership and resource resolution. Draw and triangle statistics count real submissions, including a
caster appearing in more than one slice. GPU depth area grows with the
number of tiles; this is a quality/budget choice, not a free optimization.

```cpp
// Example data values; a game should author these in its view configuration.
renderer3d::CascadeShadowView cascades{3, {12, 32, 90}, 20, 1, .001f, true};
// Create with a matching count:
// shadow_create(max_visible, tile_resolution, assets, mesh_type,
//               texture_type, error, material_type, max_skinned,
//               material_cache_entries, cascades.count);
if (renderer3d::shadow_draw_cascades(pass, world, ids, light_entity,
                                    current_camera_view, cascades, error)) {
    auto shadow = *renderer3d::shadow_result(pass);
    shadow.pcf_radius = 1;
    // Pass &shadow to render_draw/lit_draw while the pass remains alive.
}
```

All distances are world units; bias is normalized depth. Far depths must
be strictly increasing between the camera near and far planes. The first
slice starts at the camera near plane; beyond the final configured end
the shader samples no shadow. Each receiver slice is conservatively fit
around the camera frustum using a stable enclosing radius, caster extrusion
towards the directional light, authored margin, float rounding checks and
padding for half-texel snapping. Input that cannot produce a representable
conservative matrix fails without publishing metadata. The depth atlas is
cleared per tile using viewport/scissor; caller GL state, including the
scissor box and enable, is restored. A failed tile invalidates the entire
borrowed result. The borrowed `cascades` descriptor and texture are only
valid until the next draw or destruction of their owner.

The common lit shader selects the slice by camera-space world depth; hard
shadow and up to 9×9 PCF comparisons use tile-local pixel coordinates.
Taps outside a tile are lit, never taken from another tile. Legacy single
shadow shading remains supported. Optional `CascadeShadowView::transition_fraction`
is in [0, 0.5), with zero preserving discrete transitions. It defines a
symmetric half-width as a fraction of the smaller adjacent slice interval.
The actual fitted projections expand to cover the authored overlap and
caster extrusion. Within that band only, smoothstep blends independent
visibility comparisons from both tiles, not depth values. The last slice
has no blend to beyond the atlas. Nonrepresentable or overlapping bands
are rejected transactionally. Overlap can increase geometry work and
reduce effective texel density; CSM does not automatically tune its
cascades to scene content. Optional `DirectionalShadow::receiver_plane`
uses physical world distances and actual triangle derivatives to correct
per-texel depth comparisons for either shadow mode. The
Veinbash game retains its single-shadow configuration until separate
visual and performance acceptance.

The standalone 3D ECS fixture can render and capture the actual atlas:
```sh
./out/ecs3d/veingine_ecs_scene3d --instances 100000 --visible 1000 --variants 8 --legacy-texture --mixed-pose --shadow --cascades 4 --size 512 --frames 45 --depth atlas.f32
```
This uses an authored diagnostic camera grid spread through the selected
number of evenly spaced camera slices. Its remaining geometry is placed
far outside the finite slice volumes. Each tile must contain actual depth
coverage; submission/triangle/group/culled counts are checked across all
tiles. The capture is packed row-major float32 depth covering the entire
horizontal atlas. The sample uses a distinct scene layout from the
single-volume benchmark, so the two are not an equivalent-quality
performance comparison.

## Variable-duration atlas animation (optional renderer2d binding)

An animated sprite is still an ordinary `Sprite2D` with its authored
texture, size, anchor, transform, tint, blend and painter order. Add an
`animation::AtlasPlayer` component only to entities that use a clip.
The animation module owns timeline sampling and AssetServer owns the
immutable clip; the renderer only overrides the instance UV, never
changes the original sprite component. A sprite without a player
renders normally. A player with an unavailable/stale asset does not
render until a successful update, rather than silently showing another
frame. Both ordinary and multi-texture batching retain painter order.

The `VATL` asset stream is portable little-endian, with no native
pointers or struct padding. In order:
- four ASCII bytes `VATL`, u32 version 1, nonzero u32 clip count;
- per clip: nonzero u32 frame count;
- per frame: five IEEE754 f32 values, duration in seconds, u0, v0, u1, v1.
  Duration must be positive; normalized UVs form a positive-area
  rectangle within [0,1]. No trailing bytes.
The loader validates the complete stream, including cumulative time
representability, before allocating. Resident frames retain just the
derived double end times and UVs, not a second duration list. Clip
indices are zero-based in file order. Atlas texture and filtering are
independently authored; use padding/gutters for filtered frame edges.

A data-authoring example (fixture only, no engine hardcoded content):
```python
import struct
clips = [
    [(0.125, 0.0, 0.0, 0.25, 1.0),
     (0.375, 0.25, 0.0, 0.5, 1.0),
     (0.5, 0.5, 0.0, 0.75, 1.0)],
]
with open("walk.vatl", "wb") as stream:
    stream.write(struct.pack("<4sII", b"VATL", 1, len(clips)))
    for clip in clips:
        stream.write(struct.pack("<I", len(clip)))
        for frame in clip:
            stream.write(struct.pack("<5f", *frame))
```

Register the native loader once per AssetServer using
`asset_register(server, animation::atlas_asset_loader(), &atlas_type)`
and the ECS component using `animation::atlas_register(world, &player_id)`.
Request the .vatl through ordinary disk/memory/packed AssetServer APIs.
The enclosing asset owner retains its handle while players use it.
Initialize each player explicitly (including rate/loop/playing);
bare zero-initialized ECS rows are not authored players.

```cpp
animation::AtlasPlayer player{};
player.atlas = retained_clip_handle;
player.clip = authored_clip_index;
ecs::ecs_add(world, entity, player_id, &player);

// Owner pump and all component edits precede the read phase.
animation::atlas_update(world, player_id, server, atlas_type, dt_seconds);
renderer2d::AtlasBinding binding{player_id, atlas_type};
renderer2d::render_draw(scratch, world, render_components, camera, batch,
                        width, height, viewport, error, &binding);
```

Intervals are half-open: on a boundary choose the next frame, on loop
end wrap to frame zero; nonlooping end clamps to the last frame for
its full authored duration. Negative rate plays backward; pause
preserves the phase, including when seeking via `time` followed by an
update at dt=0. Invalid dt does not mutate players; an individual
invalid/stale clip or nonfinite player value clears its readiness.
The published revision must match the sample; a failed reload keeps
the old resident revision, a successful reload requires another update.
AssetServer mutation must not overlap ECS animation or rendering.
`AtlasReadPass` is a stack-scoped borrowed read cache, not an asset
lease: do not copy it into components or hold it across pump/release.
There is no per-player heap, per-frame atlas parsing or duplicated
sprite payload. The native player and sprite now have explicit portable
ECSDB schemas for authored fields, with separate sparse source components
for the asset paths/variants. Never serialize AssetHandles or cached
frame/revision. The memory/procedural path above is unchanged; for disk
and packed authored sources use the typed path below.

Actual diagnostic benchmark:
```sh
./out/ecs2d/veingine_ecs_scene2d --animated --sprites 100000 --frames 30 --size 512 --rgba animated.rgba
```
This advances real ECS players and verifies actual sprite submissions
and framebuffer pixels. It reports animation-update timings separately
from renderer submission/completion and actual atlas handle resolutions;
neither alone is game FPS.

### Portable authored sprite and atlas source binding

The owning modules provide one reflection declaration each:

- `renderer2d::sprite2d_schema()` describes the actual dense Sprite2D
  (size, anchor, base UV, tint, order, blend), excluding its derived texture
  handle. Native registration and reflection use the same component storage
  declaration; the schema and renderer share the same state validation.
- `renderer2d::sprite_texture_source_schema()` describes a sparse authored
  texture path and explicit variant (stable kind `texture`). A static sprite
  needs only this source and Sprite2D, not an animation component.
- `animation::atlas_source_schema()` describes the separate sparse authored
  VATL path and variant (stable kind `animation.atlas`).
- `animation::atlas_player_schema()` describes the actual dense AtlasPlayer
  controls/phase (time, clip, rate, loop, playing). Its native handle,
  frame and revision are not encoded; registration shares the same storage
  descriptor. Defaults are explicitly supplied by the schemas.

Bind these actual schemas to their registered ECS component IDs using
ECSDB. An authored composition can use, for example:

```lua
return {
  transform = { ["position.x"]=4, ["position.y"]=4 },
  sprite2d = { ["size.x"]=24, ["size.y"]=24, blend=1 },
  sprite_texture = { path="color-strip.tex", variant=7 },
  atlas_source = { path="motion.vatl", variant=11 },
  atlas_player = { clip=0, time=0, rate=1, loop=true, playing=true }
}
```

These are fixture file keys, not required names for game content. The two
asset paths are intentionally independent. Create one explicit kind catalog
per native consumer using the actual registered texture and atlas loader
types, tags and immutable settings as in [Assets](assets.md).
Request a cold lease using `sprite_texture_request` and
`atlas_source_request`, or the existing shared ECSDB field resolver.
After owner pumping, call `sprite_texture_bind` for a static sprite or
`atlas_source_bind` for a player. The latter samples the candidate at
dt=0 with the current controls; an out-of-range clip or invalid time/rate
is incompatible with the consumer and leaves the original state unchanged.

When replacing both texture and timing/UV data, use
`renderer2d::sprite_atlas_bind` to validate and stage both actual components
before publishing either. A pending, stale, malformed, wrong kind/variant
or incompatible candidate does not change either component. The consumer
owns the strong current/candidate leases; keep the prior pair until the
whole commit succeeds, release failed candidates explicitly, and release
the old pair only after success. No hidden retain inside the hot components.
Owner mutation admission is checked before reading live source/player state.
The native draw path is unchanged after binding: it reads only resident
handles and sampled UVs, no path or registry lookup per frame. A successful
same-handle atlas reload still requires the existing `atlas_update` before
the next sample is used.

`veingine_typed_atlas_render_test` in the standalone renderer2d examples
exercises Lua -> ECSDB wire -> independent native registry with disk-backed
and mounted VNGPCK resources, exact 2D framebuffer comparisons and
transactional pair replacement. It is a real integration fixture, not an
automatic streaming or network asset-download system.

For large repeated groups, keep the cold authored source and the shared
strong lease at the asset/prefab owner; it can initialize many native sprite
or player components. Do not copy both 192-byte path fields into every hot
runtime entity merely to render it. The sparse source components are useful
where individual entities have independently authored paths that must be
saved or replicated. The existing 100k render/update loop needs only the
native dense runtime components.

### Portable skeletal animation and native skin projection

The optional sparse `animation::RigSource` is a single authored path and
variant. Bind `rig_source_schema()` and `animation_player_schema()` to
the actual scene ECS IDs. The dense AnimationPlayer schema shares its
registration layout and common playback field descriptors with AtlasPlayer;
only time, clip, rate, loop and playing are serialized.

```lua
return {
  transform = {},
  rig_source = { path = "motion.rig", variant = 7 },
  animation_player = { clip = 0, time = 0, rate = 1, loop = true, playing = false }
}
```

This example does not require that filename or a particular asset extension.
Two explicit native catalogs on the same AssetServer can map
`animation.rig` to the CPU RigData and GPU SkinPalette loaders respectively.
Request the same reflected source through each catalog; there is no second
authored palette path. CPU-only uses `rig_source_request/bind`. A renderer
can use `skin_palette_source_request` and `skin_source_bind` to stage the
actual CPU AnimationPlayer and derived SkinRenderer together. The latter
validates both file-key leases, the active mesh's known ordered skeleton,
joint count, matching source fingerprint and clip/sample compatibility.
A rejected candidate does not change either component.

The native hot path uses `animation_player_update` or dense
`animation_update`, then `skin_renderer_sample` to translate the sampled
local clip frames to a native absolute palette pose. The latter checks
the sampled CPU revision and the two decoded source fingerprints, and
leaves its output unchanged on failure. Veinbash's live actor visual
update, attachment and corpse sampling use the same projection. It performs
no path request, string comparison, copy of matrices or retain per player.
The renderer still checks the mesh/palette and actual texel offsets at draw.

The owner holds the strong CPU and GPU leases. For transactional hot swap,
stage distinct key/variant candidates until both are ready, then release
the old pair; optional immutable pins prevent publication into live handles.
In-place AssetServer reload is not a two-resource transaction: after either
revision changes, resample and revalidate the pair before drawing. The
binding cannot undo a native resource already replaced by AssetServer.
Legacy rigs with unknown layout can be sampled on CPU but are not accepted
as a known-layout mesh/palette pair.

The standalone `veingine_typed_skin_render_test` proves real Lua/ECSDB
composition, independent disk and mounted package native registries, actual
weighted GPU deformation, safe refusal of a same-joint-count different
layout, same-layout mixed source revisions and failed decode/reload. This
is a native preparation API and fixture, not automatic streaming, editor
work, or asset synchronization over a network.

### Skeletal playback read phase

For many native players, initialize one `animation::RigReadPass` and
call `animation_read_update` and/or `animation_read_rig`. The latter
still checks the exact sampled CPU revision; the ready-resource cache is
not permission to use a stale sample. Dense `animation_update` uses one
pass across actual ECS batches. The same common implementation of
`assets::ReadyReadPass<T>` now backs AtlasReadPass, preserving its actual
native frame validation and lookup statistics.

For a real skinned render consumer, `renderer3d::SkinReadPass` provides
one rig pass plus one palette pass. Begin with the explicit CPU type and
optional exact GPU palette type (or tag-selected palette). Sample the
player through the rig pass, then call `skin_read_sample` to project the
current sample to native absolute palette indices. The cached resources
are shared, but every projected sample still checks the player's sampled
revision, requested known skeleton, both native source fingerprints,
valid clip/timing/frame indices and mix. Invalid CPU or layout state skips
a redundant GPU lookup; the destination is unchanged on failure.
Veinbash passes this state through its actual dense animation traversal,
including cross-clip fades and authored exact contact-frame overrides.
Single proxy/corpse initialization uses the same native path with a local
pass. No change to AnimationPlayer or SkinRenderer storage, serialization
or the GPU skinning path.

The cache revalidates the server ready epoch between accesses and
compares complete native handles including generations. It caches the last
contiguous exact resource only; arbitrary alternation may miss each time,
but the CPU update and projection of the same player still share one
resolution. No global scene/palette cache or additional resource owner.
See [Assets](assets.md) for the read-phase lifetime and mutation contract.

## 3D transparent shared materials

A shared `PbrMaterialAsset` can explicitly set `alpha_blend=true`. It uses
straight source-over alpha (`tint.a * albedo.a`), linear color output, depth
test enabled and depth writes disabled. Direct draws restore their caller's
blend/depth state; ECS captures lazily once for its contiguous blended run,
then restores on success or error without affecting other indexed draw buffers.
Particles use the same private scope, differing only in destination-alpha
policy (preserve instead of accumulate). Both use source-over RGB.
Actual GL major/advertised ARB_draw_buffers_blend plus valid entry points choose
indexed vs shared factors; experimental GLEW symbol exposure alone is not a
capability guarantee ([GLEW initialization](https://glew.sourceforge.net/basic.html)). Do not combine with `alpha_cutoff`, layered terrain or manual
sRGB encoding. Existing material assets remain unblended by default; their
memory descriptor is still version 6. Version 7 uses the additional coverage
flag in the existing header. The decoder validates both versions.

The ECS draw extracts opaque/masked keys at the front of the existing scratch
array and blended keys at its tail. It first sorts opaque batch keys exactly
as before, then orders the tail back-to-front using perspective clip W or orthographic clip Z at each
transformed mesh bounds center (origin if unbounded). Equal depths follow
extraction order. The physical tail begins in reverse extraction order; if it
is already depth-ordered, reverse once. Otherwise use stable LSD byte sorting
of compact source indices on exact finite binary64 keys (signed zeros canonical,
uniform bytes skipped); small sets below one byte histogram and non-native
layout use exact comparison with slot ties.
Apply one source-to-destination permutation to whole records after sorting.
Both ranges sort before reusing upload staging; depth, sortable keys and two
index arrays fit within existing staging (at most 24 bytes per visible slot),
so transparent depth ordering adds no allocation. Adjacent equivalent draw keys only may
share an instanced draw: transforms, per-instance tint/team and skin pose are
uploaded in the already sorted order. No regrouping across an intervening
material. OpenGL instancing is semantically ordered ([OpenGL 3.3 core spec](https://registry.khronos.org/OpenGL/specs/gl/glspec33.core.pdf));
singleton rigid draws remain direct. Rigid and skeletal animation are supported. Transparent objects can receive
opaque shadows, but do not cast an opaque depth silhouette in any cascade.
This is object sorting, not an order-independent or per-triangle compositor;
intersecting or self-overlapping transparent geometry can still have artifacts.
Callers must supply the valid target/depth configuration used for opaque draws.
Veinbash visual material definitions accept optional boolean `alpha_blend`.

## 3D particle ordering

For the ECS fixed-step producer and caller-owned sprite extraction, see [particles](particles.md).


`ParticlePass` owns only bounded render scratch and native GL resources; the
caller provides the simulation's camera-facing sprites and owns the typed
atlas. It shares the 3D transparent mesh indirect depth sorter but uses
forward caller order for equal depth. Signed zeros compare equal. Native
binary64 keys use stable LSD byte distribution, comparison for small sets;
non-binary64 uses exact double comparison and caller-index ties. A valid
already back-to-front batch uploads its original immutable sprite array; an
unordered batch gathers once from the sorted indices. No heap activity per
frame. Native binary64 CPU scratch remains 72 bytes per capacity element
(56-byte payload, 8-byte key, two 4-byte indices); GPU stride and upload
are 56 bytes instead of the previous 72. At capacity 100,000 this removes
1,600,000 requested GPU buffer bytes and the same upload bytes per full
batch, without changing particle geometry, alpha or depth behavior. The
GL driver may allocate additional storage.

Two 31-sample alternating CPU preparation benchmarks on the same host
used the exact V217 extraction/heap and V218 production order helper. Every
complete ordered sprite was identical; portable comparison was tested too.
Representative 100,000 random sprites p50/p95 were 23.608/27.067 ms →
5.802/7.634 ms and 23.843/25.214 ms → 5.899/6.454 ms. Already ordered
12.113/13.405 → 1.277/1.595 ms and 12.060/13.972 → 1.290/1.618 ms;
repeated depths 20.161/21.800 → 3.270/3.776 ms and 21.060/24.542 →
3.496/4.426 ms. These are isolated CPU preparation timings, not GL or game
FPS. At 99 random sprites p50 improved by about 1.3–1.4×, while small
p95 samples vary and some regress. Actual overlap and scene-depth tests
validate pixels independently, not only sorted data.

The shared mesh-tail sort was also measured against the exact V217 helper
with complete 80-byte payload records. Two 100,000 random runs were
4.595/6.453 → 4.544/5.662 ms and 4.602/5.068 → 4.580/4.891 ms (p50/p95).
Small 99 random indices improved 4.388 → 1.751 µs in the first run;
at 256 or 1,024 records some median/p95 values regressed, e.g. 256 tied
9.117 → 9.596 µs. No generalized mesh speedup is claimed. The initial
separate difference pass caused modest costs; final key encoding merges
that calculation back into the existing traversal.

V219 unified PBR and particle alpha-state preservation. Prior global particle
setters clobbered another draw buffer even though buffer-zero restoration
succeeded. Actual GL4.5 core, GL3.3 ARB and GL3.3 shared-factor profiles
all reproduced the defect. The common private scope selects actual indexed
capability, captures buffer zero and depth state, and restores them on both
a successful draw and a GL submission error. Shared factors still have
independent indexed enables. PBR composites alpha; particles leave the
destination alpha unchanged, including a nonopaque .25 target. Particle
program, VAO, array buffer, texture units, depth function and culling remain
scoped locally. No new per-particle allocation, public ABI or draw policy.

### Optional visible particle submission

`particle_pass_draw_visible` is an explicit opt-in sibling of the existing
`particle_pass_draw`. All authored sprite fields and total input capacity
are still checked. Exact zero-alpha rows and rectangles provably outside a
common lateral clip plane are omitted before depth-key generation, sorting,
gather and upload. Bounding uses the same camera right/up basis and
world-to-clip matrix as the vertex shader: a deliberately oversized
rotation-independent rectangle, double-precision plane support and a
conservative binary32 arithmetic margin. Extreme/uncertain coordinates
are retained. Near/far Z-only rejection is left to GL, so caller depth
clamp and clip-depth conventions remain valid.

The existing two index scratch arrays store original surviving row IDs;
their exact caller order supplies stable ties to the same indirect
radix/comparison sort as ordinary submission. No new per-particle allocation,
no source mutation, one gather if needed, direct immutable upload for a
fully retained already ordered input. `particle_pass_submitted` is actual
retained GPU instance count for this call, zero if no rows survive. No GL
submission or state mutation in that case. Existing draw calls remain
unchanged and applications choose the option according to actual visibility
density; the extra CPU classification is not free for fully visible batches.

Actual 100,000-particle Mesa software-GL tests used the same viewport, atlas,
geometry, depth, and stable blend order. With 80% lateral offscreen rows,
submission fell 100,000 to 20,000 (5.6 MB to 1.12 MB actual payload) and
median measured complete draw + finish 35.10 to 13.07 ms. All lateral
offscreen 27.09 to 1.43 ms with zero draw; 80% zero alpha 60.75 to
15.55 ms. Full visible p50 64.15 vs 61.73 ms varies with driver workload;
CPU classification alone costs more. All four final readback digests
are identical to ordinary draw. These are isolated software-GL tests,
not owner hardware FPS or the 100k RTS simulation target.

## Optional bounded PBR point sources (V285)

Native runtime `renderer3d::PointLight` is a sparse ECS component with
RGB radiant intensity (linear engine units), range and source radius (world
units). `render_register` assigns its world-local ID and requires the same
scene Transform as cameras and meshes; the light's position comes only from
GlobalTransform after hierarchy_update. Changing the parent transforms the
source; inherited visibility suppresses it. Transform scale does not multiply
the world-unit range/source radius. Explicit component values must be valid
before submitting the visible source; zero-initialized range/radius is not
a light. The engine does not prescribe a torch type or game-specific defaults.

The caller supplies an explicit GPU budget in
`lit_program_create(&program, &error, max_point_lights)` and separately
reserves packed records with the last argument to `render_create`.
Zero program capacity (the legacy default) generates the legacy fragment
shader without the point-loop feature and skips sparse extraction entirely.
For positive capacity the shader is generated once, checked against actual
GL_MAX_FRAGMENT_UNIFORM_COMPONENTS and driver link/uniform locations. The two
vec4s per light carry position/range and intensity/source radius. No per-frame
shader compilation, heap allocation, per-object light upload or light position
component duplication. The renderer extracts once from the actual sparse pool;
spheres outside the view frustum are conservatively culled before ancestor
visibility lookups for valid sources. Hidden invalid sources remain excluded;
a visible malformed source fails the pass. On either shader or scratch
capacity overflow the whole world draw rejects before submitting mesh draws;
no silent clipping or arbitrary light selection. Point counters describe the
current attempted pass; on success they count uploaded and culled lights.

Low-level `PointLightParams`, `point_light_pack` and `PointLightSpan` in
`renderer3d/point_light.hpp` provide the same data/validation for explicit
custom draws. Supply count*8 readable floats; the renderer never retains the
pointer. Finite position, nonnegative intensity, positive normal source radius
<= positive range, finite reciprocal and peak incident light are checked.
Failure in pack leaves its output unchanged. Direct draw validates material,
mesh and its local light span before binding; a successful draw with an empty
span resets point uniforms. The normal world pass uploads the list once;
`render_draw_entities` (portraits/explicit item previews) explicitly uses zero
local lights. These are GL owner-thread APIs.

For distance `d` between fragment and source, inside `0 < d < R`:
`I * (1-(d/R)^4)^2 / max(d, source_radius)^2`.
Outside or exactly at the range the contribution is zero. Exactly coincident
fragment/source has no defined light direction and contributes zero.
The GPU computes a scaled norm to avoid squaring extreme position differences.
This is softened inverse-square radiance in the engine's linear scale,
not a new light unit tied to game balance. **Intensity is not display RGB**;
HDR values >1 are legal, and the caller chooses exposure and a target with
adequate range. The input check bounds incident-light math, not every possible
extreme accumulated HDR/material value.

Each source reuses the shared GGX/Smith/Schlick direct BRDF and adds its
own normal-facing contribution before fog/tone mapping. PBR point sources
are unshadowed; only directional light uses the existing directional
visibility/PCF/CSM. AO, indirect hemisphere, emissive, rim and fog retain
their ordinary semantics. Legacy non-PBR materials do not receive point
contributions. Actual OpenGL verifies directional shadow independence,
source-over transparency, skinning, orthographic scene extraction and
HDR values. No additional light sorting, clustered/tiled lists, per-light
shadow atlas or automatic Veinbash torch content is implied. The V286
portable ECSDB light schema and V287 optional screen-space tiled
selection are documented below.
See [V285 validation](validation.md#v285--bounded-ecs-pbr-point-sources) for
measured extraction with a bounded visible list and real-frame checks.

## Portable authored point lights (V286)

The optional native point source is reflected by
`renderer3d::point_light_schema()` in `renderer3d/point_light_schema.hpp`.
It is a single immutable schema with key `point_light` and five f32
properties in canonical order: `intensity.r`, `intensity.g`,
`intensity.b`, `range`, `source_radius`. All values use the same
linear-radiance/world-unit semantics as the native component. A portable
source payload is 20 bytes (not a raw C++ object or native entity ID).
The common native validator rejects nonfinite inputs, negative intensity,
nonpositive range, non-normal/invalid source radius or unrepresentable
incident peak. Exactly zero intensity is permitted; omitted range/radius
is not a valid source. There is deliberately **no valid implicit default**.
An omitted `point_light` component adds nothing to the entity.

Position and hierarchy still belong to the independently authored
`scene::transform_schema()` and actual ECS scene. For example, an
authored Lua composition can be:

```lua
return {
    transform = { ["position.x"] = -0.65, ["position.z"] = 0.55 },
    point_light = {
        ["intensity.r"] = 0.7,
        ["intensity.g"] = 0.18,
        ["intensity.b"] = 0.02,
        range = 1.1,
        source_radius = 0.2
    }
}
```

This is example-authored data, not a built-in torch definition. Omit
Transform and normal identity Transform requirements are applied when
publishing into a bound renderer world. On an unbound catalog, register
the two immutable descriptors using `ecsdb::database_catalog`. A project
that already registered the native scene and renderer uses
`ecsdb::database_create` with bindings to the actual scene.local and
RenderComponents.point_light IDs; never register a second light pool.
The canonical ECSDB signature is independent of those native IDs.
Use draft_read_lua, draft_encode, draft_decode and draft_spawn; native
trusted code may use draft_set_native. Invalid complete invariants reject
encoding/decoding/publishing without a partially created entity. Draft
field editing can temporarily stage an invalid composition for repair,
but that draft cannot be published or serialized. The schema itself does
not authorize network mutation; the authoritative server still controls
which entity/component changes are legal.

One independent actual native example uses the unbound LuaJIT authoring
catalog, portable bytes and the bound ECS consumer to load distinct
warm and cold lights, with an explicit two-source budget. Typed
AssetServer material/mesh resources and actual SDL/OpenGL rendering
show the warm source disappearing under visibility and the cold source
moving with Transform; a brighter authored source yields unclamped
RGBA16F radiance above one. Run the existing renderer3d example fixture:

```sh
ctest --test-dir build -N -R '^veingine_point_light_(authoring|authored_gl)_test$'
ctest --test-dir build --output-on-failure -R '^veingine_point_light_(authoring|authored_gl)_test$'
./build/examples/renderer3d/veingine_point_light_authoring_test --gl --capture-prefix /tmp/point-fixture
```

The optional capture emits three actual PPM framebuffers. This is a
controlled rendering/serialization fixture, not Veinbash art or an
authoring UI. See [measurements](validation.md#v286--authored-point-light-schema-and-portable-scene).

## Optional tiled point-light lists (V287)

The ordinary disabled/linear PBR program remains unchanged at the API
level. For a scene with many small, spatially separated local lights, the
renderer also supports an explicit tiled program:

```cpp
// Example technical budgets, not game defaults.
const renderer3d::PointTileBudget tiles{16, 256, 16384};
renderer3d::LitProgram program{};
renderer3d::lit_program_create_tiled(&program, &error, 64, tiles);
auto *scratch = renderer3d::render_create(
    max_visible, assets, mesh_type, texture_type, material_type,
    max_skinned, material_cache_entries, 64, tiles);
```

The square tile extent is in actual viewport pixels. Positive tile, tile
count and packed index capacities are required in tiled mode. The CPU
and GL resource budgets are explicit and the smaller capacity governs
each pass; tile extent must match. A zero optional scratch budget keeps
legacy CPU allocation, except fixed descriptor/statistics fields.
Program creation checks actual GL buffer-texture size and sampler unit
limits. It owns three immutable-sized streaming GPU buffers and texture
views: RGBA32F packed point records (two texels per light), RG32UI tile
offset/count, and R32UI source indices. Reserved GPU bytes are
`max_sources*32 + max_tiles*8 + max_indices*4` (not counted in CPU
scratch requested bytes). Shader generation and allocation occur once,
not each frame. RenderScratch owns only optional bounded CPU tile
storage. No source-specific retained component duplication.

The normal ECS world draw collects visible point sources from the same
native sparse pool once. A conservative projection of the world sphere
uses actual camera clip-space row support, binary32 roundoff padding and
positive W interval division. Crossing the eye plane falls back to all
tiles. Actual GL viewport origin/size, positive/negative origin and
partial edge tiles are accounted for. The two-pass range count/prefix
and fill uses stable original source order. All-source tiles are implicit
ascending lists with no repeated packed indices; a wholly overlapping
scene needs zero packed indices. Valid empty lists are published only
after bounded preparation succeeds; insufficient source/tile/index
capacity fails before any mesh draw, never silently truncates.
There is one packed upload per nonempty world pass, no per-draw list
rebuild or heap/GL allocation.

Shader sampling uses gl_FragCoord.xy relative to the same viewport and
reads only the selected tile's local index list, reusing exactly the
same PBR point BRDF/attenuation and directional shadow semantics as the
linear program. All-source tiles directly iterate ascending source
ordinals. The explicit item preview and empty direct draw clear the
point count; nonempty direct point spans still require the ordinary
linear program (tiled nonempty is currently the ECS world path).
The renderer owns its GL buffer texture slots and caller still owns
the render target and camera state. Stats point_tiles/point_tile_indices
are actual grid count and packed index count for the attempted pass
(implicit full tiles do not count as stored indices).

Choose the program deliberately based on the workload. Tiling reduces
shading work for spatially separated sources. When lights overlap
the entire viewport it need not improve shader time; the linear
program is still supported. Actual llvmpipe tests show a speedup
for spread sources and a regression in the all-overlap case, so
no automatic performance heuristic or owner GPU FPS is promised.
No point shadows, depth clustered shading or Veinbash lighting content
are implied. See [measurements](validation.md#v287--bounded-tiled-point-light-lists).


## Typed shader source programs

For application-defined shader programs, register
`assets::shader_source_loader()` and request vertex/fragment resources
from your existing AssetServer (disk, memory, or vngpck). Once both
are settled, the renderer consumes exactly those validated bytes through
`veingine/graphics/shader.hpp`:

```cpp
// server and retained v/f source handles were obtained through AssetServer.
veingine::graphics::ShaderAssetProgram program{};
veingine::graphics::RenderError error{};
if (veingine::graphics::shader_asset_program_update(server, v, f, &program, &error)) {
    // Bind program.program in your owning GL context, then submit draws.
}
// Enqueue all intended asset reloads and pump before another update.
// On shader load, compile or link failure, program still owns the
// previous successfully linked executable (or zero on first failure).
veingine::graphics::shader_asset_program_destroy(&program);
// Release the retained AssetServer dependencies after destroying consumers.
```

The program stores only the GL name and the two exact handles/revisions,
not source memory. The caller retains strong references to dependencies,
guarantees an immutable AssetServer read phase and owning GL context.
An unchanged successful revision pair is a no-op, no compilation/draw/
allocation. A changed pair is compiled and linked into a candidate before
replacing the old executable; rejected, pending, stale, wrong-tag and failed
dependencies preserve old state. If the old program was currently bound,
GL's normal deferred deletion semantics apply; bind the new program before
drawing. The API does not poll, watch files, automatically bind/rebind
uniforms, or replace built-in generated algorithm shaders. Existing
`shader_link_source` and bounded `shader_link_files` callers remain valid.
