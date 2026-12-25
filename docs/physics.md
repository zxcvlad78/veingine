# Physics — independent ECS module

The first optional implementation is an actual Bullet 3D CPU rigid-body
backend. Bullet is confined to one translation unit, and is not included in
public headers. The engine is procedural C++20 with a versioned backend
function table; there is no inheritance or STL in the engine implementation.
The default aggregate build has physics OFF so that existing projects do
not acquire a new required dependency. The backend is linked only when
selected. No system libraries are silently fetched or installed.

## Configure and test

Install Bullet development headers/libraries through the system package
manager, then from the repository root:

```sh
cmake --preset physics
cmake --build --preset physics
ctest --preset physics -N
ctest --preset physics

cmake --preset physics-san
cmake --build --preset physics-san
ctest --preset physics-san -N
ctest --preset physics-san
```

These CPU-only profiles extend core and core-san, with GPU tests OFF and
one build job by default. To test the separately configurable physics
module and the actual ECS schedule/loop example:

```sh
cmake -S modules/physics -B out/physics -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/physics -j1
ctest --test-dir out/physics -N
ctest --test-dir out/physics --output-on-failure
cmake -S examples/physics -B out/physics-demo -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/physics-demo -j1
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 180
```

Use a cool CPU and the existing owner thermal restrictions. An aggregate
project can pass `-DVEINGINE_PHYSICS=ON`; with
`-DVEINGINE_PHYSICS_BULLET=OFF` the module compiles the generic engine
contract alone, and no Bullet-backed world can be created without providing
another real backend. There is no fake fallback. External engines must
implement the documented `Backend3D` ABI table and declare optional
capabilities. This first native table is a versioned same-process C++
contract, not yet a dynamic C# or C ABI plugin loader.

## Ownership and the fixed tick

1. Register scene components, then `physics_register(ecs, scene_ids, &ids)`.
   Body requires a collider, velocity and actual scene Transform. An absent
   or zero body/collider is invalid, not an imaginary default shape. Author
   these components explicitly. One owner-controlled physics world governs
   its ECS body set; native owner and trusted callback code must not race or
   create a second authority over the same bodies.
2. Create `PhysicsWorld` with the actual ECS mapping, author-configured
   body limit, gravity, solver iteration count, fixed step and operating
   limits, and `bullet_backend()`. The explicit limits are in SI metres,
   kilogram, seconds and radians and bound finite inputs; they do not
   promise physical precision at arbitrary extremes. First slice supports
   root transforms with unit scale (collider extents are authored separately).
   Hierarchical, scaled and compound collision bodies will require future
   explicit semantics, not an invisible transform conversion.
3. Call `physics_step()` at exactly the configured fixed tick, on the ECS
   owner thread, before scene hierarchy updates. The example uses the
   existing Schedule Fixed phase and Loop with accurate declared reads/writes.
   The shared backend is exclusive work, not an arbitrary entity-parallel job.
   All actual bodies are validated and capacity preflighted before mutation.
   Static/kinematic transforms are ECS inputs, dynamic changed pose or
   velocity is explicit external control; solver state is a runtime cache.
   Optional one-shot loads are preflighted in the sparse pool before
   any backend mutation, applied after body synchronization and before the
   solver. Dynamic poses and velocities are validated together before ECS
   publication and before consuming any load.
   An invalid authored row leaves the existing simulation untouched. An
   external backend failure faults the world, prevents further ticks and
   preserves the last committed ECS data; recreate the backend from ECS.
   This does not claim that every external-library allocation failure is
   recoverable (its own allocators/aborts are outside our control).
4. Destroy the physics world before its ECS world. Despawn / body removal
   releases the exact backend slot on the next fixed tick. Generational
   handles and bounded hash indexing avoid stale slot reuse or scanning all
   nonphysics entities. Spatial caches and native slot IDs are not save data.
   No allocations in the core hot-step path; Bullet owns its internal
   allocations, including new bodies/shapes and solver structures.
   The example reports requested *core* workspace, not Bullet RSS.
5. The same native `rigid_body_schema`, `collider_schema` and
   `velocity_schema` and `load_schema` descriptors register the real ECS shapes and bind to the
   existing Schema Registry/ECSDB canonical codec. No separate physics
   serializer or invented body identity. Cross-component operating limits
   are enforced on the actual tick, not by an incomplete individual schema.

## Queue a load

The component is not auto-created for bodies. A trusted owner system can
add it on demand, then re-use or clear it:

```cpp
// Body and collider already authored; configuration admits a 3 N*s impulse.
const veingine::physics::Load3D push{{}, {}, {3, 0, 0}, {}};
auto status = veingine::ecs::ecs_add(ecs, entity, ids.load, &push);
// If the component already exists, use ecs_set to replace its current
// contents, or mutate it via a declared Write system to accumulate loads.
// Check status before stepping. physics_step consumes on success only.
```

This is the same ECS write path used by native systems and reflected
authoring; no separate physics-side queue or direct Bullet escape hatch.

## Components and current capabilities

- RigidBody3D: static/dynamic/kinematic motion, mass, friction, restitution,
  linear/angular damping, actual 32-bit collision group/mask.
- Collider3D: box half extents, sphere radius, Y capsule radius and half
  cylinder height. Box convex margin is explicitly authored; sphere and
  capsule radii are intrinsic. No zero/negative shapes.
- Velocity3D: linear and angular vectors. Static and kinematic bodies take
  actual Transform input, require zero ECS velocity; dynamic velocity is
  committed output and may be changed explicitly by the owner.
- Load3D: optional sparse component with world-space central force (N),
  torque (N*m), linear impulse (N*s), and angular impulse (N*m*s). Each
  vector has an explicit magnitude budget; a zero budget disables that
  channel. For off-centre loads, supply the matching cross product as torque
  or angular impulse. Nonzero loads require a dynamic body and a backend
  advertising `physics_loads` (ABI 2). Force and torque act for exactly one
  configured step; impulses act once before it. The owning gameplay system
  writes/accumulates a load before the physics tick, not inside a backend
  callback. Successful commit zeros all four vectors, without structural
  mutation; failed input/output/backend ticks preserve all pending loads.
  To avoid retained zero rows, remove the sparse component outside a physics
  tick when it is no longer needed (also before removing its required body).
  An idle body without Load3D has no extra per-body allocation or lookup.
  A schedule must declare Write to the load component, even if its sparse
  pool is empty. The canonical schema describes values, not permission to
  execute a load from a network peer. Saves at fixed tick boundaries should
  preserve any pending state only with an explicitly chosen save policy.
- Actual closest raycast and read-only contact manifold visitor after a
  fixed step, with real ECS entities, point, normal, signed separation and
  normal impulse. Contacts include only touching or penetrating manifold
  points, not positive-separation speculative margins. No fabricated damage
  or event data. Visitors are synchronous, read-only, nonreentrant (busy
  status protects the owner operation); stale ECS hits are rejected.
- The backend contract distinguishes optional ray/contact/load capabilities;
  no placeholder results purporting to implement unsupported queries.

This is a verified first 3D backend, not the finished physics engine.
Follow-up: constraints, convex/mesh/
compound collider assets via AssetServer, robust contact lifecycle events,
CCD and sensor/query features, real 2D backend, native OS coverage and
comparison of backend threading/performance. The RTS does not automatically
gain expensive physics on every agent. Cross-platform or network deterministic
physics is not claimed. Current tests use the actual Bullet 3.24 package in
Linux; an external native module may have its own implementation limits.

Upstream: [Bullet Physics SDK](https://github.com/bulletphysics/bullet3),
[license](https://github.com/bulletphysics/bullet3/blob/master/LICENSE.txt)
(zlib for the library; check optional extras individually). Jolt, a
separate future candidate under its MIT license, is documented at
[Jolt Physics](https://github.com/jrouwe/JoltPhysics). No upstream sources
are vendored into this project.
