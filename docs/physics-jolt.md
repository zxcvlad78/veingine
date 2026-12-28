# Jolt 3D backend

Jolt is an additional optional native 3D solver, not a replacement for Bullet
or Box2D. Engine-facing implementation uses the same procedural ECS
`PhysicsWorld`, components, validation, fixed step and slot/entity lifecycle.
No Jolt types appear in public headers. Native interface ABI 16 includes
explicit solver resource capacities and optional mesh preparation/discard
callbacks, an explicit static triangle surface policy and optional transactional
compound preparation/install/discard and a separate native linear-cast
quality policy and optional shared JobPool admission. ABI 15 and older backend tables
are rejected rather than misinterpreted. The C ABI for language scripts is
unchanged.

## Verified dependency and build

Use the official [Jolt 5.7.0 release](https://github.com/jrouwe/JoltPhysics/releases/tag/v5.7.0),
MIT license, git commit `cf16769bb0ede9c45d57d06068ff0689e9702f5c`.
This adapter verifies the exact SDK version in compilation and requires
`OBJECT_LAYER_BITS=64`. The two 32-bit engine group/mask fields cannot be
silently truncated to narrower Jolt object layers. CMake does not fetch or
install Jolt automatically. Obtain and build the official source separately;
use its existing package target `Jolt::Jolt`. The source tar.gz from the
immutable tag used for development has SHA-256
`9a0a405f2375dc4bd9f72486c56e1cbc7794c6a62e42fc48fadea45dfc93dacc`.

Example independent CPU Jolt package (use the actual SDK path and an isolated
prefix; no system install required):

```sh
cmake -S /path/to/JoltPhysics-5.7.0/Build -B out/jolt-sdk -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/absolute/jolt-prefix \
  -DOBJECT_LAYER_BITS=64 -DOVERRIDE_CXX_FLAGS=OFF \
  -DINTERPROCEDURAL_OPTIMIZATION=OFF -DCPP_EXCEPTIONS_ENABLED=ON -DCPP_RTTI_ENABLED=ON \
  -DPROFILER_IN_DEBUG_AND_RELEASE=OFF -DPROFILER_IN_DISTRIBUTION=OFF \
  -DJPH_USE_DX12=OFF -DJPH_USE_VK=OFF -DJPH_USE_MTL=OFF -DJPH_USE_CPU_COMPUTE=OFF \
  -DTARGET_UNIT_TESTS=OFF -DTARGET_HELLO_WORLD=OFF -DTARGET_PERFORMANCE_TEST=OFF \
  -DTARGET_SAMPLES=OFF -DTARGET_VIEWER=OFF
cmake --build out/jolt-sdk -j1 --target Jolt
cmake --install out/jolt-sdk

cmake --preset physics-jolt -DJolt_DIR=/absolute/jolt-prefix/lib/cmake/Jolt
cmake --build --preset physics-jolt
ctest --preset physics-jolt -N
ctest --preset physics-jolt
```

The first verification build disabled optional higher x86 SIMD instructions
and kept SSE2, enabled Jolt assertions, and used GCC 14.2. The official SDK
emitted GCC array-bounds warnings in its unused soft-body Optimize code;
the isolated SDK build used `-Wno-error=array-bounds` (warnings remain
visible). Veingine code was built with warnings-as-errors. No external
source modifications or blanket warning suppression in Veingine. For
instrumented tests, use a separately ASan/UBSan-built Jolt package.
The engine does not create/use Jolt's built-in profiling session. V216
restoration initially built this optional SDK profiler with its default ON:
the ordinary aggregate passed99/99, but enabled-profiler ASan/UBSan
aggregate failed11 tests in the SDK's TLS accessor (Profiler.h:219). Both
official unmodified SDK packages were then configured explicitly with the
supported built-in profiler OFF options above; all 99 ordinary and all 99
ASan/UBSan tests passed. No source patches or sanitizer suppression. This
does not certify the profiler-enabled sanitizer configuration or establish
the exact TLS/compiler root cause. Core engine timing/profiling is separate.


To build Bullet, Box2D and Jolt together, configure
`cmake --preset physics -DVEINGINE_PHYSICS_BOX2D=ON -DVEINGINE_PHYSICS_JOLT=ON -DJolt_DIR=...`.
Jolt is OFF by default; existing projects acquire no additional dependency.

## Create a world

Register scene and physical components as in [physics.md](physics.md).
Choose the backend at world creation. No hardcoded game categories or
separate simulation world:

```cpp
#include <veingine/physics/physics.hpp>
#include <veingine/physics/jolt.hpp>

// cfg is the application's already validated PhysicsConfig.
// Capacities below are explicit author-provided native solver budgets.
cfg.solver_resources = {pair_capacity, contact_capacity, scratch_bytes};
auto *world = veingine::physics::physics_create(
    ecs, scene_ids, physics_ids, cfg, veingine::physics::jolt_backend());
```

The `physics_solver_resources` capability requires all three positive
capacities; other backends reject these fields instead of silently ignoring
them. Jolt pair/contact capacities must be at least four (SDK hash-map
minimum) and within SDK limits. Scratch reserves reusable bytes; the SDK
uses its malloc fallback if this is exhausted. It is not a hard process
memory limit. Actual solver allocation is not included in ECS/core bytes.
Independent native worlds may be owned by separate threads. The process
Jolt factory/type registration is shared behind the native static mutex;
initial acquisition failure returns without a world, admitted release or
unlock failure diagnoses and stops before continuing. The last owned
world unregisters types and restores diagnostics; no ownership of an
external live Jolt factory is taken. Do not mix unsynchronized external
SDK-global state changes with this adapter.

The default adapter remains single-threaded, with one conservative
broadphase layer and exact bilateral layer masks. Shared native jobs are
explicitly opt-in; they do not enable a second Jolt worker pool.

Native readback captures the body origin, rotation, linear and angular
velocity under one SDK read lock, not two independent BodyInterface
lookups. A native staged body is readable before broadphase insertion;
a missing body or invalid slot is refused without modifying the output.
The read lock is retained (no unchecked no-lock access).
Native assertion diagnostics retain break behavior except the
specific Jolt 5.7.0 Update error-status assertion that immediately precedes
a documented non-success return: that case is converted into the existing
faulted ECS physics world, with no partial ECS output or load replay.
Other assertions are not suppressed. Ordinary library memory allocation
failures are not promised to be recoverable.

## Shared JobPool opt-in

Create or reuse an owner-managed `jobs::JobPool` with asynchronous scopes
enabled. Set `cfg.job_pool = &pool` before `physics_create`. The caller
must keep the pool alive throughout the world lifetime and externally
synchronize its open/close. `jolt_required_job_capacity(worker_count)`
returns the number of actually borrowed helpers (both required async task
and range capacity), capped by the pinned SDK at 31 additional workers
plus the caller. A pool with zero workers or insufficient task/range
capacity is rejected. Two worlds sharing a pool can alternate steps but
cannot reserve it simultaneously. A failed admission does not touch ECS
or native body state. Default null selects the original serial native
job system; Bullet rejects non-null.

The backend implements Jolt's required native virtual JobSystemWithBarrier
interface, not a second engine abstraction. One native job system per
context (serial OR shared), one native barrier (pinned PhysicsSystem creates
one per exclusive Update), SDK fixed free list and bounded owned ready
references; no additional threads or per-body adapter memory. The exclusive scope and capacity checks occur before any native mutation.
Actual helper tickets are started only after body/joint synchronization and
loads, if native rigid or soft active-body count is nonzero (the adapter does
not register step listeners; pinned FrameSync only discards old broadphase
nodes). Zero active bodies still run the real native Update for maintenance,
without starting helper tasks. Each active helper is one existing async range;
dynamically enqueued native jobs from any participant execute outside the
queue lock, with the native atomic once-only job protocol and the same FP
guard as native workers. One native step per reservation; helpers drain
references and join before ECS readback. The owner releases the scope on
every admitted path. A late helper admission failure after mutation drains
partially admitted helpers, faults the ECS world and does not publish pose
or consume ECS load. Documented native Update errors also fault the world
without ECS/load publication. Unexpected job graph allocation/ownership or
callback exception is fail-stop because abandoning native dependencies
cannot safely unwind native locks/barriers. This is not a general job graph
or a recoverable external-SDK allocation guarantee.

Example (existing actual ECS demo, use cool CPU and prescribed job limits):

```sh
./out/physics-demo/veingine_physics_demo --jolt --jobs-workers 1 \
    --bodies 10000 --ticks 180 --solver-pairs 80000 \
    --solver-contacts 80000 --solver-scratch-kib 131072 --profile-solver
```

Measured on Cloud Linux CPU2,4, 1 helper+caller, real sphere-floor180
ticks (3 interleaved pairs, 20 warmup): 10k p50 +18.2%, p95 -45.4%;
100k p50 18.180→16.467ms, p95 208.508→143.079ms, same engine core bytes,
peak RSS174280→176412KiB (medians). Active native CCD100k ×12 ticks,
5 warmup, two AB/BA pairs: p50 439.624→310.293ms, p95
535.622→355.862ms, native solver p50 307.081→182.921ms; all1,200,000
stops each run. Shared reduces active-tail/solver cost but not all idle
costs; native active100k remains much slower than 60Hz. No bit-exact
whole-world or game-FPS claim. Real native graph, preflight/reuse and
fault controls exercised, actual SDK ASan/UBSan10/10; actual separately instrumented SDK TSan 1/1 (0.55s) +5/5 repeated runs (3.91s).

V307 differential measured actual zero-dispatch maintenance: 64 bodies and
one floor, slept after81 ticks, 1000 real idle Updates for each 1/2 helpers,
exact body states and two owner JobPool locks (reserve + end), no helper
tickets. Native load, teleport and removed support wake correctly; late
first/second helper lock failure after sync is tested without partial ECS
publication. Same CPU2,4 paired V306/V307 shared1 helper 3 settling pairs:
10k native backend p50 69.62→2.62us, fixed tick1.219→1.128ms; 100k native
113.11→11.89us, fixed tick15.829→15.301ms; no additional per-body storage.
100k fully active CCD p50 292.954→289.607ms, actual 1.2m stops per run.
Initial 10k active sample noisy regression, eight repeat pairs p50
23.497→23.044ms, native14.361→14.331ms; no reliable active speedup claim.
Actual native SDK ASan/UBSan11/11, TSan2/2 plus five repeats each.

## Capability matrix

| Capability | Jolt | Bullet |
|---|---|---|
| Static/dynamic/kinematic box, sphere, Y capsule | implemented | implemented |
| Fixed-step gravity, mass, inertia, damping, friction, restitution | implemented | implemented |
| Bilateral 32-bit collision masks and native closest ray | implemented | implemented |
| Forces, torque, linear/angular impulses | implemented | implemented |
| Solver resource configuration | explicit Jolt budget | existing Bullet policy |
| Optional shared engine JobPool | implemented | not supported |
| Public contact manifold/events | not yet implemented | implemented |
| Actual non-response sensors, raw overlaps and lifecycle | primitives, hulls, compounds and static front-face meshes | implemented |
| Point and fixed constraints | primitives, hulls, compounds and static front-face meshes | implemented |
| Convex mesh at zero outward margin | implemented | implemented |
| Static triangle mesh | explicit CCW front-face, zero margin | legacy two-sided, optional native edge policy |
| Compound root (primitive / zero-margin convex children) | implemented | implemented |
| Positive outward hull margin | not implemented | implemented |
| Fixed-orientation primitive sweeps and fixed-pose volumes | primitive casts/volumes against primitives, hulls, compounds and static front-face meshes | implemented |
| CCD: authored swept-sphere proxy | not supported | implemented |
| CCD: native full primitive linear cast | implemented | not supported |

Unsupported capability flags are absent; creation/query/authoring rejects
them through the shared core, with no substitute geometry or fake events.
Physical rigid-body contacts still occur inside the Jolt solver even without
public contact events. All authored output stays subject to core validation.

## Native shape queries

Use the same `physics_sweep` and `physics_query_overlap` API as Bullet
([3D query contracts](physics.md)). Box, sphere and Y capsule sources use
the same native dimensions as body creation. Query shapes are embedded on
the stack, not inserted as temporary world bodies. Sweep uses Jolt's
native translated shape cast with fixed orientation, nearest fraction,
target surface point, outward normal and genuine initial overlaps (including
movement away from an intersected body). Overlap uses the native broadphase
only to enumerate candidate body roots. Actual narrowphase decides boundary
and nontrivial cases; a strictly proven primitive-center interior witness
skips expensive penetration-depth calculation when only a Boolean root hit
is requested. Shared conservative witness math is also used by Bullet.
AABBs are never returned as actual shape hits.

Both query forms preserve full bilateral 32-bit groups/masks, exact ignored
body identity and committed native poses. Overlap emits roots once, stops
when the bounded core visitor rejects another result, and uses the existing
transactional `PhysicsConfig::max_query_hits` scratch/ordered ECS results.
No per-body query table or visitor allocation. Ray, sweep and volume use
the same native sensor selector: exclude, include or only.

## Actual sensors

The same sparse ECS sensor tag controls native Jolt `mIsSensor` on static,
kinematic and dynamic rigid bodies. Jolt omits physical response constraints
for sensor pairs. The adapter does not publish pre-solver contact callbacks
as final overlaps. After integration, the sparse native sensor index
enumerates candidates through the real broadphase and reuses the actual
Boolean volume geometry test above. At least one body must be dynamic;
sleeping dynamics are eligible. Static/kinematic-only pairs are excluded,
matching the existing Bullet policy. Mutual authored 32-bit masks are
applied. The same linked-body exclusion policy as the native solver is
also applied. Sensor/sensor pairs are visited once, regardless of iteration order.
A body traversing the entire region between fixed samples does not produce
a fictitious swept trigger.

Native user data stores the root slot and one-based dense sensor index.
The latter is an internal derived index repaired on removal by swap-and-pop.
No additional per-body slot table is allocated in worlds that never contain
sensors; the optional array grows geometrically with actual sensor count
and retains its high-water capacity for reuse. All native slot/generation
resolution and pair-history publication remain in the common ECS core.
`max_overlap_pairs=0` keeps raw queries available but does not allocate
history. A bounded history overflow faults the world before ECS transforms,
velocities or pending loads are published. No public physical contact
manifolds or contact impulses are claimed here.

## Actual point and fixed constraints

Use the shared `Constraint3D` and generation-qualified native
`ConstraintBodies` ECS relation (see [3D physics](physics.md)). The
`max_constraints` and `max_constraint_anchor` budgets control the
optional native table. Both endpoints must exist and at least one must be
dynamic. Point uses Jolt's actual `PointConstraintSettings`
`LocalToBodyCOM` anchors; fixed uses the authored normalized local
frame rotations to supply both native X/Y reference axes. No automatic
anchor detection, inferred world orientation or forced interpolation.

The native Jolt object-layer mask still represents the full authored
32-bit group and mask. Separately, a world-local native `GroupFilter`
uses root slots and a bounded sparse exclusion hash. Each distinct
disabled linked pair has a reference count, so enabling/removing one
constraint cannot restore collision while another disables it. The table
is allocated only on first actual exclusion, with capacity derived from
the configured constraint budget; no quadratic subgroup bit matrix and
no per-body exclusion table. First disable/last enable invalidates the
native contact cache of both endpoints and activates dynamic endpoints.
Raw sensor overlap uses the same linked policy; arbitrary external
ray/sweep/volume queries keep their own filter semantics.

Stable bounded backend slots own actual native joint references. New
constraints stage in a bounded list and install with one Jolt
`AddConstraints` call before the next native Update; installed joints
are also retained by the native manager. Cancellation before installation
releases the pending joint, and destruction cleans both states. The common core retires joints before
replacing or destroying a body and rejects stale endpoint generations.
Native destruction retires every joint before the bodies, including
faulted worlds. No native IDs are serialized. Default solver partition is
the Jolt SDK policy; Bullet-specific single-batch partition is deliberately
unsupported. Native contact manifolds/normal impulses still are not
published through the engine API.

## Asset-owned convex hulls

Jolt now consumes the existing typed CPU MeshData through `MeshColliderSource3D`
and `PhysicsConfig::mesh_colliders`, not through renderer assets.
It advertises `physics_convex_mesh_zero_margin`: a real convex hull of all
source positions at zero outward margin. Jolt's native convex radius
shrinks the hull internally and is not the engine's expanding margin.
Positive margin is rejected by common preflight, before native mutation.
Bullet retains its existing positive-margin capability. Jolt static triangle meshes use a separate explicit surface policy; native linear cast against their front faces is supported. Hull and compound CCD sources are not admitted by the initial linear-cast capability.

The official SDK has at most 256 hull vertices. The input source can contain
more vertices (within the authored source budget), if the native hull actually
represents them. The adapter verifies every source point against its native
hull planes under a floating-point tolerance of eight float epsilons times
the largest local coordinate scale (minimum one metre). If the SDK cannot
produce an exact-enough hull (including truncated extreme geometry),
the authored mesh is refused, rather than replaced with a simplified proxy.
The SDK-owned settings array is populated directly. Native hull COM is
offset to the authored local root with the official OffsetCenterOfMassShape
decorator and native translated inertia, preserving root transforms,
impulse/torque convention, constraints and the original source geometry.

ABI 12 adds optional paired native `prepare_mesh` / `discard_prepared_meshes`
callbacks. For each new validated distinct key, the common core assigns a
bounded shared slot and prepares the native shape before removing old bodies
or joints. The native cache keeps prepared references separately from live
references even if a slot is reassigned at its full capacity. If any shape
fails, the ECS pose, velocity, queued loads, old geometry and native joins
remain untouched and all unused preparation references are released.
Installed geometry is shared by the same world-local shape slot until the
last body is removed. With max_shapes=0 there is no native mesh allocation;
when enabled, a bounded 4B body-slot map and per-shape reference table own
only native derived data. No duplicated ECS or AssetServer authority.

## Native full-shape linear cast CCD (ABI 15)

Jolt's EMotionQuality::LinearCast is actual full-shape translational CCD,
not the engine's existing Bullet swept-sphere proxy. The SDK integrates
rotation first, measures translation against its shape inner radius
multiplied by mLinearCastThreshold, and when appropriate performs the
actual native shape cast and impulse response. Its allowed penetration is
min(mPenetrationSlop, mLinearCastMaxPenetration * inner_radius).
See the pinned [native PhysicsSystem source](https://github.com/jrouwe/JoltPhysics/blob/cf16769bb0ede9c45d57d06068ff0689e9702f5c/Jolt/Physics/PhysicsSystem.cpp)
and PhysicsSettings.h. No additional query pretending to be continuous
simulation, velocity correction or axis-aligned approximation.

The author opts in per body with the ordinary ECS sparse zero-byte
physics.ccd_linear_cast3d marker and explicit PhysicsConfig::linear_cast
ratios, not the legacy Ccd3D metre fields. Example world config:

```cpp
cfg.linear_cast = {.75f, .25f}; // fractions, no magic per-body radius
```

Both zero disables this policy; threshold must be positive, both fractions
in [0,1], threshold squared representable and reachable under the authored
linear speed × timestep. Native SDK penetration slop remains its ordinary
world setting (0.02 m in pinned 5.7.0); the Bullet CCD metre penetration
field cannot be used with Jolt. Zero penetration fraction has actual
zero additional native penetration. Only box/sphere/Y capsule dynamic
solid sources have a proven inner radius at common preflight in this
slice. Native compound/hull/triangle targets can still be hit; compound
and hull dynamic cast sources must explicitly fail closed until their
native geometry/inner-radius contract is supported. Sensors and static/
kinematic cast sources are invalid; sensors are not blocking CCD targets
and final-pose overlap history does not invent swept sensor events.

The core preflights both sparse policies without native side effects; if
both markers are present or the backend cannot support the authored
policy, the tick fails without consuming loads or changing ECS. Native
motion quality is changed only on tag additions/removal or body
recreation, by actual BodyInterface::SetMotionQuality, including pending
native bodies before batch installation. Native active CCD bookkeeping
belongs to Jolt. No extra per-body array or proxy shape is allocated.
Existing Bullet numeric policy remains independently authored, and both
backends reject the other when unsupported. A high-speed eccentric impact
can legitimately produce a larger angular velocity than the authored
operating bound: the core faults rather than clamp/commit a false result.

The native tests show discrete wall crossing x=+1.00000 vs x=-.18000
with full-shape CCD; exact off-axis sphere sweep misses a small obstacle
while a long real box stops at x=-.15500 (actual eccentric angular speed
121.24352 rad/s, refused under the 100 rad/s fixture budget and committed
under an explicitly appropriate 180 rad/s budget, same geometry/timestep).
Threshold fractions .25/.75 yield x=-.18000/-0.16000 on a short actual
translation, penetration fractions 0/.25 x=-.20000/-.18000. Actual
two-moving-body x=-.13000/.15000 with zero total momentum; connected
collision off/on x=.99848/-.17999. Native triangle front/back x=-.13000/
-1.00000, actual kinematic compound gap passes and child blocks. A true
zero-margin tetrahedron CCD target stops x=-.13000 while a trajectory
inside its AABB but outside the convex hull passes.
Rotational tunnelling, arbitrary angular swept arcs, all untested source
shapes, and public native contact/impulse/events remain unsupported.
Legacy entity encoding and actual Lua-authored snapshot reconstruction
use the shared ECSDB registry; world ratios are external configuration,
not an implicit value stored in the marker.

## Native compound colliders (ABI 14)

The same ECS root/child and AssetServer contract used by Bullet now drives a
Jolt static compound *shape* (immutable topology, usable by dynamic,
kinematic and static bodies). Each marked child contributes one real
primitive or zero-margin convex hull with its authored local pose. Only the
root is an independent native body, ray/sweep/volume/sensor output and
constraint endpoint. The SDK may optimize a single child into a native
decorated shape. The root's authored local origin is the center of mass;
native inertia is translated using the SDK offset-COM decorator, preserving
the geometry rather than silently moving the ECS root.

The optional ABI 14 callbacks use bounded transient group indices, independent
of native body slots, to prepare every new/changed compound before retiring
any old joint/body. Invalid native shapes and oversized local BVH spans reject
the whole preflight. The native tree stores half-float bounds: the full local
span must fit the largest finite half-float for multi-child compounds; this
conservative bound is explicit. No fake geometry, triangle/nested child,
or positive outward convex margin. The existing sphere/triangle contact
reduction applies only to actual standalone sphere/mesh pairs, not compound
children. Jolt still does not expose a public solver contact impulse/manifold.

Existing mesh keys are pinned in the same shared native shape pool during
preparation; new revisions have separate staged references even at full
capacity. A compound-only key retained through the deletion of its last old
body is not rebuilt or copied. Discard drops unused transient references on
success or any error. Primitive world with zero compound budget allocates
no compound native side tables. When enabled, the backend allocates one root
pointer per native body slot plus bounded group staging pointers/indices;
actual per-root metadata and shared mesh reference indices are allocated
only during composition creation. Identical immutable compound trees are not
yet deduplicated across different roots.


## Asset-owned static triangle surfaces

Set `PhysicsConfig::mesh_colliders.triangle_surface = TriangleSurface3D::front_faces`
and a nonzero triangle budget to opt in to the native Jolt triangle mesh.
The capability `physics_triangle_front_faces` is separate from legacy
`physics_triangle_mesh` because Jolt's native simulation is one-sided.
CCW source triangles define the front side; ray, sphere/box/capsule sweep,
volume tests and sensor pairs use the same front-face policy. Primitive/hull
ray behaviour is unchanged for worlds without this option. Static root
bodies only, zero outward margin, no Bullet-specific edge/weld parameters.
The backend rejects incompatible settings before mutating live state.

The shared AssetServer mesh source, key/cache, revision and native staging
are reused unchanged. A cold exact-position sorted remap welds render seams
without moving positions, preserving every authored indexed or nonindexed
triangle and winding. The SDK owns its BVH, using 21-bit coordinate compression
over the referenced local bounds (approximately one part in 2^21 per axis,
plus float roundoff). There is no implicit tolerance welding. The adapter calls
the native constructor directly rather than Sanitize, so quantization collapse
does not silently drop triangles. A conservative error bound (two full 21-bit
bins per axis plus eight float epsilons at that coordinate scale) rejects
faces whose cross-product orientation cannot survive quantization. It also
validates all decompressed triangles
with the same minimum-altitude/float-normal rule and exact triangle count.
No native source vertices or duplicate CPU decode stay resident. The SDK's
native active-edge angle is its documented default (cosine of five degrees);
it is not equivalent to Bullet's distance/weld policy. The native
`mEnhancedInternalEdgeRemoval` flag is set only on solid mesh bodies, not on
ordinary primitives/hulls or non-response meshes. Actual 512-triangle grid
tests with the initial SDK default failed: 180-tick residual speed 0.20415 m/s;
at 600/1000 ticks the lateral drift was 0.754536 m. With the native enhanced
collector, the same 180-tick test passes the original 0.1 m/s and 1 mm limits
(drift 0.000060 m). No velocity correction, geometry proxy or removed contacts.

Old/new broadphase bounds of edited installed bodies are queried only after
the first solver tick, using native speculative contact distance to cover
sleeping contact separation. Only sleeping dynamic solid neighbours satisfying
bilateral masks and linked-pair exclusions are activated. No full-world
iteration per edit, no wake query during initial population, ordinary ticks,
velocity-only writes or destruction. A sleeping dynamic body teleported
with zero velocity is explicitly activated; native gravity resumes. Actual native sleep is checked before mesh support revision
and removal; a ball then falls and settles at the new authored height.

## Native body staging and broadphase insertion

A new native body is created immediately with its unique Jolt BodyID and
engine root slot, but enters the broadphase as part of the next native batch.
The SDK reorders the insertion array while building the tree. A second
compact array retains only newly created dynamic IDs in original creation
order. All pending geometry is added in one `AddBodiesPrepare/Finalize`
operation with `DontActivate`, then only dynamic bodies activate in their
original order; a single body uses `AddBody`. Static and kinematic bodies
retain their original inactive initialization policy.

The two scratch arrays grow geometrically with actual pending insertions
and retain their high-water capacity. An empty world allocates neither;
a static-only world allocates no dynamic activation list. Each native ID is
four bytes, so an initial 100,001-body batch with 100,000 dynamic bodies
uses 800,008 bytes of insertion/activation scratch (outside core accounting).
No extra slot map, per-body duplicate ECS state or new public ABI is needed.

Pose reads and writes work on staged native bodies. Queries, load/constraint
activation and the fixed step flush pending geometry before observation or
solving. Removing an installed body does not flush unrelated pending additions;
removing a pending raw ID finalizes its batch once without stepping, then
retires the slot. Fault teardown destroys uninstalled bodies directly,
without publishing them, and releases joints before bodies. No changed
physics count, timestep, collision filter, solver iteration or fake geometry.
The SDK can still fail on exhausted native allocation resources; ordinary
SDK memory-allocation failures are not promised to be recoverable.

## Standalone and comparison demo

```sh
cmake -S modules/physics -B out/standalone-jolt -G Ninja \
  -DVEINGINE_PHYSICS_BULLET=OFF -DVEINGINE_PHYSICS_BOX2D=OFF \
  -DVEINGINE_PHYSICS_JOLT=ON -DJolt_DIR=/absolute/jolt-prefix/lib/cmake/Jolt
cmake --build out/standalone-jolt -j1
ctest --test-dir out/standalone-jolt -N
ctest --test-dir out/standalone-jolt --output-on-failure
```

The existing independent `examples/physics` demo can be built with both
Bullet and Jolt, then selects Jolt with `--jolt` and explicit
`--solver-pairs`, `--solver-contacts`, `--solver-scratch-kib`. It validates
all dynamic body heights and velocities on the same real ECS fixed schedule.
The Jolt mode reports public floor-contact counts as unavailable rather than
fabricating them. It also supports `--joints point|fixed`, `--sensor-stride` (primitive trigger zones),
`--sweep-probes`, `--volume-probes` and
`--volume-broad-repeats` on the same settled native ECS fixture. See [physics.md](physics.md) for Bullet-only demo modes.

## Measured isolated ECS workload (26 December 2026)

Same Release demo, same authored falling sphere grid and static floor,
180 fixed ticks with the first 20 excluded, serial pinned Cloud CPU,
actual final positions/heights validated for every body. The SDKs use
different contact slop/sleep policies; the long settled phase strongly
favours Jolt's sleeping path. This is not a game-frame or fully active
solver benchmark.

| Dynamic bodies | Bullet p50 / p95 | Jolt p50 / p95 |
|---:|---:|---:|
| 1,000 (4 processes/version median) | 1.787 / 2.214 ms | 0.162 / 0.933 ms |
| 10,000 (4 processes/version median) | 21.406 / 31.259 ms | 1.775 / 11.408 ms |
| 100,000 (one run/version) | 252.650 / 312.744 ms | 23.762 / 210.367 ms |

The 100k case used explicit Jolt budgets 400,000 candidate pairs, 200,000
contact constraints, 65,536 KiB reusable scratch. Both had 23,449,384 bytes
tracked core physics storage. Process peak RSS was 314,848 KiB Bullet vs
163,460 KiB Jolt. Jolt's median native solver callback was 10.50 µs in this
settled-heavy run; adapter/consumer p50 was 20.95 ms, now the important
optimization target. The Bullet callback p50 was 237.86 ms. Jolt's 100k
median is still above a 60 Hz tick, and active-phase p95 is far above it.
No claim of 60 FPS, 100k fully active rigid bodies in budget, or complete
Veinbash simulation. Further mixed-active load, shared geometry and
multi-threaded benchmarks are needed.

## Native query measurements (V187)

Same Release ECS demo, serial pinned Cloud CPU, 10,000 dynamic spheres and a
floor, 180 fixed ticks, then 10,000 sweep probes, 10,000 local overlap probes
and eight broad volumes (10,000 roots per query). Every sweep checks the
actual target entity, impact time and surface point; every volume checks the
exact returned roots. Two processes per implementation before and after the
interior-witness optimization; medians of their measured percentiles:

| Jolt query | Native narrowphase for every candidate | Strict witness + native fallback |
|---|---:|---:|
| Sweep p50 / p95 | 1.61 / 1.97 µs | 1.59 / 1.87 µs |
| Local volume p50 / p95 | 31.31 / 52.90 µs | 0.39 / 0.58 µs |
| Broad volume p50 / p95 | 21.12 / 57.39 ms | 1.15 / 1.71 ms |

The shortcut avoids expensive GJK/EPA penetration-depth work for guaranteed
interior intersections. It does not approximate boundary tests. Broad timing
was noisy (individual runs reported separately in the progress evidence).
The exhaustive independent native oracle compared 5,000 mixed/rotated volumes
and 5,000 near-boundary volumes across 64 real mixed rigid bodies: 2,792 mixed
and 1,510 boundary roots, zero mismatches; early-out and unique-root checks.
Existing Bullet exhaustive differential remains unchanged in result.

One additional 100,000 dynamic body run with 100,000 sweep/local probes and
eight broad volumes verified all target IDs/geometry and root identities:
sweep p50/p95 1.90/2.34 µs; local volume 0.51/0.79 µs; broad volume
28.24/35.62 ms. Explicit core query capacity 100,000 adds 1,200,000 bytes
(one result scratch row per capacity; not per-frame allocation).
The fixed tick p50/p95 25.47/201.52 ms still misses 60 Hz. These are isolated
CPU queries over settled geometry, not fully active simulation or game FPS.

## Native sensor measurements (V188)

Release actual ECS demo, serial pinned Cloud CPU, 180 fixed ticks with
20 warmup ticks excluded. 10,000 dynamic spheres + floor with zero sensors
versus the same dynamic bodies plus 10,000 real static trigger spheres;
two processes each, counterbalanced. Median of per-run percentiles:

| Workload | Fixed step p50 / p95 | Core bytes | Peak process RSS range |
|---|---:|---:|---:|
| 10k dynamic, no sensors | 1.881 / 13.543 ms | 2,371,880 | 22,988–23,012 KiB |
| 10k dynamic + 10k sensors | 9.766 / 29.692 ms | 5,234,080 | 35,492–35,496 KiB |

Both sensor runs observed exactly 10,000 Begin, 1,330,006 Persist and no
End events, with all 10,000 final overlap identities checked.
The optional native index capacity is 16,384 slots / 65,536 bytes, outside
core accounting. The sensor workload adds real work and native bodies;
no claim of a speedup versus the no-sensor case.

One further actual comparison used 100,000 dynamic spheres + floor and
1,000 static zone sensors (stride 100), same ECS/geometry/ticks, Jolt explicit
500,000 candidate pairs, 200,000 contact constraints and 64 MiB scratch.
Both produced exactly 1,000 Begin, 133,006 Persist, zero End, and all 1,000
final native pair identities verified. Jolt p50/p95 27.124/225.022 ms,
Bullet 287.519/351.209 ms; process peak RSS 166,304 vs 318,148 KiB, core
bytes equal 23,717,632. Jolt native sensor index capacity 1,024 / 4,096 B.
Most median steps are settled; solver p50 10.12 µs vs 266.68 ms,
adapter/consumer 23.20 vs 20.67 ms. A single run per backend, not fully
active 100k simulation, neither in 60Hz budget, not whole-game FPS.

## Native constraint measurements (V189)

Actual ECS demo, Release, serial pinned Cloud CPU, 180 fixed ticks with
20 warmup ticks excluded. Each dynamic sphere starts at its joint anchor on
the common static body; all native joint identities and anchor errors are
checked, with zero measured final anchor error. These are settled-heavy
workloads, not 100k fully active characters or whole-game FPS.

Two counterbalanced processes for each 10k case; median of per-run percentiles.
Bullet uses its explicitly supported single-batch partition:

| 10k native joints | Fixed step p50 / p95 | Peak process RSS range |
|---|---:|---:|
| Jolt point (batched installation) | 2.104 / 7.857 ms | 23,632–23,676 KiB |
| Jolt fixed (batched installation) | 2.040 / 8.602 ms | 25,776–25,932 KiB |
| Bullet point (single-batch partition) | 10.156 / 11.584 ms | 39,764–39,920 KiB |
| Bullet fixed (single-batch partition) | 21.958 / 28.734 ms | 55,392–55,452 KiB |

Core allocation is 3,651,928 bytes for each case. Native Jolt manager
receives one AddConstraints call per pending batch instead of individually
reserving on every addition. This removes repeated exact-size reserves
from that code path, but **did not resolve** the cold first-tick bottleneck:
10k point cold median 572.22 -> 609.91 ms, fixed 607.49 -> 586.98 ms.
These differences do not establish an end-to-end startup speedup.
Profile body creation, broadphase insertion, constraint setup and the first
native solver update separately before further optimization.

One 100k process per kind, 100,000 dynamic spheres + common static body,
100,000 joints, 400,000 pairs, 200,000 contact constraints, 64 MiB scratch,
same 180 ticks. All final anchors verified:

| Jolt case | Cold first tick, unbatched -> batched | Batched step p50 / p95 | Peak RSS |
|---|---:|---:|---:|
| point | 62.206 -> 62.616 s | 32.032 / 115.944 ms | 185,328 KiB |
| fixed | 60.978 -> 57.120 s | 30.334 / 124.160 ms | 207,216 KiB |

Core 36,249,432 bytes in both cases; median solver ~10 µs while
adapter/consumer ~30–32 ms after settling. Neither meets the 60 Hz
budget even at the median; the cold path remains an explicit open issue.

## Native cold insertion measurements (V190)

Temporary phase instrumentation of V189 measured a 100k point first tick:
core preflight 39.6 ms, body sync 98.1 ms, joint sync 65.5 ms,
native constraint flush 3.2 ms, first Jolt Update 60.887 s.
A diagnostic one-time `OptimizeBroadPhase` on separately inserted bodies
took 56.3 ms; optimize plus first Update took 154.9 ms. This isolates the
bad initial broadphase tree, not the constraint manager or ECS preflight.
The actual production fix uses batched native insertion as described above,
not a blanket full rebuild on every frame.

The production A/B uses exact V189 and final V190 adapter sources with the
same SDK and Release flags, unchanged actual example and budgets, serial
pinned Cloud CPU, 180 fixed ticks with 20 warmup ticks excluded from steady
percentiles. Two runs per configuration, median of per-run percentiles.
Cold first fixed physics callback includes actual creation/solver/readback
and consumers, not all application startup or ECS entity authoring.
RSS is process peak (not core allocation). Every physical anchor verified
with zero printed final error.

| Dynamic bodies + joints | Cold first tick ms (V189 → V190) | Cold factor | Steady p50 ms | Steady p95 ms | Peak RSS KiB range |
|---|---:|---:|---:|---:|---:|
| 10,000 point | 610.734 → 25.615 | 23.8× | 2.137 → 2.150 | 7.470 → 8.391 | 23,660–23,668 → 23,208–23,260 |
| 10,000 fixed | 610.028 → 25.646 | 23.8× | 2.161 → 2.225 | 8.929 → 9.805 | 25,840–25,888 → 25,364–25,424 |
| 100,000 point | 58550.890 → 338.848 | 172.8× | 32.752 → 31.035 | 122.908 → 112.643 | 185,240–185,344 → 179,900–179,968 |
| 100,000 fixed | 61703.311 → 334.443 | 184.5× | 31.715 → 29.180 | 119.889 → 115.994 | 207,132–207,228 → 201,848–201,884 |

Core bytes equal: 3,651,928 at 10k and 36,249,432 at 100k. The first
trial batched static/dynamic separately and activated in native reordered
tree order; its 100k p95 worsened to 154.310 ms point / 179.423 ms fixed.
That variant was rejected. The final implementation combines geometry
and explicitly preserves dynamic activation order, verified against the
actual native active-body list. At 100k the regression disappears in these
runs; at 10k p95 is still somewhat higher, so this is not a universal
steady-state improvement. Settled-heavy median native Update ~9–10 µs,
adapter/consumer 29–31 ms. Still above 60 Hz at 100k, not game FPS.

Separate diagnostic profile with identical instrumentation on old and new
example measures actual physics-world destruction after the full workload:

| Workload | Cold first tick ms | World destroy ms | Steady p50 ms | Steady p95 ms |
|---|---:|---:|---:|---:|
| 100k point | 61219.535 → 525.181 | 31.023 → 32.401 | 31.168 → 31.535 | 110.652 → 106.930 |
| 100k sensors | 61011.834 → 156.305 | 38.530 → 32.286 | 21.252 → 21.440 | 175.192 → 180.290 |

Each is a single diagnostic process, not the repeated A/B above.
The sensor fixture has 100,000 dynamic spheres, 1,000 actual static sensors
and the floor, with all 1,000 final overlap IDs and 1,000 Begin /
133,006 Persist / 0 End verified. No sensor events or native solver work
were dropped. Full game was separately checked with optional physics OFF.

## Native AssetServer convex hull measurements (V191)

Reproduce the 10k shared fixture (choose one or 10,000 distinct asset keys):

```sh
./out/physics-demo/veingine_physics_demo --jolt --bodies 10000 --ticks 180 \
  --mesh-shapes 1 --mesh-margin-mm 0 --solver-pairs 50000 \
  --solver-contacts 30000 --solver-scratch-kib 16384 --profile-solver
```

Actual unchanged diamond-prism source mesh, zero outward margin, dynamic
bodies above a static floor, real asset handles and independent variants
with identical geometry; all transformed bottom heights/velocities and
distinct native shape keys checked after the indicated number of fixed ticks. Same pinned
serial Cloud Release SDK/config, 20 warmup ticks excluded. Median of per-run
percentiles; RSS is process high-water, not core accounting. Different
native inertia/contact/sleep algorithms mean this is not a universal
solver speed comparison or full game FPS. The Jolt example counts actual
native shape preparations, exactly one per distinct key across each run.
Bullet has no separate preparation callback; its 0 table value means not
measured separately, not zero construction work. Bullet zero-margin at
180 ticks failed the existing settling criterion (actual speed 0.12465 m/s
vs 0.1 m/s limit), so a separate equal 600-tick comparison is reported
only for successful workloads. No acceptance criterion was relaxed.

| Backend | Dynamic bodies | Distinct asset keys | Ticks | Runs | Fixed p50 / p95 ms | Cold tick ms | Native prepare ms (Jolt) | Core bytes | Resident source bytes | RSS KiB range |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Jolt | 10,000 | 1 | 180 | 2 | 2.043 / 16.307 | 19.640 | 0.096 | 2,452,121 | 562 | 27,708–27,800 |
| Jolt | 10,000 | 10,000 | 180 | 2 | 2.703 / 19.567 | 104.295 | 80.744 | 3,844,136 | 5,620,000 | 45,248–45,312 |
| Bullet | 10,000 | 1 | 600 | 2 | 4.796 / 56.775 | 43.279 | 0.000 | 2,452,121 | 562 | 37,904–38,040 |
| Jolt | 10,000 | 1 | 600 | 2 | 1.967 / 12.107 | 20.557 | 0.036 | 2,452,121 | 562 | 27,688–27,708 |
| Jolt | 100,000 | 1 | 180 | 1 | 28.534 / 233.346 | 392.910 | 0.048 | 24,249,625 | 562 | 219,064–219,064 |

The native fixture independently verifies identical shared shape pointers,
zero authored-root COM offset, rotated asymmetric hull ray at y=4.60000,
sphere sweep and volume, real sensor exit and actual central impulse vx=1.
Reload of a jointed source retains the authored fixed anchor; 257 duplicate-
rich source vertices produce the exact four-point hull, while 257 distinct
extreme sphere points exceeding the native hull limit are rejected before
any live body is modified. Old geometry and queued impulse survive; retry
consumes the impulse once. No unsupported margin, CCD, manifold impulse,
two-sided triangle or compound approximation is advertised.


## Native static triangle surface measurements (V192)

The standalone comparison example loads the same AssetServer grid resource,
131,072 real triangles, 66,049 positions, ~3.95 MB resident CPU asset.
This is isolated native rigid-body simulation, not game frame time.

```sh
./out/physics-demo/veingine_physics_demo --bodies 10000 --ticks 180 \
  --triangle-grid 256 --profile-solver
./out/physics-demo/veingine_physics_demo --jolt --bodies 10000 --ticks 180 \
  --triangle-grid 256 --triangle-front-faces --solver-pairs 50000 \
  --solver-contacts 30000 --solver-scratch-kib 16384 --profile-solver
```

Two counterbalanced processes for each backend, same pinned serial Cloud
Release environment, first 20 ticks excluded from steady percentiles.
No simulation work removed; Bullet's public contact traversal is checked
after timing and Jolt has no public solver contact capability. Jolt's
native sleep/contact policy differs from Bullet's; settled-heavy median is
not the active-frame cost. Native prepare is separately measured for Jolt.

| Backend | Dynamic bodies | Fixed p50 / p95 ms | Cold tick ms | Native prepare ms | Core bytes | RSS KiB range | Max horizontal drift |
|---|---:|---:|---:|---:|---:|---:|---:|
| Bullet, two-sided | 10,000 | 48.324 / 61.733 | 443.629 | not separately measured | 2,452,121 | 49,848–49,864 | 0 m |
| Jolt, CCW front-face | 10,000 | 1.735 / 13.715 | 162.025 | 147.286 | 2,452,121 | 40,872–40,952 | 0.000945 m |

All 10,000 bodies pass the unchanged per-body settling and 1 mm planar
drift criterion, with exact mesh shape count and actual native ray probes.
At 100,000 dynamic spheres over the larger 640m-class grid, the identical
180-tick acceptance test **failed**: 0.166495 m worst lateral drift despite
the native enhanced internal-edge collector. Worst body 35602 moved from
(-92.250000, -69.750000) to (-92.367424, -69.868034) in XZ. The separate trial disabling
native manifold reduction on mesh pairs worsened drift to 0.181604 m,
so it was discarded. This was a native solver/large-grid stability limitation, not a V192
100k success or a performance result. The reproduced sphere/mesh seam defect
is addressed in V193 below.


## Sphere/mesh native face-witness reduction (V193)

The precise defect is reproducible with just one Jolt sphere at
(-92.25, 4, -69.75), radius 0.4m, on the full 638m grid, without Veingine's
ECS, assets or any other dynamic bodies. A native contact listener reproduced
0.166494772m drift. At landing the SDK's enhanced internal edge collector
forwarded two actual candidates: one face axis (0,-1,0) at depth
-0.0078392m and one near-face internal edge axis (0.00985756,-0.999903,
0.00985756) at depth -0.00787887m. Native manifold reduction averaged them
to (-0.0049289,0.999976,-0.0049289) in the solver's floor-to-sphere
orientation, producing lateral velocity -0.05515876m/s on each X/Z axis
from a vertical fall. SDK default active-edge mode without enhanced
collection (0.772473m drift) and a zero movement-direction hint (1.096595m
drift, even with vertical normal but multiple off-axis points) were tested
and rejected; neither is the fix.

The engine retains the existing enhanced collector and native solver.
Only in a world enabling the explicit triangle policy, its pair collision
callback wraps the native results for a solid sphere versus a static mesh.
If an actual native hit confirms the sphere-centre projection onto its
decoded CCW triangle, its projected point is inside the real triangle,
and its native axis/point match the geometric projection within the float
roundoff bound (16 float epsilons, scaled for position), the redundant
other hit may be omitted **only** on the exact same oriented plane and
native material, with no deeper separation/penetration than the face
witness beyond numerical roundoff. Plane tests use double over native
face vertices, with no distance/angle seam welding or terrain flattening.
Among equivalent face witnesses keep the deepest actual native hit.
No existing contact's normal, point, penetration depth, subshape ID or
face vertices is changed, and no contact is invented.

The bounded stack collector buffers at most eight final native hits per
pair. On overflow or external collision context it forwards all native
results unchanged in original order. There is no retained per-body state,
heap allocation by the wrapper, global terrain scan, or query invocation.
Other primitives/hulls, sensors and non-mesh worlds keep the original
native path. Distinct planes (including corners, different heights),
different native materials and real exposed edges without an actual face
witness are not suppressed. This conservative policy does not promise to
fix every dense or rotated manifold: if proof fails or the bound overflows,
the SDK's ordinary enhanced edge behavior is retained.

Actual native regression tests: the same static mesh's perpendicular
floor/wall both appear in a single solver tick, sphere stops at x=0.60000
and y=0.40000. An exposed edge with no supporting face still produces
inclined contact and moves the sphere to x=0.16992, y=0.33983. A densely
tessellated fixture returns 32 native candidates; overflow passes every
candidate, in order, with exactly the original native points/axes/IDs/depth
and supporting faces. Two distinct shallow planes with about 0.57 degree
angle retain both original native hits, with all fields and faces unchanged.
The existing U-shaped gap, slope, sensor, query and
asset lifecycle tests still pass.

### Reproduce and measure

The example can select a contiguous subset of the original grid's bodies
while retaining its exact terrain and spawn coordinates. Reference count
and first index are explicit test inputs, not runtime game data:

```sh
./out/physics-demo/veingine_physics_demo --jolt --bodies 1 --ticks 180 \
  --triangle-grid 256 --triangle-front-faces --grid-reference-bodies 100000 \
  --grid-first-body 35601 --solver-pairs 128 --solver-contacts 128 \
  --solver-scratch-kib 4096 --profile-solver
```

With only the new callback disabled in the same example build, this ECS
subset fails its original <=1mm drift threshold (0.001543m). With the
callback enabled, it passes with reported drift 0.000000m. Direct SDK
diagnostic above reproduces the exact original 100k worst drift; native
insertion order influences the subset trajectory but both baselines fail.

Repeated actual full grid benchmarks, 131072 triangles, 66049 vertices,
180 fixed ticks with first 20 excluded, serial pinned Cloud, same compiler,
budgets/geometry/body count and native SDK. Baseline/candidate alternated
for 10k, each two processes. Values are median of per-process percentiles,
not full game FPS; native sleep policy means the steady median is settled-heavy.

| Version | Dynamic bodies | Fixed p50 / p95 ms | Cold tick ms | Native prepare ms | Core bytes | RSS KiB range | Drift |
|---|---:|---:|---:|---:|---:|---:|---:|
| V192 policy (callback disabled) | 10,000 | 1.613 / 11.171 | 152.670 | 138.566 | 2,452,121 | 40,824–40,908 | 0.000945m |
| V193 | 10,000 | 1.576 / 9.925 | 173.381 | 159.340 | 2,452,121 | 40,724–40,764 | 0.000000m |
| V193 | 100,000 | 20.537 / 167.814 | 353.393 | 139.799 | 24,249,625 | 175,516–175,576 | 0.000000m |

All bodies satisfy the original settling/speed/1mm drift criteria; both
100k candidate runs succeed, the equivalent baseline repeats its 0.166495m
failure (no successful timing comparison claimed). Jolt's actual solver
median for the settled-heavy 100k run is ~10 microseconds; the adapter and
consumer capture the remaining actual fixed-step work (~18ms median).
The active-phase p95 is still far from 60Hz; across the earlier and final
100k candidate runs individual p95 ranged 144–181ms. The 10k median decreased
slightly (~2.3%) and p95 decreased (~11.2%) on these final runs; the earlier
trial had +4.5% median and ~17% lower p95. The timing varies; no universal
speed improvement is claimed. This confirms the formerly failing grid fixture, not
100k full RTS units, all active bodies or a ready game.

## Native compound measurements (V194)

Actual scheduled simulation in the same standalone example, serial pinned
Cloud CPU, Release GCC 14.2, 20 warm-up fixed ticks excluded, 16,666,667 ns
per step. Each dynamic root consists of two real children. Two processes
per backend and geometry at 10k, counterbalanced Bullet/Jolt/Jolt/Bullet;
100k Jolt primitive repeated twice. Geometry, spacing, mass, iterations,
and authored fixed-step policy match the corresponding Bullet fixture. Jolt
uses explicit 8N pair/contact budgets and 16 MiB (10k) or 128 MiB (100k)
scratch. Backend-specific sleep, manifold and penetration policies differ:
the box-root committed heights are .40000 m Bullet and .38000 m Jolt, both
inside the original 5 cm support tolerance. All root positions and linear
speeds (<= 0.1 m/s) were checked, and the hull-child fixture additionally
checks actual transformed child geometry touching the floor. No public
Jolt contact count was synthesized.

| Geometry | Backend | Dynamic roots / children | Ticks | Median p50 / p95 ms | Cold tick ms | Peak RSS KiB |
|---|---|---:|---:|---:|---:|---:|
| Two boxes | Bullet | 10,000 / 20,000 | 180 | 75.644 / 105.853 | 59.356 | 70,972–71,076 |
| Two boxes | Jolt | 10,000 / 20,000 | 180 | 4.304 / 31.600 | 26.124 | 37,764–37,824 |
| Two zero-margin hulls | Bullet | 10,000 / 20,000 | 600 | 10.242 / 112.869 | 56.209 | 77,080–77,088 |
| Two zero-margin hulls | Jolt | 10,000 / 20,000 | 600 | 4.964 / 24.584 | 28.897 | 42,968–42,996 |
| Two boxes | Jolt | 100,000 / 200,000 | 180 | 47.881 / 304.535 | 343.760–717.966 | 320,260–320,332 |

10k core allocations are identical between backends for each configuration:
5,754,296 B primitive and 5,834,521 B hull. Native Jolt prepared exactly
10,000 immutable compound trees per 10k run and exactly one shared convex
asset for 20,000 hull references (35.00 µs median native hull preparation);
total compound preparation 8.105 ms primitive / 6.855 ms hull. No steady
recreation. 100k core 56,746,808 B, ECS allocations 63,212,952 B;
exactly 100,000 native compound preparations in each run, 80.027–254.692 ms.
Actual native solver callback median near 10 µs when sleeping; adapter
and consumer p50 44.981–46.677 ms, so the common ECS grouping, native
state synchronization and consumer pipeline dominate settled ticks. These
are isolated rigid-body measurements, **not** 60 Hz at 100k and not an RTS
frame-rate claim. Shared asset geometry, tiny settled native callback and
full-budget active simulation are different costs; profile before changing
ECS grouping or native sleeping.

Reproduce with the built example:

```sh
./out/physics-demo/veingine_physics_demo --jolt --bodies 10000 --ticks 180 --compound-children 2 --solver-pairs 80000 --solver-contacts 80000 --solver-scratch-kib 16384 --profile-solver
./out/physics-demo/veingine_physics_demo --jolt --bodies 10000 --ticks 600 --compound-children 2 --compound-mesh --mesh-margin-mm 0 --compound-gap-mm 3500 --solver-pairs 80000 --solver-contacts 80000 --solver-scratch-kib 16384 --profile-solver
./out/physics-demo/veingine_physics_demo --jolt --bodies 100000 --ticks 180 --compound-children 2 --solver-pairs 800000 --solver-contacts 800000 --solver-scratch-kib 131072 --profile-solver
```

Shared Bullet/Jolt fixture verifies true gaps, rotated capsules, sleeping
support changes, stale generations, real reparenting, capacity failures,
native cleanup and fault teardown. Jolt also proves identical native hull
pointer across a standalone body and three children, one native preparation
per key, pinning across last-old-root replacement, full-cache revision
reload with attached joint, no silent positive margin, actual sensor sweep
and multi-child volume deduplication. Failed native half-float BVH bounds
preflight with two changed roots preserves both old geometries and queued
impulse; repaired retry consumes it once. Analytic angular impulse about
the asymmetric authored root gives 0.245580 rad/s, identical to measured
native angular velocity to six decimal places; the distant child rotates
about the preserved root, not about the SDK's default natural COM.

## Actively casting bodies, measurements (V195)

Unlike the earlier settled-heavy benchmarks, the explicit linear-cast
burst fixture makes every dynamic body attempt to cross a real 0.1 m slab
on each scheduled fixed tick. Source sphere radius 0.4 m, authored height
0.6 m, downward speed 90 m/s, original native damping/gravity and
16,666,667 ns step. The fixture authors the reset outside the fixed-step
timer, then measures actual engine synchronization and native simulation;
the per-root validation is also outside the timer. No body is skipped.
Every tagged body must stop at the true support within 5 cm and speed
within 0.1 m/s; every untagged body must entirely clear the slab with
downward speed >80 m/s. Native controls actually cross (first y=-.90222),
native tagged bodies stop (first y=.38000). First body retains the
existing one-shot impulse fixture. Both explicit linear-cast ratios
(.75/.25) identical across control/cast/mixed. No fake contact counts.

Pinned serial Cloud CPU, Release GCC 14.2.0, five warmup ticks excluded.
Final rebuild: two processes/mode; 10k control/cast/cast/control plus two 50% mixed
processes; 100k control/cast/cast/control. 40 ticks at 10k, 12 ticks
at 100k (seven measured ticks; the tail percentile is necessarily noisy).
Explicit native pair/contact capacity 8N and 16 MiB/128 MiB scratch,
respectively. The stress workload includes physical synchronization of
every teleported body, which is not the normal settled-world cost.

| Dynamic bodies | CCD opt-in | Stops / discrete crosses per run | Median p50 / p95 ms | Native solver p50 ms | Adapter/consumer p50 ms | Peak RSS KiB |
|---:|---:|---:|---:|---:|---:|---:|
| 10,000 | 0% | 0 / 400,000 | 15.045 / 19.503 | 5.588 | 9.366 | 18,796–18,800 |
| 10,000 | 50% | 200,000 / 200,000 | 23.547 / 33.057 | 13.843 | 9.475 | 19,596–19,600 |
| 10,000 | 100% | 400,000 / 0 | 31.633 / 35.675 | 21.639 | 9.854 | 20,188–20,292 |
| 100,000 | 0% | 0 / 1,200,000 | 187.425 / 366.353 | 82.785 | 107.279 | 133,416–133,464 |
| 100,000 | 100% | 1,200,000 / 0 | 399.598 / 599.418 | 281.469 | 122.405 | 149,476–149,480 |

Core allocation is identical for control/mixed/cast within each population
(2,371,944 B at 10k; 23,449,448 B at 100k). ECS allocation at 10k:
2,090,996 / 2,196,616 / 2,211,088 B; at 100k control/cast:
20,811,700 / 22,012,496 B. Zero-byte marker stores real membership, not
duplicated numeric values; no dedicated per-body native adapter array.
Median cold tick control/mixed/cast at 10k 19.786/26.058/52.998 ms;
100k control/cast 273.922/359.879 ms. These are isolated repeatedly
active rigid-body workloads, not frame-rate promises. The earlier identical-geometry runs also passed every outcome: 100k control p50/p95 216.269/334.696 ms and all CCD 432.207/526.642 ms; timing varies. A full 100k
active CCD step is far from 60 Hz. Opt in only where native continuous
motion matters, not on all RTS agents.

```sh
# Exact verified control, same two explicit world ratios
./out/physics-demo/veingine_physics_demo --jolt --bodies 10000 --ticks 40 --linear-cast-burst --linear-cast-threshold-permille 750 --linear-cast-penetration-permille 250 --solver-pairs 80000 --solver-contacts 80000 --solver-scratch-kib 16384 --profile-solver
# Same scene and timing, all actual bodies opt in
./out/physics-demo/veingine_physics_demo --jolt --bodies 10000 --ticks 40 --linear-cast-burst --linear-cast-stride 1 --linear-cast-threshold-permille 750 --linear-cast-penetration-permille 250 --solver-pairs 80000 --solver-contacts 80000 --solver-scratch-kib 16384 --profile-solver
# 50% opt-in: change stride to 2
# 100k: --bodies 100000 --ticks 12 --solver-pairs 800000 --solver-contacts 800000 --solver-scratch-kib 131072
```

Actual Lua/ECSDB test: legacy proxy encoding remains 160 bytes, new registry
signature rejects old bytes, explicit migration retains original numeric
proxy and refuses it on Jolt. Separate actual full-shape tag authoring
restores a canonical byte-identical 364 B scene snapshot in a candidate
world with different local ECS identities, and native simulation stops
at x=-.18000; Bullet refuses that marker. C ABI unchanged.

### V196 contact capability verification

Reviewed the pinned official Jolt 5.7.0 headers and solver ownership again.
`Jolt/Physics/Collision/ContactListener.h` explicitly documents that
`OnContactAdded` runs before collision solving; the impulse is unknown there,
and `EstimateCollisionResponse` provides an estimate. `OnContactPersisted`
also reports detection, not a public solved-impulse array. Sleeping bodies
receive removal callbacks, and linear-cast contacts can be reported twice in
one update. Neither is equivalent to Veingine's committed solver contact
event contract. `Jolt/Physics/PhysicsSystem.h` exposes listeners and
`WereBodiesInContact`, but keeps `ContactConstraintManager` private; cached
solver lambdas and opaque `SaveState` are implementation details, not a
supported per-contact post-solve impulse API. The common `BackendContact3D`
contract requires genuine normal impulses (N·s). Therefore Jolt continues
to report **no public solid contact/impulse capability** under this SDK.
Sensors, queries, native CCD and constraints remain independently supported.
An honest extension requires a supported public post-solve API or a separately
designed capability with explicitly different semantics; no private offsets,
state-blob parsing, estimated or fabricated impulses are used.
