# ECS scene and rendering

`veingine::scene` is headless (depends on ecs only). Transform is a POD TRS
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
  DirectionalLight uses +Z direction, color and ambient.
- scene::Visibility: optional shared sparse false excludes from rendering. Despawn or
  remove a render component immediately excludes from next frame.

After hierarchy_update, renderer2d::render_draw or renderer3d::render_draw queries current entity
columns directly. Screen bounds/frustum culling; bounded scratch; a
no-sort fast path, otherwise allocation-free heapsort. 2D preserves painter
order and groups adjacent same texture/blend. 3D groups compatible *opaque*
mesh/material/frame data into instanced draw calls. AssetServer is borrowed by each renderer; resolve typed handles at extraction. Missing assets are skipped and counted as unavailable. Resource ownership
remains explicit: meshes, textures, shaders, device/context, and shadow
targets must stay live. The caller binds target and configures 3D pass
(depth/viewport/culling); 2D backend establishes its own blend/culling state.
Camera/light entities chosen by the caller, no hidden active camera global.
GPU driver buffer growth is independently governed by low-level backend.
No retained game-object list, invisible fallback mesh, or content IDs.

Scope: this adds actual ECS scene and render paths; low-level renderer APIs
stay available for custom tools/backends. No PBR pipeline, transparent 3D
sorting, automatic dirty update, asset manager or render graph implied.

GPU test: real 3D camera + frustum + two triangle instances in one draw;
offscreen third skipped. Despawn/remove draw no pixels. Two overlapping
sprites from same texture render in painter order in one instanced draw,
offscreen third skipped, visibility toggling reveals underlying sprite.

See [AssetServer](assets.md) for native mesh/texture loading and tested hot reload without ECS rewrites.

## Large root-transform updates

Hierarchy updates validate every local transform and parent relationship before publication. Root-only scenes stage matrices in contiguous storage and one publication range per nonempty ECS batch, then copy validated matrices per range. If parent relationships are present, staged batch metadata expands backwards into the existing per-node reservation before resolving ancestry. Exact identity quaternion (finite nonzero scalar, zero vector part) uses direct scale/translation. This preserves transactional error behavior, requires no runtime allocation and avoids redundant per-node metadata writes on common root-only scenes.

Reproduce the CPU micro-benchmark:

```sh
taskset -c 1 build/modules/scene/veingine_scene_test --benchmark
```

100,000 changing ECS transforms, GCC Release -O3, 10 warmups and 51 timed samples, pinned one core: p50/p95 before → after (ms): identity roots 3.837/4.334 → 1.142/1.848; rotated roots 4.081/4.536 → 3.561/3.781; 1% parented 6.147/6.988 → 5.924/6.453. Requested scratch 11,048,624 → 11,048,632 bytes. Multi-batch transactional/cycle regression verifies no partial publication. These are transform timings, not full game frames or GPU FPS.
