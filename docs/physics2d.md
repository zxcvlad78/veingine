# Physics 2D — actual optional Box2D backend

The physics module has a separate planar rigid-body contract and an actual
Box2D **2.4.x** backend and an optional **3.1.1** backend. Neither is
a constrained Bullet 3D scene, a hand-written AABB collision substitute, or
automatically enabled in Veinbash. Default engine/game configuration remains
unchanged. The versioned in-process `Backend2D` ABI 11 table explicitly
distinguishes legacy iterations from native substeps.

**Backend status:** Box2D 2.4.x (Backend2D ABI 11) implements the
independent planar solver with the full capability set described below. Box2D 3.1.1 supports a smaller [verified set](#optional-box2d-311-backend). Bullet and [Jolt](physics-jolt.md) are separate optional 3D backends; neither
replaces this 2D implementation.

## Contents

- [Build and run](#build-and-run)
- [Optional Box2D 3.1.1 backend](#optional-box2d-311-backend)
  - [Optional shared jobs for Box2D 3.1.1 (V299)](#optional-shared-jobs-for-box2d-311-v299)
- [Data and authority](#data-and-authority)
  - [Lua/ECSDB authoring example](#luaecsdb-authoring-example)
- [Actual multi-fixture compounds and edge geometry (ABI 4)](#actual-multi-fixture-compounds-and-edge-geometry-abi-4)
- [Actual authored convex polygons (introduced in ABI 5)](#actual-authored-convex-polygons-introduced-in-abi-5)
- [Variable-length terrain chain assets (introduced in ABI 6)](#variable-length-terrain-chain-assets-introduced-in-abi-6)
- [Native fixed-orientation convex shape casts (introduced in ABI 7)](#native-fixed-orientation-convex-shape-casts-introduced-in-abi-7)
- [Native fixed-pose overlap-volume queries (ABI 8)](#native-fixed-pose-overlap-volume-queries-abi-8)
- [Native dynamic-body CCD and joints](#native-dynamic-body-ccd-and-joints)
- [Fixed-step implementation and queries](#fixed-step-implementation-and-queries)
  - [Pair lifecycle snapshots](#pair-lifecycle-snapshots)
- [Native bounds and limitations](#native-bounds-and-limitations)

## Optional Box2D 3.1.1 backend

V249 adds an actual ECS backend, not a substitution for the legacy 2.4
solver. The two native SDKs export the same CMake target / header names;
select **one version per build**. CMake does not fetch either SDK.

```sh
cmake -S examples/physics2d -B out/physics2d-v3 -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DVEINGINE_PHYSICS_BOX2D=OFF \
  -DVEINGINE_PHYSICS_BOX2D3=ON -Dbox2d_DIR=/path/to/box2d/lib/cmake/box2d
cmake --build out/physics2d-v3 -j2
ctest --test-dir out/physics2d-v3 --output-on-failure --no-tests=error
./out/physics2d-v3/veingine_physics2d_demo --bodies 100000 --ticks 180 --substeps 4 --profile-solver
./out/physics2d-v3/veingine_physics2d_demo --bodies 100000 --ticks 180 --substeps 4 --sensor-stride 10 --profile-solver
./out/physics2d-v3/veingine_physics2d_demo --bodies 100000 --ticks 180 --substeps 4 --sensor-stride 10 --contact-events --event-digest --profile-solver --jobs-workers 1
```

For the complete engine, additionally use `-DVEINGINE_PHYSICS=ON`.
Installed SDK consumers resolve the exact native version automatically.
Select `box2d3_backend()` from `veingine/physics/box2d3.hpp`.
Set `PhysicsConfig2D::native_substeps` explicitly, with
`velocity_iterations=position_iterations=0`. Legacy iterations are still
required for the 2.4 backend, with native_substeps=0. ABI 9 bumps the
in-process configuration contract; recompile clients/adapters using ABI 8.
No ECS component, schema, asset or network wire format changes.

Implemented capabilities: native box/circle/strict polygon static, kinematic and dynamic
bodies, finite two-sided static/kinematic segments, actual native multi-fixture
compound roots, and one-sided AssetServer chain fixtures; authored mass/inertia, velocity, loads, ray queries,
fixed-orientation convex shape casts and fixed-pose volume queries (V250),
native non-response sensors with final-pose overlaps and shared ECS pair
history (V251), native solid final-pose contact witnesses matched to
stored solver features and shared solid history (V252), native rigid distance
and revolute constraints (V253), native continuous collision (static default and dynamic
bullet opt-in).
The solver defaults to one caller worker. V299 optionally borrows the
host's existing `JobPool` (see below); there is never a separate per-world
thread pool. World creation/destruction synchronizes the process-wide
native registry; independent worlds can step concurrently with separate
budgets, or sequentially through a shared pool. Native radians are represented as
sine/cosine; no unwrapped-angle or identical numerical result promise.
Bounds follow the pinned 3.1.1 native linear slop, default linear-speed cap,
angular cap (pi/4 per fixed step) and coordinate operating limit; no global
length-unit changes or silently mapped iteration counts. This adapter does
not replace the SDK allocator or recovery policy for native allocation failures.
Native 3.1.1 bullet behavior is not identical to 2.4, e.g. continuous impact
can stop a body before the next discrete impulse solve.

All shared 2D fixture capability categories are now exposed by this backend,
subject to the native representability limits below. Unsupported authored
cases fail closed rather than becoming substitute geometry. The shared primitive demo verifies actual final transforms and native
solid contact witnesses, not fictitious contact counts.
See [validation](validation.md) for measured results. Full game scale and
stable 60Hz are not established.

The V250 query adapter uses actual `b2World_CastShape` and
`b2World_OverlapShape`; circle, oriented box and strict convex polygon
**query sources** are supported independently of body-fixture capabilities.
Native 3.1.1 uses zero-radius box/polygon proxies and a distance tolerance
of 0.1 × native linear slop (0.5mm with the SI length scale).
Initial overlaps are skipped by the cast; the volume query reports
native intersecting roots (including its native tolerance). Neither API
creates temporary bodies. Bilateral filters, exact ignored ECS generation,
bounded caller and world result capacities, sorted publication and stale
result rejection use the common engine path. The current native body has
one shape, so there is no per-body query deduplication array; compound
support will need to deduplicate actual native shape hits.
The global visitor stop is tracked across the SDK's three body-type trees.
No fabricated AABB-only verdict.

V251 exposes actual native `b2ShapeDef.isSensor` fixtures, with
`enableSensorEvents` enabled on both sensing shapes and visitors.
`b2Shape_GetSensorOverlaps` returns the SDK's final-pose geometry
snapshot after each step; the native sensor threshold is
10 × FLT_EPSILON metres, **not** the 0.5mm fixed-pose volume tolerance.
Both native filter directions apply. Unlike Box2D 2.4 contact eligibility,
3.1.1 sensors may overlap static/static, static/kinematic and sensor/sensor
pairs. No artificial dynamic-only restriction. Dynamic sensors have
ordinary authored mass, inertia and load semantics, but no contact
response; CCD marker on a sensor fails preflight. There is no swept
sensor event between committed poses.

Only actual sensors own entries in the adaptive dense root-slot list
(uint32, native shape user-data owns its dense index). The list and one
bounded reusable native shape-ID scratch grow on demand, retained until
world destruction. Ordinary bodies have no extra per-body sensor cache.
A short native overlap read is exact, a full read checks the SDK count
and refills only if necessary; destroyed native shape IDs never alias a
new generation. A sensor/sensor pair is emitted once at the lower slot,
then the shared ECS history produces canonical generation-qualified
Begin/Persist/End. Moving a static sensor does not wake sleeping bodies.
The same native sensor filter modes (exclude/include/only) apply to rays,
sweeps and volumes. The engine's history capacity bounds publication,
not the upstream SDK's internal sensor allocation; a capacity failure
faults the world without publishing pose/load/history.

V252 uses public `b2Body_GetContactData` for actual solid native solver
features. The stored manifold's geometry is generated **before** the
step's integration; a positive speculative separation is possible.
For each native contact adjacency, re-evaluate the exact native circle/
box geometry at the committed body transforms using public
`b2CollideCircles`, `b2CollidePolygonAndCircle` or `b2CollidePolygons`.
Only nonpositive final separation points whose native feature ID exists
in the stored solver manifold are published. The point and normal are
the actual native final geometric witness; `normal_impulse` is the
stored native **normalImpulse** scalar from the matched solver feature,
not totalNormalImpulse, a projected impulse vector, or a force inferred
from penetration. Sleeping bodies may retain a cached solver impulse.
A new final feature without a native stored solver feature (including
some first-CCD-frame contacts) is not published until a matching native
feature exists. No fabricated zero impulse or fake immediate event.
This is final geometric contact history, not a native hit callback or
an equivalent v2/v3 event timing promise.

Actual solid dynamic roots are indexed only when a contact history is
configured or the first raw contact visitor is requested. The latter
performs a one-time discovery of existing native roots. Dense slot list
and reusable SDK contact-data scratch are bounded by body capacity in
this single-shape backend; no contact index in dormant worlds. Native
contact adjacency is enumerated per dynamic root, with dynamic/dynamic
pairs visited once. Shared ECS transaction stages and deduplicates
multipoint pairs; contact and overlap budgets remain independent.

V253 uses actual rigid `b2DistanceJointDef` (spring disabled) and
`b2RevoluteJointDef` (local anchors, reference, ordered limits and
optional torque-limited motor). No artificial pose correction. Native
3.1.1 cannot represent unwrapped angular limits: reference must lie
within ±pi and enabled limit bounds within ±0.99pi; a backend admission
outside these ranges fails, rather than silently clamping. The common
ECS config/descriptor preflight remains backend independent; backend
admission failure faults the world without publishing partial poses
or consuming queued loads. The pinned SI minimum rod length is 5mm.

A configured joint budget allocates exactly the native joint-ID slots;
ordinary worlds without constraints allocate no joint slots. Native
body removal requires dependent joint slots retired first. ECS uses
its existing generation-qualified relation/replacement lifecycle.
Native creation wakes linked bodies, and disabling collision uses native
joint filtering. On removal, the SDK collision setter buffers one
endpoint so potential solid contacts are rediscovered; another
suppressing joint still wins. The native v3 sensor query itself ignores
linked-body filters: shared Constraint2D semantics are preserved by
excluding actual native sensor witnesses with a suppressing native
joint on the same pair. A reusable native adjacency scratch grows only
for sensors with overlaps and linked joints; no per-body secondary
registry. This is a filter of authentic geometric witnesses, not a
fabricated sensor or contact.


V254 admits native strict convex polygon bodies through the same shared ECS
schema/cache. `b2ComputeHull` can reorder vertices, weld close vertices
(4 × linear slop), or remove near-collinear ones. The adapter checks count,
actual cyclic CCW vertices and native hull validity before
`b2MakePolygon(..., 0)`; changed authored geometry is rejected rather than
silently simplified. Query source polygons remain independently validated
for native shape-distance proxies. Native zero-radius finite segment
fixtures map actual authored ±half-length endpoints and support both sides;
dynamic zero-area segments are invalid. Static and kinematic segments
may be sensors with actual native overlap geometry. The legacy backend's
native polygon skin and v3 zero-radius surfaces are not numerically
interchangeable.

Native polygon mass is computed by the SDK, but its solver derives COM
inertia by subtracting an origin-based parallel-axis term. Even a positive
float result can be inaccurate for small, off-origin polygons. V254 checks
finite mass, inverse COM inertia and actual authored mass, then compares
the same SDK mass integral on a near-COM translated polygon (no replicated
polygon integral). Reject >1% relative COM inertia error; this is a
backend representability constraint, not an alteration of the ECS shape.
Centered geometries skip the redundant recentering calculation. Native
mass/geometry admission failure faults the common world without partial
ECS pose publication or consuming queued loads. Actual COM velocity is
applied after native fixture creation. Native finite segment/circle and
segment/polygon final manifolds use the corresponding SDK collision
functions and exact stored feature-ID witnesses, including from below.
Existing ray, native shape casts/volumes, sensors, CCD, joints and
generation-safe replacement operate on the actual shape; no fake enclosure.

For the pinned native segment shape cast, the SDK distance target is
max(linear slop, total radius − linear slop) and tolerance is a quarter
linear slop; a .2m circle on a 2m translation path hits at .4025 rather than
an artificially rounded .4 parameter. Volume native tolerance remains
0.1 × slop. The actual engine demo `--edge-floor` requires one genuine
final feature witness per supported fixture and at most its native
multipoint bound; no fabricated second point when a final feature is
unmatched or separated.


V255 exposes the existing ECS CompoundChild2D relation on one actual
native body per root. Each authored circle, box, strict polygon or
finite static/kinematic segment becomes its own native fixture at the
authored local position/rotation. Dynamic compound children require
nonzero area. Native hull fidelity remains exact; no enclosing proxy.
One reusable cold geometry scratch grows with the largest admitted
compound (not all roots); native SDK owns resident shape data. Uniform
density is derived from total actual native fixture area. For more than
one fixture, create without repeated mass updates and invoke the
native aggregate mass update once after admission. Preflight matches
the SDK's reverse fixture-list float accumulation and checks positive
finite inverse COM inertia, mass accuracy, and ≤1% relative error
against native shape integrals translated near aggregate COM. Authored
body origin and actual COM velocity are preserved. Native failed shape
or mass admission destroys the unpublished body before returning.

Existing root ID ownership now encodes the native compound marker in
the same body user-data and exactly checks native generation; one
body's first (last-created) native shape owns its dense sensor/contact
index. No extra per-body fixture or root registry. Native shape
budget is bounded by the configured maximum bodies plus active
compound-child capacity; scratch follows high-water actual native
shape/adjacency counts. The sensor scratch budget also covers stale
fixture IDs retained in the previous native snapshot after the last
compound is destroyed; exact invalid IDs are omitted. Solid contacts visit each native dynamic root
once and retain every real shape-pair feature witness. Dynamic/dynamic
adjacency is visited once, exact native solver impulses retained;
common ECS history deduplicates canonical root pairs. Multi-fixture
native volume and sensor queries share a lazy root-epoch map only
when actual multi-proxy bodies are present; all native sensor shapes
are examined, with joint suppression marked once per sensor root,
and root pairs emitted once. Single-shape scenes need no root map.
Epoch rollover clears the shared dedup map. Actual finite child proxies drive sleeping-body wake-up, casts/rays
retain closest root, native mixed polygon/circle CCD uses actual
fixtures. V256 extends the same native root/shape ownership to terrain chains.


V256 admits actual one-sided native `b2CreateChain` fixtures from the
shared AssetServer ChainData2D source/cache. Native open input includes
the authored previous ghost, all actual vertices and the authored next
ghost; the pinned SDK generates n−3 segment shapes (authored count−1).
Closed input contains exactly the authored vertices, including the
closing edge, and the SDK requires at least four points. A shared
three-vertex loop is valid in Box2D 2.4 but unsupported by this native
3.1.1 representation; native admission rejects rather than padding,
substituting or silently altering the loop. Static/kinematic chains only,
no dynamic zero-area body or chain sensor source. Native chain can be
visited by actual sensors through its native enableSensorEvents flag.

One root body owns the native chain and all cloned directed segment/
ghost geometry; uniform friction/restitution and filters are authored.
Only high-water temporary native points and shape-ID scratch grow,
bounded by configured active segment/source limits. Body user-data
stores the root kind in two bits (primitive/compound/chain) plus the
exact native generation checked slot. Native shape budget includes
root capacity, compound children and chain segments; shared root-epoch
dedup and native adjacency bounds handle actual multi-proxy chains.
Root removal destroys the real chain, no stale asset handles or
resident duplicate geometry. The existing ECS source revision logic,
joint retirement, exact generation binding and staged failure paths
remain authoritative.

Native 3.1.1 ray casts on chain segments are explicitly one-sided,
unlike Box2D 2.4's two-sided native chain rays. Native shape casts
still use two-sided actual segment shape-distance proxies for both SDKs;
volumes and sensors use actual segment geometry, not a filled closed
polygon. One-sided collision and CCD preserve front/back behaviour.
Native final chain/circle and chain/polygon manifolds use the SDK's
actual functions (fresh native simplex cache for polygon; private
stored solver cache is not exposed), and publish only finite
nonpositive final features matching exact stored solved feature IDs.
No synthetic impulse or positive speculative gap. Actual native
segment neighbours/ghosts participate in solver; ghosts themselves
have no collision/query fixture. Native source bounds, polygon
welding/COM and angular representability remain explicit backend
constraints, not cross-major numerical equivalence.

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
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 600 --sensor-stride 10 --contact-events --profile-solver
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 600 --ccd-stride 10 --profile-solver
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 600 --distance-joints --profile-solver
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 600 --compound --contact-events --profile-solver
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 600 --polygon-stride 10 --polygon-reorder --contact-events --profile-solver
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 600 --compound --polygon-stride 1 --polygon-reorder --contact-events --profile-solver
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 600 --chain-floor --contact-events --profile-solver
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 180 --chain-floor --sweep-probes 1000 --profile-solver
./out/physics2d-demo/veingine_physics2d_demo --chain-sweep-benchmark 100000 --sweep-probes 100000
./out/physics2d-demo/veingine_physics2d_demo --diagonal-sweep-benchmark 316 --sweep-probes 128
./out/physics2d-demo/veingine_physics2d_demo --bodies 1000 --ticks 180 --chain-floor --volume-probes 1000
./out/physics2d-demo/veingine_physics2d_demo --volume-benchmark 316 --volume-probes 32
./out/physics2d-demo/veingine_physics2d_demo --chain-volume-benchmark 100000 --volume-probes 128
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

Size ECS component capacity from `scene::scene_component_count + physics::physics_component_count`
(plus application-specific types), not a duplicated numeric literal.
Call `scene_register` and `physics_register` **once per ECS scene**, share that
same component mapping with both physical worlds. Size registration from
the module-owned component counts above rather than repeating the current
number of IDs. The actual entities have only the components
they use; a 3D world does not instantiate a 2D solver.
The same 3D/2D native slot index chooses direct entity indexing
when the exact ECS capacity fits within the existing bounded hash size;
otherwise it retains hash probing and backward-shift deletion. Both
check the complete generational identity; no per-body storage grows.

- `physics.body2d`: common `RigidBody` data (the same physical property layout
  and schema field array as the 3D body). A distinct ECS ID selects
  dimensionality. Motion 1 = static, 2 = dynamic, 3 = kinematic. Finite
  mass in kg (positive for dynamic, zero otherwise), friction, restitution,
  linear/angular damping and group/mask. The 2D contract explicitly accepts
  16 category bits; group must be nonzero, mask may be zero. Values outside
  the native 16-bit range reject at authoring/preflight, never truncate.
- `physics.collider2d`: shape 1 = box, dimensions are XY half extents in
  metres; shape 2 = circle, radius in X and Y = 0. No implicit default shape.
  Shape 3 = native two-sided finite edge, half length in X, Y = 0. Edge lies on local X, has native polygon skin but zero area; only static/kinematic bodies or their fixture children. Shape 4 = compound root, both dimensions zero; actual child fixtures are required. Shape 5 = strictly authored convex polygon, both dimensions zero; actual sparse vertex descriptor required. Shape 6 = asset-owned one-sided terrain chain, both dimensions zero, static or kinematic root only.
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
- `physics.sensor2d`: optional zero-size sparse ECS tag. It marks the
  body's native fixture as a real non-response sensor. Requires the actual
  body2d and transitively its collider/velocity/root Transform, but does
  not supply missing authored body properties or a fictional shape.
  Adding/removing it changes actual native fixture behaviour at the
  next successful fixed step. The ordinary Collider2D layout, property
  schema and portable fields are unchanged. Static, kinematic or dynamic
  sensors use the same material/mass rules. Legacy Box2D 2.4 native
  contact eligibility requires at least one dynamic body; the optional
  Box2D 3.1.1 native sensor query supports all motion-type combinations.
  Collision group/mask applies to overlaps in both versions.

Body requires its collider, velocity and existing scene local Transform,
which transitively requires the scene global and Parent. Loads, sensors and CCD tags require body. A joint requires only the shared relation, not a body.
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
native floor and returns the restored entity ID from a raycast. Adding a trigger
is an ordinary composition, not a separate authoring system:

```lua
return {
  ["physics.sensor2d"] = {},
  ["physics.body2d"] = {motion=1, group=1, mask=1},
  ["physics.collider2d"] = {shape=1, ["dimensions.x"]=.7, ["dimensions.y"]=.2},
  transform = {["position.y"]=2}
}
```

Register `sensor2d_schema()` with the extended database. Old physical fields
and old registry bindings remain byte-compatible. The ECSDB **registry
signature** includes schema composition, so adding a binding changes the
signature and the new decoder explicitly rejects an old registry stream.
For old content, decode with its old binding, spawn, then re-encode in the
extended registry; absent sensor stays absent. Tests verify the old registry
still round-trips the same bytes and actual migrated native behavior, then
restore the new sensor tag and observe real overlap begin/persist/end.

## Actual multi-fixture compounds and edge geometry (ABI 4)

A `physics.compound_child2d` zero-size sparse marker requires the real
`Collider2D` and scene local Transform (which transitively requires Parent
and global transform). It **does not** require a rigid body, velocity,
load, or second native body. Its exact scene Parent is the owning compound
body; local XY position and Z rotation locate the native fixture. Local
Z remains a finite render-layer offset, not a physical collision axis.
Local scale must be one. Nested compounds, self/empty parent, parent with
noncompound body, dual physical dimensions and a dynamic edge fixture are
rejected. Removed parent generations are inactive orphan children, never
rebound by recycled index. A root must have at least one valid active child.
No invented root envelope. Circle uses native local centre; box uses native
locally rotated rectangle; edge uses true finite two-sided segment with
native edge skin. Native contacts, rays and CCD use actual fixtures; a gap
between children remains physically open.

Explicit `PhysicsConfig2D.compounds` (same generic `CompoundConfig` and
zero-disabled semantics as 3D) bounds root count, total active children,
and active children per body. The configured maximum physical extent
bounds distance from authored root origin plus actual conservative fixture
radius. Both 2D and 3D share the existing bounded parent hash index,
counting-scatter/sorted child order, staged/active ownership, and scratch
allocation. Validate each exact parent/root once per staged group (edge motion remains checked where needed), then reuse its existing hash bucket; no repeated string/parent lookup per sibling or extra per-body group data. The actual native compound
capability is `physics2d_compound` (synchronous borrowed
`BackendCompoundChild2D` descriptors); `physics2d_edges` is separate and
required for edge shapes. ABI 3 introduced joints, ABI 4 introduced edges/compounds; ABI 5 introduced polygons, ABI 6 terrain chains, ABI 7 sweeps; ABI 8 added volume queries; ABI 9 adds explicit native substeps to the config; ABI 10 appends optional contact-pair traversal; ABI 11 appends the borrowed pool configuration and optional pre-step admission/release callbacks. The table is version-checked.
Canonical child order and exact authored geometry comparison avoid root
recreation when the sparse pool order changes. Real edit, removal or
reparent retires existing native joints before body/fixture destruction,
then creates the new native fixture set. Old/new support wakes actual
nearby sleeping rigid bodies. If ECS did not edit the quaternion, native
unwrapped rotation is retained across body recreation rather than jumping
by a full turn. All authored capacity/relationship/shape bounds are
preflighted; backend numeric representability or native failures fault the
world and preserve committed ECS pose/velocity/load state.

- **Actual mass and inertia:** dynamic body mass is the authored total kg.
  All its area fixtures share uniform density = total mass / actual sum
  of native shape areas. Fixture mass is not duplicated as per-child
  gameplay data. Create fixtures with zero density, assign actual
  densities, validate native float mass/centre/inertia representability
  (including positive COM inertia and a 1e-4 relative total-mass
  tolerance), then call native ResetMassData once. This avoids
  intermediate inaccurate centres and O(n²) recomputation as fixtures
  are added. Native local centre can differ from authored root origin.
  The scene Transform is the root origin and Velocity2D.linear is native
  **centre-of-mass velocity**, restored after fixture creation. A central
  impulse acts at the actual native COM; angular impulse uses native COM
  inertia. Actual unequal-radius circle example verifies x=.4m COM,
  total5kg, I=3.73125kg*m² and the trajectory of the offset origin.
  Mass is the sum of area fixtures (including any overlap in authored
  fixture volumes), not a geometric union; author nonoverlapping physical
  pieces when union mass is intended. Edges have zero volume and are
  rejected on dynamic roots. Root-level material, group/mask and sensor
  flag apply to all its fixtures; independent per-fixture override and
  chain fixtures inside compound roots are not supported.
- **Committed outputs:** root is the actual query/contact identity; no
  per-fixture ECS body or synthetic child hit. Solid raw points can contain
  several real fixture contacts, while lifecycle is one root pair. With
  multi-fixture sensors/targets, native candidate traversal emits each
  actual overlapping root pair once; a lazy bounded uint32 stamp array
  is allocated only when sensors and multiple fixtures coexist, and
  reused without per-query allocation. One sensor/solid or two sensor
  roots still produce root Begin/Persist/End, not fixture-specific events.
  The existing dense sensor index is maintained on native body ownership.
- **Portable authoring:** add `compound_child2d_schema()` to the same
  ECSDB bindings; the ordinary collider and scene transform layouts and
  original registry records remain byte-compatible. Old registry bytes
  require explicit decode/re-encode migration to the extended registry;
  no invented compound tag. Native local Parent does not serialize.
  Decode and explicitly resolve/bind it to the correct generation of the
  restored root before stepping, as with 3D; missing relation rejects.

Example child:

```lua
return {
  ["physics.compound_child2d"] = {},
  ["physics.collider2d"] = {shape=3, ["dimensions.x"]=.7},
  transform = {["position.x"]=2, ["position.y"]=.2}
}
```

Actual native version-specific sources: [body mass aggregation/fixture insertion](https://github.com/erincatto/box2d/blob/v2.4.1/src/dynamics/b2_body.cpp),
[polygon geometry](https://github.com/erincatto/box2d/blob/v2.4.1/src/collision/b2_polygon_shape.cpp),
[two-sided edge](https://github.com/erincatto/box2d/blob/v2.4.1/include/box2d/b2_edge_shape.h).

## Actual authored convex polygons (introduced in ABI 5)

`Shape2D::polygon` (value 5, dimensions zero) requires an actual
`physics.polygon2d` sparse `Polygon2D` descriptor on the owning planar
body or marked compound fixture child. The descriptor requires the
existing collider but does not automatically add a Body2D, Velocity2D,
scene Parent or other authority. A physically active collider must
explicitly choose polygon shape and provide the payload; mismatched
shape/payload or missing vertices fails before mutation. An ECS-only
authoring prototype is not a native body. Ordinary circle/box/edge and
compound root collider fields remain unchanged.

- The owning portable descriptor is one count plus 8 XY vertices in local
  metres (3–8 actual ordered CCW vertices, Box2D 2.4 native maximum in
  the supported build). All unused slots must be zero; no guessed
  vertices, arbitrary convex hull, silent welding, winding reversal,
  triangulation or box fallback. The shared schema checks count, finite
  points, and strictly positive cyclic orientation of every triple, with
  representable native float cross products and explicit numerical
  margin against cancellation/degenerate area. Configured minimum extent
  bounds all pairwise vertex separations; maximum extent bounds radial
  distance from the local origin. Compound additionally validates its
  actual translated/rotated float vertices in core preflight and the
  existing conservative root radius bound. Tiny features lost in float
  transforms fail rather than collapsing in the native solver.
- Native `b2PolygonShape::Set` receives the actual validated vertices.
  Box2D constructs native normals/centroid; the adapter verifies native
  count and exact cyclic vertex sequence (only the starting index may
  change), so native welding/hull simplification cannot create a
  different geometry. Native ray, contact, actual COM/area/inertia,
  material, filters, sensor and bullet CCD use these actual shapes.
  Polygon fixtures share the existing true native multi-fixture body
  builder, rather than a separate solver or approximate hull proxy.
  Concave geometry must be composed explicitly from valid convex
  pieces; no implicit decomposition.
- `max_polygons` is an explicit budget for physically authored polygon
  records (2D bodies and marked compound children, including orphaned
  children retained as authored data); zero disables this optional
  workspace. Inactive authoring prototypes are not counted. Configured
  cap requires backend capability `physics2d_polygons` and native
  `add_polygon`. Current ABI8 rejects earlier native tables. The compound
  callback borrows the same polygon source only during actual native
  creation. No per-body or per-child vertex array for ordinary shapes:
  an optional source snapshot/cache is allocated only to the explicit
  polygon budget. One bounded generation-qualified hash index is reused
  for committed source comparison and staged native lookup, with no
  sort each fixed tick, no map rebuild when entity order is unchanged,
  and restoration of committed lookup if later preflight rejects.
  Unchanged exact source/local pose uses the existing native geometry
  and skips expensive convex validation. Borrowed ECS vertex pointers
  are cleared on all successful/rejected ticks and compound callbacks.
- Portable schema binding `polygon2d_schema()` adds count and explicit
  `vertices.0.x`, `vertices.0.y` through index 7, no native/pointer
  serialization. Old registry bytes remain exact with old binding,
  explicit decode/re-encode migration to extended registry never
  fabricates a polygon. New vertex data survives Lua authoring,
  ECSDB encode/decode and actual native ray/contact. Compound child
  Parent is a native ECS relation and must explicitly rebind to current
  root generation after decode, as before.

Example actual authored triangle:

```lua
return {
  ["physics.body2d"] = {motion=2, mass=6, group=1, mask=1},
  ["physics.collider2d"] = {shape=5},
  ["physics.polygon2d"] = {
    count=3, ["vertices.1.x"]=2, ["vertices.2.y"]=1
  }
}
```

All omitted numeric fields are schema-zero; actual vertices (0,0), (2,0),
(0,1). Actual native mass 6kg, COM=(2/3,1/3)m and COM inertia 5/3 kg*m²;
central impulse 6 N*s and angular impulse 5/3 N*m*s give real
velocity 1m/s and angular velocity 1rad/s. Source shape edits retire and
recreate attached native joints/fixtures through the same actual
lifecycle. Native source:
[Box2D 2.4.1 polygon construction and mass](https://github.com/erincatto/box2d/blob/v2.4.1/src/collision/b2_polygon_shape.cpp).

## Variable-length terrain chain assets (introduced in ABI 6)

`Shape2D::chain` (value 6) is actual native `b2ChainShape`, not a list of
disconnected edges, area polygons or a bounding box. Root body must be
static/kinematic and solid; zero area means no dynamic mass. No chain fixture
children or chain-as-sensor in this slice. Independent sensors can overlap
the chain and generate a single generation-qualified root pair even if they
touch multiple child edges. Solid contacts are one-sided (front normal to
the **right** of the ordered edge); a top floor goes right to left.
Loop direction is preserved; CCW faces outward, clockwise inward.
Native Box2D 2.4 chain **raycasts are two-sided** (verified from both
directions), unlike the solid response; ghost segments never raycast or
collide. Native overlap reports geometry, not one-sided solid response.

- `assets::ChainData2D` is an immutable AssetServer-owned resource, vertices
  in local metres. Register `assets::chain2d_source_loader(&import_limits)`
  with explicit `ChainImportLimits2D` outliving the server. Format is
  little-endian v1: u32 version=1, u32 kind (open=1/loop=2), u32 point
  count, previous.xy / next.xy (four f32), then count XY f32 vertices.
  Binary size `28+8*count`, exact; no duplicate closing vertex; both ghost
  fields are zero for loops. Open chains explicitly supply two actual
  adjacent ghost points, including normal continuity at chunk borders.
  Encoder validates before writing; decoder owns the actual data in its
  asset arena. A strict monotonic open strip (on X or Y including ghosts)
  has a linear proof of no self-intersection. Other paths get an explicit
  bounded segment-pair topology check at import only. Reject NaN,
  truncated/extra bytes, zero or reversed/overlapping adjacent edges,
  nonadjacent intersections/touches, invalid ghost topology and budgets.
  No fixed vertex array in ECS, no per-tick topology scan.
- Configure `PhysicsConfig2D.chains={server,type,max_chains,max_vertices,
  max_segments}`: max_vertices per shape; max_segments aggregates actual
  native children (loop n / open n−1) across all active chains. Zero
  chains disables workspace. Native float precision/slop and solver bounds
  checked before creation. Native scratch is one reusable vertex buffer
  bounded by both configured per-shape and aggregate limits; signed native
  array/tree byte bounds checked. World retains only sparse entity, exact
  handle, published revision and staging reference; the borrowed asset data
  is cleared on success and failure. Box2D copies into its fixture and owns
  its own native vertices/proxies; native memory is separate from core bytes.
- Author `physics.chain_collider_source2d` path and variant (typed asset
  kind `chain2d`), then resolve the exact local handle via AssetServer and
  retain it while active. No native handle on wire, no automatic path
  fallback. Shared ECSDB and Lua codec; e.g.
  `{["physics.body2d"]={motion=1,group=1,mask=1},
  ["physics.collider2d"]={shape=6},
  ["physics.chain_collider_source2d"]={path="terrain/ridge.chain",variant=7}}`.
  It requires Collider2D but does not automatically create a body.
  A pending or failed reload leaves the last ready revision. Successful
  publication causes native fixture replacement; stale or mismatched
  path/type/variant/generation or a later failed preflight preserves the
  committed native geometry. All joint endpoints retire before body
  replacement. Existing exact-generation sparse map is shared as a
  procedural helper, no sorting, no per-body vertex arrays.
- Native wake-on-edit visits every actual child AABB, not only child
  zero, so a sleeping body on a later segment wakes after support removal.
  Overlap stamp dedup includes any multi-proxy body, not just multi-fixture
  compounds. Backend requires capability `physics2d_chains`, `add_chain`,
  introduced in ABI6. The 3D ABI and existing shape values are unchanged.

Upstream [Box2D 2.4.1 chain shape](https://github.com/erincatto/box2d/blob/v2.4.1/include/box2d/b2_chain_shape.h)
and [native chain implementation](https://github.com/erincatto/box2d/blob/v2.4.1/src/collision/b2_chain_shape.cpp).


## Native fixed-orientation convex shape casts (introduced in ABI 7)

`physics2d_sweep(world, Sweep2D, PhysicsHit2D*, ignore={})` performs
a **linear native Box2D 2.4 GJK shape cast** at committed body poses.
The source is an actual circle, oriented box, or strictly authored
convex polygon (3–8 ordered CCW points), with the same shape construction
as real fixtures. No implied area for edge/chain/compound sources, which
return unsupported. Those geometries are supported as actual **targets**.
The source has fixed angle in radians around +Z, the XY origin moves
from `from` to `to`; no rotating sweep/CCD update.

```cpp
namespace p = veingine::physics;
const p::Sweep2D cast{{p::Shape2D::circle,{0.25f,0}}, {0,3}, {0,-1}, 0, 1, 1};
p::PhysicsHit2D hit{};
const auto result=p::physics2d_sweep(world,cast,&hit,actor);
// Check result.status and hit.hit; actor is optional, exact world-local ID.
```

For a polygon source, set shape kind polygon with zero dimensions and
the `polygon` pointer to a validated actual `Polygon2D` for the
synchronous call. For primitives that pointer must be null; no per-body
cast source storage. The existing polygon author validator, native
vertices and radius convention are shared. Input finite bounds, native
16-bit mutual group/mask and sensor mode enforced, nonrepresentable/zero
translation rejected (the same float direction check protects rays).
`ignore` is an exact current world-local generational body, not an
index-only exclusion; stale handle or stale hit fails closed. Invalid,
unsupported, stale or faulty outputs do not overwrite the caller's
result. A malformed native hit (wrong filter/ignored slot, nonunit or
nonfinite normal, invalid fraction/position) faults the world. The native
callback is optional under `physics2d_sweeps`; Current ABI8 is version/size checked.
3D ABI9 and all component layouts are unchanged.

- **Actual geometry:** native `b2DistanceProxy` for both real cast source
  and exact target fixture child; `b2ShapeCast` yields fraction on the
  full translation, native target witness point and outward normal,
  including the solver's native skin/tolerance rather than exact
  analytic contact in all cases. Closest hit wins; equal fractions use
  lower native slot, and same-slot equal hits have a stable numeric
  point/normal tie break. Circle curved edge hit, true oriented
  rectangle, polygon excluding its bounding-box corner, true compound
  gap and actual edge/chain children verified. Native shape casts against
  chain/edge are **two-sided geometric queries** (like native ray/distance
  queries), not the separate one-sided solid chain solver response.
  Ghost segments have no native proxy and cannot be hit.
- **Initial intersections:** test actual geometry/radii via native
  `b2TestOverlap` at start, skip an initially overlapping **child**;
  later distinct children of the same root remain eligible. No invented
  zero-fraction penetration normal. Native shape-cast tolerance can also
  reject shapes already very close at start. Use separate overlap/contact
  logic for initial penetration. Initial overlap is not an implicit
  ignored whole root; explicit ignore skips all its fixtures.
- **Broad-phase:** pinned 2.4 public headers expose
  `b2World::GetContactManager().m_broadPhase` and per-proxy
  `b2FixtureProxy::childIndex`. Query actual native tree leaves, not
  whole-chain scans for each duplicate fixture callback. Axis-aligned
  and short sweeps use one AABB. Long diagonal sweeps partition their
  translated source AABB into chronological overlapping slice boxes.
  Number of slices is bounded by geometric source thickness and
  sqrt(actual native proxy count), avoiding a fixed scene-specific
  subdivision. Each fixed fat proxy can overlap only a contiguous
  interval of these monotonic boxes; if it overlaps the preceding
  **actually queried** box it was already visited. Deduplicate using
  the native fat AABB and one previous box, no stamp map, scratch pool
  or per-body allocation. Every narrow-phase cast always uses the full
  original translation. When a closest fraction lies within the already
  covered range, later slices cannot supply an earlier geometric hit.
  Bounds are conservative for native skin and float interpolation.
  AABB is only a candidate filter, never the returned hit.
- **Correctness oracle:** 10,000 seeded mixed queries against 100 actual
  native roots (primitive, polygon, edge, compound, sensors and 64-chain
  children), including dynamic/kinematic committed poses, filters and
  ignored slots, compared exact root slot/fraction/point/normal to
  exhaustive native fixture-child casting without any broadphase.
  Actual 4204 hits / 5796 misses / 276 chain hits, 6000 diagonal.
  Query interleaving leaves tested native trajectories/contact histories
  unchanged. Owner-thread synchronous read; native external solver
  allocation/threading limits remain.

Upstream pinned [Box2D 2.4.1 GJK distance and shape cast](https://github.com/erincatto/box2d/blob/v2.4.1/src/collision/b2_distance.cpp),
[broad-phase](https://github.com/erincatto/box2d/blob/v2.4.1/include/box2d/b2_broad_phase.h),
[tree query](https://github.com/erincatto/box2d/blob/v2.4.1/include/box2d/b2_dynamic_tree.h).
Measured targeted performance and full regression commands in PROGRESS.md.


## Native fixed-pose overlap-volume queries (ABI 8)

`physics2d_query_overlap(world, OverlapQuery2D, out, capacity, count,
ignore={})` retrieves unique actual intersecting roots at committed
native poses. This is complementary to sweeps (which skip initial
overlap) and distinct from the fixed-tick sensor/contact histories.
It does not create a physical body, assign mass, change ECS or produce
invented penetration directions.

```cpp
namespace p = veingine::physics;
// Explicit world creation budget: config.max_query_hits=128.
const p::OverlapQuery2D q{{p::Shape2D::circle,{2,0}},{{0,0},0},1,1};
p::PhysicsVolumeHit2D hits[128]{}; // shared PhysicsVolumeHit record
uint32_t count=0;
const auto result=p::physics2d_query_overlap(world,q,hits,128,&count);
// On success, hits[0..count) contains actual roots in ascending ECS index.
```

- Actual circle, oriented box, strict convex 3–8 point polygon sources
  use the same source validator and native fixture builder as the sweep.
  Polygon data borrowed synchronously, null for primitive sources.
  Edge/compound/chain sources are unsupported rather than fabricated
  area volumes; their actual fixture children are valid targets.
  Actual native geometry overlap includes shape radii and native
  tolerance, no invented contact normal/penetration. Closed chain
  interior is empty (not a filled polygon), open ghosts nonphysical,
  chain/edge volume queries geometric/two-sided like native GJK.
- Explicit `PhysicsConfig2D.max_query_hits` (0 disables) bounded by
  max_bodies. Caller capacity and this budget jointly bound hits.
  Allocation is one reusable staged result buffer, only if configured,
  counted in core bytes. Null buffer with zero capacity is permissible
  (success only if no eligible hit). Failure/overflow/stale leaves caller
  bytes and count unchanged, capacity error is recoverable without
  faulting world. Caller owns valid aligned, disjoint count/result
  storage. Native failure/malformed slot/filter/duplicate root faults
  world without partial output. No user callback runs mid-query;
  synchronous owner-thread only. Exact ignored ECS generation and
  sensor mode/mutual masks, same native query policy as sweeps. If a
  capacity error stops enumeration, it is not also a claim that all
  unvisited native roots were live.
- Native actual broadphase proxy/child selection reuses sweep filtering.
  Every positive result must have genuine geometric proof: native
  `b2TestOverlap` or a conservative **strict interior witness** from
  an actual native target distance-proxy vertex. If that point is
  inside the true circle or all true native polygon planes by a
  positive native skin/float margin, the convex volumes intersect;
  every inconclusive case goes through actual native GJK overlap. No
  AABB verdict. Native compound/chain root may have many proxy hits;
  stamp only on actual overlap. Reuse existing sensor overlap stamp
  and epoch when actual multiproxy bodies exist, allocated at fixture
  creation if an enabled volume query needs it, retained for the
  world lifetime. Ordinary single-proxy worlds allocate no stamp.
  Epoch wrap resets the existing stamp array. Stop after all possible
  native roots have been emitted: the unvisited proxies cannot add
  another root. In particular a broad query over one 100k-edge chain
  does not traverse all 100k edges after the first real intersection.
- Native order is spatial. Stage committed root identity/filter, then
  in-place unsigned ECS-index radix sort plus small comparison-sort
  fallback, exact live generation and component validation in sorted
  index order, then publish. At most four recursive byte levels,
  fixed counter arrays on stack; no duplicate result array or new
  per-entity storage. One live generation per index, so ascending
  index uniquely orders all legitimate results. All aligned caller
  result bytes preserved on invalid/unsupported/stale/overflow/fault.
  `PhysicsStats2D.query_capacity` reports configured stage budget;
  external native proxy/stamp memory separate from core bytes.
- Verified native mixed-scene exhaustive differential (20,000
  queries including 10,000 near-boundary actual witness choices),
  identical unique root sets, stamp rollover and interleaving with
  sensor pair snapshots. Real compound gap, later child hit,
  chain seam dedup, loop empty interior, ghost miss, rotated box
  and strict polygon actual geometry, sensors/filters/exact ignored
  root, current vs stale generations and bounded result retries.
  See PROGRESS.md for controlled CPU benchmarks and test counts.

`physics2d_volume_queries` optional ABI8 callback emits actual native
root slots only; the engine owns transactional ECS identity resolution
and bounded publication. Existing pair event streams remain unchanged.
3D ABI9 and all component layouts remain unchanged.


## Native dynamic-body CCD and joints

- `physics.ccd2d` is an optional zero-size sparse tag and requires a real
  dynamic solid body. It maps directly to native Box2D `SetBullet(true)`:
  normal native dynamic/static continuous collision remains unchanged,
  and bullet mode additionally performs dynamic/dynamic continuous collision.
  No invented sphere proxy, threshold or widened collider schema. Removing
  the tag resets the live native flag without recreating a body; a recycled
  body slot never inherits that flag. A sensor, static or kinematic author is
  invalid. A backend without explicit `physics2d_ccd` rejects the tag. A compound dynamic solid body uses the actual native fixtures with the same bullet policy.
  `PhysicsStats2D.ccd_bodies` counts authors at the last successful step.
  CCD does not create swept sensor events. The real thin dynamic wall
  regression compares the same physical trajectory with and without the tag.
- `physics.constraint2d` stores a `Constraint2D` with local XY anchors in
  metres and a true native joint kind: 1 = fixed distance (native distance
  min/max/length equal to the exact authored positive length), 2 = revolute
  hinge (native local anchors and explicit reference angle, radians).
  A hinge optionally has lower/upper angles in radians and an angular
  motor with signed speed rad/s and maximum positive torque N*m. Fields
  irrelevant to the chosen kind or disabled option must be zero; absent
  options are not implicit limits or motor forces. The actual solver uses
  native joint constraint compliance/tolerances, not teleported endpoints.
  The explicit `collide_connected` flag determines native collision
  suppression; multiple suppressing joints retain suppression until all
  relevant links allow collision.
- Both joint dimensions use one ECS-local sparse `ConstraintBodies`
  generation-qualified endpoint relation (`ids.constraint_bodies`); the
  joint entity has no rigid body or collider requirement. A relation with
  zero handles, self-link, two nondynamic bodies, invalid author or dual
  2D/3D joint descriptors rejects preflight. Previously bound missing
  endpoint generations become inactive orphan rows; an index reused by
  another entity cannot silently bind. Valid reauthoring and actual body
  replacement retire old native joints before destruction, then recreate
  the exact link. Native add/remove failures fault the world; on a faulted
  world synchronized counts are diagnostic, not ECS-authoritative.
- Explicit nonzero `max_constraints`, `max_constraint_anchor`,
  `max_constraint_length`, `max_constraint_angle` bound active native joint
  slots and authored physical values. The length must be at least
  `limits.min_extent` (which itself meets Box2D native linear slop).
  Motor speed and torque are additionally bounded by existing physical
  limits. All four joint config fields zero disables their workspace;
  backend capability `physics2d_constraints` required when configured.
  The core shares its bounded sorted joint-cache algorithm with 3D;
  there is no duplicate portable codec or per-body list of joints.
- ECSDB authoring adds `ccd2d_schema()` and `constraint2d_schema()` to
  the same registry. Old binding bytes remain exact; explicit migration
  has no invented CCD or joint. Encode only authored portable fields,
  never native or ECS-local endpoint handles. Restored joint requires
  explicit resolution/binding of endpoint IDs before stepping.

Example portable joint:

```lua
return {
  ["physics.constraint2d"] = {
    kind=2, ["anchor_b.x"]=-1, enable_limit=true,
    lower_angle=-.5, upper_angle=.5, enable_motor=true,
    motor_speed=2, max_motor_torque=20
  }
}
```

Native Box2D 2.4.1 documentation and implementation:
[dynamics](https://github.com/erincatto/box2d/blob/v2.4.1/docs/dynamics.md),
[world CCD/joints](https://github.com/erincatto/box2d/blob/v2.4.1/src/dynamics/b2_world.cpp),
[distance](https://github.com/erincatto/box2d/blob/v2.4.1/include/box2d/b2_distance_joint.h),
[revolute](https://github.com/erincatto/box2d/blob/v2.4.1/include/box2d/b2_revolute_joint.h),
[fixture filter](https://github.com/erincatto/box2d/blob/v2.4.1/src/dynamics/b2_fixture.cpp).

## Fixed-step implementation and queries

`PhysicsConfig2D` gives body capacity, explicit fixed step, native gravity,
velocity/position solver iterations, SI limits, optional `max_contact_pairs`
and `max_overlap_pairs` snapshot budgets (zero disables the corresponding history).
The core validates inputs,
all conflicts and capacities before sync, replaces a native body when its
authored material/mass/collider/sensor membership changes, stages all native outputs and
validates them before any ECS write. Failure before mutation preserves
previous committed native state; native failure faults the world until it is
destroyed/recreated from ECS. No partial pose/velocity/load publication.
Destroy the native world before ECS destruction. No hidden hot-step heap
allocation in the core. 2D and 3D share the exact generational slot hash,
free-list logic, physical material/limit validation, typed dense column
helpers, sparse load-pool rules and the bounded generational pair-history
algorithm. Contact and sensor-overlap histories use distinct buffers;
there is no allocation or per-pair string lookup during a physics step. Native Box2D owns its separate internal
allocation. Native edit masks distinguish position, angle and velocity
changes, so changing only commanded velocity cannot accidentally reset an
unwrapped native rotation. Static geometry changes wake sleeping dynamic
neighbours from native old/new broad-phase bounds, not a global scan.
Non-response sensor edits do not run the extra solid support wake query.

Run one exclusive owner-thread system in `Schedule::Phase::Fixed`, followed
by normal scene hierarchy synchronization. Declare Read for `ids.body2d`,
`ids.collider2d`, `ids.sensor2d`, `ids.ccd2d`, `ids.constraint2d`,
`ids.constraint`, `ids.constraint_bodies`, `scene.parent`, `ids.body`,
`ids.compound_child`, `ids.compound_child2d`, `ids.polygon2d`, `ids.chain_source2d`;
Write for `ids.velocity2d`, `scene.local`, `ids.load2d`. The real examples
run in the existing fixed Loop, including checked-access execution.
`physics2d_raycast` and `physics2d_visit_contacts` are synchronous snapshots
of committed native geometry. The ray returns nearest qualifying fixture's
real generation-qualified ECS entity, world XY position, normal, fraction;
a ray starting inside a fixture follows Box2D 2.4's native semantics
(no initial-inside hit). Collision and ray masks require mutual compatibility.
With `Ray2D::sensors` (SensorRayMode2D), the default `exclude` mode skips
trigger fixtures; `include` includes them; `only` requires a sensor hit.
A selected hit includes the real `sensor` flag. Requesting sensor modes
without the backend capability returns unsupported, not a solid hit.
The contact visitor uses actual **solid** native world manifold points with
nonpositive separation, A-to-B normal, and the native stored normal impulse;
it is not a continuous-collision callback or a begin/end lifecycle event.
`physics2d_visit_overlaps` returns canonical actual sensor pairs with
sensor flags for both endpoints. No fictitious normal, manifold or impulse
is emitted for sensors. Raw visitors/rays reject a despawned or removed-body
generation (stale) rather than returning an invalid ECS target from the last
native snapshot. Visitor may stop early; reentrant step/destroy/query
returns busy. Do not mutate ECS/backend from callbacks.

### Pair lifecycle snapshots

- `physics2d_visit_contact_events` and `physics2d_visit_overlap_events`
  are separate repeatable snapshots of the last successful fixed tick:
  one unordered generation-qualified ECS pair, canonical ordering, phase
  `begin`, `persist` or `end`. The latter may refer to a removed generation.
  A recycled ECS index creates a new generation pair, never a false persist.
  Consume each snapshot once per corresponding `PhysicsStats2D.contact_step` /
  `overlap_step`. Zero history capacity disables its event API; raw contacts
  or raw overlaps still work with the capability.
- Solid pairs come from actual solved nonpositive manifold points. Multiple
  points on a box face count once. In 2D no positive-separation release
  hysteresis is authored in this slice. Sensor pairs come from actual
  native fixture overlap at the final native pose, not contact manifold points.
  Both history captures run after output validation, before Transform,
  Velocity or queued Load commit. If either distinct pair budget is exceeded,
  the solver world faults and neither history commits; no partial event
  snapshot or ECS output escapes. Rejected preflight preserves the previous
  history and native state. The faulted world must be destroyed/recreated.
- Native Box2D 2.4 updates its broad-phase pair graph after solving and
  its sensor `IsTouching` flag may still describe the earlier pose. The
  adapter evaluates actual sensor candidate geometry using Box2D's own
  `b2TestOverlap` at the final transforms. This prevents a one-tick
  entrance/exit delay and still uses native collision eligibility. Native
  sensors have no manifold and never apply a contact response. Pair snapshots
  are not swept sensor events: a very fast object passing entirely through
  a thin sensor between committed poses does not produce a fabricated
  begin/end. That limitation is tested; continuous sensor queries are future work.
- The legacy Box2D 2.4 backend lazily allocates a bounded dense uint32 sensor-slot index
  (4 bytes per configured body when the first sensor is created, retained
  for reuse until world destruction). It visits native contact edges of
  those sensors instead of scanning unrelated solid contacts. Swap removal
  maintains exact slot ownership and sensor/sensor pairs emit only once.
  No sensor index or second native traversal is allocated/executed in a
  scene with no sensors and histories disabled. The core only probes
  per-body sparse sensor membership when the tag pool is nonempty.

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

Current slice: actual circles, oriented boxes, arbitrary valid convex polygons, finite two-sided edges, one-sided asset-owned terrain chains and multi-fixture compounds, static/dynamic/kinematic
bodies, real collisions/filter groups, impulse/force/torque, closest ray,
native fixed-orientation convex shape casts and fixed-pose volume queries, raw solid contact snapshot, real non-response sensor overlap, bounded
contact and overlap begin/persist/end, ECSDB and fixed schedule. Compound chain children, additional joint kinds, alternative
native/version-specific backends and Windows/macOS runtime tests remain
future work. No networking/determinism or 100k rendered-game claim.
See [PROGRESS.md](../PROGRESS.md) for measured benchmark cases and failures,
not just headline speeds. Upstream [Box2D 2.4.1 dynamics manual](https://github.com/erincatto/box2d/blob/v2.4.1/docs/dynamics.md),
[overview](https://github.com/erincatto/box2d/blob/v2.4.1/docs/overview.md),
[native contact update](https://github.com/erincatto/box2d/blob/v2.4.1/src/dynamics/b2_contact.cpp),
[native world step](https://github.com/erincatto/box2d/blob/v2.4.1/src/dynamics/b2_world.cpp),
[MIT license](https://github.com/erincatto/box2d/blob/v2.4.1/LICENSE).


### Pair-only contact history (ABI 10)

Backends may advertise `physics2d_contact_pairs` and supply the synchronous
`contact_pairs` callback alongside the full `contacts` callback. History
captures one genuine final-pose, nonpositive, solved feature per root pair.
The public raw contact visitor still emits all actual feature witnesses.
When the capability is absent, history uses the raw contact traversal.
The Box2D 3 adapter shares native traversal and final geometry with raw
contacts; in multi-fixture worlds, a lazy root epoch map is reused by
contacts, sensor and volume queries. Only after a real stored feature is
found does traversal skip remaining shape witnesses for that root pair.
This is not a full integrity audit of skipped trusted SDK geometry.
The optional table entry adds one pointer; no per-body duplicated storage.


For profiling commit ordering separately from native geometry,
`veingine_physics2d_demo --bodies 100000 --ticks 180 --substeps 4
--edge-floor --polygon-stride 1 --contact-events --event-digest
--interleave-lanes` creates static floors first, then dynamic bodies
column-wise across lanes rather than row-wise. It exercises actual
out-of-order canonical pair keys and validates all final body poses,
raw contacts and ordered history. The option is test-only; no game
or backend config changes.


### Optional shared jobs for Box2D 3.1.1 (V299)

`physics2d_shared_jobs` is a real Box2D3 capability in ABI11. It does not
change body components, persisted schemas or the network format. The
optional `PhysicsConfig2D.job_pool` is a **borrowed runtime pointer**, not
serialized content. Leave it null for the existing single-caller solver.
Legacy Box2D 2.4 rejects a nonnull pool. Configure the existing shared pool
with `JobConfig.async_task_capacity`, and keep the pool wrapper alive and
externally synchronized for the world lifetime. Native participants equal
`worker_count + 1`; the pinned SDK caps at 64 participants, so the adapter
rejects exceeding that cap instead of silently clamping. Both task and
range budgets must be at least `participants + 2` (one separately enqueued
solver task per participant, optionally concurrent native tree and island
split; other range phases finish before the next phase). This is derived
from the pinned SDK task lifecycle, not gameplay tuning. Actual range
splits honor native minimum and configured grain. Zero additional workers
or insufficient async storage rejects opt-in construction.

Before any ECS-to-native reconciliation or load, the shared pool scope is
reserved on the calling thread. Busy returns `PhysicsStatus::busy` with no
native mutation, ECS output write or consumed load. A reopened idle pool
with mismatched configuration/native worker count rejects step admission
instead of silently changing solver semantics. The scope ends on all
admitted step outcomes. The actual solver enqueues multiple barrier tasks;
the caller helps the queue while waiting, rather than trying to run a
synchronous `parallel_for` callback to completion. The native SDK cannot
report callback admission failure after entering the solver, so a broken
admitted invariant fails-stop rather than falling back to a potentially
hanging serial barrier or partial result.

Choose opt-in from actual workload profiling; native worker count is fixed
for a world's lifetime. Small scenes remain faster in serial, and default
configuration is unchanged. No per-world thread pool, no user pressure to
oversubscribe CPU, no automatic Jolt adapter, no engine/game claim of stable
100k at 60Hz. Native measurements and actual ECS traces are in
[validation](validation.md#v299-shared-asynchronous-physics-jobs-28-december-2026).
The standalone `veingine_physics_box2d3_jobs_test` executable has a verified
small default test and explicit `10000 120` or `100000 120 --reverse`
benchmark arguments. Benchmarks include actual loads, body states and
canonical contact history; keep heavy native tests supervised and respect
CPU/thermal limits. Recompile ABI11 C++ clients.

### Shared-pool example and workload profiling (V300)

Use `box2d3_required_job_capacity(additional_workers)` for the pinned SDK
budget. The result is the minimum **both** async task and queue range
capacity; 0 means the configured worker count is unsupported. In the native
example, `--jobs-workers 1` means one helper plus the caller, with four
slots of each kind; no extra per-world thread pool. The option is rejected
by the legacy SDK and query-only special benchmarks. Leave it absent for
single-caller execution. The ordinary and distance-joint scenes both use
this path. The pool must live longer than the physics world.

`--profile-solver` reports p50/p95 native step, adapter (physics step minus
native step), and demo event consumer separately. The fixed-step timer
includes all three; medians of phases need not sum to the median total.
Previously the residual included the demo's history consumers. Timing
buffers and additional timing read exist only in the profiled example;
no per-entity engine instrumentation. The actual 100k lane fixture (100k
supports and 10k sensor overlaps) verifies all final transforms and native
witnesses, event digests and memory; see [validation](validation.md#v300-shared-physics-example-and-phase-profile-28-december-2026).
The 100k whole tick remains well over 16.7ms; choose the worker budget based
on measured workload and do not infer game FPS or native owner-GPU timing.

### Final contact geometry reuse (V301)

The optional native Box2D3 raw and representative contact traversals still
validate actual native shapes, obtain the stored solved contact feature,
re-evaluate final geometry and require a matching nonpositive witness.
During each synchronous traversal, the last actual native geometry/pose on
each side can be reused by its complete shape ID (including native
generation); only immutable data from this traversal, not authored copies
or persistent per-body caches. Each visit starts with empty records; any
native pose edit, destruction, shape recreation or later solve is observed
by a new visit. The raw and pair-only paths use the same implementation.
Two stack records total 344 bytes on the measured Linux x64 build, with no
new retained storage. The existing native solver traversal is not reentrant.

See [validation](validation.md#v301-exact-native-contact-geometry-reuse-28-december-2026)
for independent native witness/lifetime checks, exact dense trace parity
and workload-specific gains/tail regressions. No changed schema, wire,
shape support or numerical tolerances.
