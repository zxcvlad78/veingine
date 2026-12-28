# Physics 3D — independent ECS module

The optional 3D module has native Bullet and Jolt CPU rigid-body
backends. Both are confined to their adapter implementation files and are
not included in public headers. The engine is procedural C++20 with a versioned backend
function table; the core is procedural without STL. Only native API
callback adapters use the third-party library interface.
The default aggregate build has physics OFF so that existing projects do
not acquire a new required dependency. The backend is linked only when
selected. No system libraries are silently fetched or installed.

**Backend status:** native Bullet remains available; Jolt 5.7.0 is a separate
opt-in 3D backend with primitive bodies, rays, sweeps, fixed volumes,
sensors, point/fixed joints, batched native broadphase insertion and
zero-outward-margin convex meshes. Its capability set is intentionally smaller.
Both use Backend3D ABI **12** (solver resource configuration and optional staged
mesh preparation); the Bullet V10 feature set is unchanged. Box2D remains the independent
[2D backend](physics2d.md). See [Jolt](physics-jolt.md) for its exact
configuration, tested features and currently unsupported operations.
Do not conflate an isolated rigid-body benchmark with 100k RTS gameplay.

## Contents

- [Configure and test](#configure-and-test)
- [Ownership and the fixed tick](#ownership-and-the-fixed-tick)
- [Queue a load](#queue-a-load)
- [Components and current capabilities](#components-and-current-capabilities)
- [Optional contact lifecycle](#optional-contact-lifecycle)
- [Native 3D non-response sensors (introduced in ABI 8)](#native-3d-non-response-sensors-introduced-in-abi-8)
- [Fixed-orientation native convex sweeps and CCD (ABI 9)](#fixed-orientation-native-convex-sweeps-and-ccd-abi-9)
  - [Fixed-pose native overlap volumes (ABI 10)](#fixed-pose-native-overlap-volumes-abi-10)
  - [Authored continuous collision detection](#authored-continuous-collision-detection)
- [Independent ECS constraints (introduced in ABI 4)](#independent-ecs-constraints-introduced-in-abi-4)
  - [Solver partition and the heavily jointed workload](#solver-partition-and-the-heavily-jointed-workload)
- [Actual convex collision mesh (introduced in ABI 5, current ABI 16)](#actual-convex-collision-mesh-introduced-in-abi-5-current-abi-16)
- [Actual static concave triangle collision mesh (ABI 6)](#actual-static-concave-triangle-collision-mesh-abi-6)
  - [Geometry edits and sleeping contact support](#geometry-edits-and-sleeping-contact-support)
  - [Explicit internal edge policy](#explicit-internal-edge-policy)
- [Actual compound shapes (introduced in ABI 7)](#actual-compound-shapes-introduced-in-abi-7)
  - [Typed authored collider asset sources](#typed-authored-collider-asset-sources)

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
project can pass `-DVEINGINE_PHYSICS=ON`; with all native options OFF
(`VEINGINE_PHYSICS_BULLET`, `VEINGINE_PHYSICS_BOX2D`, `VEINGINE_PHYSICS_JOLT`) the module
compiles only the generic engine contracts. Without Bullet or another real
3D backend, a 3D world cannot be created. There is no fake fallback. External engines must
implement the documented `Backend3D` ABI table and declare optional
capabilities. The current ABI 16 table is a versioned same-process C++
contract, not yet a dynamic C# or C ABI plugin loader.

## Ownership and the fixed tick

1. Register scene components, then `physics_register(ecs, scene_ids, &ids)` once. Size ECS
   component capacity from `scene::scene_component_count + physics::physics_component_count`
   plus any application-specific types; both counts are statically checked
   against their owning registration tables.
   The same expanded mapping registers both 3D and 2D component IDs
   (21 physical IDs plus four scene IDs, including optional sensor/CCD components and 2D joint descriptors); declare
   `ids.body2d`, `ids.sensor`, `ids.ccd` and `ids.ccd_linear_cast` Read in a 3D scheduler system as well as existing
   body/compound child access (including `ids.compound_child2d` Read). A dual 2D+3D body or 2D body marked as a
   3D compound child fails preflight before native mutation in either world.
   No additional 2D native context is created by a 3D world.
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
   Direct compound children have an explicit unit-scale local pose and
   scene parent relation (below). Arbitrary scaled bodies, nested compounds
   or bodies parented to other bodies are not implicitly converted.
3. Call `physics_step()` at exactly the configured fixed tick, on the ECS
   owner thread, before scene hierarchy updates. The example uses the
   existing Schedule Fixed phase and Loop with accurate declared reads/writes.
   The shared backend is exclusive work, not an arbitrary entity-parallel job.
   ABI16 adds optional borrowed `PhysicsConfig::job_pool` and paired
   `begin_step`/`end_step` on a supporting `physics_shared_jobs` backend.
   Admission occurs before native mutations and may return busy/invalid/
   capacity without faulting or consuming loads. End follows every admitted
   step, including failed validation and native errors. Native helpers must
   complete before post-solve readback, not operate on ECS pointers.
   See [Jolt](physics-jolt.md#shared-jobpool-opt-in) for the actual adapter.
   Bullet rejects this opt-in; serial remains the default.
   All actual bodies are validated and capacity preflighted before mutation.
   For an exact generational native slot only, unchanged authored body and
   collider fields retain the validation proof from insertion under the
   immutable world configuration. The same field comparison controls
   reconciliation; a new generation or any descriptor change requires full
   body validation. Pose/velocity, loads, sensors, CCD, asset revisions and
   compounds remain independently validated every step. Exact unit
   quaternions skip mathematically redundant normalization without an
   epsilon. Primitive rows record the existing no-mesh sentinel directly;
   actual mesh references still require the normal typed AssetServer
   validation and source counts still reject unused sources.
   Static/kinematic transforms are ECS inputs, dynamic changed pose or
   velocity is explicit external control; solver state is a runtime cache.
   Optional one-shot loads are preflighted in the sparse pool before
   any backend mutation, applied after body and constraint synchronization and before the
   solver. All authored joint inputs are also preflighted; affected constraints are
   retired before either endpoint body is removed or replaced. Dynamic poses and velocities are validated together before ECS
   publication and before consuming any load.
   An invalid authored row leaves the existing simulation untouched. An
   external backend failure faults the world, prevents further ticks and
   preserves the last committed ECS data; recreate the backend from ECS.
   This does not claim that every external-library allocation failure is
   recoverable (its own allocators/aborts are outside our control).
4. Destroy the physics world before its ECS world. Despawn / body removal
   releases the exact backend slot on the next fixed tick. Generational
   handles and a bounded adaptive slot index avoid stale slot reuse or scanning
   all nonphysics entities. At world creation the direct entity-index array
   is used only if its exact ECS capacity is no greater than the original
   power-of-two hash capacity (two entries per body, rounded up). Otherwise
   the existing sparse hash and backward-shift removal remain. Both paths
   check the whole generational entity and support the same active-slot
   swap/free-list. The direct path never increases allocated index bytes;
   no runtime growth or second map. Spatial caches and native slots are not save data.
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
  cylinder height, or convex_mesh/triangle_mesh with zero numeric dimensions and a sparse
  MeshColliderSource3D source, or compound with zero dimensions and margin.
  Box/hull/triangle native margin is explicitly authored; sphere and
  capsule radii are intrinsic. No implicit default shape.
- Compound child: zero-size sparse marker requiring a collider, actual
  scene local Transform and Parent, but no body or velocity (see below).
- Velocity3D: linear and angular vectors. Static and kinematic bodies take
  actual Transform input, require zero ECS velocity; dynamic velocity is
  committed output and may be changed explicitly by the owner.
- Load3D: optional sparse component with world-space central force (N),
  torque (N*m), linear impulse (N*s), and angular impulse (N*m*s). Each
  vector has an explicit magnitude budget; a zero budget disables that
  channel. For off-centre loads, supply the matching cross product as torque
  or angular impulse. Nonzero loads require a dynamic body and a backend
  advertising `physics_loads` (ABI 10; load callback unchanged from ABI 2). Force and torque act for exactly one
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
  normal impulse. Raw queries include only touching or penetrating manifold
  points, not positive-separation speculative margins. Visitors are synchronous,
  read-only, nonreentrant (busy status protects the owner operation); stale ECS
  hits are rejected. Optional generation-qualified pair events below are a
  derived fixed-step snapshot, not an independent authority.
- `physics.sensor3d`: optional zero-size sparse tag requiring the actual 3D body
  and its collider, velocity and scene root (see below). No response from
  collisions, independent real overlap queries.
- The backend contract distinguishes optional ray/contact/load/sensor capabilities;
  no placeholder results purporting to implement unsupported queries.

## Optional contact lifecycle

Set `PhysicsConfig.max_contact_pairs` explicitly to the maximum distinct
simultaneous pairs. Zero (default) does not allocate contact history, enumerate
contacts at step time, or perform pair lookups. The raw point visitor remains
available independently when the backend supports it. The history is two
canonical sparse-in-use pair snapshots, a bounded open-addressed index and
its touched-bucket list. Reversed pairs and multiple manifold points coalesce.
Only touched buckets are cleared. The shared allocation-free heap sort orders
pairs by entity index and generation; merging the two snapshots during a
visitor needs no event allocation or per-body history. The current snapshot is
built from the actual backend's final manifold points after validating dynamic
outputs, **before** ECS/queued load publication. Capacity overflow after solve
returns `PhysicsStatus::contact_capacity`, faults the world, and preserves ECS
poses, velocities and queued loads; no partial event list is visible. Recreate
from the unchanged ECS with a suitable budget. A rejected preflight does not
alter the previously committed event snapshot, and faulted worlds cannot expose
partial contact events.

This works through the current ABI 16 `contacts(context, max_separation, visitor,
user)` callback: backend reports actual points at or below the requested signed
separation in metres. Only actual touching/penetrating points (`<=0`) can
create Begin. Author `contact_release_distance` (metres, zero exact) to keep an
already-touching pair across tiny actual positive Bullet manifold gaps; the
current snapshot may persist within this explicit limit but no new contact is
invented from a speculative point. If the backend no longer has a qualifying
manifold or separation exceeds the limit, End is emitted. The raw point query
always requests zero; no change to impulses, solver, positions or collision
filter semantics. Example: 1 mm opt-in in the floor demonstration avoids
reopening the same resting contact due to numeric jitter. This is not a hidden
contact thickness, geometric proximity query, trigger sensor, CCD, or guarantee
of identical events across different solvers/platforms.

`physics_visit_contact_events` reports one Begin/Persist/End per unordered pair
on the last successful fixed step. Events are generation-qualified historical
values: End can refer to removed/recycled entities; do not treat identifiers as
live pointers. Validate before mutating ECS through its owner. Check
`physics_stats(world).contact_step` to process each step once; repeated reads or
early stop are non-consuming and do not advance it. Call after **each** fixed
step if history matters, not after a slow render frame (only the last step is
retained). Do not mutate ECS or reenter the physics backend from a visitor.
For disabled history, visitor returns `unsupported`; before first enabled step
it produces no events. Raw contact details remain independently accessible.

```sh
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 180 --contact-events
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 180 --contact-events --contact-release-mm 1
```

The 3D and 2D contact and sensor histories reuse the same bounded canonical
pair buffer, hash and event merge. The 3D positive-separation retention policy
is unchanged. See [Physics 2D](physics2d.md).

The fixture processes actual events in the fixed scheduler and validates all
real body positions/velocities, contact begin/end balance and committed step.

## Native 3D non-response sensors (introduced in ABI 8)

Add `ids.sensor` to an actual 3D body to describe a trigger, using the
owning `sensor_schema()` (`physics.sensor3d`). It is a zero-byte sparse
tag; author the ordinary physical body and actual collider explicitly.
It requires the same body, collider, velocity and scene root; no dummy
geometry or duplicate native body. The ordinary Collider3D and body
field layouts remain unchanged. Current primitive, convex mesh, static
triangle surface and compound roots all use their actual collision
geometry. A triangle trigger represents its surface, not the enclosed
AABB or a solid volume. Removing the tag restores actual solid collision
on the next successful step; affected joints retire before body replacement,
as for other changed physical definitions. The body retains its real mass,
gravity/velocity and explicit joint behavior: the tag disables collision
response, not explicit constraint forces.

```lua
return {
  ["physics.sensor3d"] = {},
  ["physics.body3d"] = {motion=1, group=1, mask=1},
  ["physics.collider3d"] = {
    shape=1, ["dimensions.x"]=.6, ["dimensions.y"]=.2,
    ["dimensions.z"]=.6, convex_margin=.01
  },
  transform = {["position.y"]=1.7}
}
```

This schema is a new binding in the shared ECSDB registry. The original
binding and its portable bytes are unchanged. Adding the tag schema
changes the registry signature: decode existing streams with their old
registry, then re-encode in the extended registry. A missing sensor tag
stays absent. Native slot/pair data is not serialized.

Bullet bodies use its no-contact-response flag. The world-local near
callback omits solver manifolds for a sensor pair, since a second,
pre-integration sensor test would have no physical purpose. The ordinary
callback is restored when no sensors remain. After native integration,
moving proxies whose actual final geometry escapes their existing bounds
are refreshed before the fixed step commits, independently of query calls; Bullet DBVT's
immediate pair insertion and unique hashed candidate array are used
without a second tree query per sensor or a duplicate index. Candidate
pairs can retain broadphase false positives: use **actual native
`contactPairTest`** (closest-point collision algorithms) and only results
of non-positive separation. No extra solver step, simulated impulse,
or fictitious contact point. Actual generation-qualified pair identity
and sensor flags are verified by the core. Bullet's internal query scratch
allocation is separate from the allocation-free core. See the upstream
[Bullet 3.24 dispatch source](https://github.com/bulletphysics/bullet3/blob/3.24/src/BulletCollision/CollisionDispatch/btCollisionDispatcher.cpp),
[discrete geometry query](https://github.com/bulletphysics/bullet3/blob/3.24/src/BulletCollision/CollisionDispatch/btCollisionWorld.cpp)
and [DBVT pair insertion](https://github.com/bulletphysics/bullet3/blob/3.24/src/BulletCollision/BroadphaseCollision/btDbvtBroadphase.cpp).
Jolt uses its native `mIsSensor` flag and an optional dense sensor index
to enumerate actual final-pose broadphase/narrowphase volumes (see
[the Jolt implementation](physics-jolt.md#actual-sensors)); it does not
expose unsupported public solver manifold/impulse data.
The explicit overlap policy, as with 2D, requires at least one dynamic
body, mutual group/mask and permitted linked collision (constraints may
disable it). Sleeping dynamics are eligible; changing only sensor
geometry does not run extra support wake queries. These are discrete
committed snapshots, not swept triggers: passing entirely between two
steps produces no invented Begin/End event.

Set `PhysicsConfig.max_overlap_pairs` to an independent nonzero history
budget if events are needed. Zero disables allocated history, not raw
native queries. `physics_visit_overlaps` returns the actual sensor pairs
once per query, canonical generation-qualified IDs and flags, without
normals or impulses. `physics_visit_overlap_events` reads the last
committed Begin/Persist/End diff; `overlap_step`, `overlap_pairs`,
`overlap_capacity` and `sensors` are available in PhysicsStats. Contact
history and overlap history stage and publish together; either history
overflow faults the world, preserves both committed counters and all ECS
poses/velocities/queued loads, and makes partial event data inaccessible.
Invalid authored preflight leaves previous valid history readable.
Raw contacts exclude sensor pairs and reject stale bodies; raw overlaps
reject stale bodies too. Historical End can refer to removed generations.

`Ray3D.sensors` uses the common `SensorRayMode`: `exclude` (default),
`include`, or `only`. The real closest qualifying geometry is returned
with `PhysicsHit3D.sensor`. Old ray aggregate initializers keep excluding
sensors; the 2D aliases share the same mode. A backend without
`physics_sensors` fails closed when a tag, overlap history or nondefault
ray mode is requested. ABI 8 added the native sensor boolean to the primitive, mesh and compound
add callbacks and the optional overlap callback. ABI 9 adds actual sweep
and CCD callbacks below; rebuild clients against the new table rather than
pretending older layouts are compatible.

```sh
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 180 --sensor-stride 10 --contact-events --contact-release-mm 1 --profile-solver
```

This real fixed scheduler example authors one static sensor per chosen
dynamic body and verifies each final overlap against its exact expected
entity, all dynamic poses/velocities, real floor contacts and event balance.
It is an isolated CPU fixture, not a game-frame or 100k real-time claim.
The intentionally expensive stress invocation is available with
`--bodies 100000 --sensor-stride 100`; run only on a safe CPU environment.

## Fixed-orientation native convex sweeps and CCD (ABI 9)

`physics_sweep(world, Sweep3D, PhysicsHit3D*, ignore={})` translates an
actual primitive convex shape along a nonzero segment at a fixed normalized
orientation against the committed native world. Its shape uses the same
`Collider3D` dimensions (box half extents with explicit margin, sphere
radius, Y capsule radius and half cylinder height) as ordinary bodies.
Only primitive cast **sources** are supported in this slice. Actual
native convex, static BVH triangle and compound **targets** are supported.
Mesh and compound cast sources fail explicitly, never degrade into bounding
volumes. A sweep is not a ray with expanded AABB hit results: native
Bullet `convexSweepTest` on a stack primitive returns the actual nearest
TOI fraction, target contact point and normal. The sweep itself uses zero
allowed penetration. No allocation of engine-owned query body or ECS
entity. Rotation remains fixed; this is not a rotating-body sweep, a
zero-length overlap query or a depenetration API. Starting in penetration
follows native Bullet sweep behavior; use separate overlap/contact logic
when initial overlap matters.

```cpp
// Sphere radius .2 metres; query from -3 to +3 on X, mutual mask/group.
// Optional exact generation-qualified entity exclusion.
const veingine::physics::Sweep3D cast{
    {veingine::physics::Shape3D::sphere, {.2f,0,0}, 0},
    {-3,0,0}, {3,0,0}, {0,0,0,1}, 1, 1
};
veingine::physics::PhysicsHit3D hit{};
const auto result=veingine::physics::physics_sweep(physics, cast, &hit);
```

The same `SensorRayMode` policy and native filter masks used by rays
apply (exclude default/include/only). Ignore accepts a live, synchronized
body in this world; a stale or unsynchronized entity is rejected, and
the backend sees only a validated slot. Closest hit generation, sensor
mode, fraction and finite result validation are shared with raycast.
Invalid dimensions, nonrepresentable/zero segments, invalid quaternion,
unknown sensor mode or missing group fail before the native query. A
backend lacking `physics_sweeps` returns unsupported.

A native query must not depend on whether the application happened to
read a preceding query. After integration Bullet's final shape AABBs are
checked against existing native proxy bounds; only escaped geometry is
refreshed, every fixed tick regardless of query usage, with no second
solver step. Rays/sweeps/overlaps then read already-current native
geometry; they do not update the broadphase themselves. Native candidate
bounds may be conservative; actual cast/narrowphase rejects false hits.
The tested two-world fixture verifies identical CCD path/contact history
with or without per-tick public queries; this is not a claim of universal
cross-platform physics determinism.

### Fixed-pose native overlap volumes (ABI 10)

`PhysicsConfig::max_query_hits` explicitly enables bounded result scratch (0
disables; at most `max_bodies`). A backend must advertise
`physics_volume_queries` and provide its matching callback. No per-body
query stamp, second result buffer, or ECS/query-body allocation is needed in
Bullet: each native DBVT proxy identifies one rigid-body root. ABI 10
appends the capability/callback; prior 3D tables require recompilation.
The Box2D backend table is independently versioned (ABI 11; native substeps, pair-only contact history, optional shared JobPool admission). Both dimensions now share
`PhysicsVolumeHit` (the dimension-specific public names are aliases),
root resolution, bounded staging, in-place unsigned radix ordering and
transactional publication. Recompile callers of the C++ API.

```cpp
namespace p = veingine::physics;
// Example authored query: sphere radius .4 m, at an actual world position.
p::OverlapQuery3D query{
    {p::Shape3D::sphere, {.4f,0,0}, 0},
    {{2,1,3}, {0,0,0,1}}, 1, 1, p::SensorRayMode::include
};
p::PhysicsVolumeHit3D hits[32]{};
uint32_t count{};
const auto result=p::physics_query_overlap(physics, query, hits, 32, &count);
```

Source geometry and quaternion normalization match sweep (actual box, sphere
or Y capsule; fixed pose, no mesh/compound source). Mutual 32-bit groups and
masks, sensor inclusion/exclusion, exact generation-qualified optional ignore,
and committed native final poses match ray/sweep. An empty mask yields no
results. Actual primitive, asset-backed convex hull, static triangle BVH and
compound geometry can be targets. A triangle surface is not an implicit
solid volume. A root with several touching children or manifold points
appears exactly once. Native broadphase bounds only enumerate candidates,
never establish a hit. For remaining boundary/complex candidates Bullet
`contactPairTest` reports a real finite signed separation <= 0; positive
speculative separation is excluded. No extra acceptance distance is applied.
An unambiguous actual primitive center strictly inside the query geometry
is also a genuine overlap witness; conservative native rounding guard and
box inner support extents ensure this proof never grows the shape.
Hull/triangle/compound origins are not used as witnesses. No native solver
body, temporary proxy, pair cache insertion or user callback is involved.

Output is a unique array of exact live root handles sorted by ECS index,
each with a sensor marker. There is deliberately no fabricated nearest
point, normal, or penetration depth for a volume. If either the caller's
capacity or configured result budget is exceeded, return
`PhysicsStatus::query_capacity` without modifying caller bytes or count;
retry a smaller region or with sufficient configured scratch. An empty
zero-capacity query is valid, an actual hit is not. Invalid/aliasing buffers,
stale/unsynchronized generations, malformed backend slots/duplicates and
backend failure likewise never publish partial lists. A backend failure
faults the world; ordinary capacity failures do not. Queries execute on the
owner thread against the already committed native data and do not mutate
solver state or trigger a tick. The native DBVT may enumerate remaining
nodes after early stop; there are no further contact tests or emissions.

The independent exhaustive Bullet oracle compares actual native contact
sets without a broadphase over mixed and near-boundary volumes; additional
ECS tests cover compound gaps, asset hull and triangle geometry, filters,
rotations, movement, stale handles and fault/capacity transactions.
The scheduled example measures actual verified queries, separately from
the physics step:

```sh
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 180 --volume-probes 1000 --volume-broad-repeats 32 --contact-events --profile-solver
```

### Authored swept-sphere continuous collision detection

`physics.ccd3d` (`Ccd3D`, sparse; `ccd_schema()`) requires the actual
3D body and its transitively required collider, velocity and transform.
It is an optional **native dynamic solid primitive** capability. Absence
disables it. Author both positive, finite fields in metres:
- `motion_threshold`: perform native CCD when predicted linear displacement
  during the fixed step exceeds this threshold. Must be strictly below the
  configured max linear speed × fixed step and have representable squared
  magnitude. A below-threshold movement uses ordinary discrete integration.
- `swept_radius`: actual radius of the native Bullet CCD sphere proxy about
  the body COM. Must be at least configured minimum extent and fit within
  the primitive's inscribed COM sphere (sphere/capsule radius or smallest
  box half extent). No auto-selected radius or implicit magic default.

`PhysicsConfig.ccd_allowed_penetration` is explicit world-local native CCD
tolerance in metres, zero default, nonnegative and strictly smaller than
every enabled proxy radius. This Bullet CCD is a **translated sphere proxy**
even on box/capsule bodies; unlike the public oriented primitive sweep
query, it does not promise exact full-shape, rotating, arbitrary mesh, or
moving-versus-moving continuous geometry. Dynamic hull/compound CCD is
unsupported until it can be authored with a justified geometric contract.
Static/kinematic bodies and sensor movers cannot carry CCD. Solid movers
respect the actual native masks, linked collision policy and non-response
sensor targets.

```lua
return {
  ["physics.ccd3d"] = {motion_threshold=.1, swept_radius=.15},
  ["physics.body3d"] = {motion=2, mass=2, group=1, mask=1},
  ["physics.collider3d"] = {shape=2, ["dimensions.x"]=.15},
  ["physics.velocity3d"] = {["linear.x"]=120},
  transform = {["position.x"]=-1}
}
```

The CCD component is owned by the shared schema/ECSDB registry, not a
second Lua serializer or cached native save value. Adding its binding
changes the registry signature: decode legacy streams with the old
registry and explicitly re-encode in the new one; absence remains
disabled. Before native mutation, validate the sparse CCD rows together
with their real body and collider. Apply sparse properties in the
existing body synchronization and disable native fields when the
component is removed, with no widened per-body core row or duplicated
numeric state. Unchanged native scalars do not get rewritten; native
slot retirement clears its CCD state. `PhysicsStats.ccd_bodies` reports
only the committed successful tick. A backend without `physics_ccd`
rejects the authored swept-sphere policy rather than silently pretending to support it.

Bullet creates internal predictive contact manifolds for this CCD
algorithm. They are not touching-contact events: use the actual native
predictive manifold identities to exclude them from internal triangle
edge adjustment, then release them after the native solve before raw
contact queries or any later body retirement. The optional native index
scratch needed only when edge smoothing and CCD coexist is bounded by
body capacity and allocated once, not a solver-loop allocation.

Native source: [Bullet 3.24 CCD and motion clamping](https://github.com/bulletphysics/bullet3/blob/3.24/src/BulletDynamics/Dynamics/btDiscreteDynamicsWorld.cpp),
[native convex sweep](https://github.com/bulletphysics/bullet3/blob/3.24/src/BulletCollision/CollisionDispatch/btCollisionWorld.cpp).
Test fixture crosses a thin solid wall in discrete mode (x=+1.00000),
while CCD clamps the same initial speed/shape to x=-.20000. A triangle
surface with native edge smoothing also clamps to x=-.15000 and can be
retired safely after the predictive solve. Mutating threshold/radius,
removing authored CCD, recycled slot, sensor and filter behavior, invalid
schema and native failure are tested along with real sweep targets,
orientations, curved edge, compound gap, stale generations and native
query independence.

The actual independent scheduler example can opt in selected falling
spheres and verify native sweep targets:

```sh
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 180 --ccd-stride 10 --ccd-threshold-mm 50 --ccd-radius-mm 400 --contact-events --contact-release-mm 1 --sweep-probes 1000 --profile-solver
```

The example verifies all dynamic local poses/velocities, real active pairs,
expected CCD count, then actual nearest sweep identity/fraction/target
point for every requested probe. It reports isolated CPU solver/adapter
timings and cold/warm native query timings, not GPU or game FPS.

### Authored full-shape linear cast CCD (ABI 15)

A separate sparse marker, physics.ccd_linear_cast3d (ids.ccd_linear_cast,
ccd_linear_cast_schema()), explicitly selects native full-shape linear
translation. It is not a replacement for the Bullet metre-valued Ccd3D
component. The marker requires the same actual 3D body and transitive
collider/velocity/Transform. The two policies are mutually exclusive on one
entity. A backend must advertise physics_ccd_linear_cast and implement
configure_linear_cast; a world must author PhysicsConfig::linear_cast
with a positive threshold fraction and a penetration fraction from zero to
one (both zero disables the world feature). Jolt's actual inner radius is
the sphere/capsule radius or smallest box half extent. Threshold is a
fraction of that radius per fixed step; allowed penetration is the authored
fraction capped by native ordinary solver penetration slop (Jolt 5.7.0
default 0.02 m). It is not ccd_allowed_penetration from Bullet.

```lua
return {
  ["physics.ccd_linear_cast3d"] = {},
  ["physics.body3d"] = {motion=2, mass=2, group=1, mask=1},
  ["physics.collider3d"] = {shape=2, ["dimensions.x"]=.15},
  ["physics.velocity3d"] = {["linear.x"]=120},
  transform = {["position.x"]=-1}
}
```

Jolt supports actual dynamic solid primitive sources, including box and
capsule full-shape geometry, and actual admitted native solid targets
(including compound and CCW triangle mesh). The initial source capability
does not include hull/compound sources, static/kinematic sources or
sensors. Linear cast is not an exact rotational sweep or a guarantee for
every possible movement/target combination. Native relative CCD on
two translating dynamic bodies, sensor and bilateral layer filters, and
linked-pair exclusion are verified. No synthetic public contact impulse,
swept sensor or fake velocity clamp is published. If solver results exceed
the authored operating limits, the native world faults and the ECS/loads
are not committed.

The shared Schema/ECSDB registry owns the marker as zero-size presence,
not a new numeric duplicate. Adding a binding changes the signature; old
registries preserve old bytes, explicit migration retains old proxy
values and absence of the new tag. Legacy formats are never interpreted
as native linear cast. A canonical snapshot restores the marker in a
separate candidate world and actual native simulation. The caller must
include the actual world policy in its content compatibility signature.
The common slot tracks only a one-byte derived CCD mode; enable/disable
native quality in place and configure only on tag addition/replacement.
Current active-burst example and measured limitations: [Jolt guide](physics-jolt.md#native-full-shape-linear-cast-ccd-abi-15).

## Independent ECS constraints (introduced in ABI 4)

`Constraint3D` is a sparse, ordinary authored component. It requires the
native sparse `ConstraintBodies3D` relation on the same entity, **not** a body
or a scene Transform. `constraint_schema()` provides the same typed physical
parameters for ECSDB, Lua and canonical wire values. It has no valid implicit
kind/default; authors must provide actual kind and frame values. The native
relationship stores two exact world-local generation-qualified body handles.
There is deliberately no reflection of those local IDs, pointer bytes or
backend slots. The external document/network owner must resolve stable
identities into this world before stepping; a general portable entity relation
codec is not yet implemented. The integration test authors a real joint from
LuaJIT via ECSDB, encodes identical canonical parameters before and after
binding the local relation, and runs an actual Bullet constraint. A restored
portable component requires a fresh native relationship binding; it cannot
silently inherit a local handle from a save or peer.

- `ConstraintKind3D::point`: keeps the two local anchor positions together,
  allows relative rotation; both local frame rotations must be identity so
  nonidentity unused data cannot silently be accepted.
- `ConstraintKind3D::fixed`: matches both anchor positions and local frame
  rotations. Frames are normalized through the same pose validation as
  bodies before the backend. Both kinds use SI local coordinates on unscaled
  root bodies. At least one endpoint must be dynamic. No hidden breaking
  threshold, motor, limit or damage behavior is claimed.
- `collide_connected`: explicit boolean. The real Bullet backend uses its
  linked collision policy and invalidates **only** the affected cached
  broadphase pair when that policy changes, avoiding stale cached contact
  manifolds when collision is turned off. Multiple constraints may disable
  the same pair; removing just one does not override the remaining policy.
  Removing a joint wakes its dynamic endpoints so gravity/support changes
  take effect even if the body was sleeping.

To enable, set `PhysicsConfig.max_constraints` (active joint budget) and a
positive finite `max_constraint_anchor` (magnitude in metres). With budget
zero, no joint arrays/backend joint table are allocated and authored joints
are explicitly rejected as unsupported rather than silently ignored. The
solver advertises `physics_constraints` iff both versioned callbacks are
present; ABI 3–15 tables do not match the current ABI 16. Every actual constraint sparse row
is preflighted for explicit parameters, relation presence, nonzero distinct
in-world indices, finite anchors and frames, and live endpoint motion. If an
exact endpoint generation or its body component disappears, the relation
becomes inactive, the old native joint retires and the ECS owner retains the
authored component. The generation must never be rebound by index. Restore
an exact same-generation body or explicitly bind a different generation to
reactivate the constraint. Empty, self, impossible-index, incompatible and
malformed relations or active-capacity overflow reject before backend side
effects. `PhysicsStats.constraints`, `constraint_capacity` and
`orphaned_constraints` expose the synchronized current counts (on a faulted world, use them only
as diagnostic counters, not a committed live joint inventory).

The core keeps bounded active joint snapshots and sparse row pointers plus
free joint slots only when enabled; sorted incremental merge retains unchanged
joints, retires those with changed parameters, endpoints, or destroyed/replaced
body objects before body removal, then re-adds after body synchronization.
No per-ordinary-body relationship storage or hot core allocation. A normal
pose edit does not rebuild a joint. On partial backend add/retirement failure,
world faults and ECS/queued loads remain uncommitted. Backend destruction
always removes every actual constraint before either endpoint, even after a
fault. No hidden automatic deletion of authoring data or partial outcome.
Schedule Fixed declares Read to `ids.constraint`, `ids.constraint2d` and `ids.constraint_bodies`
in addition to existing body reads and pose/velocity/load writes, including
when there are no joints.

Native example (all authored local anchor values explicit):

```cpp
veingine::ecs::EcsEntity link{};
veingine::physics::Constraint3D constraint{};
constraint.kind=veingine::physics::ConstraintKind3D::fixed;
constraint.anchor_a={1,0,0};
constraint.collide_connected=false;
const veingine::physics::ConstraintBodies3D endpoints{body_a,body_b};
// Check each status and only step once the full composition is bound.
veingine::ecs::ecs_spawn(world,{&ids.constraint,1},&link);
veingine::ecs::ecs_set(world,link,ids.constraint,&constraint);
veingine::ecs::ecs_set(world,link,ids.constraint_bodies,&endpoints);
```

Actual fixed scheduler examples with 1,000 suspended dynamic spheres and
1,000 distinct real constraints against one static support:

```sh
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 180 --joints point
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 180 --joints fixed
```

All authoritative body velocities and positions and every transformed anchor
are checked from ECS after real simulation, not from a decorative scene.

### Solver partition and the heavily jointed workload

Bullet 3.24's default per-island callback searches the sorted constraint list
from its start for each island ([upstream tagged source](https://github.com/bulletphysics/bullet3/blob/3.24/src/BulletDynamics/Dynamics/btDiscreteDynamicsWorld.cpp)).
Many independent constrained dynamic bodies can therefore spend quadratic
work looking up joints. The optional `SolverPartition3D::single_batch_with_constraints`
policy, supported by `physics_single_batch`, requests its existing single solver
batch path when at least one actual joint is present. With no actual joints it
uses ordinary islands, avoiding unnecessary global solving and the empty-list
path in Bullet's unsplit implementation. Default policy remains unchanged;
unsupported/nondefault policies are rejected; there is no automatic heuristic
or hidden body count threshold. The explicit policy can change sleeping/island
scheduling and floating-point order in complex scenes, not a universal speedup
or cross-policy determinism guarantee. Actual point/fixed joints, dynamic
pair momentum, collision policy, detachment and no-joint restoration are tested
in both policies. Example profiling times the actual complete backend step vs
native adapter plus optional consumer, not just draw submission:

```sh
./out/physics-demo/veingine_physics_demo --bodies 10000 --ticks 180 --joints point --profile-solver
./out/physics-demo/veingine_physics_demo --bodies 10000 --ticks 180 --joints point --single-batch --profile-solver
```

This policy uses official Bullet APIs; no vendored solver fork or stripped
collision checks. Results are workload-specific real rigid body tests, not
100,000 units in a full RTS or graphics/network frame rate.

The 2D distance and revolute joints (introduced in ABI 3, current ABI 11) share the same ECS-local `ConstraintBodies` relation and bounded generation-qualified joint cache. `ConstraintBodies3D` remains a source-compatible alias. Do not attach both joint descriptors to a single entity; either world rejects that composition. See [Physics 2D](physics2d.md).

## Actual convex collision mesh (introduced in ABI 5, current ABI 16)

A convex body uses `Collider3D{Shape3D::convex_mesh, {}, margin}` and
the sparse `MeshColliderSource3D` on the same entity. Its typed, portable
`path` (up to 255 bytes plus NUL) and `variant` are described by
`mesh_collider_source_schema()`, the same descriptor used by ECSDB/Lua/canonical
wire data. The source component is independent of the shape kind and shared by convex
and static triangle geometry. The native `handle` is never encoded. The owner resolves the
exact authored resource and keeps a strong AssetServer reference while
the component uses it. No renderer or GPU asset is required.

- Register (or reuse) the AssetServer CPU `mesh_source_loader(true)` type for
  OBJ/native mesh, then supply `PhysicsConfig::mesh_colliders` with that server,
  exact type, explicit maximum distinct active shapes and maximum source
  vertices per shape. Zero shapes disables the feature and allocates no
  per-body mesh cache. A backend advertises `physics_convex_mesh` for
  outward-margin support or `physics_convex_mesh_zero_margin` for exact
  zero-margin hulls, with the current ABI 16 shared mesh callback.
- Collision geometry is the convex hull of all local source positions
  (in metres). Both CPU vertex layouts are supported; indices and render
  attributes do not affect a convex hull. One frame only. This shape is not a
  concave triangle collider, compound shape, or animated/skinned collision
  surface. Margin expands the hull outside its vertices; it is a physical
  authoring parameter, not a hidden default. A zero-margin-only backend
  rejects positive margin before any native mutation.
- Source must be ready, exact owner/type/generation/path/variant, and have
  a nonzero published revision. Initial loading/unresolved/stale references,
  arbitrary paths, mismatched key, foreign type/handle, excessive source points,
  nonfinite or degenerate/coplanar geometry, out-of-bounds vertices/margin
  and distinct shape budget overflow fail before solver mutation. Primitive
  bodies cannot silently retain an unused source. Geometry validation uses
  linear passes to establish finite extents and a nondegenerate tetrahedron
  under the configured minimum extent.
- Two bounded hash-indexed shape working sets resolve exact asset revision
  and margin, not string-based asset lookup. The native core has no retained
  asset payload pointers. It validates each new unique shape once, not once
  per body. Existing revision geometry is reused across ticks. AssetServer
  remains the sole CPU resource owner. Bullet builds and optimizes one actual
  convex hull per native shape slot, shares it among referencing bodies and convex compound children,
  and deletes it when the last native reference is removed. Native solver
  geometry never borrows the source allocation after the callback returns.
- Successful asset publication changes revision and replaces affected shapes
  and bodies at the next successful fixed step. A pending/failed reload
  preserves the previous ready geometry; a newly published but invalid
  collision source rejects the tick without a partial solve. Removing the
  final source reference invalidates its handle; an existing native copy
  remains safe, but the next step refuses the unresolved component. Exact
  generation rebind is explicit. Constraints retire before affected
  bodies and recreate after synchronization. No automatic reload or fallback
  to a box. No mutation of the AssetServer while physics is stepping.
- The scheduler must declare `ids.mesh_source` Read and run on the same
  owner thread as the AssetServer; the source server outlives PhysicsWorld.
  Restore the portable fields, resolve the resource locally before stepping.

Example: actual AssetServer-loaded diamond prism bodies, contacts,
fixed-schedule transform/velocity checks and shared shape telemetry:

```sh
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 600 --mesh-shapes 1 --profile-solver --contact-events
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 600 --mesh-shapes 1000 --profile-solver --contact-events
```

The example intentionally varies the number of exact source variants with
identical geometry; shared versus distinct is a source/shape reuse comparison,
not equivalent optimizations of arbitrary different art. All actual transformed
local support vertices are checked against the floor after the dynamic bodies
settle, including bodies which legitimately settled on a different face.

## Actual static concave triangle collision mesh (ABI 6)

Use `Collider3D{Shape3D::triangle_mesh, {}, margin}` with the **same**
`MeshColliderSource3D` and schema/AssetServer type above, and a static body
(zero mass, zero authored velocity, root unit-scale Transform). Neither
dynamic nor kinematic concave bodies are supported in this slice; invalid
compositions fail before backend mutation. No convexification, no AABB
fallback, no dedicated duplicate CPU loader. Explicit
`PhysicsConfig::mesh_colliders.max_triangles` enables concave collision and
bounds triangles per source. Max vertices and shared max_shapes also apply.
The ABI 6–introduced shared `add_mesh` callback advertises convex and/or triangle
capabilities separately; key includes shape kind, exact asset generation,
published revision and margin. Same source can be used by both kinds, but
native geometry is correctly distinct. Mesh shape stats count both kinds.

Indexed CPU meshes retain their vertex/index topology; nonindexed meshes
interpret each consecutive triplet as an actual triangle. Require complete
triplets, finite bounded local vertices and in-range indices, nondegenerate
triangles with at least the configured minimum altitude, and a normal that
is representable by the float backend. Animated meshes are not accepted.
Unused vertices still count against source limits. The compressed Bullet
BVH has a finite leaf index range; a larger configured budget is rejected
when creating the native world. Mesh shape owns the compact native XYZ
and index arrays, one BVH and interface per exact shared shape, and optional
edge adjacency. Owner destroys BVH before its interface and arrays. Source
memory never escapes the callback; pending/failed reload preserves the
previous ready revision, successful reload replaces affected bodies and
retired joints, and an incompatible published source rejects preflight.
A missing/released source is rejected even though old native geometry still
owns safe copied data.

### Explicit front-face triangle surfaces (ABI 13)

The legacy `TriangleSurface3D::two_sided` default preserves the Bullet
contract (including existing margin and optional seam policy). Jolt advertises
a separate `physics_triangle_front_faces` capability. To select it, set
`mesh_colliders.triangle_surface = TriangleSurface3D::front_faces`,
positive vertex/triangle/shape capacities and **zero** outward margin,
edge distance and weld distance. CCW winding determines the solid side of
simulation, ray, sweep, volume and sensor intersections. Selecting an
unsupported policy rejects world creation or authored body preflight; it
does not silently switch direction, add reversed triangles or round corners.
Jolt uses the native 21-bit/axis compressed triangle BVH; exact authored
positions are welded only at equality for seams, never across gaps, and
every native decompressed triangle must satisfy the same minimum-altitude /
float-normal validation as the authored geometry. Native quantization can
therefore reject a source that is otherwise valid for Bullet. See the
[Jolt backend guide](physics-jolt.md#asset-owned-static-triangle-surfaces).
V193 preserves the native enhanced edge collector while reducing only
redundant exact coplanar sphere/mesh contacts with a proven native face
witness; [limits and measured regression](physics-jolt.md#spheremesh-native-face-witness-reduction-v193).

### Geometry edits and sleeping contact support

Actual testing found native solvers can leave a sleeping sphere suspended after
its static support was removed/rebuilt. Both Bullet and Jolt query the
edited body's old/new broadphase bounds and activates only sleeping dynamic,
filter/relationship-compatible candidates. No full-world traversal per edit,
no artificial velocity, no query during initial population, unchanged ticks,
or backend destruction. This also covers primitive support removal and
authored transform edits; real falling-body tests verify the generic fix.

### Explicit internal edge policy

Raw triangle collision has a real artifact on tessellated planar surfaces:
diagonal contact normals at internal edges can push bodies sideways. Positive
`triangle_edge_distance` and `triangle_weld_distance` (metres) enable a
world-local, separately advertised `physics_triangle_edges` capability; both
zero select raw Bullet triangles. Weld distance must not exceed the authored
minimum extent. Edge adjacency is built once on the owned native shape via
Bullet's official [internal edge utility](https://github.com/bulletphysics/bullet3/blob/3.24/src/BulletCollision/CollisionDispatch/btInternalEdgeUtility.cpp).
It uses the explicit weld/distance thresholds, native angular epsilon/default
edge-angle policy, and a degeneracy threshold derived from minimum extent.
The native world applies that utility before solving its actual manifolds,
not by installing a global contact callback or forking the solver. Ordinary
non-mesh worlds keep the original Bullet world and no extra manifold scan.
Authored triangle winding should face the intended surface; standard raw
collision works on both sides, the utility's ordinary front-facing policy
is used for general edge normals.

Corrected planar sphere contacts require actual support on that finite
triangle or a real coplanar neighbour found using the existing BVH; if
the projection falls outside the mesh, the original boundary contact is
preserved. The support point and signed depth are recomputed from the
actual sphere radius and triangle plane. Bullet's
[SphereTriangleDetector](https://github.com/bulletphysics/bullet3/blob/3.24/src/BulletCollision/CollisionDispatch/SphereTriangleDetector.cpp)
uses the actual plane and the sphere radius (not the triangle margin);
the correction preserves those native face semantics rather than inflating
a sphere only at seams. Actual concave openings and slope normals remain.
For general convex contacts use the native edge adjustment, discard only
redundant corrected coplanar rows when a true deeper face contact exists,
and keep isolated contacts and nonplanar creases. Coincident sphere contact
rows are merged at float roundoff tolerance with stable deepest retention.
Stale friction basis/impulses are reconciled on changed normals. The
correction is not a general remeshing, mesh welding operation, dynamic
concave solver, or guarantee that arbitrary nonmanifold art has no artifacts.

Actual fixed scheduler examples using indexed static ground with an explicit
edge policy and real sphere-floor contacts (same total floor area, varying
triangle count), actual all-body height/velocity and lateral drift validation:

```sh
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 600 --triangle-grid 1 --profile-solver --contact-events
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 600 --triangle-grid 256 --profile-solver --contact-events
```

Actual tests also prove a U-shaped opening with falling sphere and real
surface contacts, indexed and OBJ triplets, margin semantics, a real slope,
static-only rejection, exact source replacement/sharing, actual constraints
and ECSDB/Lua typed source authoring. Performance is CPU workload-specific,
not a graphics FPS or full-scale RTS benchmark.

## Actual compound shapes (introduced in ABI 7)

A real composite rigid body is authored as an ECS root with
`RigidBody3D` + `Collider3D{Shape3D::compound, {}, 0}`, a unit-scale
root Transform, and zero or more ordinary scene entities; only entities
with the zero-size sparse `physics.compound_child3d` marker contribute
collision geometry. The root must have **at least one active child**.
Each marked child requires a local scene Transform, actual scene Parent
pointing to the root (exact generation) and its independently authored
Collider3D. A child is **not** a RigidBody or an independent solver island.
The root is the entity returned by rays, raw contacts and contact lifecycle
events. The child uses the root's mass, collision group/mask and body settings.

```cpp
// Root has a registered body and valid root Transform.
const veingine::physics::Collider3D compound{
    veingine::physics::Shape3D::compound, {}, 0};
veingine::ecs::ecs_set(ecs, root, ids.collider, &compound);

veingine::ecs::EcsEntity child{};
veingine::ecs::ecs_spawn(ecs, {&ids.compound_child, 1}, &child);
const veingine::scene::Parent parent{root};
const veingine::scene::Transform local{{2, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};
const veingine::physics::Collider3D box{
    veingine::physics::Shape3D::box, {.5f, .4f, .3f}, .01f};
veingine::ecs::ecs_set(ecs, child, scene_ids.parent, &parent);
veingine::ecs::ecs_set(ecs, child, scene_ids.local, &local);
veingine::ecs::ecs_set(ecs, child, ids.collider, &box);
// Check every ECS status; author other children independently.
```

- Explicit `PhysicsConfig::compounds` bounds roots, total active children
  and children per root. All zero disables the feature and allocates no
  compound workspace/side table; the backend must advertise
  `physics_compound` and implement ABI 10 `add_compound`.
- Box, sphere, Y capsule and AssetServer convex hull children are actual
  native shapes with normalized local rotation and translation, no AABB
  substitution or dummy body. The configured maximum extent bounds the
  conservative sum of child center distance plus primitive/mesh radius.
  No child scaling; use authored extents/vertices. Nested compound children
  and concave triangle children are rejected; an ordinary standalone static
  triangle mesh may collide with a compound.
- `MeshColliderSource3D` requires Collider3D, not RigidBody3D; it can be
  used on real marked children without implicitly creating a body. The
  same exact asset generation/revision/margin shape pool supplies convex
  children and independent rigid bodies. Each actual native reference is
  acquired/released, including partial native add failure; no retained
  AssetServer pointer. The distinct shape budget can exceed body count
  only within the configured compound-child budget.
- Sparse tagged children are collected into bounded staged data, grouped
  by exact parent generation with a hash index and linear counting scatter.
  Only compact indices within an individual parent are sorted by entity;
  arbitrary sparse order does not rebuild unchanged bodies. Core allocates
  once at world creation. Changed local pose, collider, exact mesh revision,
  child membership or parent rebuilds affected roots; joints retire first.
  The native compound owns its primitive shapes and borrows reference-counted
  convex shapes. It destroys the native composite before releasing children.
  Sleeping neighbors in edited support bounds wake as for standalone shapes.
- The authored root position is the center of mass. Bullet uses its standard
  native compound AABB inertia approximation; no child-mass accumulation,
  automatic COM recenter, breakable joints or articulated ragdoll is claimed.
  Jolt uses its SDK compound mass/inertia, translated to the authored local
  root with an OffsetCenterOfMassShape, and permits only zero-margin mesh
  children. Optional ABI 14 prepare/install/discard callbacks stage all
  changed native compounds before retiring any live body or joint. A native
  refusal rejects the tick without consuming ECS loads. Existing shared
  immutable mesh shapes are pinned across last-old-root retirement.
  Parent disappearance makes a marked child physically inactive, never
  accidentally reattaching it to a reused entity index. Scene hierarchy
  consumers still need the caller to remove/reparent stale scene children.
  A live noncompound body parent, self/nested parent, invalid local pose,
  empty root or exceeded budgets rejects the tick before mutation.
- Schema/ECSDB/Lua uses the same marker, Collider3D, Transform and typed
  mesh path descriptors. Native Parent entity/AssetHandle are resolved
  world-local relationships, not portable fields. Author the relation and
  resolve resource before tick. The scheduler declares Read for
  `ids.compound_child` and existing scene parent/mesh source; local Transform
  is already declared Write for dynamic body synchronization.

Real scheduled examples (root/child counts, all-body settling checks,
actual floor contacts and shared shape telemetry):

```sh
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 600 --compound-children 2 --profile-solver --contact-events
./out/physics-demo/veingine_physics_demo --bodies 1000 --ticks 600 --compound-children 2 --compound-mesh --compound-gap-mm 3500 --profile-solver --contact-events
```

The example's `--compound-gap-mm` controls fixture center spacing beyond
child-count times local child spacing (default 1500 for primitive children,
3500 for the convex fixture), not a change to the physics engine. The
convex test validates the actual transformed support vertices minus each
child's authored margin against the floor with the same 0.05 m tolerance
as the original single-hull example. At 1000 convex compound roots with
1500 mm extra spacing the actual native solver left at least one root beyond this
tolerance even after 1000 ticks (surface y=-0.050217 m). The wider 3500 mm
fixture passed; do not interpret that as a solver correction or a guarantee
for densely interacting convex bodies. The engine does not teleport or
clamp those shapes to the ground.

This is a verified first 3D backend, not the finished physics engine.
The independently versioned 2D ABI 11 uses the same bounded parent-index/counting-scatter/sorted-child/cache owner implementation and common compound configuration, but true native Box2D fixtures and planar COM semantics. There is no 3D backend ABI or layout change. See [Physics 2D](physics2d.md).

Follow-up: other constraint types, articulated mechanisms, nested/static
triangle compound semantics if required, additional rotating/multi-hit or
asset-shaped queries, advanced CCD beyond the documented native policies, additional
2D geometry/joints/opt-in native continuous motion, native OS coverage and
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

### Typed authored collider asset sources

`veingine/physics/asset_sources.hpp` provides cold-path preparation and
binding for the existing reflected `MeshColliderSource3D` and
`ChainColliderSource2D` components. Build a consumer-local kind catalog using
the real CPU loader tag/context and pass the exact AssetTypeId configured on
the target physics world. `collider_source_request` resolves the source path
and variant through its actual schema; after AssetServer publishes the data,
`collider_source_bind` validates the lease and writes only the source's native
handle. Commit the source component and keep the strong lease alive until all
borrowers are finished. A failed or pending bind leaves the component unchanged.
Neither source helper releases an older borrowed handle automatically. This is
not a per-body lookup; the physics shape cache and reload semantics are
unchanged. Both a native Bullet convex mesh and a Box2D chain can be prepared
from disk or a mounted VNGPCK in independently configured worlds. No asset
parsing or path inference is introduced in the solver.

The source adapter now also uses the shared native-value overload of the
schema reference resolver: the chosen field is verified against the actual
source schema and read from its native offset. This replaces separate path
extraction, while retaining the whole-source invariant checks and all prior
Bullet/Box2D behavior.


### Shared physical event ordering (V258)

Both 2D and 3D histories store canonical unique generation-qualified
pairs and publish Begin/Persist/End by merging two sorted snapshots.
The commit path first detects already sorted pairs exactly, uses a
single comparison sort for small snapshots, and otherwise partitions
in-place by the full first entity key (index and generation), followed
by the full second key inside each equal-first-key run. No extra
resident row array or change to the ABI, capacity, native witness
policy, pair deduplication or positive-separation existing-only rule.
The `--interleave-lanes` physics2d demo exercises real unordered capture
without changing geometry; arranged native traces were already sorted.
See PROGRESS and validation for the exact measured comparison.
