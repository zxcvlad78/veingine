# Physics 2D — actual optional Box2D backend

The physics module has a separate planar rigid-body contract and an actual
Box2D **2.4.x** backend. It is not a constrained Bullet 3D scene, a hand-written
AABB collision substitute, or automatically enabled in Veinbash. The native
dependency is independently selectable; default engine/game configuration
remains unchanged. The versioned in-process `Backend2D` table permits a
different real 2D solver. This version does not claim support for Box2D 3.x's
different C API.

## Build and run

Install development files for the compatible **2.4.x** Box2D version through the
platform's package manager. Nothing is downloaded by CMake. Two independent
backends can be explicitly selected; Linux CPU presets:

```sh
cmake --preset physics2d
cmake --build --preset physics2d
ctest --preset physics2d -N
ctest --preset physics2d

cmake --preset physics2d-san
cmake --build --preset physics2d-san
ctest --preset physics2d-san -N
ctest --preset physics2d-san

cmake -S examples/physics2d -B out/physics2d-demo -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/physics2d-demo -j1
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 600 --profile-solver
```

Standalone module (no Bullet dependency):

```sh
cmake -S modules/physics -B out/physics2d-module -G Ninja -DVEINGINE_PHYSICS_BULLET=OFF -DVEINGINE_PHYSICS_BOX2D=ON
cmake --build out/physics2d-module -j1
ctest --test-dir out/physics2d-module -N
ctest --test-dir out/physics2d-module --output-on-failure
```

Aggregate builds pass `-DVEINGINE_PHYSICS=ON -DVEINGINE_PHYSICS_BOX2D=ON`.
Set `VEINGINE_PHYSICS_BULLET=OFF` for the independent 2D-only native library;
enable both for disjoint 2D/3D worlds in one ECS scene. With both native
options OFF the generic contracts still compile; no fake solver is provided.
The owner PC's thermal/test policy applies: CPU-only, bounded parallelism,
explicit CPU test selection, no unattended graphics load.

## Data and authority

Call `scene_register` and `physics_register` **once per ECS scene**, share that
same component mapping with both physical worlds. Registration now contains
12 physical component IDs (plus the 4 scene IDs), so rebuild native integration
against the expanded mapping and size the configured
component capacity accordingly. The actual entities have only the components
they use; a 3D world does not instantiate a 2D solver.

- `physics.body2d`: common `RigidBody` data (the same physical property layout
  and schema field array as the 3D body). A distinct ECS ID selects
  dimensionality. Motion 1 = static, 2 = dynamic, 3 = kinematic. Finite
  mass in kg (positive for dynamic, zero otherwise), friction, restitution,
  linear/angular damping and group/mask. The 2D contract explicitly accepts
  16 category bits; group must be nonzero, mask may be zero. Values outside
  the native 16-bit range reject at authoring/preflight, never truncate.
- `physics.collider2d`: shape 1 = box, dimensions are XY half extents in
  metres; shape 2 = circle, radius in X and Y = 0. No implicit default shape.
  The oriented physical geometry follows the actual scene quaternion around
  positive Z.
- `physics.velocity2d`: XY m/s, scalar angular rad/s; default zero.
  Static poses are ECS inputs and static velocities must be zero.
  Dynamic and kinematic bodies publish the native position/rotation/velocity
  on successful ticks. Kinematic velocity is an explicit command to move the
  body, not an invented dynamic force; it can push dynamic bodies.
- `physics.load2d`: optional sparse one-step central force and impulse in
  XY, scalar torque and angular impulse about the COM. Only nonzero
  dynamic-body loads are legal, all four magnitude limits are explicit
  (zero disables the corresponding channel). Consumed exactly once on a
  successful tick, not silently on validation or backend failure.

Body requires its collider, velocity and existing scene local Transform,
which transitively requires the scene global and Parent. Loads require body.
No duplicate transform, fake body instance, 2D-specific scene graph or
independent serialization format. A 2D body is a unit-scale scene root: XY
metres, rotation quaternion X/Y must be zero and Z/W finite/nonzero together.
Translation Z is a finite **render layer**, not a physical collision axis;
it and scale are not overwritten. Choose camera/projection metres-to-screen
mapping; don't feed pixel coordinates into the native solver.

Both worlds reject *before mutation* an entity carrying both body IDs,
or a 2D body that is also a marked 3D compound collider child. This is
checked by actual ECS queries over conflicting signatures, not by walking
all entities each tick. One owner-controlled world per body set; never run
two worlds on the same dimensional body set. The native slot cache has no
authority to overwrite a removed ECS component; despawn or body removal
retires the exact generation's native body on the next successful tick.

### Lua/ECSDB authoring example

The same owning physics/scene descriptors register with the shared ECSDB:

```lua
return {
  ["physics.body2d"] = {motion=2, mass=2, friction=.7, group=1, mask=1},
  ["physics.collider2d"] = {shape=2, ["dimensions.x"]=.5},
  ["physics.load2d"] = {["impulse.y"]=2},
  transform = {["position.y"]=3, ["position.z"]=9}
}
```

`rigid_body2d_schema`, `collider2d_schema`, `velocity2d_schema`,
`load2d_schema`, and the existing scene transform descriptor describe
actual component bytes. Spawn via the ECSDB draft, encode/decode
canonical bytes and restore without serializing native slots or pointers.
The tested Lua example creates real ECS entities, restores them through the
same canonical codec, applies the stored impulse once, lands on an actual
native floor and returns the restored entity ID from a raycast.

## Fixed-step implementation and queries

`PhysicsConfig2D` gives body capacity, explicit fixed step, native gravity,
velocity/position solver iterations and SI limits. The core validates inputs,
all conflicts and capacities before sync, replaces a native body when its
authored material/mass/collider changes, stages all native outputs and
validates them before any ECS write. Failure before mutation preserves
previous committed native state; native failure faults the world until it is
destroyed/recreated from ECS. No partial pose/velocity/load publication.
Destroy the native world before ECS destruction. No hidden hot-step heap
allocation in the core. 2D and 3D share the exact generational slot hash,
free-list logic, physical material/limit validation, typed dense column
helpers and sparse load-pool rules. Native Box2D owns its separate internal
allocation. Native edit masks distinguish position, angle and velocity
changes, so changing only commanded velocity cannot accidentally reset an
unwrapped native rotation. Static geometry changes wake sleeping dynamic
neighbours from native old/new broad-phase bounds, not a global scan.

Run one exclusive owner-thread system in `Schedule::Phase::Fixed`, followed
by normal scene hierarchy synchronization. Declare Read for `ids.body2d`,
`ids.collider2d`, `scene.parent`, `ids.body` and `ids.compound_child`;
Write for `ids.velocity2d`, `scene.local`, `ids.load2d`. The real examples
run in the existing fixed Loop, including checked-access execution.
`physics2d_raycast` and `physics2d_visit_contacts` are synchronous snapshots
of committed native geometry. The ray returns nearest qualifying fixture's
real generation-qualified ECS entity, world XY position, normal, fraction;
a ray starting inside a fixture follows Box2D 2.4's native semantics
(no initial-inside hit). Collision and ray masks require mutual compatibility.
The contact visitor uses actual native world manifold points with
nonpositive separation, A-to-B normal, and the native stored normal impulse;
it is not a continuous-collision callback or a begin/end lifecycle event.
Visitor may stop early; reentrant step/destroy/query returns busy.

## Native bounds and limitations

For the version-specific native implementation, the intrinsic Box2D
2.4 linear slop is 0.005 m; native polygon skin, restitution threshold,
sleep/continuous-collision policies are the library's own defaults. The
adapter rejects a config whose minimum supported extent is below that slop,
or whose authored maximum velocity times the time step exceeds native
translation/rotation limits (2 m and pi/2 rad per step at standard MKS
scale). The solver itself retains its native large-step/clamping behaviour;
committed pose/velocity still must satisfy configured bounds. Native
mass comes from real fixture density (authored mass / native unit-density
shape mass) and actual shape inertia; no forced unit mass or fake kick.

Current slice: actual circles and oriented boxes, static/dynamic/kinematic
bodies, real collisions/filter groups, impulse/force/torque, closest ray,
raw contact snapshot, ECSDB and fixed schedule. More shapes, multi-fixture
compounds, joints, sensors, explicit CCD policy, contact lifecycle, alternative
native/version-specific backends and Windows/macOS runtime tests remain
future work. No networking/determinism or 100k rendered-game claim.
See [PROGRESS.md](../PROGRESS.md) for measured benchmark cases and failures,
not just headline speeds. Upstream [Box2D 2.4.1 dynamics manual](https://github.com/erincatto/box2d/blob/v2.4.1/docs/dynamics.md),
[overview](https://github.com/erincatto/box2d/blob/v2.4.1/docs/overview.md),
[MIT license](https://github.com/erincatto/box2d/blob/v2.4.1/LICENSE).
