# Validation

This page records how to establish evidence; it does not certify every
feature, operating system or game workload. For the latest verified change,
see [PROGRESS.md](../PROGRESS.md). Previous full quantitative reports and
regressions are retained in [history](history.md).

## Reproduce CPU regressions

```sh
cmake --preset core
cmake --build --preset core
ctest --preset core -N
ctest --preset core

cmake --preset physics -DVEINGINE_PHYSICS_BOX2D=ON
cmake --build --preset physics
ctest --preset physics -N
ctest --preset physics

cmake --preset physics-san -DVEINGINE_PHYSICS_BOX2D=ON
cmake --build --preset physics-san
ctest --preset physics-san -N
ctest --preset physics-san
```

Presets select an anchored CPU allowlist. Inspect the selected tests before
execution. Do not run unfiltered tests from a GUI-enabled build or rely on
an exclusion pattern. Keep builds sequential: one job by default, at most
four cores total on the owner PC, stop the owned load at CPU package 84°C
or unknown temperature. Never change device power, driver or fan settings.

The sanitizer profiles enable ASan/UBSan; leak detection normally remains
enabled. Cloud ptrace prevented LSan in recent runs, so those results are
**not** leak-free claims. Earlier actual GPU testing separately identified
a driver/libdbus 1,953-byte finding in a minimal SDL/GLEW/GL reproduction.
System libraries are not necessarily instrumented.

## Real-frame and device testing

- Automated actual SDL/OpenGL integration on Cloud uses Mesa software GL.
  Compare framebuffer pixels, actual asset/movement actions, frame timestamps
  and server state to a baseline. This is not owner GTX performance.
- Owner GPU tests only with current consent, visible supervised window,
  strict 60 FPS cap and user able to stop. Prior hotspot exceeded 100°C;
  GPU core temperature is not hotspot temperature.
- Audio dummy device validates callbacks and PCM, not listening quality.
- Dedicated headless local transport or transport-disabled tests do not
  establish public WAN availability, authentication or attack resistance.

## V259 UI editing regression (27 December 2026)

The shared immediate/retained word edit fixture runs in `veingine_ui_test`,
`veingine_ui_tree_test` and the relocated SDK's `sdk_ui`. Build the standalone
UI module and use an explicit test list:

```sh
cmake -S modules/ui -B out/ui -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build out/ui --parallel 2
ctest --test-dir out/ui -N -R '^veingine_ui_(test|tree_test)$'
ctest --test-dir out/ui --output-on-failure -R '^veingine_ui_(test|tree_test)$'
```

Actual SDL/Mesa integration (GUI build with `VEINGINE_GPU_TESTS=ON`) exercises
the same input adapter through the UI demo, Viewer, Veinbash console and
seed menu. Run only on a permitted graphical environment; software GL
frames do not prove physical GPU performance:

```sh
ctest --test-dir out/gui -N -R '^(veingine_ui_demo|veinbash_console_smoke|veinbash_menu_seed_smoke)$'
ctest --test-dir out/gui --output-on-failure -R '^(veingine_ui_demo|veinbash_console_smoke|veinbash_menu_seed_smoke)$'
```

Validated V259: full Werror Release build, named aggregate 126/126 including
the relocated SDK consumer (9 actual tests), 12/12 additional SDL/Mesa routes,
standalone ASan/UBSan UI 9/9 (LSan disabled). No native IME or OS-level
input-method test, owner-GPU test or platform runtime claim. The SDK's
audio fixture selects its own SDL driver; do not set SDL_AUDIODRIVER for it.

## Latest measured engine snapshot (V215, 27 December 2026)

| Check | Result |
|---|---|
| CPU aggregate, warnings as errors, Bullet + Box2D + Jolt + real .NET | 99/99 (21.84 s) |
| Same selection ASan/UBSan | 99/99 (34.34 s); Jolt SDK instrumented, CoreCLR not instrumented; LSan not verified |
| Matched aligned storage (V213) | Standalone memory 1/1, ECS 2/2 Release and ASan/UBSan; over-aligned typed module regressions; exact 100k dense/25k sparse data/memory |
| LOD hysteresis (V215) | 13 actual mesh/reference RGBA frames exact; 100k ECS metadata jitter 1,200,000→0 changes, exact 25603616 B; default timing comparable |
| Native validator failure (V214) | Release targeted 3/3; baseline fault escaped with outstanding aligned allocation, candidate returned false and released exactly once; actual ECS/registry/draft/wire retry and rollback tests |
| Installed SDK (V214) | Full 9/9 actual runtime; CPU/physics 7/7 ordinary + ASan/UBSan; minimal custom libdir 4/4; standalone ECS 2/2; required component/version/dependency rejection and relocation checks |
| Previous standalone Jolt-only physics / comparison demo (V195) | 9/9 and 29/29 |
| Standalone RPC (V200) | 2/2 TLS-enabled, 1/1 TLS-disabled |
| Previous standalone ECSDB (V199) | 8/8 without .NET, 9/9 with .NET; actual scoped Lua ScriptSystem and C# V1/V2/V3 |
| Actual native/managed demos (V198) | 2/2; 1,000,000 managed ticks = 1,000,000 ECS counter |
| Previous standalone LuaJIT module (V185) | 3/3 |
| Actual SDL/Mesa 2D/3D raster (V215) | 42/42 (6.47 s); actual LOD mesh frames and prior raster/transparent regression cases |
| Actual SDL/Mesa ASan/UBSan (V215) | 12/12 (8.70 s), LSan disabled; system driver not instrumented |
| Actual SDL/Mesa GL (V215) | 3/3 (0.28 s); 11 skin RGBA images identical to V214 |
| UI clipboard/runtime (V206) | 7/7 Release Werror, actual isolated SDL clipboard fixture and 12/12 SDL/Mesa UI regressions (26.34 s) |
| UI standalone/runtime (V205) | 7/7 Release Werror; actual SDL/Mesa UI 12/12 (25.91 s); dark/light demo screenshots identical to V204 |
| Standalone Jobs/Schedule (V204) | 1/1 each Release Werror, 20 repeats each Debug/Release, targeted TSan both exit0 |
| Standalone schema (V203) | 3/3 Release Werror, targeted TSan bundle fixture exit0 |
| Actual Veinbash mod/schema runtime (V203) | 2/2 (20.33 s), real SDL/GL and matching/refused TCP/save |
| Previous standalone AssetServer (V202) | 12/12 Release Werror, callback failure lifecycle |
| Actual Veinbash smoke | 9 timber / 27.70 simulated seconds; harvest, cargo, skin, fog, audio timing; cap60 retained |
| Dedicated server | 60 ticks, 2,405 entities, zero dropped time; transport disabled |
| Actual Veinbash transport regressions (V215) | 16/16 (45.85 s), local TCP/TLS and 8/16/32 authenticated principals |

V197 restored the official SHA-512 verified .NET SDK 10.0.405 / CoreCLR
10.0.16 and reran real managed tests on the unchanged V196 code. Windows/macOS
and owner-GPU performance are not validated; no owner binary replaced.

V211 sorts compact transparent source indices rather than whole MeshKeys:
ordered extraction reversal, stable binary64 byte sort with signed-zero ties,
comparison fallback, then one inverse permutation. Existing upload staging
contains all transient scratch; no allocation. Differential reference validates
3,220,290 full records (signed extremes, zeros, subnormals, exact ties and guards).
Five actual paired 100k transparent scene runs: submit p50 equal88.281→69.768ms,
depth64 85.970→73.711ms, requested100k layers87.725→72.910ms. Exact five entire
RGBA frames (including 10k/100k eight-overlap fixtures), same scratch/draw counts.
Not 60Hz in software GL; see [PROGRESS.md](../PROGRESS.md) for alternatives,
complete times and limitations.

V210 coalesces only adjacent equivalent draw keys in the sorted transparent
range, without changing its depth or extraction order. Rigid transforms,
instance appearance and skin poses reuse existing staging in exact order.
Actual overlap matches the independent singleton draw sequence, including
camera reversal, ties and separated A/B/A material keys. Six real alpha
frames compare byte-for-byte to V209. Matched 10k homogeneous scene draws
10000→1 with submit p50 34.705→9.178ms; runs of 16 material keys 10000→625,
37.207→14.150ms. Fully interleaved materials remain 10000 draws. Scratch
unchanged. Actual 100k homogeneous transparent objects one draw still
p50 90.662ms on software GL, not real-game 60FPS. See [PROGRESS.md](../PROGRESS.md).

V209 adds explicit shared PBR transparent mode, separate from cutout and
legacy opaque materials. The existing draw scratch is partitioned; clip W
sorting with extraction-order ties occurs before upload staging is reused.
Straight alpha preserves opaque depth and skips opaque shadow silhouettes.
Real SDL/Mesa readbacks validate sorted rigid/skinned overlap, texture/tint
coverage, single/cascade shadows, capacity, version/flags/reload, GL state
restoration and actual incomplete FBO error. Mesa GL4.5, forced GL3.3 with
ARB indexed blending, and forced GL3.3 without that extension all pass,
with four exact cross-profile frame comparisons. GLEW experimental flags
were insufficient and are not used to select unsupported calls. Five matched 100k opaque
benchmarks showed plain submit median ~3% higher, PBR complete essentially
unchanged; no zero-overhead claim. Lazy capture of the contiguous blend pass
reduced actual 10k transparent draw median from 79.086 to 68.195ms relative to
per-item capture. The feature still sorts whole objects, not individual
triangles. See [scene](scene.md#3d-transparent-shared-materials) and
[PROGRESS.md](../PROGRESS.md).

V208 borrows sparse pool storage once after checked read acquisition, uses
exact dense entity membership (index and generation), and bounds the view
lifetime to the structural phase. Scene visibility uses the same primitive
for local/ancestor access; no per-entity state or extra allocation. Actual
100001-row visibility p50 decreased 13.3–49.5% across four mixed/parented
cases; software GL end-to-end gains were small and p95 variable. Eight
actual raster captures match V207 byte-for-byte, two regressing prototype
variants were discarded. See [ECS](ecs.md), [scene](scene.md) and
[PROGRESS.md](../PROGRESS.md) for benchmark details and limitations.

V207 replaces the three generic 3D point/vector transforms for each
2D sprite with one validated XY plane projection in the scene module.
It preserves double intermediates, finite narrowing/corner validation,
culling, painter order and asset handling. 20,000 arbitrary finite affine
inputs and actual 100k mixed projection differential checks pass. Median
isolated projection p50 4.957→2.067ms; full software GL submission improved
in three of four tested texture-slot workloads, not in every case.
Seven real RGBA comparisons are byte-identical; 11/11 raster/demo tests
pass. The experimental texture cache was discarded rather than retaining
an unproven optimization. See [scene](scene.md#ecs-2d-submission-benchmark)
and [PROGRESS.md](../PROGRESS.md) for precise timings and limitations.

V206 adds a caller-owned clipboard adapter shared by immediate and
retained text editors. Only explicit admitted focused input actions access
it. Copy/cut use exact selected UTF-8 bytes; cut waits for successful write.
Bounded paste reuses scalar insertion, releases borrowed data once, rejects
invalid provider results and cannot also submit a console command. Real
isolated SDL offscreen copy/cut/paste and ordinary UI regression suites
passed; owner clipboard and cross-application compositor interoperability
were not tested. Matched normal 8B/2048B edit benchmarks were comparable,
with 8B additional UI context reserve and no per-node or per-edit core
allocation. Exact measurements and limitations are in
[PROGRESS.md](../PROGRESS.md).

V205 indexes actual Node rows once and collects twenty optional sparse
capabilities through their existing dense ECS pools. Larger pools use
indexed Node probes, empty pools skip all per-node queries. There is no
new per-node state or allocation. Tests cover unrelated non-node members,
sparse relocation, mutable interaction, invalid frame rejection, and exact
geometry hashes in eight benchmark workloads. Five matched Release runs
with 10000 children reduced layout median 3.964→3.506 ms for plain rows
and 4.044→3.602 ms for mixed capabilities; scratch/ECS bytes unchanged.
Both real dark/light SDL demo captures are pixel-identical to V204,
and twelve actual UI runtime regressions pass. See
[PROGRESS.md](../PROGRESS.md) for variable tails, method and GPU limits.

V204 contains ordinary propagating C++ exceptions from native job or
system callbacks. Worker and caller finish the assigned batch once; serial
and nested pool counters and the callback guard are restored. Scheduler
ends checked access scope and structural lock even when a system throws,
reports the failed system in stable order, and stops later batches. The
new failure statuses do not imply rollback or containment of untrusted
native code. Exact V203 subprocess regressions (five paths) and current
Debug/Release/ASan/UBSan/targeted TSan results are documented in
[PROGRESS.md](../PROGRESS.md). Matched Release dispatch benchmark found
variable timings, not a general speedup. Actual GL and local TLS tests
passed; owner hardware and public WAN were not tested.

V203 reproduced a permanently lost schema pin after foreign-thread
bundle destruction in V202: bundle metadata freed, one reference retained
and reload remained ASSET_BUSY. V203 checks owner admission before any
pin-side AssetServer access, returns BUSY without consuming the bundle on
foreign/reentrant destroy, and preserves session ownership for retry.
Owner destruction releases all exact pins, reports the first invalid
unpin and consumes metadata. The bundle retains the exact pinned file
pointer; no repeated mutable AssetServer slot lookups when registering
the immutable graph. Tests register genuine independent ECS worlds on a
background thread during unrelated owner asset churn and verify all
required defaults, plus real foreign session mutation and later reload.
Targeted TSan passed 3301 independent worlds; ordinary 20200 and
ASan/UBSan 3546 in the full suites. Matched 64-file Release benchmark,
five interleaved 256-registration runs, pin median p50 10.119→9.578µs,
register24.345→23.684µs (variable tails). No general performance/race-free
claim. Real modded SDL/Mesa/client/server exact-byte save/connect and
rejection 2/2. See [schema ownership contract](schema.md#asset-backed-custom-ecs-components).

V202 reproduced three ordinary C++ callback exceptions against exact V201:
worker decode terminated the process (exit 134), owner finalize left a
pending job and mutation guard stuck, and destroy left an invalidated
entry with retained storage. The new boundary contains decode/finalize
errors with exact phase diagnostics, preserves ready revisions, reclaims
engine-owned memory, and attempts native cleanup once. Destroy exceptions
are counted, not retried; successful reload remains published, and server
teardown reports cleanup failure while still joining workers and freeing
arena/metadata. Tests also cover failed initial finalization, cancelled
running decoder, exact shutdown join and foreign/reentrant teardown refusal.
100 repeated Debug and 100 repeated Release fixture runs pass in addition
to the complete suites. Direct targeted LSan was attempted and blocked by
Cloud ptrace; no native sandbox or external leak-free claim. Identical
normal asset fixtures retain exactly the same payload and malloc counts;
only +8B owner metadata. Matched raw lookup median p50 9.82→10.50ns,
p95 12.40→13.05ns under variable Cloud, same 91B compiled hot lookup.
Actual river remains 1411 ticks, same 905544B asset payload and RGB
byte-identical. See PROGRESS for all workload measurements. See
[AssetServer callback contract](assets.md#threading-and-memory).

V201 adaptive AssetServer arenas reduce actual user-visible CPU asset
storage without moving live pointers. Five interleaved Release runs with
10k live resources, same 4096 target: 41,388,890→508,890B (single uint64),
→5,478,890B (aligned nested custom), →1,308,890B (native 4x4 RGBA).
The nested case adds 20,000 malloc calls; eager initial reserve preserves
the prior capacity and allocation count. No blanket latency improvement.
Actual same Veinbash river scenario, identical 1411 simulation ticks,
geometry/draws/renderer scratch, payload 1,566,237→905,544B (-42.2%).
Three differing RGB pixels at 960×640; Mesa, not owner GPU performance.
See [AssetServer](assets.md#threading-and-memory) and PROGRESS for exact
load/RSS measurements.

V200 adds an explicit local host authorization gate to typed RPC before
request dispatch, binds replies to the exact admitted endpoint/peer generation/
call/method, and retries malformed/denied errors inside the existing bounded
incoming slots. It does not change the wire format or authenticate peers
by itself. Veinbash's actual server now uses per-method phase permissions;
TLS, credentials, authoritative ownership, fog and domain checks remain
separate. Verified local clients at 8/16/32 seats, actual 4096-row snapshots
for two seats, reconnect and restart. In the 32-seat Cloud fixture, server
peak RSS 32,500 KiB, staged authentication 88–138 ms (mean 110.72 ms).
This is a local integration measurement, not public WAN or arbitrary-N scale.
The initial dynamic dependency scanner could not resolve the isolated Cloud
LuaJIT path; explicitly setting the Cloud build RPATH resolved it without
changing project sources. Matched raw loopback baseline/candidate Release
benchmarks (pinned one CPU, three interleaved runs, 256 measured each):
median of p50 5.801→5.741µs and p95 6.121→6.201µs, variable p99; no
meaningful speed claim. Rpc endpoint and MethodSchema sizes are unchanged
(120 and 32 B), TypedEvent +8 B for endpoint binding. See [RPC](rpc.md#typed-methods-and-host-authorization).

V199 restricted scoped Lua uses V3 selected-field projection and explicit
host component/field grants plus a required scope component. Actual 100k
two-component rows, full57→selected8 bytes per row (−86%). Final two-run
median of p50s 41.947→35.927ms (−14.4%); p95 full119.471/47.815 and
selected38.285/37.821ms, variable shared Cloud. Metadata792B and cap879B
adapted 8→2 rows in the exact fixture; wide ungranted 32KiB component did
not govern row scratch. Final 96/96 Werror and 96/96 ASan/UBSan with actual
CLR, real GL3/3. Not full-game simulation performance, nor a network
authorization/sandbox claim. See [scoped Lua](ecsdb.md#scoped-projected-luajit-queries-v199).

V198 native V3 multi-component selected projection: actual 100k rows,
same two component values, full 73 -> selected 8 canonical bytes/row,
wire scratch at batch128 9,344 -> 1,024 B. Median of four run p50s dense
8.545 -> 3.821ms, sparse-mixed 12.838 -> 7.616ms. Actual C# V3 tests and
previous unmodified V197 C/C++/C# ABI binary compatibility pass. V2 final
p50 retained within roughly 2.5% of previous baseline under shared Cloud
variation. See [V3 query](ecsdb.md#multi-component-selected-field-queries-abi-v3)
and PROGRESS for complete measurements and limitations.

V196 restricted LuaJIT query benchmark: real 100,000 ECS rows, rich
8-field reflected component, one Lua field sum validated across 23 scans/batch
(3 warmups, 20 measured). On serial pinned Cloud Release, one-row batches
54.383/67.091ms p50/p95; 64-row batches 29.561/38.088ms,
256-row batches 29.517/30.588ms. Scratch 301/4,648/17,896 bytes; VM peak
61,322/70,005/96,501 bytes. Reverse-order 100k repeat: 51.506/61.258,
31.365/71.611, 32.726/37.013ms respectively; shared Cloud tails vary.
A batch-256 full projected query remains too
costly to run on 100k entities at 60Hz as a whole-frame operation, and
does not measure RTS FPS. See [restricted ECSDB queries](ecsdb.md#restricted-luajit-runtime-queries).

Jolt primitive comparison: 100,000 dynamic spheres + floor, 180 fixed ticks,
p50 23.762ms versus Bullet 252.650ms; p95 210.367ms versus 312.744ms, process
peak RSS 163,460 versus 314,848 KiB. See [the complete workload and limitations](physics-jolt.md#measured-isolated-ecs-workload-26-december-2026).
Different sleep/contact policies, isolated physics, serial Cloud; not full-game FPS.

V187 native query differential: 10,000 mixed/near-boundary Jolt volumes,
zero native-oracle mismatches. Actual 100,000 sweep and local volume queries:
p50/p95 1.90/2.34 µs and 0.51/0.79 µs; eight broad 100k-root volumes
28.24/35.62 ms. See [query workload and limitations](physics-jolt.md#native-query-measurements-v187).


V188 native sensor regression: 20,000 solid/mixed selector volumes and
15 actual sensor pairs against native exhaustive narrowphase, zero mismatches.
100k dynamic + 1k sensor isolated comparison verifies all root identities and
event history; Jolt 27.124/225.022 ms p50/p95 vs Bullet 287.519/351.209 ms.
[Workload and caveats](physics-jolt.md#native-sensor-measurements-v188).

V189 actual native point/fixed joint fixtures: shared Bullet/Jolt tests,
linked-pair exclusion and pending cancellation, all anchor identities checked.
[Native constraint measurements](physics-jolt.md#native-constraint-measurements-v189).

V190 native body batch: actual pending read/write, ray/sweep/volume/overlap,
original native activation order, removal/reuse, early teardown and fault
without ECS publication. Repeated 100k actual point/fixed first tick
58.551/61.703s → 0.339/0.334s; full method, steady-state tradeoffs and
separate destruction timing are in [V190 measurements](physics-jolt.md#native-cold-insertion-measurements-v190).

V191 actual Jolt asset-owned zero-margin convex hull tests: shared native
shape identity, rotated COM/root geometry, real sweep/volume/sensor and
reload with attached joint, preflight refusal of 257 extreme vertices and
retry, duplicate-rich source accepted. [Workload and limits](physics-jolt.md#native-assetserver-convex-hull-measurements-v191).

V192 actual static CCW triangle mesh: shared native BVH, exact open U
gap and slope, front/back primitive ray/sweep/volume and sensor behaviour,
native sleeping-body teleport/reload/removal, joint and shape lifetime,
compressed-geometry refusal before mutation. The 10k body / 131072-triangle
grid passes the original 1 mm drift and settling criteria. 100k large-grid
test fails on 0.166495m worst lateral drift; not declared stable.
[Native measurements and limitations](physics-jolt.md#native-static-triangle-surface-measurements-v192).

V193: exact native reproduction of the V192 sphere/mesh drift and
conservative native face-witness reduction. Genuine floor+wall corner,
exposed edge, shallow distinct planes and all 32 overflow contacts verified.
The original 100k sphere/131072-triangle grid passes twice (0.000000m reported
lateral drift; original 1mm threshold). p50/p95 20.537/167.814ms, isolated
settled-heavy solver workload, not full-game FPS or active 60Hz.
[Reproducer and workload](physics-jolt.md#spheremesh-native-face-witness-reduction-v193).

## Performance requirements

Use identical inputs, compiler flags, budgets and timing method before/after;
report repeated p50/p95, memory and work counters with hardware and scenario.
Keep synthetic 100k ECS queries, solver bodies, render submission, complete
frames and multiplayer simulation separate. A performance goal of 100k units
does not mean all units should be rigid bodies at 60 Hz. Do not invent FPS
from software GL or isolated CPU work. Document regressions as well as wins.


V194 native compound colliders: shared exact convex shape across actual
standalone/child references, dynamic authored COM and analytic inertia,
rotated geometry, true gap, sensor query/root deduplication, joint reload,
native preflight refusal and fault/reuse. Two 100k actual compound-root runs
(200k primitive children) passed every original height/speed settling check:
median p50/p95 47.881/304.535 ms. Isolated physics, not 60 Hz/full game.
At 10k zero-margin compound hulls Jolt uses one native hull for 20k children.
[Measured workloads and limitations](physics-jolt.md#native-compound-measurements-v194).


V195 native full-shape linear cast CCD: separate explicit world policy and
portable sparse tag, actual thin-wall/long-box off-axis impact, native
threshold/penetration, both moving sources, joint filtering, compound and
front-face triangle targets, atomic fault and replacement/reuse. Legacy
Bullet swept-sphere behavior unchanged. Lua/ECSDB canonical 364 B snapshot
restores the native tag and actual solver impact. Actual active repeated
100k source bursts (12 ticks, two runs) verify 2.4 million real stops;
separate discrete control verifies 2.4 million actual crossings.
100k full CCD median p50/p95 399.598/599.418 ms; active work is not 60 Hz
or whole-game FPS. [Measured workload](physics-jolt.md#actively-casting-bodies-measurements-v195).

## V216 orthographic camera regression evidence

The full Release Werror profile with rendering/audio, UI, examples, tools,
editor and TLS registered 265 tests. Initial serial execution passed 262;
the remaining three (SDK audio consumer, audio module, audio demo) failed
because an externally forced SDL dummy driver overrode the test's own
`SDL_SetHint` call. Unsetting SDL audio-driver environment overrides and
rerunning the exact three tests passed all three; 265 distinct tests passed
across the two runs, not one uninterrupted green run. Real game smoke,
pack/runtime, menu, editor and TCP/TLS tests ran on the Cloud, not owner GPU.

The renderer-focused ASan/UBSan profile ran 17 actual test executables
(including SDL/Mesa OpenGL), all passed. A separate CPU LSan attempt was
blocked by the Cloud ptrace restriction, so there is no leak-free claim.
The 13 old LOD frames, six ECS render frames against the rebuilt V215
renderer, and 11 skeletal frames were byte-identical. Nine current ECS
frames were exact across GL4.5 core, forced GL3.3 ARB indexed and forced
GL3.3 shared blend state. Orthographic real PBR, fog, transparent order,
shadow cascade and LOD cases were validated, not just matrix equations.

Optional Bullet/Box2D/Jolt and .NET aggregate profile separately reran
on V216 after Cloud SDK recovery: 99/99 ordinary (21.87s), 99/99
ASan/UBSan (32.31s), actual .NET SDK10.0.405/CoreCLR10.0.16 and
installed consumer. The initial restored SDK's default built-in profiler
caused 11 reproducible UBSan failures at its TLS accessor; ordinary
99/99 had passed. Explicitly rebuilt both official Jolt packages with
its unused optional profiler OFF and retained the failure evidence.
No Jolt source change or sanitizer suppression. See [SDK build](physics-jolt.md).
No native Windows/macOS, owner GPU, WAN or general 100k-unit game performance
guarantee follows from these tests.

## V217 retained attachment LOD regression evidence

The actual typed AssetServer, attachment and anatomy-region ECS update
followed by native LOD update produced 2,000 unintended mesh transitions
in 1,000 distant frames before the fix. The corresponding baseline
fixture failed. After reconciliation, zero distant and zero jitter-frame
transitions occurred; actual equipment changes, upper/lower threshold
crossings, hiding/showing and stale selections were checked. Exact entity
identity and allocated ECS bytes remained unchanged. This is measured
state churn, not a measured frame-time improvement.

Relevant Release Werror tests 18/18 (213.60s), including real SDL/Mesa
OpenGL presentation/packed/mod smokes; targeted ASan/UBSan 2/2 (0.33s).
A separate actual game fixture authored hysteresis .2 in a temporary
editable visual catalog and resolved 15 shared native LOD sets with 10
explicit policies. Actual gameplay delivered 9 timber in 27.70 simulated
seconds, and 60 FPS cap sequencing passed (121 draw starts, minimum
550.528 ms with software GL). Production authored visuals remain unchanged.
The default capture differs from V216 at one of 1,024,000 RGB pixels,
with 15 resolved sets and no optional policies, 121 draw starts/minimum
555.141 ms in software GL. Both images were inspected.
No general performance guarantee, new full aggregate count or owner GPU
validation follows from the targeted test suite.

## V218 particle ordering

Actual old and new GL draws of 257 overlapping rotated/tinted sprites with
repeated depths match the independently ordered reference exactly (1,157
non-black pixels), preserve source data and match across Release/ASan/UBSan.
Real scene occlusion, zero submission, overflow and invalid input remain
covered. CPU reference fixture covers 1,222,032 complete sprite records,
both native radix and forced comparison paths, already-ordered bypass and
scratch sentinels. Existing 3,220,290 complete mesh-record permutations were
retested using the shared sorter. Release Werror 39/39 (7.64s) and
ASan/UBSan 11/11 (5.82s) with actual SDL/Mesa OpenGL.
Real default Veinbash game delivered 9 timber in 27.70 simulated seconds,
with 9 extraction events/99 particles; frame cap60 sequencing passed
(121 starts, minimum 489.696 ms software GL). Final evaluated image differs
from V217 at 66 of 1,024,000 RGB pixels, visually unchanged.
See [measured CPU preparation](scene.md#3d-particle-ordering) for performance
and capacity arithmetic. No owner GPU FPS or full game throughput claim.

## V219 shared scoped alpha-state regression

The prior V218 particle draw actually failed to preserve another draw
buffer in GL4.5 core, GL3.3 ARB and GL3.3 with the indexed factor extension
disabled. The fixture uses opposite buffer-zero/one enable states, distinct
indexed factors/equations when supported, a nonopaque destination, and an
actual incomplete framebuffer error after drawing state has been captured.
After the fix all three profiles preserve the unrelated buffer, restore
blend/depth/cull on success/error, keep the original draw error, and retain
destination alpha. Complete 257-particle RGBA frames equal V218 on all
three profiles. Nine prior PBR ECS captures equal the actual new captures
on each of the three profiles. Release Werror39/39 (7.57s), core-profile
ASan/UBSan11/11 (6.13s). Final header-only cleanup reran Werror5/5 (2.65s) and
actual ASan/UBSan particle draw on all three profiles, each exact RGBA.
Real default game 9 timber/27.70 simulated seconds, 9 extraction events
and 99 particles, 121 starts/minimum 531.735 ms with cap60; final screenshot
differs at 65 of 1,024,000 RGB pixels from V218 and was visually inspected.
No actual owner GPU or LSan claim.

## V220 keyboard activation

Actual Veinbash SDL menu-exit baseline reproduced absent button focus.
The revised menu responds to initial Tab, pointer outside release without
activation, Shift+Tab, Tab and Space, suppresses repeated activation, and
executes the same ECS action. The 960×640 focused actual framebuffer was
inspected; Exit has the authored accent, prior unfocused capture 1280×800.
Core regression covers legacy raw routing, opt-in semantic click with no
pointer press/release, mixed Tab/activation and pointer priority, disabled
control, modal trap and invalid second typed reducer. Layout retains the
same allocation count. Relevant Release Werror 30/30 (43.40s), final
explicit diagnostic argument parser test 1/1 (0.01s). ASan/UBSan 11/11 (2.97s), including actual SDL menu Exit and Settings.
Final paced keyboard capture passes both Release and sanitizer builds; the
960×640 complete RGB frames match exactly. No owner GPU, full aggregate
or leak-free claim.

## V221 keyboard reveal in ordinary scroll containers

An actual ECS baseline test failed because ordinary offscreen focus targets
were skipped. New regression covers two-axis nested reveal, reverse/wrap,
oversized targets, impossible clip with no partial scroll, disabled and
hidden controls, default and null route compatibility, pending scroll,
stale input, pointer arbitration, modal scope and typed slider after
relayout. A virtual-list fixture with the optional flag preserves existing
100,000-item seek and rebind. Actual OpenGL fixture verifies clipped and
revealed pixels. Actual SDL UI demo Tab reveals the text field (128 px
scroll), with 1120×700 screenshot inspected. Normal demo 1120×700 capture
pixel-identical to V220, 7,992 vertices, 10→12 draw commands because of
explicit scroll clipping. Release Werror32/32 (41.94s), ASan/UBSan14/14
(4.06s), actual SDL/Mesa OpenGL. The complete 128×128 RGBA fixture and
1120×700 SDL focus demo BMP match exactly across Release and sanitizer.
No owner GPU, native Windows/macOS, full aggregate or leak-free claim.

## V222 exact packed entry and borrowed canonical key

Actual package fixture contains 20,000 shared-prefix 16-byte files; compare
exact V221 baseline static library/tool with final V222 builds in alternating
trials. Every read and native resource was verified, all released; see
[measured workloads](assets.md#direct-immutable-package-entry-access). An
80-byte budget reproduced actual baseline failure because of copied 93-byte
key, and succeeds with exact 64-byte resident after removing duplicate keys.
Pack tests cover valid and empty direct entries, copied/foreign/misaligned/
one-past/null/wrong-size entry requests, concurrent exact reads, mutation of
mounted snapshot and checksum failure. Real AssetServer covers normalized
alias, variants, independent memory key ownership, reload, missing-key async
error, canceled/revived stale generations and final cleanup. Targeted
pack/server tests 2/2; aggregate Release Werror39/39 (86.08s), including
actual packed runtime, CLI and Viewer; external SDK consumer1/1 (5.71s),
standalone assets module12/12 (0.35s). ASan/UBSan15/15 (0.69s) and
actual verified 196-asset package/SDL/Mesa game under sanitizer: 9 timber
in 27.70 simulated seconds, 9 extraction events/99 particles, cap60
121 draw starts/minimum 620.148 ms software GL. Actual screenshot 17 of
1,024,000 RGB pixels different from V219 default; inspected. No owner GPU,
full aggregate, LSan, or whole-game performance claim. See measured owner
enqueue-only regression in the asset guide.

## V223 compact mounted TOC

Actual 20,000-entry V222 package: two sets of 13 alternating measurements,
every trial verifies all payloads and 200,000 deterministic permuted-key
lookups. Exact native metadata decreases from 2,980,184 to 2,500,184 bytes;
the timings differ modestly in both directions. No general speed claim.
See [mount/lookup measurements](assets.md#compact-mounted-package-metadata).
Empty packages retain no dummy array; two short keys and variable-length
keys (including UTF-8 and longer than a wire record) retain only native
entries and contiguous canonical keys. Existing snapshot, direct-entry,
reload, checksum and async lifecycle checks pass. Release Werror39/39
(90.78s) incl actual packed runtime (78.01s), Viewer and CLI; external
SDK1/1 (6.00s); independent assets module12/12 (0.36s); ASan/UBSan15/15
(0.60s). Actual 196-asset verified package in SDL/Mesa sanitizer game:
9 timber/27.70 simulated seconds, 9 events/99 particles, 121 draw starts,
minimum 626.202ms with cap60; inspected final 1280×800 frame is RGB
pixel-identical to V222. No owner GPU, LSan, full aggregate or FPS claim.

## V224 mixed sparse table predicate cache

Real 100,000-entity native query workload, every iteration validates all
matched counts and values, zero additional requested world/cursor bytes.
13 alternating baseline/candidate process pairs, each 31 timed/5 warmup
samples. [Full timing/table](ecs.md#interleaved-sparse-driven-table-predicates-v224)
includes the slight single-table regression and exact higher-table fallback.
Native test uses 64 distinct interleaved tables, two independent cursors,
mixed required/excluded sparse and archetype terms, exact driver order,
both real columns, version invalidation and requery after mutation.
Targeted ECS2/2 (0.16s). All 269 enumerated Release Werror tests passed:
266/266 (556.53s) with SDL dummy environment, and separate SDK/audio3/3
(6.58s) without inherited dummy driver, including actual SDL/Mesa client,
editor, real local TCP/TLS multiplayer up to 32 clients. Targeted
ASan/UBSan43/43 (11.97s) with actual SDL/Mesa render and gameplay.
Actual 196-asset package sanitizer client: 9 timber/27.70 simulated seconds,
9 events/99 particles, 121 draw starts/minimum 613.653ms cap60, inspected
1280×800 frame RGB pixel-identical to V223.
Optional pinned Jolt/Bullet/Box2D and .NET 10 aggregate revalidated:
99/99 Release (22.26s) and 99/99 ASan/UBSan (33.21s), including actual
managed test and native physics tests. No owner GPU, Windows/macOS/WAN,
LSan or whole-game FPS claim.

## V225 portable SDL3 CMake dependency

No renderer, audio or game runtime code changed. Official SDL3 CMake
configuration with pkg-config disabled: separate platform1/1 (0.17s)
and audio2/2 (0.34s); forced SDL3 config-disable pkg-config fallback:
platform1/1 (0.13s), audio2/2 (0.33s). Both disabled: configuration rejects
with exact SDL3 missing diagnostic. Native ldd confirms all four test
executables resolve the same actual libSDL3.so.0.

Full Werror build for both producer discovery methods, targeted module
boundaries/SDK/actual SDL/Mesa GL and audio10/10 (config11.75s, fallback8.21s).
Exported platform/audio link to one stable imported dependency name.
Relocated SDK cross-discovery config producer → pkg-config consumer6/6
(0.50s), pkg-config producer → config consumer6/6 (0.49s). Both default SDK
consumer fixtures also pass including exact installed header and path checks.
Headless physics SDK with SDL config disabled1/1 (5.06s), no SDL imported
target or helper installed. Actual packed client smoke1/1 (80.27s);
targeted ASan/UBSan platform/audio/GL5/5 (1.10s). Build restored to
config-first discovery policy. Native Windows/macOS, owner GPU, LSan
and general FPS not claimed.

## V226 native dependency discovery without pkg-config

Standalone script Werror: direct native shared LuaJIT (PkgConfig disabled)
3/3, distribution pkg-config route3/3, explicit official installed static
archive3/3. Actual ldd/readelf/nm confirm the same native shared library for
both shared modes and real static LuaJIT symbols without a LuaJIT shared
dependency in the archive case. An explicit wrong library (actual SDL3)
and missing header/library paths reject with the compatible-LuaJIT diagnostic.
Compile/link probe checks Lua 5.1 and used LuaJIT symbols without running a
target binary. Static script tests do not establish native external Lua
module loading or native Windows/macOS support.

Full main Werror build with PkgConfig disabled (official SDL config, native
LuaJIT path, Fontconfig imported target) 266/266 tests (617.49s), plus
SDK/audio3/3 separately without dummy environment (7.30s), total269/269
including actual SDL/Mesa, game and local 32-player TLS fixture. Relocated
SDK rejects an explicitly unusable LuaJIT without publishing target.
Default pkg-config producer also builds, targeted23/23 (9.94s).
Cross-discovery direct producer→pkg-config consumer6/6 (0.51s) and
pkg-config producer→direct consumer6/6 (0.51s); same stable exported target.
No-pkgconfig ASan/UBSan19/19 (1.36s); verified 196-asset packed sanitizer
game 9 timber/27.70 simulated seconds, 9 events/99 particles, 121 draw starts,
minimum658.759ms cap60; inspected final 1280×800 RGB frame exact V224.
Optional physics/.NET no-pkgconfig aggregate99/99 Release (23.50s) and
99/99 ASan/UBSan (37.86s), actual managed runtime and Jolt/Bullet/Box2D.
No owner GPU, native Windows/macOS, LSan or whole-game performance claim.

## V227 single target-private compiler warning policy

49 CMakeLists and 235 duplicated warning invocations consolidated. All
706 generated GNU compile commands matched V226 exactly (file/output/
complete command); actual Werror build had no compile/link work.
Configure-only CMake fixture validates GNU/Clang/AppleClang/MSVC-style/
unknown branch selection and PRIVATE scope, not native MSVC execution.
Targeted main10/10 (11.43s) including relocated SDK and actual SDL/Mesa
render/audio; independent ECS2/2 (0.18s), script3/3 (0.04s). Actual
standalone dedicated server built with PkgConfig disabled; authored headless
fixed ticks, option validation and ELF presentation-dependency check passed.
Optional native physics/.NET100/100 Release (24.47s) and100/100 ASan/UBSan
(37.95s) including new policy fixture. Full main V226 was verified with
269 tests; V227 does not claim another full main suite. No native Windows/
macOS, owner GPU, LSan or runtime performance claim.

## V228 actual 100k MatchRuntime CPU workload

Independent Veinbash Release build, no PkgConfig, Werror, 2 participants
(one worker plus caller pinned to CPUs 0,1). The actual MatchRuntime runs
20 idle, 20 fog-stable and 20 active fixed ticks with 100,000 Lua-prefab
actors, two owners, real group formation, extraction and combat. These are
expanded test fixtures, not a fully populated production map. Reproduce
from the repository root with the standalone CPU build:

```sh
cmake -S examples/veinbash -B out/match -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON \
  -DVEINBASH_CLIENT=OFF -DVEINGINE_TESTS=ON
cmake --build out/match --target veinbash_match_runtime_test -j2
out/match/veinbash_match_runtime_test examples/veinbash/assets --scale 100000 2
out/match/veinbash_match_runtime_test examples/veinbash/assets --dense-scale 100000 2
```

Seven alternating baseline/candidate pairs per map, median across runs,
all milliseconds (not rendering FPS):

| Full tick | Simple 512² before → after | Weighted 1024² before → after |
| --- | ---: | ---: |
| Idle p50 | 5.309 → 4.207 | 6.189 → 5.011 |
| Fog-stable p50 | 3.696 → 2.579 | 4.400 → 3.307 |
| First active | 641.416 → 97.772 | 245.954 → 256.796 |
| Active p50 | 40.077 → 37.482 | 58.699 → 55.185 |
| Active p95 | 54.612 → 55.881 | 160.910 → 147.457 |

Movement/fog hashes, moved counts, stock (0+3+0=3) and target health81
matched every pair. No additional tracked ECS/actor/terrain/stock/fog bytes.
Strictly unweighted zero-dilation direct LOS routes can use a conservative
separating-axis sufficient proof outside the padded blocked rectangle;
uncertain/weighted/dilated/out-of-field segments retain exact DDA. Differential
36k cases, 28,431 exact DDA comparisons and 4,737 new sufficient proofs.
Read-only fog collection now uses const ECS columns; old read-lock failure
reproduced. 100k emitter benchmark unchanged/moved medians 3.923→2.653ms
and 10.709→8.725ms, same fog storage and visibility. Reported simple p95
and weighted first-tick regressions are retained; dense 20Hz not stable.

Actual standalone CPU Werror54/54 (7.45s); tightened DDA comparison
rebuilt and passed. Targeted ASan/UBSan5/5 (5.31s), both actual 100k
modes also passed with identical hashes/stock/health/moved counts; leak
checking disabled on Cloud. Actual shipped initial map has 13 live actors
(128 cap), 2405 live ECS (4096 cap), 16128 cells, 16.667ms step.
Actual SDL/Mesa GL renderer2/2 (20.53s), 196 packed
assets verified, packed game delivered 9 timber in 27.70 simulated seconds,
9 contact events/99 particles, 756 visible meshes/25 draw calls, 121 starts
minimum568.530ms cap60, actual HUD/route/skin/harvest/fog PASS. Inspected
1280×800 frame; 53/1024000 differing RGB pixels versus V226. No intentional
visual change, owner GPU, Windows/macOS or whole-game FPS claim.

## V229 weighted flow construction on real dense sim

Temporary instrumentation on the actual 100k weighted MatchRuntime
showed a logistics tick of 130.005ms (109.170ms route construction,
14.204ms parent-tree preparation, 6.282ms access snapshot). First group
route construction104.458ms, tree13.107ms. Separate phase sample of two
million-cell builds: clearance25.480/18.844ms, initialization29.122/28.351ms,
Dial queue63.764/61.507ms (4 buckets). Profiling code was removed.

Integral row-major vertical rolling sums reuse the existing field heap
scratch and count each blocked cell once in its clipped window; no new
allocation. Cardinal parents are ordered by absolute neighbor index
(north, west, east, south; absent directions on width-one grids), so a
weighted equal-key tie compares its canonical direction directly instead
of decoding and bounds-checking a known parent. Public graph digest
742e7a34ff116945 (2,066,364 queries) unchanged. Independent footprint oracle
checks every target on 13×17, 17×13, 3×21 and 21×3 maps, multiple physical
radii including exact edge contact and the next representable float above,
blocked-cell mutation and restore. Fractional raster unchanged.

Isolated real 1024² weighted field (same dense pattern, radius .55, one
core, three runs of seven goals); cold median60.008→54.421 row-only→52.117ms,
warm54.441→49.988→47.208ms, tree14.020→14.002ms. All native parent/distance
hashes and memory 17,825,888B/field identical. No FPS assertion.

Full MatchRuntime, seven strictly serial alternating pairs per map, same
fixture/participants/commands as V228. Medians in milliseconds:

| Full tick | Simple 512² before → after | Weighted 1024² before → after |
| --- | ---: | ---: |
| Idle p50 | 4.097 → 3.948 | 5.137 → 5.250 |
| Fog-stable p50 | 2.382 → 2.375 | 3.252 → 3.377 |
| First active | 76.874 → 95.233 | 259.576 → 269.056 |
| Active p50 | 38.191 → 34.392 | 59.532 → 55.187 |
| Active p95 | 51.158 → 50.452 | 159.426 → 161.823 |
| Group issue | 132.078 → 132.234 | 217.957 → 189.800 |

Identical fog/movement hashes, moved counts, stock (0+3+0=3), health81 and
tracked memory. Simple map does not exercise the changed weighted or
positive integral dilation branch, showing timing variation on this host.
Isolated field build and actual dense group-issue median improved; full
first tick and dense p95 did not. No claim of stable dense 20Hz or general
whole-game performance. Weighted DDA and congestion need further profiling.
Standalone CPU Werror54/54 (7.30s), ASan/UBSan5/5 (6.25s) plus both actual
100k modes with exact state; leak detector disabled on Cloud.

Actual SDL/Mesa GL renderer2/2 (11.42s); 196 packed assets verified,
packed game9 timber/27.70 simulated seconds, 9 events/99 particles, 756
visible mesh instances/25 draw calls; 121 starts min567.263ms cap60.
Inspected actual1280×800 RGB frame, 93/1024000 differing pixels versus
V228; no intentional art change. No owner GPU, native Windows/macOS or
LSan claim.

## V230 exact weighted segment integration

The existing DDA splits every segment at actual crossed cell boundaries.
The immutable field and map identity/revision are validated once per
line, the already-known integer cell coordinates are passed into the
shared swept-bounds proof, and unreachable cells reject before endpoint
interpolation. Finite comparisons avoid repeated general-purpose min/max
calls. The original rounded binary32 endpoints, actual physical radius,
swept raster fallback, traversal/cost accumulation order, and weighted
acceptance rule remain unchanged. No new per-cell data or allocation.
Uniform direct movement still uses the established proof.

The independent slow test uses public map raster/flow-edge queries rather
than the optimized swept-dilation proof: 102,400 segments, 39,677 accepted,
five cell sizes and mixed graph/physical radii, axis-aligned, diagonal,
coincident, fractional/edge cases, stale field, wrong map and invalid
arguments. Every accepted cost and rejected output matches exactly.

Isolated real 1024² weighted flow, three alternating runs × five samples
per variant, pinned one core. All per-query costs and decisions are hashed;
field storage remains 17,825,888B. Dense100k long segments, 2,316 accepted:
median286.318→143.411ms (range266.919–351.172→131.083–268.869), digest
5e2ac2824517af03. Open weighted20k, all accepted:635.431→285.636ms
(range593.574–825.141→241.026–374.681), digest833cb028d37035b2.

Actual full 100k MatchRuntime same fixture as V228/V229 (not a production
100k map, not graphics FPS). Seven strictly serial alternating pairs,
medians in milliseconds:

| Full tick | Simple 512² before → after | Weighted 1024² before → after |
| --- | ---: | ---: |
| Idle p50 | 3.992 → 4.082 | 5.031 → 4.686 |
| Fog-stable p50 | 2.408 → 2.413 | 3.033 → 3.041 |
| First active | 89.650 → 67.759 | 281.472 → 143.398 |
| Active p50 | 34.160 → 34.920 | 53.082 → 54.615 |
| Active p95 | 48.564 → 51.976 | 146.294 → 130.382 |
| Group issue | 139.338 → 122.175 | 180.029 → 184.853 |

All fog and movement hashes, resource conservation, target health81, moved
counts and tracked memory match. First active and dense p95 reductions are
real measured results, not stable20Hz. Dense p50/group issue and simple
p50/p95 regressions retained in the report. Earlier seven pairs (before
consolidating repeated field-current predicate, exact hashes) dense first
274.500→160.375ms and p95 142.790→149.993ms; host variance is substantial.
Standalone CPU Werror54/54 (7.40s); targeted ASan/UBSan5/5 (5.30s).
Both actual 100k modes under ASan/UBSan preserve hashes/stock/health/moved
counts. Leak checking disabled on Cloud. Actual SDL/Mesa GL2/2 (2.32s),
196 packed assets verified, actual game9 timber/27.70s, 9 events/99 particles,
756 visible meshes/25 draw calls, 121 starts min583.674ms cap60.
Inspected1280×800 RGB frame93/1024000 differing pixels versus V229. No
intentional art change, owner GPU/build, LSan, Windows/macOS or FPS claim.

## V231 exact crowd collision queries

The actual dense 100k MatchRuntime profile (20 active ticks) invokes
1,646,578 boolean-only sweeps and 2,013,782 detailed sweeps. Boolean
callers only need a clear/obstructed result, so continuing after any exact
intersection did unnecessary work. Preserve detailed stationary-first,
lowest arbitration-key blocker selection for repair. Reuse stationary
relative velocity/speed² and share the finite swept-circle clamp; exact
strict tangency and trajectory math unchanged. No persistent allocation.
100k independent binary32-scaled numerical oracle cases, 74,682 overlaps,
including exact tangent/adjacent representable float and zero-speed cases.

Temporary actual instrumentation, same movement/fog/stock/health/moved
hashes: dense boolean callbacks4,142,464→2,676,435, exactly 1,466,029
removed (after-first callbacks1,466,029→0), detailed2,157,422 unchanged.
Simple boolean500,828→358,466 (142,362 removed). Instrumented actual dense
boolean sweeps summed thread time237.58→166.88ms, detailed191.43→193.12ms,
detour392.71→313.69ms, route324.23→287.52ms, phase median plan25.770→25.341ms,
max133.449→126.300ms. These are instrumentation timings, not the clean
benchmark. Source restored; rebuilt Release executable exact byte match.

Isolated actual production `sweep_actors` compiled into fixture, real
100k-row spatial grid and 300k queries per mode, three alternating runs
of five samples each on one pinned core:

| Query | V230 median ms | V231 median ms | Outcome digest |
| --- | ---: | ---: | --- |
| Boolean only | 197.742 | 91.854 | 1e3805484edc6ab2 |
| Detailed blocker | 191.865 | 183.122 | 101815f91634334a |

Both modes exactly263,509 obstructed; detailed blocker identity and
classification identical, storage9,988,692B. Boolean time range
152.795–344.527→72.012–140.240ms, detailed140.223–312.609→128.663–304.302ms.
Actual production function, isolated crowd fixture, not full game FPS.

Full unchanged 100k MatchRuntime fixture, seven strictly serial alternating
pairs per map, median milliseconds:

| Full tick | Simple 512² before → after | Weighted 1024² before → after |
| --- | ---: | ---: |
| Idle p50 | 4.186 → 4.413 | 4.823 → 4.852 |
| Fog-stable p50 | 2.493 → 2.483 | 3.039 → 3.009 |
| First active | 92.349 → 77.061 | 156.804 → 170.089 |
| Active p50 | 37.821 → 37.291 | 52.927 → 54.268 |
| Active p95 | 53.316 → 52.815 | 138.352 → 131.279 |
| Group issue | 131.698 → 139.368 | 184.051 → 176.665 |

All hashes, stock conservation, target health81, moved counts and tracked
memory exactly match. Dense median/first and simple issue regressions
reported; isolated queries and actual callback count clearly improve, not
stable20Hz dense or production 100k. A prior five-pair early-exit-only
measurement had dense p50/p95 53.701/115.494→54.926/124.759ms, first
138.058→159.871ms; host variance substantial. Detour static checks and
remaining tail latency next. Standalone Werror54/54 (7.31s).
Targeted ASan/UBSan5/5 (5.82s) plus both actual 100k modes with exact
hashes/stock/movement/health. Leak detection disabled on Cloud. Actual
SDL/Mesa GL2/2 (2.63s), 196 packed assets verified, actual game9 timber/
27.70s, 9 events/99 particles, 756 visible meshes/25 draw calls, 121 starts
min593.412ms cap60. Inspected1280×800 frame52/1024000 differing RGB
pixels versus V230; no intentional art change. No owner GPU/build, LSan,
Windows/macOS or whole-game FPS claim.

## V232 local detour reachability and revalidated body witnesses

Actual dense100k MatchRuntime instrumented 20 active ticks: 115,045 local
searches, 1,429,202 candidate enqueues (195,676 already queued), 380,766
repeated reachable-cell validations and 622 repeated unreachable. Local
per-cell byte now memoizes reachability of the immutable field/destination;
failed edges can still be tried from other predecessors. A previous real
collision also provides an optional actual body index; revalidate this
witness with the new segment using the exact same swept overlap and
broad-phase float-rounded midpoint/circle and bounding box. If the witness
fails, continue ordinary grid enumeration; no inferred blocked destination,
no endpoint-only approximate shortcut. Detailed stationary-first stable
blocker choice, BFS/cardinal ordering and terrain checks preserved. No new
persistent bytes; bounded 1,089 × 4-byte local witness stack scratch (4,356B).

Actual instrumented dense380,766 witness revalidations, 377,463 hits,
3,303 misses, exact grid sweep count1,226,482→849,019. Simple48,085 attempts,
37,159 hits,10,926 misses, sweeps177,235→140,076. Exact actual state hashes.
Temporary instrumentation removed; rebuilt Release binary byte identical
to the measured candidate. Isolated actual private production sweep
query on real 100k actor grid, 100k groups of three incoming edges,
15 samples per version: median85.766→62.003ms (range65.004–131.907→
47.122–179.765), 299,287 obstructed, exact boolean digest f6484bd21baa7092
and grid9,988,692B. Explicit case first edge crosses actual body, second
approach clear; repeated occupied endpoint still obstructed.

Actual public MatchRuntime movement fixture search (600 deterministic
small authored layouts of off-center stationary bodies) gave exact
position/order/tick hashes for baseline and candidate in all600. A
negative control that incorrectly treats any failed edge as a permanently
inaccessible cell differs in66/600; seed549 never arrives in120 ticks
versus45 for the correct code. That concrete layout is a persisted game
movement regression; the negative control compiles then fails precisely
`failed incoming edge does not prevent a different valid approach`.
The correct runtime reaches the goal without teleporting/overlapping or
moving stationary blockers.

Full unchanged 100k MatchRuntime fixture, seven strictly serial alternating
pairs per map, median milliseconds:

| Full tick | Simple 512² before → after | Weighted 1024² before → after |
| --- | ---: | ---: |
| Idle p50 | 4.938 → 4.587 | 5.311 → 5.370 |
| Fog-stable p50 | 2.883 → 2.798 | 3.283 → 3.513 |
| First active | 106.132 → 106.845 | 182.202 → 187.531 |
| Active p50 | 45.213 → 44.327 | 58.045 → 60.421 |
| Active p95 | 88.957 → 77.992 | 163.603 → 149.790 |
| Group issue | 173.601 → 186.519 | 236.307 → 218.209 |

All fog and movement hashes, resource conservation, target health81,
moved counts and tracked memory match. Dense p95 improves while median
and first tick regress. The isolated query and actual enumeration count
improve; host timing variance is substantial. Static memo-only earlier
7 pairs dense p50/p95 57.702/161.192→58.981/158.987, first181.005→190.924.
Not stable20Hz dense, not production 100k content or graphics FPS.
Standalone CPU Werror54/54 (7.70s).
Targeted ASan/UBSan5/5 (5.85s), both actual 100k modes exact hashes/stock/
health/moved counts, leak detection disabled in Cloud. Actual SDL/Mesa
GL renderer2/2 (2.49s), 196 packed assets verified, actual game9 timber/
27.70s, 9 events/99 particles, 756 visible meshes/25 draw calls, 121 starts
min567.780ms cap60. Inspected1280×800 RGB frame94/1024000 differing
pixels versus V231. No intentional art change. No owner GPU/build/binary,
LSan, Windows/macOS or whole-game FPS claim.

## V233 reuse exact directed-edge evidence on expanded detours

Actual dense100k instrumentation (20 active ticks):63,379 detour calls,
51,666 wide-ring fallback searches. Narrow647,847 + wide578,635 swept
edges; wide repeats514,397 earlier exact edges (85,533 clear,428,864 blocked).
Static checks451,521 +400,617 with344,862 repeated. No contradictions.
Simple narrow84,541 +wide92,694 edges; repeated15,854 clear57,383 blocked.

Use a single bounded local window for both searches. The cell word holds
reachability/visitation plus tested/clear bits for the four cardinal
predecessors and the virtual actual start. A directed edge identity is
valid only within one immutable snapshot, same actor/radius and target
field; failed edge is not a blocked destination. Keep the existing
witness scratch. Reset queued membership after narrow failure and restart
wide BFS in original order; cache only immutable geometry, never a path or
first-step choice. State storage grows by at most1,089B stack per search
(16-bit instead of 8-bit per cell); witness/queue capacity unchanged,
zero additional persistent bytes.

Actual candidate instrumentation: dense narrow647,847 +wide64,238 swept
edges (total712,085 vs1,226,482), cached clear85,533/blocked428,864;
static checks507,276 vs852,138. Simple84,541 +19,457 (103,998 vs177,235),
cached15,854/57,383; static77,110 vs129,150. Exact state. Temporary code
removed; rebuilt Release executable byte identical to measured candidate.

Isolated real production detour function with real100k actor grid and
50k local searches, 15 samples per variant one pinned core: median
266.718→212.648ms (range244.229–312.623→163.217–245.773), exact7,623
successful searches and goal/waypoint/steps digest53eb8e4c354a182d;
grid storage9,988,692B unchanged. Not whole-game FPS.

600 deterministic authored small-world layouts: all trajectory/order/tick
hashes equal baseline. Negative control retaining narrow visited state in
the wide queue changes308/600, seed12 stalls at120 ticks versus55 correct.
Added seed12 to actual movement regression; incorrect build precisely
fails `wide search restarts visitation while retaining exact geometric evidence`.
Previously added V232 failed-incoming-edge regression retained.

Full unchanged actual100k MatchRuntime fixture, seven strictly serial
alternating pairs each map, medians milliseconds:

| Full tick | Simple 512² before → after | Weighted 1024² before → after |
| --- | ---: | ---: |
| Idle p50 | 4.420 → 4.206 | 5.506 → 5.324 |
| Fog-stable p50 | 2.479 → 2.598 | 3.509 → 3.369 |
| First active | 90.785 → 82.104 | 182.617 → 164.256 |
| Active p50 | 37.454 → 39.337 | 56.986 → 56.961 |
| Active p95 | 52.210 → 57.519 | 148.984 → 150.007 |
| Group issue | 143.125 → 141.030 | 205.958 → 194.469 |

All fog and movement hashes, resource conservation, target health81,
moved counts, and tracked bytes match. No blanket latency win: first
active/group improve, simple median/p95 and dense p95 regress in this run.
Isolated production query and actual repeated-edge counts show the benefit.
Not stable20Hz dense, not production 100k content or full-game FPS.
Standalone CPU Werror54/54 (7.46s); ASan/UBSan5/5 (5.68s).
Both actual 100k modes exact under ASan/UBSan; leak detection disabled
on Cloud. Actual SDL/Mesa GL2/2 (2.45s), 196 packed assets verified,
actual game9 timber/27.70s, 9 events/99 particles, 756 visible meshes/25
draw calls, 121 starts min578.922ms cap60. Inspected1280×800 RGB frame
17/1024000 differing pixels versus V232. No intentional art change.
No owner GPU/build/binary, LSan, Windows/macOS or whole-game FPS claim.

## V234 exact bounded fog distance transform

Actual dense100k 1024² map profile: 16 changed player0 updates, current
positive emitter bounds plus max radius median544,768/1,048,576 cells,
player1 initial1,089. Restrict both separable passes to the conservative
rectangle; all finite sources are inside it. Lower-envelope breakpoints
use the original absolute cell coordinates (scratch indices alone are
local), and evaluation keeps the same arithmetic/ties. Every previously
visible cell outside the current bound expires to explored; unknown and
remembered state remain unchanged. No source means empty transform,
checkpoint force and per-player revision semantics retained; full-map
bounds use the full original work, skip expiry and early exit bound scan
once full coverage is conservatively established. No new persistent or
per-update allocation.

Candidate actual dense instrumented p0 bounds median.956ms, expiry.326,
rows2.8715, columns5.544 versus prior rows2.268/columns8.0585. Player1
bound1,089, bound scan.734, expiry.655, rows.010/columns.007 versus original
rows1.198/columns7.069. Simple p0 bounds141,312/262,144, rows1.317→1.042,
cols2.616→1.576 plus .296/.078 scan/expiry. Temporary instrumentation
removed; rebuilt Release exact binary match.

Independent full-circle raster, 1,420,080 cell comparisons in each serial
and parallel runtime on 97×61 map with fractional .3 cell size. Disjoint
corner jumps, overlapping variable radii, zero sight, extreme radii,
outside-map source, player removal and exact revisions. Both original full
transform and new bounded transform pass. Negative control that skips
outside-box expiry fails existing checkpoint history regression; correct
retains exact packed history/visibility.

Actual standalone fog100k native ECS sources, two players, 512², seven
alternating pairs:

| Fixture | First update ms | Unchanged mean ms | Moving ms |
| --- | ---: | ---: | ---: |
| Bounded before → after | 11.078 → 8.145 | 2.530 → 2.632 | 8.992 → 6.579 |
| Full distributed before → after | 16.427 → 16.432 | 3.640 → 3.202 | 12.333 → 12.298 |

Same storage7,226,208B and visibility104,353 bounded/262,144 full cells,
remembered0. Final actual full 100k MatchRuntime, seven strictly serial
alternating pairs per map, median milliseconds:

| Full tick | Simple 512² before → after | Weighted 1024² before → after |
| --- | ---: | ---: |
| Idle p50 | 4.166 → 4.488 | 4.999 → 5.020 |
| Fog-stable p50 | 2.565 → 2.595 | 3.102 → 3.112 |
| First active | 83.595 → 74.265 | 148.851 → 165.546 |
| Active p50 | 37.267 → 32.853 | 51.699 → 50.699 |
| Active p95 | 55.243 → 49.964 | 148.708 → 139.921 |
| Group issue | 153.345 → 141.363 | 183.110 → 188.684 |

Exact actual movement/fog hashes, moved counts, stock and target health81,
tracked bytes unchanged. Dense first/issue and idle regressions retained;
timing variance is substantial. Not stable dense20Hz, production 100k
content or rendering FPS. Full distributed-source fog shows no meaningful
regression in the measured case; no universal guarantee.
Standalone CPU Werror54/54 (7.33s), ASan/UBSan5/5 (5.98s) plus both
actual100k modes exact; leak detection disabled in Cloud. Actual SDL/Mesa
GL renderer2/2,196 packed assets verified, actual game9 timber/27.70s,
9 events/99 particles,756 visible meshes/25 draw calls,121 starts
min577.726ms cap60. Inspected1280×800 RGB frame7/1024000 differing pixels
versus V233. No intentional art change. No owner GPU/build/binary, LSan,
Windows/macOS or whole-game FPS claim.


## V235 shared live motion

Actual V234 MatchRuntime phase profile: 99,999 active queue rows, 99,997
Move observations, no invalid/ready rows in instrumented moving ticks.
Ownership checks (including instrumentation) median simple5.574→5.091ms,
dense5.640→5.300; whole order phase and observation varied/regressed in
instrumented runs. `world_live_motion` combines existing predicates:
Motion is generation-checked and `world_motion` already rejects retained
bodies. Shared optional Health rule remains `!health || hp>0`; absent
Health is not death, nonpositive and NaN are not live. Eight simulation
sites use this shared capability, no new per-row allocation/cache or
permission change. Existing owner membership and exact generation checks,
FIFO, transfer cancellation and observation unchanged.

Seven runs (20 alternating full passes each) on 100k real ECS movers:

| Actual world rows | Separate predicates ms | Combined ms | Live | ECS bytes |
| --- | ---: | ---: | ---: | ---: |
| Homogeneous | 2.963731 | 2.438553 | 100,000 | 20,006,144 |
| Mixed optional/no Motion, zero/absent Health and Corpses | 1.834296 | 1.609588 | 40,000 | 33,121,080 |

Exact actual native pointer parity for every row, exact repeated result
counts and same world allocation for both paths. New regression checks
optional/zero/negative/NaN Health, missing Motion, retained corpse despite
positive Health, despawn/reused index, queue interruption for zero-health
and retained healthless body; live healthless queue remains active with its
pending FIFO. Existing owner transfer and stale-player generation tests
retained. One-owner Player-membership-cache experiment discarded: simple
p50/p95 33.661/51.059→33.864/59.364ms; dense52.101/148.735→52.332/144.467,
first167.095→183.429. Additional cache assumption not justified; absent
from final code.

Final combined-predicate actual full100k MatchRuntime, seven strictly
serial alternating pairs per map, median milliseconds:

| Full tick | Simple512² before → after | Weighted1024² before → after |
| --- | ---: | ---: |
| Idle p50 | 4.229 → 4.419 | 5.192 → 5.008 |
| Fog-stable p50 | 2.604 → 2.569 | 3.127 → 3.098 |
| First active | 89.793 → 78.898 | 182.414 → 165.663 |
| Active p50 | 36.318 → 35.351 | 49.499 → 52.337 |
| Active p95 | 52.365 → 49.151 | 164.056 → 139.198 |
| Group issue | 148.402 → 140.577 | 191.708 → 173.584 |

Dense median regressed; unstable dense20Hz remains open. All 28 matching
full runs conserved stock0+3+0=3, target HP81,20 gather/20 combat ticks,
simple moved1986024 and fog/movement hashes f3a44f497f6312e8 /
8445c45a9c9a042c, dense moved1905792 hashes b87acbab1d0aadb6 /
8bcbb2879a4797a7. Exact respective tracked ECS/actor scratch/spatial/route/
terrain/stock/fog bytes; RSS variable and not an allocation claim. Final
rebuilt Release test binary identical to measured candidate after profile
instrumentation removal.

Werror standalone54/54 (7.85s), ASan/UBSan54/54 (28.99s), both100k
under ASan/UBSan exact, no LSan claim. Actual SDL/Mesa software GL
renderer2/2 (19.74s), packed assets196 verified, game9 timber/27.7s,
9 events/99 particles, 756 meshes/25 draws,121 starts min560.165ms cap60.
Actual1280×800 captured frame inspected,52/1,024,000 RGB pixels differ
from V234; no intentional art change. No owner GPU/build/binary, optional
physics/.NET repeat, native Windows/macOS, WAN or whole-game FPS claim.


## V236 native Windows loop backend

`modules/loop` had no Win32 clock in the current tree. `clock_windows.cpp`
uses native QueryPerformanceCounter and fixed boot frequency cached once,
returns checked floor of counts×1e9/frequency without floating precision
loss or 128-bit compiler requirement. Rare overflow product goes through
bounded binary long division with residues below frequency. No output
mutation on invalid/overflow. The native wait reads QPC, returns on an
already elapsed deadline, uses a relative100ns ceiling, re-reads time
immediately after create and each wake until the same absolute deadline,
closes each handle including on errors. High-resolution flag optional,
ordinary fallback, no resolution/power policy change, no SDL dependency.

- 17 deterministic arithmetic vectors incl. 64-bit max frequency/counter,
  overflow, invalid/null, rounding; 200,000 wide-reference random cases
  including exact ceil bounds. Fixed-vector branch separately compiled
  with `-U__SIZEOF_INT128__` on GCC (not MSVC claim) and passed.
- Werror standalone Linux3/3 (.09s), ASan/UBSan3/3 (.11s; LSan disabled).
  Actual POSIX absolute and relative fallback paced/short/elapsed/
  signal-interrupted deadline tests. Fresh aggregate Linux Release Werror
  core68/68 (19.20s) with PkgConfig disabled, SDK/procedural/modules/
  dependency graph and real local TLS/RPC. Dedicated Linux actual60 ticks,
  entities2405,dropped_ns0,transport disabled, no SDL/GL/audio dependency.
- Seven Debian packages verified against signed 2026-12-21 trixie snapshot;
  isolated extracted MinGW-w64 GCC14-posix and headers12.0.0, no system
  install. Actual Windows x64 CMake cross-configure Release Werror and
  build/link both test executables, static standard runtime for test PE.
  Verified PE32+ and imported Kernel32 QPC/QPF/CreateWaitableTimerExW/
  CreateWaitableTimerW/SetWaitableTimer/WaitForSingleObject/CloseHandle;
  only Kernel32 and msvcrt imports. Wine10 isolated signed packages also
  attempted; aborts during prefix creation (invalid free) before test,
  same on independent `cmd /c ver` and short prefix. Runtime limitation,
  no native Windows execution claim.
- Native CI job matrix ubuntu-24.04/windows-2025/macos-15 with
  read-only token, no credential persistence, official checkout v7.0.1
  pin `3d3c42e5aac5ba805825da76410c181273ba90b1`, five-minute-scale
  small standalone module build with warnings-as-errors and CTest.
  YAML structure validated and equivalent Linux commands executed;
  workflow has not been pushed or run on GitHub, no macOS/MSVC evidence.
  Sources: [GitHub-hosted runners](https://docs.github.com/en/actions/reference/runners/github-hosted-runners),
  [official checkout release](https://github.com/actions/checkout/releases/tag/v7.0.1).

No owner machine build/GPU/thermal settings or stable binary changes.
Whole native Windows/macOS engine/game still open; see portability audit.


## V237 native threading and jobs ownership

New independent `veingine::threading` module uses native POSIX pthreads or
Windows CRT `_beginthreadex`, exclusive SRW lock and condition variables.
Stable Thread object, native storage/alignment, no detached worker, no heap
trampoline argument, explicit consumed join. Finishing Windows thread may
have its ID reused before join; check signaled handle before live self-join.
Actual Linux x64 Thread=16B, pthread_t=8B, Mutex40B, Condition48B. Eight bytes
per persistent worker for explicit ownership, no per-dispatch allocation.
No busy-wait implementation replacing native synchronization.

Jobs production private dependency, same public pool/range/threshold API.
Native join failure during partial startup rollback or normal close retains
stopped state; retry closes only unjoined handles, no usable workers or new
dispatch/open. First lock error before admission/idle shutdown returns
`job_system_error`; after admission unrecoverable sync invariant failure is
diagnosed and fails-stop instead of touching an unowned queue/freeing live
worker state. Existing Linux native wrappers expanded: EAGAIN creation and
join/initial lock failures, later join failure after a successful join,
separate intentional unlock-failure child verifies SIGABRT; normal retry
and work exact. MatchRuntime and loop/jobs demo consuming teardown check
pool close success before destroying dependent world storage. Ordinary range callback exceptions still contained/drained.
Native actual thread test 20 rounds of two workers and exact synchronized
increments, 100 fast-return reuse cases, explicit invalid/duplicate/self
join. Jobs test harness uses shared native thread/clock, test-only atomic
probes on consistent native storage (GCC atomics or Windows Interlocked),
real simultaneous ranges, nested/busy boundaries. Linux fault injection
remains test-only and not in the Windows build.

Independent native driver linked against exact V236 original jobs archive
and final V237, same code/clock, two cores and one additional worker, seven
alternating pairs per fixture. Each mode 4 warmups +48 samples. Exact output
arrays and digests eb60859feeccff28 / 8b5d33251db7eb7b / 9e44c3b9d84f7645.
Median microseconds over seven runs:

| Items / work rounds | Serial p50/p95 before → after | Parallel p50/p95 before → after |
| --- | ---: | ---: |
| 64 / 2 | .170/.171 → .170/.171 | .190/.201 → .190/.210 |
| 16,384 / 64 | 1911.209/2376.741 → 1857.559/2479.434 | 1020.862/1293.763 → 1049.015/1262.816 |
| 100,000 / 8 | 832.510/1280.037 → 800.540/1113.125 | 689.171/761.166 → 681.757/727.403 |

Mixed timing, no broad performance gain or whole-game FPS claim. Actual
native kernel benchmark, not full MatchRuntime. Full game-state check below.

- Werror standalone native threading1/1 and jobs1/1, TSan2/2 actual
  (.28/.29s). Fresh aggregate Linux CPU-only Werror, no-pkgconfig69/69
  (18.91s), ASan/UBSan69/69 (24.77s; LSan disabled). Relocated SDK separately
  runs public threading/jobs test sources linked against exported targets.
  Public header/namespace check caught missing namespace on new native type
  header, fixed genuine alias ownership; full final module/dependency/style
  checks passed. Actual local TLS/RPC included.
- Both Win32 x64 MinGW PE test executables build Werror using signed isolated
  GCC14 toolchain (V236), verified native imports including SRW locks,
  condition wait, `_beginthreadex`, handle wait/close, Kernel32/msvcrt only.
  No native runtime claim; Wine control failure V236 not repeated. Scoped
  native CI matrix expands to loop/threading/jobs on Ubuntu24.04,
  Windows2025, macOS15; YAML validated, GitHub not pushed/run.
- Standalone Veinbash Werror54/54 (7.64s), actual100k simple/dense under
  Release and ASan/UBSan, focused ASan5/5 (6.21s). Exact simple moved1986024,
  dense1905792, fog/movement hashes f3a44f497f6312e8/8445c45a9c9a042c and
  b87acbab1d0aadb6/8bcbb2879a4797a7; stock0+3+0=3, health81, 20 gather and
  combat ticks, exact respective tracked memory. Still not full dense20Hz.
- Actual loop/jobs demo 60 frames/fixed ticks, one additional worker,
  60 serial/60 parallel batches,235 worker ranges, ECS bytes440488 unchanged.
  Dedicated actual60 ticks2405 entities/dropped_ns0, transport disabled.
  Actual SDL/Mesa GL renderer2/2 (2.44s),196 pack assets verified,
  final game9 timber/27.7s,9 events/99 particles,756 meshes/25 draw calls,
  121 starts min576.424ms cap60. Actual1280×800 RGB frame inspected,
  28/1,024,000 pixels differ from V235; no intentional art change. Final
  consuming app teardown exercised by real demo, dedicated and packed game.

No owner machine build/GPU/thermal settings or stable binary changes;
no push, no Windows/macOS native engine runtime, no LSan, optional physics
or .NET rerun. Next migrate AssetServer's native worker and owner lifecycle;
filesystem/atomic port separate.


## V238 AssetServer native worker ownership

AssetServer now uses shared `threading::ThreadId`, native `Thread`,
`Mutex`/`Condition`, and native identity comparison. No asset-specific
thread trampoline or duplicate synchronization failure diagnostics; jobs
and assets share `threading::require_sync`. Private module dependency,
internal tests explicitly link the real dependency. Worker handle array is
zero-initialized, metadata accounting uses exact native wrapper size.
Linux worker +8B, no added per-asset allocation; root confined file reads,
atomic payload accounting, callback exceptions and owner policy unchanged.

Ordinary acquisition failure still releases all partially acquired state.
Consuming owning raw-pointer teardown (including startup rollback) cannot
safely lose a native join error and free worker-visible memory, so a failed
native synchronization invariant is diagnosed and fails-stop before
releasing any resident resource or source/arena buffer. Unlike JobPool's
explicit retryable owning-handle API, there is no new AssetServer BUSY
contract after shutdown has started; ASSET_BUSY/INVALID still mean no
teardown and callback-exception status consumes on completion as before.
Actual native Linux failure injection covers 10 allocations, 1 mutex,
1 condition and 3 workers, all successful retries. Two child negative
controls induce join failure during partial creation and resident teardown
and verify SIGABRT; resident cleanup sentinel must not run when join was
not proven. Existing foreign/reentrant refusal and running decode shutdown
retain actual test coverage.

20,000 actual asynchronous memory-backed registered RawBytes resources,
one worker+caller, seven strictly serial alternating baseline/candidate
pairs, exact same external driver, digest81dc3b59951b5532. Metadata
4,102,736→4,102,744 B (+8B), payload1,268,890 B exact, all resources ready
and individually verified, released, destroyed. Median milliseconds:

| Phase | Before | After |
| --- | ---: | ---: |
| Create | 1.141017 | 1.160394 |
| Request | 15.447313 | 16.066582 |
| Drain | .479719 | .472305 |
| Get/release | 1.469684 | 1.398250 |
| Destroy | .628908 | .650819 |
| Total | 19.534661 | 20.246627 |

Total regression (~3.6%); no broad speedup claim. Reliability improvement,
no per-asset memory growth. Werror standalone assets12/12 (.35s),
ASan/UBSan12/12 (.45s), TSan12/12 (.61s); root Linux CPU-only Werror69/69
(19.63s), ASan/UBSan69/69 (25.62s), no-pkgconfig and real local TLS/RPC,
SDK/procedural/module/dependency checks. Windows threading/jobs real x64
MinGW PE cross-build updated with shared sync diagnostic; full AssetServer
Windows native build remains blocked by distinct file/atomic APIs.

Standalone Veinbash54/54 (8.07s), focused ASan5/5 (6.28s), actual100k
Release/ASan simple and dense exact moved1986024/1905792, hashes
f3a44f497f6312e8/8445c45a9c9a042c and b87acbab1d0aadb6/8bcbb2879a4797a7,
stock0+3+0=3, health81 and 20 gather/combat ticks, exact tracked bytes.
Actual SDL/Mesa GL renderer2/2 (2.70s); dedicated60 ticks,2405 entities,
zero dropped ns (transport disabled);196 packed assets verified; packed
client9 timber/27.7s,9 events/99 particles,756/25 draws,121 starts
min610.951ms cap60, normal exit. Inspected1280×800 frame differed in
88/1024000 RGB pixels versus V237 (no intentional visual change).

No owner machine build/GPU/thermal settings or stable binary changes;
no push/LSan/Windows/macOS runtime claim; full asset file/atomic/other
native portability and dense20Hz still open.


## V239 — shared native script/session owner identity

The VM and native ECSDB session use `threading::ThreadId` and native equality
instead of direct POSIX calls. Explicit private CMake dependencies make
standalone and installed SDK linking independent of transitive pthread
flags. Six real foreign-thread regression tests use the native Thread API
without changing their refusal/checksum/ownership assertions. The public
native table is unchanged; creating-thread lifetime is part of the existing
exclusive ownership contract. The optional managed host mutex remains
separate and .NET was not re-tested in this slice.

Root Linux Werror69/69 (14.99s), ASan/UBSan69/69 (16.57s), no-pkgconfig,
including installed SDK and local TLS/RPC. Standalone script3/3 (.01s) and
ECSDB8/8 (.03s). Actual MinGW x64 COFF compilation of script.cpp and
native.cpp using genuine LuaJIT headers, Werror; neither a complete
Windows link nor native Windows/macOS runtime.

Seven strict alternating pairs of 100,000 Lua calls after 10,000 warm-up,
the actual pre-change executable and identically built candidate. Verified
checksum in every run, Lua peak bytes restricted27078/27102 (both builds),
trusted38854 exact. Times in milliseconds:

| Mode | Old median (min–max) | New median (min–max) |
| --- | ---: | ---: |
| Restricted | 32.306 (27.121–36.884) | 29.905 (27.603–33.143) |
| Trusted JIT | 15.093 (12.897–23.700) | 13.422 (11.904–18.750) |

Overlapping ranges; no claim that shared identity is a speedup or changes
game FPS. Standalone Veinbash54/54 (3.83s), focused ASan5/5 (1.44s).
Actual100k simple/dense Release/ASan exact moved1986024/1905792,
fog/movement hashes f3a44f497f6312e8/8445c45a9c9a042c and
b87acbab1d0aadb6/8bcbb2879a4797a7, stock0+3+0=3, health81,20 gather and
combat ticks, exact tracked ECS/spatial/route/terrain/fog bytes versus
V238. Dense active p50/p95 45.596/129.844 ms (not stable20Hz).
Actual SDL/Mesa renderer2/2 (1.32s), dedicated60 ticks/2405 entities
dropped0 (transport disabled),196 packed assets verified. Packed client
9 timber/27.7s,9 events/99 particles,756/25 draws,121 draw starts
minimum574.232ms cap60, normal exit. Inspected1280×800 frame differed in
48/1024000 RGB pixels versus V238 (no intentional visual change).
No owner build, GPU, binary, push or leak-free assertion.


## V240 — common non-wrapping identity and native atomic operations

One common `algorithm::next_identity` now serves eight callers with
independent per-domain counters: five duplicated loops in AssetServer,
AudioMixer, level Document, Session and Veinbash map removed. Existing Lua
VM, native ECSDB session and Lua query-binding callers unchanged in
behavior. Nonzero monotonic identity and permanent exhaustion preserved.
The new shared native 64-bit load/strong CAS works on naturally aligned
mutable storage: Linux compiler atomics unchanged in relaxed semantics,
Windows InterlockedCompareExchange64 is stronger (load is same-value CAS).
No additional allocation/field. This is not a generic reference-count or
publication API; other atomics remain for separate migrations.

Dedicated identity test with one real worker + caller: exactly 100,000
unique contiguous IDs, then 1,000 final available IDs out of 4,000 attempts
at exhaustion, no wrap/reuse; CAS failure updates expected and high-bit
values preserved. Linux independent algorithm4/4 (.08s); root Werror70/70
(12.17s), ASan/UBSan70/70 (17.37s), standalone assets12/12 (.19s), identity
TSan1/1 (.04s). The installed/relocated SDK runs the same native identity
test against its public headers and normal link dependencies. Actual
MinGW x64 cross-built all four algorithm test PE executables Werror,
identity imports only Kernel32/msvcrt. No native Windows/macOS run.
Native CI matrix includes algorithm, not executed before next push.

Actual GCC -O3 x64 wrapper around old vs new identity allocation (same
driver and compile flags): extracted .text byte-identical,
SHA978972c7d55d01005609ed2455033c21110e94fd825f273e54aa0eacbfa199c9.
No broad speedup claim or Windows runtime measurement.

Standalone game54/54 (4.08s), focused ASan5/5 (1.39s), actual100k
simple/dense Release+ASan exact moved1986024/1905792, fog/movement hashes
f3a44f497f6312e8/8445c45a9c9a042c and b87acbab1d0aadb6/8bcbb2879a4797a7,
stock0+3+0=3, health81,20 gather and20 combat ticks, exact tracked bytes.
Dense active p50/p95 45.917/134.052ms (not stable20Hz).
Actual audio mixer/system/client3/3 (1.04s); SDL/Mesa GL renderer2/2
(1.63s), dedicated60 ticks/2405 entities/dropped0 (transport disabled),
196 packed assets verified. Packed client9 timber/27.7s,9 extraction
events/99 particles,756/25 draws,121 starts min559.018ms cap60, normal
exit. Inspected1280×800 frame94/1024000 RGB pixels different versus V239.
No owner build, GPU, binary, push or LSan claim.


## V241 — native AssetServer budget and cancellation atomics

Shared threading native AtomicWord32 is exact LONG storage on Windows
(no cast from same-width unrelated C++ int), uint32_t on POSIX. Native
32/64 relaxed load/CAS/subtraction and 32-bit acquire load/release store;
Windows Interlocked stronger than minimum order, no runtime benchmark
claim. Payload stats remain logically const with mutable actual storage;
cancel/reset flag occupies old Work structure padding on Linux x64.
Before/after Work72B, input offset16, AssetServer416B, payload/peak/metadata
offsets328/336/344. No additional per-work/per-asset bytes. No direct
compiler atomics remain in asset production sources.

Actual native thread publication test100,000 producer/consumer handoffs,
non-atomic payload protected by release/acquire flag and acknowledgment;
32/64 CAS/subtraction high bits. Linux standalone threading2/2 (.03s),
TSan2/2 (.37s). MinGW x64 cross-built new PE, imports only Kernel32/msvcrt,
not Windows native runtime. AssetServer native tests12/12 Werror (.18s),
ASan/UBSan12/12 (.24s), TSan12/12 (.69s), including shutdown/cancel and
injected resource-acquisition failures. Root71/71 Werror(14.21s), ASan/
UBSan71/71(15.61s), installed SDK/local TLS tests included.

20,000 actual asynchronous memory-backed RawBytes resources, seven
alternating baseline/candidate pairs using actual V240/V241 static library
and same driver. Exact ready resources, digest81dc3b59951b5532 and identical
metadata4102744B/payload1268890B. Median milliseconds:

| Phase | Before | After |
| --- | ---: | ---: |
| Create | 1.598365 | 1.282704 |
| Request | 13.696490 | 15.837543 |
| Drain | .511879 | .551564 |
| Get/release | 1.503417 | 1.598564 |
| Destroy | .688570 | .716953 |
| Total | 21.033615 | 19.863917 |

Mixed phase measurements; not a broad speedup claim. Standalone game54/54
(4.24s), focused ASan5/5 (1.15s); actual100k simple/dense Release/ASan
moved1986024/1905792, fog/movement hashes
f3a44f497f6312e8/8445c45a9c9a042c and b87acbab1d0aadb6/8bcbb2879a4797a7,
stock0+3+0=3, health81,20 gather and20 combat ticks, exact tracked bytes
versus V240. Dense active48.425/122.839ms (not20Hz).
The cloud volume reset after the observed tests; the exact candidate code
was recovered from the pinned checkpoint atop the V240 manifest. Earlier
raw logs and the V241 MinGW executable did not survive; results above are
recorded observations, not reconstructed raw logs. GL rerun on restored code.
Fresh no-pkgconfig Werror SDL/Mesa build after recovery; actual renderer
2/2 (20.10s), dedicated60 ticks/2405 entities/dropped0 (transport disabled),
196 packed assets rebuilt and verified. Packed client9 timber/27.7s,
9 events/99 particles,756/25 draws,121 starts min573.873ms (60FPS cap),
normal exit. Inspected1280×800 frame88/1024000 RGB pixels differed vs V240.
Native Windows asset filesystem confinement/link/runtime and other atomic
consumers remain open. No owner build, GPU, binary, push or LSan claim.


## V242 — native Fog scratch publication and TLS context references

FogScratch keeps one independent lease per parallel callback. Its word
acquire CAS uses relaxed failure and release store on returning the scratch;
serial bypass and completion barrier unchanged. Native word fits old
padding and actual tracked fog bytes identical. TLS context retain uses
the existing shared relaxed 64-bit load/strong CAS, release uses native
acq_rel subtract-and-return-new-count. No TLS handshake, certificate,
protocol, admission or authority changes. Independent live refs may be
retained/released from separate threads; raw stale pointers are not refs.

Actual fog differential: 1,420,080 independent raster cell comparisons,
bit-identical serial/parallel results, revisions and fallback memory.
Fog + native atomic2/2 (.16s). TLS context test executes 200,000 actual
concurrent retain/release pairs (server/client, one worker plus caller,
each owns a live reference and releases exactly its own last reference);
existing real local TLS session tests still pass. Root no-pkgconfig Werror
71/71 (16.83s), ASan/UBSan71/71 (17.39s), SDK and local TLS/RPC included.
Verbose TLS repeat (10.84s) confirms concurrent ownership. Focused TSan3/3
(12.01s): native atomic .09s, real TLS session10.96s, Fog .95s.
MinGW compiler restored from same signed Debian snapshot packages and
all seven hashes checked; native threading2 PE cross-build (atomic exe
Kernel32/msvcrt). No Windows/macOS runtime or full TLS/socket port claim.
CI now treats zero CTest tests as error; current CMake3.31 deliberate
zero-case control exits8. Actual runner checks by SHA pending.

Five alternating pairs, actual dense synthetic100k match with one worker
plus caller on the same SDL/Mesa build configuration, before and after.
All exact moved1905792, hashes b87acbab1d0aadb6 and 8bcbb2879a4797a7,
stock0+3+0=3, health81,20 gather/20 combat, and all tracked bytes
(fog27704256B). Median of per-run p50/p95 milliseconds:

| Metric | Before | After |
| --- | ---: | ---: |
| Idle p50/p95 | 4.820/6.021 | 5.115/7.732 |
| Fog-stable p50/p95 | 2.944/3.411 | 3.322/4.713 |
| Active p50/p95 | 46.525/121.729 | 50.233/122.217 |
| Group issue | 184.791 | 238.581 |

Active p50 +8% regression; p95 +0.4%, with overlapping ranges (p50
43.966–48.959 vs 47.909–59.025, p95 109.538–154.278 vs108.459–152.668).
Stable fog also regressed despite bypassing changed scratch leasing;
run-to-run variance and mixed phases do not establish a causal atomic
cost. No speedup claim; dense active not stable20Hz.
Standalone game/client62/62 (4.54s), focused ASan6/6 (2.44s),
actual100k simple/dense Release+ASan exact moved1986024/1905792, hashes
f3a44f497f6312e8/8445c45a9c9a042c and b87acbab1d0aadb6/8bcbb2879a4797a7,
stock0+3+0=3, health81,20 gather/20 combat, all tracked bytes.
Actual SDL/Mesa renderer2/2 (14.16s), dedicated60 ticks/2405 entities
dropped0 (transport disabled),196 packed assets verified. Packed client9
timber/27.7s,9 events/99 particles,756/25 draws,121 starts min563.081ms
cap60, normal exit, inspected1280×800 frame2/1024000 RGB pixels differing
versus V241.
No owner build, GPU, binary, push or LSan claim.


## V243 — PathPicker and Viewer native worker ownership

Both tools use shared native Thread and AtomicWord32 release/acquire
publication. Thread.active is the sole handle state, with explicit
owner-only queries. Ordinary creation failure returns an error and
retains no worker; consuming join is checked before moving results,
freeing listing storage or clearing a borrowed pack pointer. An impossible
native join failure diagnoses and stops before continuing; it is not an
ordinary recoverable error. File confinement/symlink policy and pack
validation unchanged. The tools still have Linux-specific filesystem
operations; no Windows/macOS runtime claim.

Actual native Werror tests2/2 (.02s), ASan/UBSan2/2 (.04s), TSan2/2 (.05s).
Linux test-only linker-wrap injects pthread_create EAGAIN and retries;
three child join failures (directory destroy, directory poll, viewer pack
job join) terminate SIGABRT before result release. Tests also cover duplicate
start, explicit join, outstanding scan destruction and real pack/verify/
unpack exact bytes. Independent standalone path picker1/1 (.01s).
Root warning/procedural/module/dependency checks4/4 (4.10s).

Actual SDL/Mesa Viewer tool suite11/11 (12.93s), including directory picker,
package actions, real recording waveform, virtual list, skinned preview,
OBJ conversion and atlas. Inspected actual1120×700 picker and package
operation screenshots. Linux x64 layout: DirectoryScan8232→8240,
PackageJob12368→12376 bytes (+8B per persistent worker, no per-entry
growth). No performance speedup claimed. No production engine/game code
changed by this tool-only slice; targeted tests instead of rerunning
unrelated full simulation benchmarks. No owner build, GPU, binary,
push, Windows/macOS execution, or LSan claim.


## V244 — process-lifetime native managed host mutex

Official SDK10.0.405/CoreCLR10.0.16 restored under isolated Cloud prefix
using the previously pinned Microsoft tarball SHA-512 (see ECSDB docs),
process-local writable HOME/XDG and empty NuGet sources. No owner SDK or
system installation. Shared native static mutex initializer used directly
with constinit (no active mutex copied). Managed host runtime mutex now
uses the shared threading API; an initial lock failure returns backend
error before loading the process runtime, and impossible admitted unlock
failure diagnoses and stops before continuing. Only cold hostfxr loading
is serialized; managed entry, ECS callback and tick behavior unchanged.

Actual standalone ECSDB9/9 (.29s), including CLR V1/V2/V3 and eight
concurrent cold/warm opens on two separate creating threads and ECS worlds,
exact native counter and cleanup after each. Test-only linker wrapper
injects initial lock EIO before runtime load (recoverable, retry with
actual plugin succeeds) and a child unlock EIO after actual CLR
initialization (SIGABRT). Root Linux Werror72/72 (14.34s) plus ASan/UBSan
72/72 (15.35s), real managed test, local TLS and relocated SDK included.
Native threading static mutex 20k exact concurrent increments and TSan
1/1 (.31s); no CLR-wide TSan assertion. Actual independent C11 and C#
demos2/2 (.08s); actual C# million ticks gives exactly 1,000,000 ECS
counter. First manual invocation mistakenly used relative runtimeconfig
and assembly paths and was rejected by the existing absolute path
contract; repeated with absolute paths successfully. Actual MinGW
threading2 test PE and managed.cpp COFF compilation with official host
headers; no full Windows link or native Windows/macOS CLR runtime.
No game code changed in this slice. No owner build, GPU, binaries, push
or LSan assertion.


## V245 — actual Jolt ownership and physics demo registration

Official Jolt 5.7.0 release archive SHA256
`9a0a405f2375dc4bd9f72486c56e1cbc7794c6a62e42fc48fadea45dfc93dacc`,
separate unmodified Release and instrumented Debug SDK builds with
assertions, object layer64, baseline SSE2, profiler disabled, GPU
compute disabled, RTTI/exceptions enabled. Two external SDK array-bounds
warnings exempted from Werror only in the SDK. Actual signed Debian
Bullet3.24 and Box2D2.4.1 packages and .NET 10 SDK isolated in Cloud.
No host SDK changes. Shared constinit native mutex for cold process
runtime, no active mutex copy, independent native worlds and last-user
teardown. Standalone actual Jolt9/9 (.38s), two owner threads,
eight native worlds across four cycles; injected first lock failure
recovers, admitted unlock and consuming release lock fail-stop,
each tested in a separate process.

First physical demonstration sweep exposed an existing regression:
37/58 passed; all 21 actual Box2D demos failed before native solver
creation (ECS workspace component capacity24 vs actual scene4 +
physics21 =25). Both dimension demos derive capacity from module counts
statically checked against the owner descriptor tables. Exact-capacity
registration succeeds; one short is refused without partial registry
or output mutation. Rebuilt actual demo and registration tests59/59
(8.78s); all21 actual Box2D demos under ASan/UBSan21/21 (19.86s).
Full optional final Linux Werror105/105 (18.67s) and independently
instrumented ASan/UBSan105/105 (27.77s) including actual Jolt, Bullet,
Box2D, CLR, LuaJIT and local TLS. ASan leak detection disabled; no
leak-free assertion. No game code changed. No owner GPU/build,
Windows/macOS execution or push.

Actual Jolt100,001 body planar-grid fixture (100k spheres + static
triangle floor), 180 ticks, final position y=.38000, core23,449,448 B.
Fixed-step p50/p95=21.40829/197.52390 ms; native solver p50=.01121 ms,
adapter/consumer p50=20.54484 ms (independent medians do not sum).
The native sleeping workload still misses a sustained 60 Hz target;
this correctness slice is not a speedup claim.


## V246 — actual 3D adapter profile and exact committed-state comparison

Temporary per-phase instrumentation of the actual 100k sphere + triangle
floor example (180 ticks, 131,072 triangles) was removed before production
benchmarks. Independent phase medians in milliseconds: body gather 7.296,
authored matching 2.186, native synchronization 1.954, solver .013,
dynamic native read/validation 7.736, final commit 1.983; all other
phases individually below .004. Medians do not add into an exact tick.

Jolt uses one SDK BodyLockRead for body origin, rotation and both
velocities (previously two SDK interface calls, each acquiring a read
lock). Actual staged and published native static/kinematic/dynamic
states, both velocities, removed/reused slots, invalid slot and null
output exercised directly; missing body refuses without output mutation.
One-lock-only three paired runs measured median adapter/consumer
20.888→19.816 ms; total p50 23.828→22.292, p95 210.716→193.958 ms,
variable. No claim about runtime outside the tested scenarios.

Core 3D exact live generational descriptor reuse fuses comparison and
validation: unchanged finite values were validated on insertion against
immutable limits; changed/new descriptors always undergo full body
validation. Raw ECS mutation tests reject invalid motion/mass/friction/
restitution/damping/group/shape/dimensions/margin, plus invalid velocity/
transform even with unchanged descriptors, before native add/remove,
native mutation or partial output. Valid mask edit and generation reuse
recreate exactly once. Mesh staging borrows existing row storage, sets
primitive sentinel directly, and retains actual mesh source validation
and revision checks; no changes to compound topology or asset ownership.
Exact unit quaternion (squared norm == 1.0, no epsilon) avoids identical
normalization. A descriptor-only intermediate experiment was variable
and did not prove speedup (median adapter 22.163→20.990ms but total p50
23.328→24.164ms); retained the single proof comparison as part of the
measured final combination, not as an independently proven win.

Five alternating baseline/final Release pairs, same actual Jolt 100k
grid workload and solver budget (400k pairs,400k contacts,131072 KiB
scratch), no benchmark instrumentation:

| Metric | Baseline median (ms) | Final median (ms) |
| --- | ---: | ---: |
| Fixed-step p50 | 24.56733 | 19.16650 |
| Fixed-step p95 | 217.35306 | 217.15565 |
| Adapter/consumer p50 | 22.49695 | 18.10473 |
| Native solver p50 | .01095 | .01095 |

p50 range 22.974–29.708/18.032–21.048 ms, adapter 21.919–24.663/
16.524–18.546 ms, p95 201.782–231.624/192.393–225.042 ms.
All 10 real fixtures have zero measured horizontal drift, height .38,
core24,249,673 bytes, same asset/geometry/ECS bytes. Median adapter
reduction19.5%; still not stable60Hz. No per-body allocation or public
ABI change. Separate five alternating actual 10k mixed CCD bursts,
12 ticks each: total p50 27.58222→27.72423ms (+0.51%; no speedup),
p95 44.34328→36.06990ms (variable; baseline range29.470–157.182,
final26.047–39.458), adapter10.82289→10.30029ms and native solver
17.64612→17.49431ms medians. Each run actual60k stopped +60k discrete
crossings, core2,371,944B. No visual or game FPS assertion.

Separate temporary state digest (13 exact float bit words for position,
rotation, linear/angular velocity plus entity index/generation for
every committed body at every tick; no padding):
- Jolt grid 100,001 bodies,180 ticks, identical digest sequence SHA256
  `e8382dd82859ae93f6a176f9688998cab2f6e6c21bb75e822098d92d4dbd022e`.
- Jolt compound mesh 1001 bodies,600 ticks, identical sequence
  `12aa74d8ce653ae3fb2779d009454b643792f1bbb91e188f5de9073cc0fe9110`.
- Bullet triangle65 bodies,180 ticks, identical sequence
  `7c559f32b2eeb1ca5c4bd5ee9547b3edfb021ef8407af1db7379709360e7f65d`.
- Jolt active mixed CCD1001 bodies,12 ticks, identical sequence
  `064673a47c43498cefc1d7df26847959c0b4e34deac8d4295e86c47bb33eadbc`.
All fixture assertions pass, exact digest comparison not a general
collision-free equality proof. Restored instrumentation before final
build. Final optional CPU root Linux Werror105/105 (24.83s)
and ASan/UBSan105/105 (47.79s); actual 58 physics demos and registration
59/59 (8.63s), ASan/UBSan59/59 (109.82s). Real official Jolt5.7.0
separately instrumented SDK, Bullet3.24, Box2D2.4.1 and actual CLR
in the aggregate; leak detection disabled. No game code changed, no
owner build/GPU, native Windows/macOS or push.

## V247 — adaptive physical body index

The shared 2D/3D body index chooses direct entity-index storage when the
ECS entity capacity fits within the existing bounded hash table, otherwise
retains the original hash/backshift. Direct lookup bounds the index and
still requires the exact entity generation; dense slot removal/swap and
free-list reuse retain the same invariants. No second map, per-body allocation
or public ABI change. Actual x64 size probe: 3D world648/slot124/row96B,
2D world592/slot92/row72B before and after. Actual Bullet/Box2D tests with
the same body capacity5 and compact ECS9 vs sparse128 validate the final
valid index, removal/swap, generation reuse and stale ignore before native
sync followed by the exact overlap. Core bytes 1864 vs1892 (3D), 1528
vs1556 (2D), exactly28B difference, with the original 16 hash entries
retained for the sparse world.

Three alternating real Release pairs per dimension, 180 ticks each.
Jolt100,001 body sphere/triangle-floor grid, identical 131,072 triangles,
solver budget400k pairs/400k contacts/131072 KiB scratch:

| Metric | Baseline median (ms) | Adaptive median (ms) |
| --- | ---: | ---: |
| Fixed-step p50 | 17.79447 | 14.08536 |
| Fixed-step p95 | 190.72685 | 168.31245 |
| Adapter/consumer p50 | 15.19389 | 12.68605 |
| Native solver p50 | .01129 | .01042 |

All six runs: zero measured horizontal drift, height .38, ECS allocation
20,816,000B, asset resident source3,950,795B; core24,249,673→23,601,101B,
exactly648,572B less (262144−100001 slots ×4B). Adapter median −16.5%;
p50 range15.063–18.709/12.953–18.137ms; p95 range155.715–199.675/
149.336–211.460ms. Variable tails; not stable60Hz.

Box2D100,000 dynamic bodies +316 lane floors with contact history:

| Metric | Baseline median (ms) | Adaptive median (ms) |
| --- | ---: | ---: |
| Fixed-step p50 | 46.38390 | 40.30992 |
| Fixed-step p95 | 183.46512 | 166.54025 |
| Adapter p50 | 22.59162 | 22.19818 |
| Native solver p50 | 20.60252 | 17.74672 |

All six runs: verified100,000 dynamic bodies/floor contacts, Begin100,000,
Persist13,700,000, End0; ECS allocation18,864,712B unchanged; core
22,550,888→21,903,576B, exactly647,312B less (262144−100316 slots ×4B).
p50 range44.653–60.384/40.149–51.659ms; p95 range165.015–186.121/
151.306–173.437ms. The adapter median changed modestly and the native
solver also varied; do not ascribe the full timing delta to the index.
No stable 60Hz or game FPS claim. Large 2D demo wall time is much longer
than measured fixed ticks; phase profiling of setup/teardown remains open.

Independent backend-agnostic test uses actual shared slot functions and
both world/slot types, deterministic churn across five compact/equal/sparse
capacity configurations per dimension. Total1,000,000 operations and
7,714,024 exact oracle comparisons, including stale/out-of-domain identity,
dense swap and free-list reclamation. Release and ASan/UBSan pass.
Final Release configured CMAKE_COMPILE_WARNING_AS_ERROR=ON, generated
compiler flags explicitly verified -Werror; index/native3/3 (.11s),
demos/registration59/59 (7.38s), complete optional root106/106 (26.52s).
ASan/UBSan with actual official instrumented Jolt SDK, Bullet3.24,
Box2D2.4.1 and CLR: index/native3/3 (1.14s), demos/registration59/59
(100.20s), complete root106/106 (52.37s); leak detection disabled.
Standalone physics project, all three native backends disabled, actual
Release -Werror test1/1 (.07s), same exact randomized comparison count.
ldd reports libc and the Linux loader only; no native solver dependency.
No owner build, GPU validation, Windows/macOS native run or new push.


## V248 — actual Box2D 2.4.1 TOI stall; separate v3.1.1 native probe

Same 100,000 dynamic bodies /316 lane floors /180 ticks /native contact
history with continuous defaults. Temporary phase instrumentation,
restored before production rebuild:
- Allocate/register 0.379ms, native world4.734ms, author spawn104.834ms,
  schedule .029ms; hierarchy22.967ms, final validation8.490ms, cleanup
  ~9.36ms. Total142.898s, fixed-loop142.747s, samples sum142.747s,
  first tick310.807ms, maximum130.703s.
- Second actual run instrumented the public Box2D2.4.1 `b2World::GetProfile`
  after each native step. Fixed loop121.210s, max core tick108.311s.
  Native tick43 step108,285.977ms, `solveTOI`108,238.914ms
  (99.9565%), solve37.945ms, collide3.555ms. All100k verified, actual
  contact history Begin100k/Persist13.7m/End0. Timings variable, root
  cause native continuous collision event processing.
- [Official 2.4.1 solver source](https://github.com/erincatto/box2d/blob/v2.4.1/src/dynamics/b2_world.cpp):
  SolveTOI repeatedly finds the next event by scanning the contact list.
  [Official v3 migration guide](https://box2d.org/documentation/md_migration.html)
  describes the replacement CCD algorithm (not collision sub-stepping
  from v2). No silent disabling of native CCD; no patch to upstream
  2.4.1 or legacy adapter behavior.

Separate standalone C17 [probe](../examples/physics2d_box2d3_probe/README.md)
using the official [3.1.1 release](https://github.com/erincatto/box2d/releases/tag/v3.1.1)
pinned signed commit8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3. Retrieved
commit archive local SHA256
`dee7bcf0f50b3dcccf67678ce14ffe3ce02583b51b8b03e447ab30a84c3436ef`.
Release, static SDK, SSE2, no AVX2, samples/benchmarks/docs/unit tests,
heavy validation and Tracy OFF; SDK and probe -Werror.
One worker via native synchronous default, continuous flag true (checked
after creation), identical physical author geometry and mass/damping/
gravity, four native v3 substeps (numerically different solver).
All three actual 100k runs (without Veingine adapter) verified every
body/floor contact and Begin100k/End0, zero lateral drift, final
vertical error .000244141m, speed0. Native step totals
4512.465/3913.205/4022.847ms; worst ticks416.402/316.745/236.071ms;
p95 65.479/68.376/63.862ms, p50 .000451ms (sleeping bodies).
Not a backend integration, not stable60Hz and no cross-major exact state
or equivalent solver-iteration claim. Standalone CTest2/2: 1000-body lane
smoke and actual non-bullet dynamic versus thin static floor, one tick
continuous y=.105000049 versus discrete y=−.666666746. Control only,
not a new production physics policy. Current engine keeps 2.4.1 default.

Temporary production and demo source instrumentation restored to byte-exact
V247 hashes; only standalone probe sources and documentation added/changed.
Restored Release root built with actual -Werror, CTest106/106 (26.07s).
No new sanitizer claim for v3 SDK, no owner build/GPU/Windows/macOS/new push.

## V249 — optional native Box2D 3.1.1 primitive ECS adapter

The exact 3.1.1 package from V248 is selected by
`VEINGINE_PHYSICS_BOX2D3=ON`, explicitly with `VEINGINE_PHYSICS_BOX2D=OFF`.
Standalone configure tests reject wrong SDK versions and both-version configuration; relocated consumer tests pass.
No default backend change or downloaded dependency in CMake. ABI9 adds
explicit native substeps (both legacy iterations zero); v2 still requires
legacy iterations and native_substeps zero. Native world registry activity is
serialized only for create/destroy; native body slots and all ECS handles
are qualified by the current world/generation. The 3.1.1 SDK world registry
exhaustion and release/reuse, sixteen independent worlds on two owner
threads, actual ray ties and mask checks are covered by the native fixture.

Pinned sources: [world.c](https://github.com/erincatto/box2d/blob/8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3/src/world.c),
[body.c](https://github.com/erincatto/box2d/blob/8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3/src/body.c),
[constants.h](https://github.com/erincatto/box2d/blob/8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3/src/constants.h).
The native angular cap is pi/4 per fixed step, native default continuous
collision remains enabled; native task callbacks left at default (one
caller worker). Actual thin static wall stops at x=−.10010m; discrete
dynamic-vs-dynamic x=.90000m, opt-in bullet x=−.07500m. No claim about
identical v2/v3 momentum timing or intermediate manifold data. Native
mass/inertia impulse, force/torque, wake on support edits, separate ECS
authority, root stale/reuse, unsupported preflight, physical rotation and
kinematic motion verified.

Same independent lane author fixture as V248, actual engine scheduler,
fixed loop and ECS hierarchy, no native contact/sensor history available.
Three final Release runs with 100,000 circles +316 boxes, 180 ticks and
four native substeps, one caller worker. Each run verifies all 100,000
dynamic transforms and two actual rays per sphere (sphere surface and
its supporting floor). Maximum lateral error0, vertical error.000244m,
final speed0. No fabricated manifold or contact count.

| Run | End-to-end (s) | Core tick p50 (ms) | p95 (ms) | max (ms) |
|---|---:|---:|---:|---:|
| 1 | 7.525 | 12.562 | 88.293 | 263.821 |
| 2 | 7.026 | 12.043 | 115.247 | 272.219 |
| 3 | 6.255 | 11.813 | 77.938 | 239.940 |

Median p50 12.043ms, p95 88.293ms. Sleeping native solver median p50
5.38us, adapter p50 11.313ms. Core allocated bytes17,254,944,
ECS allocated bytes18,864,712, external native storage not included.
Unlike V248, contact history is not available in this adapter; no fair
cross-major speed ratio or total-memory reduction claim. V3 still has
long active ticks; not stable60Hz or a 100k-game benchmark.

Cloud Linux only: full final Release -Werror root73/73 with actual TLS,
including SDK relocation, and full ASan/UBSan root73/73 with separately
instrumented official Box2D3.1.1 Debug SDK (no native profile/AVX2/heavy
validation). Standalone v3 demos3/3 Release and3/3 ASan/UBSan; 2.4/Bullet/Jolt Release
root103/103, standalone legacy demos21/21, final installed legacy SDK
retest1/1. ASan leak detection disabled. New versioned source only;
no owner PC runtime/build/GPU, new push, Windows/macOS or game FPS claim.

## V250 — native Box2D3 fixed-orientation casts and fixed-pose volumes

Pinned SDK actual [world.c](https://github.com/erincatto/box2d/blob/8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3/src/world.c)
uses native GJK shape distance with radii and 0.1 × linear slop in
`b2World_OverlapShape`, and native swept shape geometry in
`b2World_CastShape`. Query source proxy uses authored world pose;
native 3.1.1 zero-radius box/polygon and circle radius, no fake AABB
verdict. Native volume iteration stops the current body-type tree only;
adapter preserves the global visitor stop. Initial-overlap casts ignored.
The common ECS result transaction handles all caller/world overflow,
stale generations, exact ignore and sorted root publication.

Independent exhaustive public native narrow-phase oracle runs against
96 actual native circle/box shapes of all motion types, committed poses and
bilateral filters. 10,000 fixed-orientation casts compare nearest actual
native root, fraction, point and normal (8392 hits/1608 misses), and
10,000 volumes compare exact unique native root sets (3203 roots emitted).
Circle, oriented rectangle and strict convex polygon query sources.
Boundary controls 0.2mm gap accepted within native 0.5mm tolerance,
1mm gap rejected. Native world-budget/caller overflow restores untouched
bytes, no extra array per native body; one-hit core stage only +12B.

Actual Release Linux one-caller-worker ECS demos, native four substeps:
100k circles+316 floors,180 ticks, 100k native supporting shape casts and
100k actual local volumes in the same scene. Every query and physical
body verified (max horizontal0, vertical.000244m, final speed0).
Fixed tick p50 10.479ms, p95 74.372ms, max214.952ms; end-to-end6.903s
including query validations; core17,254,956B and ECS18,864,712B.
No native contact history available; no stable60Hz or game benchmark.

| Workload | Actual queries | p50 (µs) | p95 (µs) |
|---|---:|---:|---:|
| Local sweeps on100,316 native bodies | 100,000 | 1.00 | 1.39 |
| Local volumes on100,316 native bodies | 100,000 | 0.43 | 0.73 |
| Long diagonal sweep on99,541 native static bodies | 1,000 | 16.94 | 23.19 |
| Broad volume of all99,541 actual native roots | 16 | 47,187.41 | 54,826.90 |

Broad result includes native geometry traversal, ECS resolution,
sorting and publication; not a local query timing. No cross-major speed
ratio: numerical tolerance and native broadphase differ.

Final full headless Release -Werror with TLS 74/74 (22.27s), instrumented
ASan/UBSan root74/74 (35.47s; independent native differential5.13s).
Standalone v3 demos7/7 Release (.29s),7/7 ASan/UBSan (4.43s);
legacy Jolt/Bullet/Box2D2.4 root103/103 (14.06s), demos21/21 (2.03s).
Exact native 3.1.1 Release/instrumented Debug SDKs from V248/V249;
relocated installed SDK exercised by both root suites. CPU preset list
includes the new query differential. LSan disabled; no owner build,
GPU, native Windows/macOS or game FPS claim.

## V251 — native Box2D3 sensor snapshots

Pinned [sensor.c](https://github.com/erincatto/box2d/blob/8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3/src/sensor.c)
tests actual radii-aware native distance < 10 × FLT_EPSILON metres after
integration; both sensor and visitor must enable sensor events. The SDK
queries all motion-type trees (including static/static and sensor/sensor).
Native snapshot APIs return shape IDs with generations. Current adapter
uses actual native IDs, rejects invalid generations, emits one sensor/sensor
pair and delegates lifecycle to the common ECS history. The upstream SDK's
native allocations are separate; an ECS history budget does not cap them.
No synthetic collision impulse or swept sensor event.

Independent native narrow-phase oracle: 64 post-step mixed native scene
snapshots, 91,648 eligible pair candidates, 1,615 actual pairs (172
sensor/sensor), exact unordered pair matches and no duplicates. On the
same mixed sensor/solid scene: 10,000 actual casts (7,111 hits, 2,889
misses), 10,000 volumes (2,174 matching roots), all three modes.
Native final-pose first-tick entry and exit, true non-response, sensor
mass and inertia, sleeping-body sensor edit, native stale shape ID and
ECS generation reuse, disabled raw-history mode, transient passage with
no fabricated event, capacity-fault atomicity, adaptive scratch full
buffer/refill and visitor early stop exercised.

### Sensor snapshot adapter profile

A controlled A/B experiment compares the first implementation (exact
native capacity read and full source identity check for every sensor)
against the final implementation (cold index invariant, actual short
read, full-buffer count/refill). One SDK Release build; same other
adapter objects; isolated benchmark 100,000 static sensors and 100,000
static native visitors, exactly one allowed pair per sensor, one committed
native step. 128 raw snapshot scans per run, warmup8 excluded. Every scan
verifies the entire creation-order root sequence, no duplicate/missing
pair; raw enumeration only, not a game or ECS tick.

| Run | Baseline p50/p95 (ms) | Final p50/p95 (ms) |
|---|---:|---:|
| 1 | 14.5321 / 19.5889 | 5.8699 / 8.0273 |
| 2 | 13.8850 / 18.4633 | 5.8702 / 8.2846 |
| 3 | 14.7793 / 20.7386 | 6.6991 / 8.9146 |
| Median | 14.5321 / 19.5889 | 5.8702 / 8.2846 |

Raw p50 reduction about 59.6% (2.48×). Exact native IDs, dense index,
scratch capacity and root membership tests are unchanged in meaning;
the short-read scratch reserves one detection slot before amortized
growth, capped by the number of possible other roots.

The corresponding whole scheduled ECS scene is much heavier:
100,000 dynamic circles, 316 floors and 100,000 native sensor regions
(200,316 native bodies), 180 ticks, one worker, four native substeps.
All six alternate baseline/final runs verify actual 100,000 transforms
and overlaps; Begin100,000 / Persist14,800,000 / End0;
maximum lateral0, vertical .000244m and final speed0.
Core39,103,576B and ECS39,516,120B exclude native SDK storage.

| Run | Baseline core p50/p95 (ms) | Final core p50/p95 (ms) |
|---|---:|---:|
| 1 | 110.507 / 215.076 | 118.423 / 203.613 |
| 2 | 108.657 / 191.277 | 115.396 / 202.969 |
| 3 | 105.714 / 182.656 | 113.244 / 183.933 |
| Median | 108.657 / 191.277 | 115.396 / 202.969 |

Median adapter p50 49.118→49.316ms; independently measured native
solver p50 55.597→60.218ms. Variable native broad-phase/sensor workloads
and scheduler overhead dominate. This comparison does **not** show
improved full-tick time; the raw enumeration gain is not a game FPS claim.
Final maximum ticks392.158–458.235ms. Full active 60Hz remains open.

Final 10,000-region lane run: 100,000 dynamic circles +316 floors,
180 ticks with 10,000 sensor regions. All 100,000 bodies and10,000
final native sensor pairs verified, Begin10,000/Persist1,480,000/End0,
p50/p95 33.357/112.030ms, max322.564ms; core19,466,072B and ECS
21,317,912B. End-to-end10.827s. No unsupported solid contacts counted.

Final cloud Linux Release -Werror with TLS 75/75 (22.91s), ASan/UBSan
75/75 (37.09s) with separately instrumented 3.1.1 SDK, standalone v3
demos8/8 Release and8/8 ASan/UBSan (6.68s). Legacy 2.4/Bullet/Jolt
root103/103 (16.49s), standalone legacy21/21 (2.71s). The CPU preset
allowlist includes the new native sensor fixture. Relocated SDK consumer
passes. Leak detection disabled, no leak-free, owner build/GPU, Windows/
macOS, stable60Hz, new push or full-game claim.

## V252 — native Box2D3 final-pose solid contact witnesses

Actual separate C17 probe with the pinned SDK demonstrates the stored
`b2Body_GetContactData` geometry is not final-pose geometry:
circle/floor max point difference3.966mm and separation7.931mm;
tilted box/floor max point difference31.438mm and separation56.169mm.
Positive speculative gaps are reported by native stored data
(.002m stationary gap:180 stored points, zero actual nonpositive).
First CCD frame may have final overlap but no stored solver contact.
Native normalImpulse and totalNormalImpulse are different fields;
the latter includes substepping/restitution and is not substituted.

Adapter uses public [collision.h](https://github.com/erincatto/box2d/blob/8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3/include/box2d/collision.h)
native final-pose circle/box manifolds and matches each nonpositive
point's feature ID to actual stored native contact data. Reports
native point, A-to-B normal, nonpositive final separation, stored
normalImpulse scalar, never manufactured zero or force. A new
feature without solver data cannot report a solved impulse witness.
This also explicitly changes some first-contact timing versus v2.
Native cached sleeping impulse is not a new impact event.
Dense solid dynamic root list allocated when contact history is
configured or raw visitation first requests contacts. Only actual
native root adjacency is read, scratch grows with high-water bound,
dynamic/dynamic emitted once, common ECS pair set handles multipoint.

Independent actual native four-body oracle240 steps:
712 matching final witnesses (point, normal, separation, exact native
stored normalImpulse),150 multipoint pairs,76 positive points
excluded,191 dynamic pairs, max point correction0.011046m.
Native speculative gap, ECS Begin/Persist/End, stale/reused exact
generation, sensor toggle, native dynamic dense removal/reuse, early
visitor stop, overlap/contact budget fault atomicity tested.

Actual Linux Release single-worker 100k dynamic circles+316 static
floors,180 ticks,4 native substeps, actual solid contact history enabled.
Every final native contact witness and ECS transform verified;
Begin100,000 / Persist13,600,000 / End0. End-to-end11.704s;
core tick p50/p95 49.045/91.478ms, native sleeping solver p50
5.63µs, adapter p50 45.038ms. Core allocated21,903,576B and ECS
18,864,712B exclude native SDK and backend index/scratch.
V248 legacy2.4 used the same author fixture but different numerical CCD
solver and 13.7m persisted snapshots. No identical cross-major semantics,
stable60Hz or total game scale claim.

Final cloud Linux Release -Werror with TLS76/76 (21.92s), ASan/UBSan
76/76 (35.56s) with instrumented native 3.1.1 SDK, native demos9/9
Release and9/9 ASan/UBSan (7.58s). Legacy Bullet/Jolt/Box2D2.4
root103/103 (14.80s), demos21/21 (2.17s). Relocated SDK consumer
included, CPU preset selects new fixture. LSan disabled; no owner build,
GPU, native Windows/macOS or game FPS claim.


## V253 — native rigid distance and revolute constraints, Box2D 3.1.1

Pinned SDK actual [joint.c](https://github.com/erincatto/box2d/blob/8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3/src/joint.c)
constructors, distances with spring disabled (rigid rest length), native
revolute local anchors/reference/ordered limits/motor torque. Native reference
clamp ±pi and enabled limit bounds ±0.99pi are rejected outside the SDK range;
no silent conversion to a different authored joint. A 5mm linear slop is
the native SI minimum rod length. One native joint ID per configured slot,
none when disabled, bounded reusable sensor adjacency scratch only as needed.
Body removal must retire actual native joints before slot reuse.
Creation wakes sleeping endpoints. Public native collision setter buffers
potential proxies before deletion of a suppressing joint; remaining joint
filters remain effective. Native v3 sensor overlap queries do not consider
joint filtering (independent C17 probe: live suppressing joint, one
actual overlap with exact dynamic endpoint); common Constraint2D engine policy excludes a genuine
native sensor witness if an actual native joint suppresses that pair.
No fake native contact or second authoritative relation registry.

Shared fixture (v2 and v3) exercises exact authored endpoint/replacement/
orphan/rebind, descriptor replacement, preflight capacities, atomic ECS
publication failure, multiple suppressors and sensor End/Begin. In native v3,
the measured 2m rod ends at 2.00018m, reauthored 1.5m verified; revolute with
both authored local anchors and .2 rad reference reaches .70025/-.30025
rad under actual motor direction/limits, then freely spins after removing
limits and motor. Additional native raw fixture checks joint/endpoint slot
bounds and reuse, rejection of silent length/reference/limit clamps,
solid native contact restoration without an endpoint edit, and sleeping
endpoint waking under a newly inserted actual rod.

Actual Cloud Linux Werror Release one worker / four native substeps,
180 ticks, same authored independent rod fixture:

| Dynamic bodies / anchors / rods | 10,000 each | 100,000 each |
|---|---:|---:|
| Verified final rod distances and dynamic transforms | 10,000 | 100,000 |
| Maximum distance error | 0.000709 m | 0.000739 m |
| Fixed-step p50 | 12.098 ms | 147.682 ms |
| Fixed-step p95 | 18.117 ms | 188.679 ms |
| Actual native solver p50 | 9.562 ms | 119.833 ms |
| Adapter p50 | 2.412 ms | 27.639 ms |
| Full process wall time | 2.796 s | 53.300 s |
| Core allocated B | 4,600,640 | 46,000,640 |
| ECS allocated B | 7,327,576 | 63,681,672 |

These core/ECS counters exclude SDK and backend buffers. Native joint slots
consume 8 B per configured slot on this SDK/platform; sensor adjacency
scratch is independent and only grows when needed. The 100k scene has
200k native bodies, 100k relations and 300k ECS entities. Neither this
independent rod fixture nor the 10k median establishes stable 60Hz or
active full-game scale. No physics-major numerical-equivalence claim.

Final Linux TLS Release -Werror77/77 (22.42s); ASan/UBSan77/77 (36.44s)
with separately instrumented 3.1.1 SDK. Standalone v3 demos11/11 Release
(1.26s) and11/11 ASan/UBSan (18.94s). Legacy Bullet/Jolt/Box2D2.4 with
TLS enabled105/105 (27.79s), standalone legacy21/21 (2.64s), relocated SDK consumer included. CPU preset
allowlist includes the shared native joint fixture. LSan disabled; no
owner hardware test, Windows/macOS or game FPS claim. ABI9 unchanged.


## V254 — exact native convex polygons and finite two-sided edges

Pinned 3.1.1 SDK `b2ComputeHull` welds close points and simplifies
near-collinear geometry; adapter accepts only unchanged cyclic authored
CCW vertices and a validated native hull, then creates the native
zero-radius polygon. Dynamic polygon mass/COM/inertia use native fixture
geometry; actual primitive and polygon shapes share one admission path.
Static/kinematic finite segments map exact endpoints ±authored half-length;
no dynamic zero-area body, no fictional width. Native segment shape query,
sensor eligibility and two-sided physical manifolds are genuine.

A separate C17 probe with SDK mass functions scans 90 offsets ×40 triangle
widths (21–60mm); 1,618 candidates with positive unit and actual native
COM inertia nevertheless diverge >1% from the same SDK integral evaluated
near the center of mass. Example offset2m/width25mm/mass6kg:
origin-derived .000410080 vs centered .000416668 kg·m² (1.581%).
Native preflight checks representability and rejects >1% relative error
using the SDK's own recentered integral, not a second hand-written one.
Exact centered mass skips recentering. No silent native assertion/clamp,
no resident duplicate shape. Raw fixture rejects native weld,
near-collinear simplification, negative/canceled or inaccurate positive
inertia and reuses the empty native slot. Shared actual ECS rejection
retains published pose and pending load. Valid 6kg right triangle:
actual COM .66667/.33333 and moment 1.66667, exact authored COM velocity;
actual centrally applied impulse gives vx=1 and omega=1. Translated
representable triangle retains inertia. Native polygon actual CCD test
control x=.90000, bullet x=−.19500, target vx=1.74731 after next solve.

Independent actual native final geometry/solver witness scans, 240 ticks:
prior box floor/circle+box oracle 712 points,150 multipoint pairs,
76 positive points excluded,191 dynamic pairs. Finite segment with
circle and actual bevelled polygon, above:639 points,105 multipoint,
149 positive excluded,191 dynamic pairs; below:638/104/150/191.
Only final nonpositive separations matching actual stored native feature
IDs; exact stored normalImpulse scalar. Real rotated segment ray from
both sides and beyond endpoint miss; native circle cast fraction .4025000
instead of .4 (native target radius−linear slop); real volume hit/miss,
actual segment sensor and end, kinematic movement, exact retirement.
Shared Lua/ECSDB polygon canonical decoded ray Y=.5 and empty corner
(legacy128B, standalone200B); old bytes identical. No compound/chain body capability advertised.

Actual Cloud Linux Werror Release single worker, four substeps, 180
ticks, octagon author pool reordered, exact native contacts and every
resting ECS transform checked:

| Workload | 10k box floors | 10k edges | 100k box floors | 100k edges |
|---|---:|---:|---:|---:|
| Native floors | 100 | 100 | 316 | 316 |
| Verified polygon roots | 10,000 | 10,000 | 100,000 | 100,000 |
| Final actual contact witnesses | 20,000 | 19,916 | 200,000 | 199,683 |
| Root-pair Begin / Persist | 10k / 1.36m | 10k / 1.36m | 100k / 13.6m | 100k / 13.6m |
| Fixed-step p50 (ms) | 6.693 | 5.623 | 93.495 | 78.961 |
| Fixed-step p95 (ms) | 13.437 | 11.713 | 149.829 | 141.400 |
| Actual native sleeping solver p50 (µs) | 5.16 | 3.17 | 5.99 | 5.84 |
| Adapter p50 (ms) | 6.193 | 4.820 | 78.516 | 65.983 |
| Full process (s) | 1.560 | 1.417 | 19.354 | 16.508 |
| Core allocated B | 3,800,032 | 3,800,032 | 37,352,192 | 37,352,192 |
| ECS allocated B | 2,712,184 | 2,712,184 | 26,890,776 | 26,890,776 |

No End in these settling fixtures. Finite edge final witness count can
be legitimately one per polygon rather than two; demo requires each
actual support pair, verifies normal/point/transform and bounds by
actual shape feature count. No fabricated extra witnesses. Different
native geometry and final witness counts; do not claim identical solver
results or an equivalent speedup. With edge history disabled, same
100k actual final contacts (199,683) and transforms verified: p50/p95
30.601/98.375ms, native sleeping solver p50 5.68µs, adapter p50 24.667ms,
10.655s full, core32,703,560B. This isolates cost of event/history
processing by changing features, not a same-feature optimization.
No stable 60Hz or full-game claim. Core/ECS memory excludes native
SDK/backend buffers; geometry remains native-owned.

Final Cloud Linux TLS Release -Werror80/80 (22.27s), ASan/UBSan80/80
(35.46s) with instrumented SDK; standalone v3 demos14/14 Release (1.21s) and14/14
ASan/UBSan (22.40s). Legacy Bullet/Jolt/Box2D2.4 TLS105/105 (29.98s),
standalone legacy21/21 (2.59s), additional actual legacy edge demo
64 polygons,128 witnesses,32 native sensors, all transforms verified.
Relocated SDK consumer and explicit CPU preset included. ABI9 unchanged.
LSan disabled, no owner build/GPU, no Windows/macOS or game FPS claim.


## V255 — native multi-fixture compound bodies

Actual authored circle, oriented box, strict native convex polygon,
and finite static/kinematic edge children on a single native body.
Dynamic children must have nonzero area. Native aggregate uniform
density and authored origin/COM velocity; one `b2Body_ApplyMassFromShapes`
after actual shape admission (no repeated mass recomputation).
Native shape list accumulation order preflight, finite inverse COM
inertia and native recentered integral ≤1% relative discrepancy.
Independent actual SDK C17 probe: 90 offsets ×41 radii (10–50mm),
2,671 positive but >1% inaccurate aggregate COM-inertia candidates.
Offset4m/radius10mm/mass5kg origin-derived .000762939 vs centered
.000749999 kg·m² (1.725%); actual fixture rejects. Actual two-circle
mass5kg, COM .4m, inertia3.73125; mixed rotated triangle and circle
COM .50344/.14934 inertia10.01671 against analytic values.
Impulse gives vx3/omega2, authored body origin rotates around COM.
Mixed circle/polygon native bullet control x=.90000, enabled−.19500,
target vx1.46918 on next native solve.

Actual independent C17 native cold mass-construction A/B, three
alternating paired samples, exact same actual fixture count and
mass/COM/inertia:

| Fixtures on one native body | Native mass update each | Single native batch | Ratio |
|---|---:|---:|---:|
| 1,000 | 5.6356ms | .8814ms | 6.39× |
| 10,000 | 629.2284ms | 11.9166ms | 52.80× |

This compares actual cold native shape insertion, not continuous
simulation or a same-feature game frame benchmark.

Reusable native geometry and shape-ID scratch grow only to actual
high-water child count; no per-body duplicated fixture records.
Body native user-data low bit denotes compound and exact root slot
generation is checked. One lazy epoch map (4B per configured root only
with an actual multi-proxy query) deduplicates volume/sensor outputs
and marks native linked-suppressed pairs once per sensor root.
Single-shape paths need no stamp. Exact native shape budget
covers stale prior snapshot IDs even after the last multi root
is retired. Raw native test four fixture overlap pairs emitted
as one root pair, two compound roots/four actual volume fixtures
dedup to two roots, sensor-only/solid-only/ignore/global early stop,
epoch rollover, stale/exact recycled generations, one-child compound
budget/replacement, native dynamic edge and weld rejection.
Independent dynamic/dynamic/solid native fixture-contact oracle
720 exact witnesses,240 dynamic/dynamic, max actual adjacency8
with root capacity4. Actual SDK native query and contact features
(not raw AABB envelope). Shared ECSDB restored actual circle/edge
compound root and rotated polygon child, exact portable bytes.

One worker, four native substeps, 180 actual ECS ticks. Every
root transform/velocity and actual support feature verified:

| Workload | 10k circle compounds | 10k polygon compounds | 100k circle compounds | 100k polygon compounds |
|---|---:|---:|---:|---:|
| Actual native child fixtures | 20,000 | 20,000 | 200,000 | 200,000 |
| Native floors | 100 | 100 | 316 | 316 |
| Sensors | 1,000 | 0 | 10,000 | 0 |
| Final actual contact witnesses | 20,000 | 28,600 | 200,000 | 227,262 |
| Root-pair Begin/Persist | 10k/1.36m | 10k/1.36m | 100k/13.6m | 100k/13.6m |
| Both/one actual support side roots | 10000/0 | 4300/5700 | 100000/0 | 13631/86369 |
| Fixed-step p50 (ms) | 10.304 | 13.087 | 122.284 | 203.120 |
| Fixed-step p95 (ms) | 18.542 | 24.703 | 256.526 | 352.874 |
| Native solver p50 (ms) | 1.608 | .00479 | 19.385 | .00598 |
| Adapter p50 (ms) | 7.287 | 11.672 | 90.492 | 188.056 |
| Full process (s) | 2.424 | 2.924 | 29.426 | 39.286 |
| Core allocated B | 4,787,480 | 7,713,416 | 46,819,336 | 75,545,400 |
| ECS allocated B | 7,873,624 | 9,993,016 | 66,116,440 | 85,708,152 |

Circle compound sensor events1000/148000/0 and10000/1480000/0;
contact End0 in all fixtures. Actual compound polygon final
witness count isn't always four: direct pinned native SDK C17
probe at authored y0 reports four final nonpositive matched
features, at y258 and y1800 one child has positive final 1.907–5.841µm
separations and the other two nonpositive, with exact stored IDs.
Native solver supports the stationary root; adapter must not
fabricate missing nonpositive features. Demo records actual
support sides, verifies each root pose/velocity and native point/
normal, requires a true native support witness, and bounds count
by shape features. This is neither identical-fixture numerical
equivalence nor stable60Hz. Core/ECS memory excludes SDK/backend
buffers. Polygon history processing dominates; measure pair-only
history opportunities without reducing raw manifold fidelity after
native chain parity.

Final Linux TLS Release -Werror82/82 (23.33s) and ASan/UBSan82/82
(34.95s) with instrumented SDK; standalone v3 demos17/17 Release
(2.01s) and17/17 ASan/UBSan (34.26s). Legacy Bullet/Jolt/Box2D2.4
TLS105/105 (29.01s), standalone legacy21/21 (2.29s).
Relocated SDK consumer and explicit CPU preset included.
ABI9 unchanged. LSan disabled; no owner build/GPU, native
Windows/macOS or game FPS claim.


### V256 — actual Box2D3 terrain chains

Pinned native 3.1.1 SDK, actual authored chain segments and ghost vertices.
Final native direct witnesses: flat circle 195/polygon 250, slope circle
195/polygon 100; zero unmatched exact native feature IDs. Positive final
separation excluded (146 flat, 306 slope); seven sloped features observed.
Test native one-sided ray vs two-sided shape sweep, front/back CCD, seams,
kinematic chain/joint, actual sensor overlap, chain reload, closed-loop
minimum four vertices, budget and stale generation/reuse. No fabricated
contact for an unsupported or speculative native feature.

| 180 fixed ticks | 10k circles | 10k polygons | 100k circles | 100k polygons |
|---|---:|---:|---:|---:|
| Verified roots | 10000 | 10000 | 100000 | 100000 |
| Final contact points | 10000 | 19901 | 100000 | 199810 |
| p50 ms | 4.761 | 7.231 | 88.909 | 98.733 |
| p95 ms | 10.150 | 13.877 | 139.657 | 157.843 |
| Core bytes | 2454240 | 3809104 | 24144128 | 37381616 |
| ECS bytes | 2226136 | 2789528 | 21907496 | 27440280 |

100k real segments, 100k local sweeps: p50 0.82 µs, p95 1.04 µs,
117.912 ms total; 128 wide volume queries p50 28.312 ms, p95 42.025 ms,
3855.308 ms total. Core memory excludes the native SDK and backend.
These are standalone simulation and query fixtures, not a game FPS claim.
Final Release TLS -Werror 83/83, instrumented ASan/UBSan 83/83;
standalone native examples 24/24 in both; legacy Bullet/Jolt/Box2D2.4
TLS 105/105 and standalone legacy 21/21. LSan disabled, no owner GPU
or cross-platform runtime check.


### V257 — actual contact-pair history

Box2D3.1.1 native exact primitive/edge/compound/chain witness comparison and
300-tick twin ECS raw-fallback/pair-only test (generation reuse, sensor
toggle, exact event ordering and raw manifold equality). Release Werror/TLS
83/83; independent physics2d CMake 24/24. Actual instrumented native SDK
ASan/UBSan 83/83 + standalone 24/24 (LSan disabled). Legacy
Box2D2.4/Bullet/Jolt Werror/TLS 105/105 + standalone 21/21. 16 actual 100k-body, 180-tick
benchmarks in an AB/BA control, identical event digests and raw point counts.
See PROGRESS for mixed p50/p95 data. No stable 60Hz, LSan, owner GPU or
cross-platform validation claim.


### V258 — shared exact physical pair-history ordering

Baseline native profile captured actual 100k-root snapshots and isolated
native+hash capture, hash clear, sorting and event merge. Four arranged
traces were already sorted; actual interleaved lanes provided 316 adjacent
inversions. 31 repeated trace replay verifies exact full 16-byte pairs;
paired full 100k × 180 native runs match ordered event digests, raw counts
and byte totals. Interleaved sort p50 17.934→9.455ms, full tick p50
105.306→92.557ms; p95 full tick 162.756→162.205ms. Ordered case sort
p50 .236→.225ms. Actual 60Hz not demonstrated. Direct shared pair-history
test covers exact generation ordering, duplicates, replacement, hysteresis,
small/large bounds and overflow. Release Werror/TLS core 84/84,
standalone 25/25; core ASan/UBSan 84/84, standalone 25/25 with actual
instrumented Box2D3 SDK (LSan disabled); legacy Box2D2.4/Bullet/Jolt
Werror/TLS 106/106 + standalone 22/22. No owner GPU or cross-platform claim.


## V281 — empty sparse exclusions and actor collection

Query admission omits membership work for a version-pinned empty excluded
pool; the declaration remains checked. Actor collection uses a genuine
Corpse sparse exclusion rather than repeated per-actor presence lookup.
Existing optional Health policy, order, owner and arbitration identity are
unchanged. Real consumer test covers a positive-HP retained corpse with
Motion/MoveOrder still present, a dead actor, a live healthless actor,
populated and emptied corpse pools, exact stationary bodies and living moves.

Seven serial interleaved pairs in the standalone ECS 100k row fixture:

| Excluded empty sparse types | Baseline p50/p95 (ms) | Candidate p50/p95 (ms) |
|---:|---:|---:|
| 0 | 0.031 / 0.037 | 0.031 / 0.037 |
| 1 | 0.436 / 0.529 | 0.031 / 0.037 |
| 6 | 0.913 / 1.118 | 0.033 / 0.056 |

Same 100,000 native values, digest 4999950000, world 3,616,552 bytes and
same native cursor size. Five additional paired 13-shape native queries on
100k rows with populated sparse pools found exact rows/digests, median
variations approximately −7% to +4%. The existing 72/70 term fixture
0.581→0.564 ms, one populated exclusion 0.624→0.649 ms, and both sparse
fallbacks 5.469→5.460 ms. No claim that populated queries universally improve. Fresh/reserved/emptied pools, populated exclusion
outside the inline prefix, >2 actual fallback, mixed sparse driver table
columns, undeclared empty exclusion and structural staleness verified.

Actual expanded 100k MatchRuntime paired on 2 allowed CPUs, 2 requested
participants (1 worker + caller), 7 counterbalanced process pairs per map;
20 idle, 20 stable fog, 20 active ticks. Median of process timings (ms):

| Mode/phase | Baseline p50 / p95 | Candidate p50 / p95 |
|---|---:|---:|
| Simple idle | 3.883 / 4.348 | 3.364 / 4.091 |
| Simple stable fog | 2.399 / 2.671 | 1.997 / 2.306 |
| Simple active | 32.860 / 47.437 | 32.520 / 43.259 |
| Dense idle | 4.816 / 5.357 | 4.031 / 4.312 |
| Dense stable fog | 3.169 / 3.936 | 2.650 / 2.905 |
| Dense active | 48.252 / 147.574 | 49.014 / 152.635 |

Group issue median simple 134.407→127.060 ms; dense 236.943→177.744
ms. First active simple 87.476→90.558 ms, dense 175.437→170.227 ms.
Exact invariants in all 28 real processes: simple moved 1,986,024; dense
1,905,792, gather/combat 20 ticks, HP 81, stock 0+3+0=3. Simple fog
f3a44f497f6312e8 movement 8445c45a9c9a042c, dense fog b87acbab1d0aadb6
movement 8bcbb2879a4797a7. All tracked ECS/actor/spatial/terrain/route/stock/
fog bytes identical. Full active dense median and tail slightly regress;
no stable 20Hz dense simulation, general FPS, production 100k content or
hardware cache-miss claim. Reproduction from a root build with Veinbash
example: `taskset -c 0,1 ./examples/veinbash/veinbash_match_runtime_test
/path/to/veinbash/assets --scale 100000 2` (or `--dense-scale`).


## V282 — formation membership and canonical order

Real group commands use exact generational membership in the existing
claims scan, then spatial slot visits reuse the same row-indexed byte
scratch only during that immutable snapshot. The single-actor access path
uses its former membership lookup; subsequent movement plans initialize
the byte array before consuming it. A known already canonical selection
does not need sorting; a first inversion uses the original full sort.
Duplicate, foreign and stale selections still reject unchanged.

In the native movement fixture, 100,000 actors, 80,000 selected, 20,000
unselected with a separate outsider pending reservation, both sorted and
reversed addressed handles. Seven serial alternating paired processes per
comparison pinned to CPUs 0,1. Median command times (ms):

| Comparison | Sorted baseline → candidate | Reversed baseline → candidate |
|---|---:|---:|
| Membership only | 67.786 → 64.842 | 70.819 → 62.219 |
| Sort check (initial trial) | 67.809 → 61.411 | 61.782 → 63.994 |
| Sort check (early inversion fallback) | 70.198 → 62.455 | 69.975 → 63.209 |
| Original → retained combination | 84.989 → 62.101 | 78.798 → 64.563 |

The initial sort-check trial was replaced by the early-inversion fallback.
The timings are noisy; reverse input still uses the original sort and no
intrinsic reverse-sort speedup is claimed. Every result retained ordered
destination digest 46f423ff8debb736, identical exact order per entity,
unique slots excluding live unselected occupants and pending claims,
ECS 25,207,072 B, scratch 14,600,472 B, routes 8,913,088 B and spatial
3,697,236 B. Small fixture also includes friendly unselected blockers,
foreign/duplicate/stale handles, repeated group orders and eight compared
actual movement ticks; the original single access/narrow-gap tests pass.

Actual expanded MatchRuntime with 100,000 live actors and two actual
participants, 7 alternate pairs per mode, 20 idle/20 fog/20 active ticks:
median of per-process metrics in ms.

| Phase | Simple baseline → candidate (p50/p95) | Dense baseline → candidate (p50/p95) |
|---|---:|---:|
| Idle | 3.243/3.524 → 3.247/3.644 | 4.077/4.568 → 4.000/4.501 |
| Stable fog | 1.941/2.345 → 1.986/2.189 | 2.535/2.881 → 2.490/2.801 |
| Active | 29.195/42.800 → 29.554/41.898 | 42.653/133.975 → 43.069/123.081 |
| Group issue | 123.321 → 117.193 | 205.806 → 181.475 |
| First active | 61.908 → 75.004 | 135.587 → 157.022 |

All 28 actual processes exactly preserve simple moved 1,986,024; dense
1,905,792; combat/gather 20 ticks; target HP81, stock0+3+0=3. Simple fog
f3a44f497f6312e8 movement8445c45a9c9a042c, dense fog b87acbab1d0aadb6
movement8bcbb2879a4797a7. All tracked native memory bytes unchanged.
First active tick regressions and full dense tail remain; this is a
command-side improvement, not evidence of full-game FPS or fixed20Hz.

Reproduce in a Linux root Release build with the Veinbash example:
```sh
taskset -c 0,1 ./examples/veinbash/veinbash_movement_test --formation-selection-bench 100000
taskset -c 0,1 ./examples/veinbash/veinbash_match_runtime_test /path/to/veinbash/assets --scale 100000 2
taskset -c 0,1 ./examples/veinbash/veinbash_match_runtime_test /path/to/veinbash/assets --dense-scale 100000 2
```

Actual Linux Werror CPU 264/264, actual SDL/Mesa GL 23/23, SDK inner
12/12; ASan/UBSan standalone game regressions 2/2 and all three actual
100k fixtures. LeakSanitizer disabled, therefore no leak-free assertion.
Captured real river frame 3 differing RGB pixels in 614,400, exact
1411 ticks/9 draws/48,556 triangles/904,144 B payload; no graphics changes
or owner-PC GPU performance/native platform claims.

## V283 — anchored retained popup placement and focus

The native V282 preflight proves existing authored popup semantics: a
100×100 scrolling parent with 20px ordinary content plus absolute popup
y70/height80 has max_scroll50 even when closed. Open/scroll/close preserves
that extent. The source contract intentionally retained it; no legacy
absolute geometry or scroll owner is silently changed.

The opt-in direct-parent Popup placement reuses actual inherited clipping,
Node sizing and ComputedNode hit/draw geometry. Explicit Above/Below,
alignment and gap are authored data; preferred side flips if needed,
otherwise larger side is clipped without implicit portals or resize.
No feasible visible side/anchor closes through shared popup/focus lifecycle.
The new native regression checks original extent, near-edge flip, oversized
clipping, partially visible anchor, scroll/resize recovery, nested modal
dismiss and click, an unplaceable scrolling parent, invalid NaN gap,
conflicting authored offset, root without anchor, and focus reveal across
the nonlinear anchor boundary (outer scroll untouched, inner scroll reveals
actual option). Exact existing tree scratch reservation retained.

Native x86-64 Popup sparse value 12→20 bytes; no extra per-Node value or
layout allocation. Initial candidate ordinary tree 10,000 rows seven pairs
layout p50/p95 3.524/3.944→3.635/5.157ms, draw1.682/1.970→1.768/2.218.
Retained variant uses one validated sparse tree flag and specializes only
the position pass; no per-node anchor check in ordinary trees. Fresh
seven serial alternating pairs pinned CPUs0,1 (101 measured frames each):

| Metric | Baseline p50/p95 ms | Retained p50/p95 ms |
|---|---:|---:|
| Layout | 3.557 / 4.069 | 3.541 / 4.068 |
| Draw emission | 1.684 / 1.916 | 1.730 / 2.091 |

Both exact tree3,972,160 bytes, ECS3,531,923 bytes; 60,000 vertices and
one draw command every frame. Layout is effectively unchanged in this
fixture; small draw regression remains despite unchanged draw algorithm.
Native layout object text30,236→33,885 bytes (+3,649 B); no retained
per-row storage. Not a game FPS claim. Reproduce in a Release UI build:
```sh
taskset -c 0,1 ./modules/ui/veingine_ui_tree_test --benchmark
```

Actual SDL/Mesa GL demo uses an Auto-height option list. Normal 1120×700
anchor (871,399,220,36) and popup (879,439,204,108) below. Authored 720×560
bottom-edge fixture anchor (471,453,220,36) popup (479,341,204,108) above.
Actual relocated option click and keyboard Escape restore selected value
and focus. Existing closed UI capture compared with legacy authored
layout; no game art or general responsive UI claim. Use
```sh
./examples/ui/veingine_ui_demo --popup-placement-smoke --capture /tmp/above.bmp
./examples/ui/veingine_ui_demo --popup-below-smoke --capture /tmp/below.bmp
```
See [the public API contract](ui_tree.md#parent-anchored-popup-placement).

Final root Werror cold1156 steps/36 final incremental, CPU265/265
(53.91s), actual SDL/Mesa GL26/26 (150.03s), SDK inner12/12.
Standalone UI 11/11 ordinary (0.14s), 11/11 ASan/UBSan (0.75s)
with LSan disabled, standalone actual SDL/Mesa GL5/5 (3.92s).
Both captured open dropdowns visually inspected; default closed legacy
1120×700 frame and final anchored closed frame have exactly 0 differing
RGB pixels in 784,000. Actual Veinbash river scene retains 1411 ticks,
9 draws, 48,556 triangles, 904,144 B asset payload and 1,027,736 B render
scratch; 3/614,400 differing RGB pixels vs V282. No owner GPU, native
Windows/macOS or game-wide responsiveness claim.

## V284 — bounded multiline retained text and tooltips

Native V283 preflight: the passive tooltip in a 60×80 logical viewport
with 16 source glyphs generated only 9 glyph quads on y21 with panel
y18..34. The shared V284 wrap path generates all 16 over y21/31, panel
y18..44. It uses actual viewport and optional authored outer max width;
at 40px outer width four readable lines fit. At viewport height25 only
8 complete-word glyphs on one line are drawn, at height14 none. The
line budget derives from the scaled font line height and available height;
overflow/underflow from finite line inputs and negative authored width
reject. The measured first line is reused directly for the common
single-line hint. Text and line data are borrowed; no per-line allocation.

Retained TextLayout.wrap_words is opt-in and mutually exclusive with
single-line ellipsize. Native regression verifies center/left/right per-line
alignment, vertical centering of complete visible lines, overwide word/
scalar forward progress + actual scissor, zero width/tiny height,
CRLF/trailing blank, Cyrillic/malformed UTF-8 fallback and kerning reset
on next line, invalid mutually exclusive modes. Intrinsic Text measurement
remains natural unwrapped size; callers allocate the content height.
No wrapping auto-height reflow, multiline field editing, shaping, bidi,
IME or last-line ellipsis claim. See [public contract](ui_tree.md#bounded-multiline-text).

Actual SDL/Mesa GL720×560 uses real DejaVu Sans glyph atlas and ECS retained
label+passive tooltip, both actual vertex streams checked: label57,
tooltip139 submitted glyph quads on multiple lines, authored360px tooltip
outer width. Dark and light/native kerning (130 pairs) captures visually
inspected. Default demo closed1120×700 capture preserves all784,000 RGB
pixels and7992 vertices; opt-in scissor for selective narrow demo labels
changes commands12→30 (initial all labels65 rejected). Narrow labels no
longer spill across neighboring columns, but some captions are abbreviated,
not a complete responsive layout redesign.

Actual native serialized 7 alternating process pairs pinned to CPUs0,1;
tooltip draw includes ui_begin/tree_draw/ui_end/data using the real
passive source, 101 samples short,31 samples4KiB,7 samples1MiB. Stress
viewport60×25 shows one full line. Median of process timings:

| Tooltip bytes | Baseline p50/p95 ms | Candidate p50/p95 ms |
|---:|---:|---:|
| 4 | 0.000762 / 0.000792 | 0.000821 / 0.000832 |
| 4095 | 0.180658 / 0.298590 | 0.001102 / 0.001172 |
| 1048575 | 49.831294 / 54.938789 | 0.001092 / 0.001252 |

Short exact glyph stream hash e5ce11c0e16ca2a8, 4 glyphs. Long intentionally
9 clipped glyphs baseline→8 whole-word glyphs in the one-line region,
identical output for both long lengths within each build. This measures
bounded real tooltip work, not universal rendering FPS; short tooltip
cost increases ~59ns. UI allocation135,344 B unchanged.

Actual 10,000 retained ordinary nonwrapped labels, 31 measured frames in
each of seven serial alternate pairs, exact240,000 vertices and one
draw command, full vertex/command digest 9265ef21936aea7f.

| Phase | Baseline p50/p95 ms | Candidate p50/p95 ms |
|---|---:|---:|
| Layout | 4.553889 / 5.672213 | 4.538760 / 7.167854 |
| CPU draw | 3.960537 / 5.778051 | 3.849089 / 5.677182 |

Exact retained tree3,972,064 B; ECS3,958,662→3,968,663 B (+10,001 B
reserved sparse TextLayout stride; native size3→4 B). Tooltip size48 B
unchanged. Layout p95 regression observed, no general ordinary speedup
claim. Native test bench source and commands kept in milestone evidence.
Reproduce actual OpenGL fixtures in a Release UI example build:
```sh
./examples/ui/veingine_ui_demo --wrapped-text-smoke --capture /tmp/wrap.bmp
./examples/ui/veingine_ui_demo --wrapped-text-smoke --light --kerning --capture /tmp/wrap-light.bmp
```

Final root Werror cold1158 steps and final2; CPU266/266 (55.59s),
actual SDL/Mesa GL28/28 (183.35s), SDK inner12/12; standalone UI
Release12/12 (0.15s), Debug ASan/UBSan12/12 (0.72s, LSan disabled),
standalone actual SDL/Mesa GL7/7 (5.86s). Actual Veinbash river scene
1411ticks,9 draws,48,556 triangles,904,144 B asset payload/1,027,736 B
render scratch; 3/614,400 differing RGB pixels vs V283. Owner GPU,
native Windows/macOS and production FPS not verified here.

## V285 — bounded ECS PBR point sources

Actual Release SDL/OpenGL 3.3 context (Mesa llvmpipe, LLVM19.1.7);
reported fragment uniform components16,384, UBO block65,536 bytes and
90 UBO bindings. Program uses ordinary uniforms, not a UBO or guessed
hardware budget; explicit maximum is checked and actual link can reject.
Default capacity zero generates no point loop. Reproduce in a real
display/context (owner GPU only with consent):
```sh
ctest --test-dir build -N -R '^veingine_point_light(_data)?_test$'
ctest --test-dir build --output-on-failure -R '^veingine_point_light(_data)?_test$'
```

Actual 64x64 direct PBR plane; same native target and centered light
range, roughness and material; exact native RGBA frame hashes from
FNV-1a test. Color output below is linear RGBA8 unless stated otherwise.

| Case | Center RGB | Actual RGBA digest |
|:---|---:|:---|
| No lights, legacy or enabled zero | 0,0,0 | 6927fac75e74a325 |
| Directional, legacy or enabled zero | 68,39,20 | 77fd67cdecb4c92d |
| Near red point only | 154,0,0 | fbb106c73106c765 |
| Red + blue points | 154,0,116 | 3145c67f414a14ed |
| Red + green directional | 154,39,0 | 81bd21373fdcdb4d |
| Red + shadowed green directional | 154,0,0 | fbb106c73106c765 |
| Shadowed directional only | 0,0,0 | 6927fac75e74a325 |
| Half-alpha red point | 77,0,0 | adf34c2072409cf5 |
| Far red point | 31,0,0 | ffb81729bba2344d |
| Outside range/reset | 0,0,0 | 6927fac75e74a325 |

The first two match the actual V284 native baseline. Directional shadow
uses a real filled depth target; does not shadow the point contribution.
RGBA16F bright point center2.414062, finite and >1 before post. Skin palette
from typed native AssetServer VRIG with translated second joint and actual
GL skinned mesh gives identical frame9b80eb378f25bafd to independent rigid
translation (zero byte differences). A direct failure with an invalid
material does not bind point uniforms; actual source-over alpha restores
original blend/depth state. Native CPU pack validates finite values, radii,
ranges, negative/overflow and non-mutating rejection.

Actual ECS renderer: two lights + offscreen third, hidden source, sphere
overlap with offscreen center, capacity overflow before mesh draw (both
program and scratch limits), parent moves out/back/hidden, hidden invalid
source excluded, visible invalid fails, despawn, explicit preview no points,
disabled shader and zero point frames. Parent movement back returns
full frame digest b30e2e7d2bc83d55; disabling or despawning all sources
returns black 6927fac75e74a325. No fake geometry/emissive substitution.

### Extraction scale

Native Release actual ECS sparse PointLight with actual hierarchy global
matrices, exactly one light visible and all others outside camera; no mesh
draws (measure collection + one uniform bind, no fragment shading, setup
and hierarchy update outside timed loop). Five serial baseline/refined
AB/BA pairs; 61 interleaved enabled and disabled pass samples per process.
Medians of process p50/p95, milliseconds:

| Source count | Initial trial | Refined |
|---:|---:|---:|
| 100 | .006533 / .006633 | .003287 / .003346 |
| 10,000 | .604651 / .644036 | .261369 / .303087 |
| 100,000 | 6.160862 / 7.036893 | 2.698521 / 2.970481 |

At 100k exact requested ECS16,404,740B and scratch1,184B in both
implementations; the latter includes 128B for four packed records.
Valid offscreen range rejection avoids redundant scene visibility
queries; same exact accepted/culled counts. Baseline program without
point feature skips sparse collection (around .0007ms in this test).
All visible points are still limited by configured uniform and packed
storage capacity; full-scale visible lighting needs a different spatial
selection strategy. No claims about owner GPU, graphics quality, actual
100k simultaneous lit meshes or production FPS.


Initial full GL review caught Viewer's fixed ECS component capacity of eight:
seven genuine Viewer smoke paths failed registration with the added native
component. Replaced that capacity by the sum of the owning module declaration
counts; visibility failure fixture now derives one-less budget. The native
point fixture itself uses the exact declared scene+render budget.

Three final-source additional 100k runs had median p50/p95
2.785395/3.250786ms (one p95 reached6.287533ms); requested storage unchanged.
No universal latency promise.

### Fragment shading cost with an explicit visible-light budget

Actual native SDL/Mesa GL, one full-viewport plane, RGBA16F, fixed camera,
directional + ambient base and 32-capacity program. 31 serialized
alternating draws per mode, three processes; clear, draw, glFinish timed,
so these include software driver work and transfer/synchronization cost.
Medians of process p50/p95, milliseconds:

| Visible points / shader | 64×64 | 256×256 |
|:---|---:|---:|
| Off (legacy shader) | .217196 / .318326 | 1.011974 / 1.606316 |
| Enabled 0 | .214962 / .283771 | 1.071686 / 2.117954 |
| 1 | .255568 / .335889 | 1.422964 / 2.185621 |
| 4 | .369872 / .580476 | 2.369075 / 3.806195 |
| 16 | .880086 / 1.044706 | 6.273329 / 9.575927 |
| 32 | 1.526887 / 1.859580 | 11.251653 / 17.837741 |

Center float HDR color finite, monotonically increasing, both zero-point
programs identical. The full-screen cost grows with visible light count;
this does not establish a safe owner-GPU budget or a performance claim
for a full game scene. Clustered/tiled/spatial light selection is separate.

### Final regression and native scene

Root Linux Release Werror cold1088 plus final42 incremental steps; final
CPU267/267 (44.77s) including procedural style/module boundaries and
nested relocated SDK12/12 with point_light.hpp installed. Actual SDL/Mesa
GL40/40 (148.61s), including all seven repaired Viewer smoke paths.
Standalone renderer3d Debug ASan/UBSan CPU11/11 (14.53s), actual GL10/10
(5.52s); LSan disabled, driver not instrumented. No leak-free claim.
The root actual Veinbash river scene reached its flooded deck in1411
ticks; 9 submitted meshes/draws, 48,556 triangles and 904,144 B asset
payload unchanged. Fixed renderer scratch1,027,736→1,027,760 B (+24 B);
V284 vs V285 native RGB960×640 frame 3/614,400 pixels differ,
max channel difference78. Point-light content is not authored in this
game scene yet. Owner supervised hardware tests remain open.

## V286 — authored point-light schema and portable scene

The reflection descriptor is optional and native sparse, five f32 fields,
20 canonical bytes. The engine's exact source validator is shared by the
schema and native renderer/packing. One declared position lives in the
Transform schema. Actual native ECSDB data test:
```sh
ctest --test-dir build -N -R '^veingine_point_light_(authoring|authored_gl)_test$'
ctest --test-dir build --output-on-failure -R '^veingine_point_light_(authoring|authored_gl)_test$'
```

Actual LuaJIT2.1.1737090214; native component IDs8 and9 in independent worlds,
same portable signature and 84-byte entity snapshot including Transform,
byte-exact cross-world re-encode. Required identity Transform/global/parent
closure. Invalid Lua fields, types, nonfinite/negative values, invalid
range/radius and missing required numeric data reject and reset draft.
Native wrong descriptor binding rejected; decoded truncated payload at
every offset and intentionally malformed canonical light range rejected
without partial publication. Direct invalid native draft update preserves
valid bytes. Staged invalid field edit rejects encode (written=0) and spawn
(output entity unchanged), then repaired publication succeeds. Omission
of optional source creates no fallback component.

### Actual authored OpenGL scene

Native example: Lua table from unbound catalog, canonical ECSDB bytes
to bound runtime, native typed mesh and PBR resources from actual AssetServer,
scene hierarchy + orthographic camera, exactly two-source explicit budget.
Actual SDL/Mesa native RGB framebuffer128×128, sampled left/right pixels:

| Scene | Left | Right | RGB frame SHA256 |
|---|---:|---:|---|
| Warm and cold | 123/34/6 | 8/63/123 | a0f8cf65d2d5472801a3e00d543342d6b800754ce1680bd586fa038e0c72f7fe |
| Warm hidden | 3/3/3 | 8/63/123 | 95aadb8c40501e83241e6d5b0f275695d174b76b463d148fc15111d812cda253 |
| Cold moved to left | 8/63/123 | 3/3/3 | 97e51bf5fabf0c8ebeedd29980eafe02dd3fc0f8a9d248ecb7de95c43e6581f2 |

Actual brighter authored RGBA16F sample2.701172/.683105/.077759 before
postprocessing. Three native PPM framebuffer captures inspected. This
demonstrates portable light authoring and actual rendering, not game art,
automatic light content, scene editor or physical GPU performance.

### Native validation/extraction unchanged storage

Three serialized AB/BA process pairs, 61 render-pass samples per process,
100,000 actual sparse sources with exactly one visible, no mesh draws.
Median process p50/p95 ms: V2852.899689/4.384630 vs V2862.701368/3.265365.
Exact ECS16,404,740B / render scratch1,184B (four packed lights128B);
same accepted and culled counts. Shared source validator does not create
new authority or retained per-source memory; moderate timing variation,
not a blanket speed or FPS claim.

### Final regressions

Root Release Werror incremental152 steps + final2 (integration fixture
only), CPU268/268 (45.57s), actual SDL/Mesa GL41/41 (140.95s), inner
relocated SDK12/12, procedural_style/module_boundaries pass. Independent
renderer3d Debug ASan/UBSan CPU11/11 (14.38s), actual GL10/10 (2.82s);
independent examples/renderer3d actual LuaJIT/GL sanitizer2/2 (0.23s).
LSan disabled: no leak-free claim. Actual Veinbash river scene1411 ticks,
9 meshes/draws, 48,556 triangles, scratch1,027,760B, resident payload904,144B;
final native RGB960×640 frame exactly equals V285 (0/614,400 differing
pixels), no authored point content changes. Owner GPU and native
Windows/macOS validation remain separate.

## V287 — bounded tiled point-light lists

Actual GL3.3 Mesa llvmpipe preflight: buffer texture limit134,217,728
texels, fragment32/combined192 texture units; real RGBA32F records,
RG32UI range and R32UI index sampling, left64/0/0 right64/128/0.
Tiled actual program capacity2049 passed vs fragment uniform-only
capacity2048; this is a creation test, not a simultaneous light workload.

CPU tile test: 512 valid sparse test records, actual orthographic,
perspective and rotated perspective cameras, negative viewport origin
and partial edge tiles. Independent clip projection of25,132 visible
interior sphere sample points never missed their source; conservative
extra tiles permitted. Eye-plane crossing includes all tiles, stable
source ordering, exact range/index accounting, invalid tile/packed
capacity rejection and empty/reuse. Reserved263,240 B in test storage.
All-source implicit tile list tested with one-index budget.

Native actual 256×256 GL renderer differential vs ordinary linear
shader: exact RGBA8 bytes in every listed case.

| Scene | Actual RGBA digest | Stored references / all-pairs |
|---|---|---:|
| Orthographic spread | bf5b061e92160dbd | 900 / 16384 |
| Partial positive viewport | e7f6f6ed06eb8da4 | 1056 / 13440 |
| Negative viewport | ecbae3f035260796 | 1056 / 13440 |
| Directional shadow | 26044e288e1e6499 | 900 / 16384 |
| Transparency | 1164ca0192bc74b9 | 900 / 16384 |
| Posed skin | 86fa2d199ed9d54e | 900 / 16384 |
| Perspective | ce7d5f63279e3b1e | 1156 / 16384 |
| Eye-plane crossing | 97b9d64a84286057 | 1387 / 16384 |
| All overlap | 3d6f00315cf24a15 | 0 / 16384 (implicit lists) |

Actual unclamped RGBA16F sample45.656250/11.429688/2.296875
bitwise identical. Missing CPU scratch and insufficient packed index
budget fail before mesh draw; nonempty direct tiled span rejected,
explicit preview resets and equals disabled shader, all overlap fits
one-index budget. Existing V285/286 ordinary point/directional scenes
remain exact. No point-shadow claim.

### Measured cost, not owner GPU FPS

Actual native SDL/Mesa render draw + glFinish, same PBR plane and64
sources, 256² target,31 alternating samples per mode, three serialized
process pairs, medians of process p50/p95:

| Workload | Linear ms | Tiled ms |
|---|---:|---:|
| Spatially separated | 6.349131 / 9.832734 | 2.375329 / 3.115214 |
| All overlap | 21.262330 / 23.971763 | 24.882860 / 26.828263 |

Spread: ~2.67× p50 improvement; dense all-overlap p50 ~17% slower
despite implicit full tile lists, so no universal rendering acceleration
claim. Initial non-compressed trial had16,384 stored overlap indices;
final uses0, avoids full coverage index payload and shader index fetch.
CPU scratch requested3120→70776 B in fixture with explicit64 sources,
256 tiles and16,384 maximum packed indices; GPU tiled buffers reserve
69,632 B (32B/source, eight/tile, four/index). Actual stored index count
900 spread,0 overlap; allocation is explicit capacity rather than implicit
dynamic growth. No per-entity storage; no frame heap/GL allocation.
Reproduce:
```sh
ctest --test-dir build -N -R '^veingine_point_tiles(_gl)?_test$'
ctest --test-dir build --output-on-failure -R '^veingine_point_tiles(_gl)?_test$'
./build/modules/renderer3d/veingine_point_tiles_gl_test --bench
```
Only run native owner GPU with consent and supervised thermal limits.

The benchmark clock was switched to SDL's portable performance counter
(no platform-specific POSIX timing in the fixture). Three additional
same-workload paired processes: spread5.996320/6.455466→2.314770/2.573753ms;
all overlap21.419923/23.716748→24.814787/28.422419ms. Confirms the same
sparse benefit and dense regression on software GL.

### Final regressions

Root Linux Release Werror incremental155 steps, CPU269/269 (54.49s),
actual SDL/Mesa GL42/42 (188.25s), relocated SDK12/12 and procedural
style/module boundaries. Final portable benchmark clock fixture rebuild
with targeted CPU/GL2/2 (0.50s); production code unchanged. Standalone
renderer3d Debug ASan/UBSan CPU12/12 (14.89s), actual native GL11/11
(11.26s); LSan disabled, driver not instrumented. Actual Veinbash
river1411 ticks, 9 draws/48,556 triangles/904,144 B asset payload unchanged,
scratch1,027,760→1,027,776 B (+16 B fixed fields); final RGB960×640
frame3/614,400 differing pixels, max channel difference78. No game
lighting content or art changes, no owner GPU/Windows/macOS runtime claim.


## V288 shader source ownership and GL replacement (28 December 2026)

The native fixtures are independent modules. Run the CPU and GL tests
separately, on an authorized graphical environment for the latter:

```sh
cmake -S modules/assets -B out/assets -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build out/assets --parallel 2
ctest --test-dir out/assets -N -R '^veingine_assets_shader_source_test$'
ctest --test-dir out/assets --output-on-failure -R '^veingine_assets_shader_source_test$'

cmake -S modules/graphics -B out/graphics -DCMAKE_COMPILE_WARNING_AS_ERROR=ON -DVEINGINE_GPU_TESTS=ON
cmake --build out/graphics --parallel 2
ctest --test-dir out/graphics -N -R '^(veingine_shader_asset_gl_test|veingine_graphics_test)$'
ctest --test-dir out/graphics --output-on-failure -R '^(veingine_shader_asset_gl_test|veingine_graphics_test)$'
```

Actual native root Release Werror CPU allowlist270/270 (46.49s), nested
relocated SDK12/12 (including installed typed source and native render),
actual SDL/Mesa GL44/44 (144.10s), standalone Debug ASan/UBSan assets19/19
and graphics native GL2/2. LSan disabled in Cloud. Typed source fixture
checks exact disk/memory/package bytes and real budget/failed reload;
native GL red/green/blue/red with preserved prior pixels/program revisions
on source decode, stage compile and link failure. Unchanged successful
10,000 updates 0.300450ms in that fixture, unchanged program and
AssetServer payload/metadata; not a frame benchmark. Actual legacy GL
texture and shader APIs pass and Veinbash river capture pixel-identical
to V287. Native owner GPU, Windows/macOS and public WAN not tested here.


## V289 grouped retained UI ordering (28 December 2026)

`veingine_ui_tree_order_test` covers authored order/ties, mixed archetypes,
actual computed geometry, independent ordered draw vertices/colors,
pointer ownership and overlapping root reorder. The optional
`--benchmark` compares real full UI layout on 10k flat/ordered and
10240 grouped children. Compare matching geometry/draw digests and memory,
not only timing. Native root Release Werror CPU allowlist271/271
(45.63s), actual SDL/Mesa GL44/44 (147.40s), nested SDK12/12;
standalone UI Debug ASan/UBSan13/13 (1.51s), LSan disabled.
Actual Veinbash river same simulation/render budgets; 0/614400 differing RGB pixels, maximum per-channel difference 0 vs V288.
No owner GPU, native OS or game-scale FPS assertion.


## V290 deterministic shared integer primitive (28 December 2026)

`veingine_algorithm_mix64_test` validates ten reference vectors and
one million generated inputs with a canonical independent digest
f07cf2a785f774fb (unsigned modulo arithmetic). The installed SDK uses the
same fixture against the relocated public header. The legacy and common
leaf routines also emitted identical optimized instruction bodies in a
controlled GCC codegen fixture; no runtime throughput claim.
`veingine_assets_catalog_test` verifies lexical order of 1024 actual
permuted filesystem keys plus prior catalog cases. Full cold Linux Release
Werror 1186 steps, CPU allowlist272/272 (57.22s), actual SDL/Mesa
GL44/44 (199.76s), relocated SDK recheck13/13, independent scene
module and dependencies Debug ASan/UBSan37/37 (6.61s), LSan
disabled. Existing seeded map, weather, recruitment, anatomy and world
save tests, actual Veinbash river frame 0/614400 differing pixels.
No new native Windows/macOS, WAN, .NET runtime or owner GPU verification.


## V291 authored schema file ownership split (28 December 2026)

`veingine_schema_asset_test` compares actual native descriptors and all
40 canonical default wire bytes from direct chosen-path, heap decode,
rooted disk, memory and mounted vngpck (source file removed). Existing
bundle graph/pinning, schema validator, ECSDB and game-save fixtures
continue to execute. The optimized pre/post object public strong-symbol
sets match exactly (26); internal shared helper linkage remains private.
No runtime throughput comparison claimed. Root CPU allowlist272/272
(45.18s), actual SDL/Mesa GL44/44 (163.26s), SDK13/13;
additional focused schema/save9/9 (1.07s), standalone
Schema/dependencies Debug ASan/UBSan36/36 (6.79s), LSan disabled.
Real Veinbash river reference 0/614400 differing RGB pixels, maximum per-channel difference 0 vs V290.
Native Windows/macOS, owner GPU, .NET runtime or whole-game release
readiness are not established by this refactor.


## V292 opened-file metadata (28 December 2026)

Native Linux focused fixture verifies exact stat fields, duplicate and
distinct handles, high identity half, only intended comparison fields,
1ns same-second modification difference and error preservation.
One-entry pack built with pinned V291 pack object versus V292 actual
implementation: metadata 223→143 B; identical package bytes
and read payload. Eight AB/BA samples of 100k native fd observations
each, median 17.594→18.107ms (+2.92%); microbenchmark only. Portable Linux metadata
64B vs native stat144B. Pinned MinGW GCC14 produced actual x86-64 PE
subsystem 6.2 native HANDLE test, imported Win32 functions confirmed.
No execution on Windows/macOS; API precision depends on filesystem.
Root CPU272/272 (55.56s), actual GL44/44 (199.38s),
relocated SDK13/13, standalone Level/dependencies ASan/UBSan41/41
(7.49s), headless game save/dedicated TLS admission3/3
(5.72s), LSan disabled. Veinbash river reference 0/614400 differing RGB pixels, maximum per-channel difference 0.


## V293 immutable lease shutdown (28 December 2026)

Actual V292 baseline returned ASSET_OK on destroy with an immutable
lease; test exits without using the consumed pointer. New fixture
checks busy refusal and continued unrelated loading, duplicate group
pins, rollback, idempotent terminal join, new work rejection, canceled
initial loads and ready reloads, exact resident release and destruction. Native x64 server416/slot40/metadata48/work72
B unchanged. Delayed real Veinbash schema decoder reads pinned data
while owner joins; session release/destroy follows normally. Root
CPU272/272 (44.86s), GL44/44 (142.23s), SDK13/13,
focused2/2, standalone Level/dependencies ASan/UBSan
41/41 (6.65s), headless game4/4 (5.84s),
LSan disabled. Native focused TSan2/2 (0.09s).
River reference 0/614400 differing RGB pixels, maximum per-channel difference 0. No owner GPU/native OS test.


## V294 sorted archetype membership (28 December 2026)

`veingine_ecs_archetype_query_test` exercises actual 96 populated
archetypes and the empty archetype, interleaved dense/sparse IDs,
small and wide terms, exclusions, pure sparse and mixed singleton
queries, independent exact membership/order, checked access and
stale cursor. Actual before/after 100k entity/1025 archetype/4096
component native profiles in docs/ecs.md, plus pure sparse driver with
4096 real rows; same bytes, previous field offsets, row order and batch
counts. Root CPU273/273 (44.93s), actual GL44/44
(136.70s), SDK13/13; standalone ECS/dependencies ASan/UBSan
13/13 (6.01s) with checked access, actual game6/6
(7.85s), LSan disabled. River reference same two preexisting frame variants (0 or 3/614400 differing pixels, max78); six relinked-legacy vs five
final frames have the exact same two hashes. Both variants exist in the
baseline; no new query-induced frame difference observed.


## V295 compact rare sparse index (28 December 2026)

Native 100k entities/4096 sparse uint32 types populated at distinct
indices, 1–4 members per type. World base 2,426,184 B; extra requested
bytes old 20,008,064 / 36,795,008 / 53,631,104 / 70,370,304,
new 49,152 / 98,304 / 196,608 / 196,608. Exact value sums,
generation-qualified native and borrowed access; 56 B view unchanged.
Paired pinned CPU2/4 profiles in PROGRESS.md; dense 100k workload
retains memory and exact values, p50 native/view/query +1.04–4.02%.
Separate out-of-line fallback was rejected. `veingine_ecs_required_test`
fault-injects every promotion allocation: add6, first range7, already
paged range3, all preserve existing membership and retry; range failures
preserve world bytes/version. Required and bulk spawns, tag, reuse,
swap-remove, last partial page and allocation-free reserved range verified.
Standalone Release15/15, root CPU273/273 (44.43s), actual SDL/Mesa GL44/44
(145.53s), relocated SDK13/13; checked standalone ECS/deps
ASan/UBSan13/13 (6.00s), headless game6/6 (8.18s), LSan disabled.
River metrics unchanged 1411 ticks/9 draws/48556 triangles; exact V294
alternate RGB image (0/614400 differing pixels against alternate,
3/614400 against primary, max78). No owner GPU/Windows/macOS runtime.


## V296 optional single-line UI preedit (28 December 2026)

Actual V295 SDL event adapter ignored editing events, accepted committed
UTF-8; native OS IME could still appear under default SDL behavior.
Explicit shared router buffer and strict scalar offset validation tested
in native immediate and retained fields: 15 valid offset combinations,
14 malformed/capacity cases, complete commit/undo and no preview mutation,
focus/cancel/Enter and mixed event guards, geometry and output digest.
Standalone UI Release28/28, checked ASan/UBSan UI13/13 (1.36s, LSan
disabled), actual SDL/Mesa demo9/9 (7.11s). Actual preview captured at
1120×700 dark and 720×560 light with native SDL candidate-area coordinates
and selected Cyrillic scalar. Licensed explicit DejaVuSerifCondensed
fixture with125 actual kerning pairs and logical caret314,377. These are
synthetic SDL event paths in real executable with software GL, not a live
OS input method test. Root Release Werror incremental146 steps and CPU
274/274 (47.37s), relocated SDK13/13, root software GL46/46 (162.82s).
River1411ticks/9 draws/48556 triangles, same previous primary RGB hash
564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b;
3 differing pixels vs known alternate (max78), no new image variant.
Viewer/game consumer opt-in, native OS IME/Windows/macOS and owner GPU
verification are open.


## V297 shared SDL composition consumers (28 December 2026)

Final exact Release Werror incremental41 targets, CPU274/274 (47.09s),
software SDL/Mesa GL52/52 (187.98s), nested relocated SDK13/13 and standalone
UI Debug ASan/UBSan13/13 (1.40s) plus actual client SDL/Mesa
ASan/UBSan3/3 (console, quantity, seed; leak detection disabled). Earlier focused
consumer test15/15, final mixed cancellation input coverage included.
Actual 7 Viewer GL cases use SDL editing/commit and validate no operation
changes during preedit. Console uses retained single field, Enter/Tab/history/
toggle guarded, later explicit commit and submit verified. Actual menu seed
preserves committed numeric draft under Enter/Escape, address/port and local
connect/refusal; quantity dialog legacy fixture verifies no submission on
Enter or first Confirm, committed text then Escape and ledger unchanged.
Actual screenshots 1280×800 console and 960×540 quantity visually checked;
no native OS IME or successful physical transfer UI end-to-end claim.
River1411 ticks/9 draws/48556 triangles, 0/614400 RGB pixel differences
against V296, 3 against known alternate (max78), RGB SHA
564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b.
No owner GPU, native Windows/macOS or WAN runtime verification.


## V298 bounded disk source watch (28 December 2026)

Actual rooted disk source checks: initial pending/late attach, unchanged
native read wrapper proof, same-size replacement with restored mtime,
explicit force reload, decode/finalize/IO/retry, successful publication with
prior destroy-callback diagnostic, pin/queue/foreign/callback/revive/quiesce,
packed and memory exclusion. 4096 actual resource variants, 65536 mixed
index operations and full check/release; allocation fault injection10/14,
mutex/condition/3 worker failure controls and retries. Slot/Metadata/Work
40/48/72 bytes unchanged, server-only +16B opt-out. 100k configured slots,
8 watched/16 pending adds1848B (rejected direct index401776B).
Same library and executable pinned CPUs2,4, AB/BA8 runs/mode,512 actual
4096B files each x15 repeated checks: median p50 explicit2.7395→watch1.662ms,
p95 3.6005→2.047ms; per-run decode/publication count7680→0, decoded bytes
31,457,280→0, exact resident payload2111378B; metadata54888→100512B.
No content hash, no universal throughput/game FPS claim.
Release standalone20/20 (0.48s), ASan/UBSan20/20 (0.78s), focused
TSan1/1 (0.30s), actual shader GL ASan/UBSan1/1 (0.29s); LSan disabled. Root Release Werror incremental259
(initial578) CPU275/275 (45.93s) and SDL/Mesa GL52/52 (179.06s), relocated
SDK13/13 (installed watch header+link). Actual watched shader source
revisions red→green→blue→packed red, unchanged check no new source
publication, previous executable preserved across failed source/compiler/
linker. River1411 ticks/9 draws/48556 triangles, V297 0/614400 pixels; max 0; RGB SHA 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b; no new image
variant. Host-driven checks, no OS event backend or dependency graph.
Owner GPU, native Windows/macOS, WAN and actual game mod hot-reload UI
not validated in this slice.


## V299 shared asynchronous physics jobs (28 December 2026)

Native pinned Box2D3.1.1 feasibility one vs two participants, 100000 actual
active dynamic circles, 120 ticks at 1/60s and four substeps, four pinned AB/BA
pairs: p50/p95 50.998/70.263→28.0945/48.352ms, all120 trace ticks identical,
100000 contact events and 9750000 cumulative native contacts each, exact body
counts. Prototype not shipped; production borrows common `JobPool` with
stable physical worker index and bounded exclusive async groups (no extra
threads). Native solver barrier groups are separately enqueued, never
synchronously substituted. Pool admission before reconciliation/loads, busy
and insufficient/mismatched config control, two worlds, stale ticket,
foreign/nested/exception, queue/task exhaustion, 200 actual two-way
rendezvous, five allocation failure prefixes with full reclaim/retry.
Actual legacy rejection, SDK ABI11 and public scope linkage.

Actual full ECS adapter benchmark (not native-only), contact history on,
real periodic loads, 120 ticks. Final AB/BA2 pairs under pinned CPUs2,4:
10k p50/p95 7.811/12.2855→6.751/9.143ms, 100k
120.670/170.577→98.4295/140.490ms. Exact every tick; 100k digest
7006b9cdd2ebaff3, pair sum9178654, phases225304/8953350/143274,
core allocated32195156B both; same loads consumed once. Earlier four AB/BA
pairs 115.431/159.3495→92.6045/129.008ms with identical trace. Small
256-body workload p50 .188→.255ms: explicitly opt-in for suitable scale,
no automatic fixed-world downgrade or 60Hz claim. Optional pool storage272B
(4 tasks/ranges), native adapter tokens/context200B, worker launch context
+16B/helper, no per-body change. V298 versus candidate synchronous dispatch
comparison large parallel p50 988→1011µs, p95 1218.95→1157.84µs (variable).

Final Release Jobs2/2 (0.17s), Box2D3 14/14 (0.51s), legacy Box2D13/13
(0.51s). ASan/UBSan Jobs2/2 (0.38s), native-instrumented Box2D3 14/14
(7.80s), LSan disabled. Jobs TSan1/1 (0.02s), native C SDK freshly built
from exact pinned3.1.1 archive with TSan, actual shared ECS adapter and
floor/CCD/queries2/2 (2.20s), no blanket race-free claim. Separate reused shared sensor/joint/fault
fixture passed Release + ASan/UBSan + native TSan (evidence, not new CTest).
Root Release
Werror CPU278/278 (47.71s), GL52/52 (194.26s), relocated SDK13/13. River
1411 ticks/9 draws/48556 triangles, V298 3/614400 pixels; max 78; RGB SHA f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3; V295 alternate exact.
Scene payload904200B vs earlier904144B. Native Windows/macOS,
owner GPU, public WAN, Jolt shared pool and full game100k remain open.

## V300 shared physics example and phase profile (28 December 2026)

Actual engine demo, 10k/100k dynamic bodies with horizontal lanes, 10%
native sensors, raw final support verification, fixed 180 ticks/substeps4,
20 warm-up ticks; CPUs2,4 and two AB/BA pairs. `--jobs-workers 1` uses
existing shared asynchronous pool; default serial. Aggregate medians of
per-run p50/p95 (ms):

| Bodies | Serial fixed p50/p95 | Shared fixed p50/p95 | Serial native p50 | Shared native p50 | Serial adapter p50 | Shared adapter p50 | Serial/Shared consumer p50 |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 10,000 | 5.372/10.771 | 5.166/10.991 | 1.014 | .693 | 3.181 | 3.627 | .200/.207 |
| 100,000 | 88.544/133.825 | 70.247/114.435 | 17.268 | 8.835 | 56.193 | 51.206 | 2.411/2.282 |

100k whole tick −20.7% p50/−14.5% p95; 10k p95 worsens slightly. Earlier
pairs before instrumentation showed variability; compare actual workloads,
not universal improvements. Exact 100k event digests `56582770b8a66e42`
and `cc750bfe19a8723f`, 100k begin/13.6m persist/0 end; 10k overlap begin,
1.48m persist/0 end. All final supports/overlaps and body positions satisfy
fixture checks, core24,114,736B and ECS21,317,912B unchanged. The V299
separate per-tick benchmark proves exact serialized physical trace parity;
this demo verifies final poses within fixture tolerances and exact events.

An out-of-tree instrumented single translation unit, linked ahead of the
unchanged native physics archive, investigated the exact 100k phase costs
(excluded from shipped source; warm-up20):

| Phase | Serial p50/p95 ms | Shared p50/p95 ms |
|---|---:|---:|
| Preflight | 4.886/6.713 | 4.760/6.491 |
| Reconcile and loads | 2.975/4.180 | 3.285/5.138 |
| Actual native step | 12.957/73.464 | 7.883/52.655 |
| Stage native output | 3.327/5.059 | 3.151/4.095 |
| Capture contact/overlap histories | 32.857/47.037 | 34.084/49.876 |
| ECS publish | 1.164/1.904 | 1.190/1.865 |

Identical event digests; capture is dominant; this instrumentation is
separate from the production build and is not a new speedup. Follow-up
should isolate native traversal vs pair capture/sort, preserving exact
solved feature and final geometry; no shortcut that changes semantics.

Release Werror CPU280/280, actual SDL/Mesa GL52/52, installed relocated
SDK13/13, standalone Box2D2.4 demo23/23 including exact invalid CLI; native
Box2D3 ASan/UBSan demo5/5, separate shared joints64 with max error0.000692m,
helper boundary/native jobs1/1. Actual river frame RGB SHA
f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3,
0/614400 differing pixels versus V299, 9 draws/48556 triangles, payload
904200B, scratch1027776B. LSan disabled; no new TSan run for the
profile-only path. Owner GPU, Linux actual hardware presentation, Windows/
macOS native runtime and 100k full game remain unverified.

## V301 exact native contact geometry reuse (28 December 2026)

V300 internal phase follow-up (out-of-tree instrumented TU): actual 100k
lane native contacts+capture p50 serial/shared 29.626/33.099ms, native
sensor overlap1.567/1.796ms, canonical commit.189/.203ms. Dominant cost
was contact traversal, not sorting. Reused actual native shape type,
geometry and final transform in two visit-local generation-qualified
scratch records (172B each, 344B total stack). Validation, raw witnesses,
impulses, exact final geometry, native solved feature IDs and history
ordering remain unchanged. Production Release `.text` and relocation
records match the measured candidate object (SHA of `.text`
0448dca4e3f28191d05ba6147bc867163921fc7b018d9bbca5a841b9dff02165).

Actual instrumented native workloads, two AB/BA pairs, 180 ticks/substeps4,
20 warm-up, pinned CPUs2,4, one additional shared worker. Median of per-run
p50/p95 (ms). Instrumentation linked out-of-tree; no production timing
calls. Exact final support checks, event trace and core/ECS bytes all four
fixtures.

| Actual workload | Contact capture base p50/p95 | Cache p50/p95 | Whole tick base p50/p95 | Cache p50/p95 |
|---|---:|---:|---:|---:|
| 100k lane,10k sensors | 30.587/36.714 | 22.328/27.556 | 57.454/81.298 | 49.987/85.160 |
| 10k interleaved edge/polygon | 2.652/3.972 | 2.412/2.760 | 6.245/10.805 | 5.745/9.476 |
| 10k compound polygon | 5.381/7.003 | 4.626/4.980 | 13.162/18.850 | 11.259/19.254 |
| 10k chain polygon | 3.357/4.629 | 3.373/3.888 | 7.210/12.853 | 7.297/11.502 |

100k lane contact −27.0% p50/−24.94% p95, whole tick p50 −13.0% but
p95 +4.75%. Mixed/compound capture p50 −9.05/−14.04%; chain p50 +0.48%.
Exact contact/overlap hashes: lane `56582770b8a66e42`/`cc750bfe19a8723f`,
mixed `bb306e4813a1e165`/`75bf280be5833565`, compound
`e47ce40adf5e77d5`/`00177fb358feaad5`, chain
`678c844a8bf9bea5`/`0dde1f1056f430e5`. Lane core24,114,736B and ECS
21,317,912B exact, no retained per-body storage.

Separate actual dense moving ECS trace (V299 fixture, 120 ticks with actual
loads, two AB/BA pairs):

| Bodies | Base serial p50/p95 ms | Cache serial | Base shared | Cache shared |
|---:|---:|---:|---:|---:|
| 256 | .191/.340 | .172/.273 | .209/.352 | .202/.360 |
| 10,000 | 8.186/11.850 | 8.090/11.079 | 6.750/9.060 | 6.762/9.828 |
| 100,000 | 116.701/176.240 | 117.626/159.517 | 92.279/143.023 | 89.996/119.338 |

Exact per-tick bitwise transform/velocity/load and event digest,
100k `7006b9cdd2ebaff3`, pair sum9,178,654, phases225304/8953350/143274,
core32,195,156B unchanged. Dense 100k serial p50 +0.79%, shared p95
−16.56%, 10k shared p95 +8.48%; no universal speedup, no 60Hz guarantee.
Small timing differences are measured tradeoffs, not feature losses.

Native lifetime fixture moves an actual tracked floor without a solve
(stored native feature remains), excludes the now separated contact,
restores exact original features, recreates same native root slot with a
new shape generation and solves two new actual support witnesses. Independent
native mixed primitive, compound, chain and twin-world exact feature oracles
remain unchanged. Standalone Release14/14 .54s, actual native ASan/UBSan
14/14 7.65s, fully native instrumented TSan3/3 2.66s (including contact
lifetime/oracle); LSan disabled. Root Werror CPU280/280 46.88s, actual
SDL/Mesa GL52/52 202.35s, relocated SDK13/13. Actual river 1411 ticks,
9 draws/48556 triangles, payload904200B/scratch1027776B, RGB SHA
f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3,
0/614400 different RGB pixels vs V300. No native Windows/macOS or owner GPU,
full game scale or stable 60Hz claim.

## V302 retained ECS scrollbars (28 December 2026)

Optional ECS control and style; same ScrollPosition single authority.
Full native horizontal/vertical exact thumb geometry, pointer grab/track
click/outside motion/release, keyboard, bound-pane and bar wheel, stale
layout cancellation, pending external offset, nonpickable hidden/disabled/
zero-range targets, invalid axes/entity/style/reducer/scope, modal and
recycled nested virtual target. Actual 100,000-item list retains the
existing bounded reusable rows. Reused the two existing padding bytes
for derived scrollbar/scroll_bound flags: Record376B unchanged; UiTree
544→600B (+56 bytes once per tree, including 2 component IDs and bounded
active gesture state), no frame allocations.

Actual root baseline/candidate AB/BA benchmark (10k nodes, one pinned CPU2):

| Ordinary 10k-ish sibling workload | Baseline layout p50/p95 ms | Candidate p50/p95 ms | ECS bytes delta | Exact geometry/draw digest |
|---|---:|---:|---:|---|
| ordered | 3.914/5.575 | 3.537/4.521 | +523 | `5588cfaee33f0df9` |
| flat | 10.504/20.677 | 6.466/13.062 | +523 | `1c8ca9a0c3ac7e81` |
| groups | 6.902/10.364 | 5.541/8.811 | +523 | `6a20deba3cbb98d7` |
| small-groups | 6.113/8.614 | 5.761/9.177 | +523 | `9b408713fcb8484f` |

Independent 10k-node layout/draw fixture p50/p95: layout 3.744/5.069→3.873/5.300ms, draw 1.780/2.167→1.794/2.200ms; scratch 3972208→3972264 bytes, ECS 3531923→3532198 bytes. All commands/vertices exact in order fixtures; fixed per-world registry/gesture overhead, no per-node byte increase. Initial four AB/BA pairs before moving validation to the scrollbar-only structural pass showed mixed p50 and noisy p95; final single pinned CPU2 measurements below remain workload-dependent; separate two-CPU run was noisy and retained in evidence. No general acceleration claim.

Actual dark1120×700 and light720×560 SDL/Mesa frames inspected: real thumb
drag and Home/Down/End on a 100,000-item list, final offsets3599496 and
3599636 logical pixels, tail content visible without clicking a recycled
item. Existing non-scrollbar default smoke 172 nodes,7992 vertices,30
commands; exact RGB SHA946012f5f03d0aef04f2d974c2a9099b2a0def5268051d432be3ebc423f757dd,
0/784000 different pixels. Generic UI demo, not game art or owner GPU.

Release Werror standalone UI+deps29/29, ASan/UBSan29/29 (8.18s),
LSan disabled. Root Release CPU281/281 49.29s, actual SDL/Mesa GL55/55
206.59s, relocated SDK14/14 including the exact shared test source.
River1411 ticks/9 draws/48556 triangles, payload904200B scratch1027776B; known V298 RGB variant exact; 3/614400 differing pixels vs V301, max78, SHA 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b. No native OS shaping/IME, owner GPU, Windows/macOS or game-release
claim; user binary not replaced.


## V303 — actual Viewer and PathPicker scrollbar adoption (2026-12-28)

One explicit authored wrapper and rail constructed by the shared tool
helper, no extra scroll authority, no modifications to core V302. Viewport
height is capped by the product of row_pool minus one and row_height,
validated finite; rail shares the same tool palette and keyboard navigation.
Actual Browser 4098 logical entries/64 pooled rows, wheel15 rebinds,
and PathPicker 1031 logical entries/24 pooled rows, wheel12 rebinds;
two package-picker passes. Grab leaves offset unchanged, motion to end sets
exact max, release retains rail focus, Home returns to zero and selection is
unchanged. Three idle draws: zero row binds and three layouts. Both
3840×2160 logical layouts stay within pools, not hardware performance.

Inspected actual 1120×700 SDL/Mesa screenshots, visible nonoverlapping
rail and unchanged preview region. Browser RGB SHA
e1a6b01f195cefa068b4a5e97be7fae6cc4b3a3a6497414026232b2e6c2d681c;
picker RGB SHA 1ad4028ef3a924e041aaef871bfb977010f0cf7e64434f890471519424482e75
(the fixture directory nonce varies). Root Release Werror CPU281/281
49.38s plus five separately selected Viewer/PathPicker CPU tests .09s;
actual GL55/55 205.35s (all seven Viewer smokes), relocated SDK14/14.
Standalone Debug Werror ASan/UBSan12/12 23.97s, all seven Viewer GL
smokes, model/package-worker/WAV/PCM/path picker. LSan disabled for
this environment; no leak-free or new TSan claim. River metrics unchanged
1411ticks/9 draws/48556 triangles, payload904200B, scratch1027776B;
RGB SHA564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b,
0/614400 different pixels vs V302. Owner GPU/binary and Windows/macOS
runtime not tested. No game UI redesign or throughput claim.


## V304 — actual physical inventory scrollbar integration (2026-12-28)

Remove passive custom track+thumb and duplicate range/clamp/geometry. Actual
sibling rail, row+gap keyboard stride, two-gap width/min thumb from existing
authored style; no separate offset or core changes. One fewer UI node and
entity handle. Test-only authored grid scenario, three mounted 4x4 containers,
fourth unique item placed by the native MatchRuntime and then moved by real
SDL input. No shipped scenario/profile changes; fixture explicit diagnostic
ground mesh bindings only satisfy actual preload (not game art).

Real SDL 1280×800 range288 and 960×540 range428: press preserves offset,
drag/release reaches actual max, final compartment cell visible, Home/End and
wheel route to same offset, selection/body/bag revisions, unique identity,
condition, amount and placement unchanged. Subsequent true item drag changes
only intended cell to (2,0); empty actor hides rail. Actual captures inspected:
1280×800 RGB SHA ea828c71b8b5d7afcece5a612a302838ff9b8d73c64a0e4d812f7b19a6de5b98
and 960×540 65da040187b59e4e4d76581687cdecda8402ca010667a93d953d1a1f888bdad7
(first registered run); final 1280×800 adae0370da2b0f9eda38575cce0b1c5933fb227676e162967722179ae3f3fa2a (7/1024000 pixels changed, max59), 960×540 exact. River1411ticks/9draws/48556triangles, payload904200B scratch1027776B, known V301 RGB SHA f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3, 3/614400 pixels vs V303 max78. Root
Werror CPU281/281 54.09s, actual GL56/56 227.55s, relocated SDK14/14;
focused game ASan/UBSan4/4 22.28s (two actual popup SDL/Mesa cases and
two native inventory tests). LSan disabled; no leak-free, native owner-GPU or
cross-platform runtime claim, user binary unchanged.


## V305 — retained ECS console scrollback and SRP (2026-12-28)

Cloud workspace reset recovered exact V304 1879-path manifest and verified
pinned signed native dependency/physics caches before cold build. Model
ring next/count sequence, clear, oldest-to-newest pointer bindings, one
ScrollPosition; no manual offset/shown count, no copied log rows, changed
bindings only and idle early return. One sequence field, three new UI nodes
and per-pooled-row sparse VirtualRow metadata, not a measured memory win. Real Scrollbar sibling with authored
gap, existing color palette, captured pointer and keyboard focus.
First real SDL test reproduced stale focus after scroll invalidation;
caller now consumes layout_required before querying focus or applying
a second reducer. Actual registered regression verifies full ring wrap,
anchor shift and expired clamp, follow end/submit/resize, thumb drag,
track/wheel/Home/End/Down, captured revision cancellation, rail focus
cannot execute or edit command, field focus resumes actual native input,
clear removes all bindings/range; prior local IME/undo/commands/saves/debug
tests preserved. ConsoleOverlay production TU441→333 lines, diagnostics244,
private declaration/accessor28; no engine-core changes.

Actual SDL/Mesa screenshot 1280×800 final visible submitted output RGB
a3ea88e17412e9a8ca03e555b1ee62df8d82ba5d4243e6f784dfe723fe404ab4;
960×540 scroll view RGB5c2f93bd7198cff647ddf323959c97cfcc204ca5bd7238f2e94551483c475e34;
IME frame RGB14b0a446896a41cdd329644a89426a1c9d361af155394fe024e73198113ccb74.
Actual screenshots inspected, small view clips partial first row by design,
not visual acceptance or throughput claim. River1411ticks/9 draws/48556triangles, payload904200B scratch1027776B, RGB known V303 exact 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b (3/614400 max78 vs V304). Cold root Werror1206,
final incremental verified, CPU281/281 73.89s, GL56/56 292.02s,
relocated SDK14/14, focused Release4/4 23.44s, Debug ASan/UBSan
4/4 37.11s including actual console/debug/save menu. LSan disabled,
no new TSan/native OS IME/owner hardware or user binary publication.


## V306 — opt-in shared Jolt native jobs (2026-12-28)

Pinned Jolt5.7.0, ABI16, actual JobPool exclusive admission, 1 native
barrier, owned bounded ready refs, one existing helper task per participant.
100 rounds of actual production adapter native graph at 1 and 2 helpers:
6400 parents/children/batch per mode, helper-created independent children,
native barrier/fanout and references drained. ECS test verifies invalid
old ABI/capability/capacity, busy/reopened pool, no changes to pending load
or transform on rejection; staged native failure and real Update pair/
contact capacity failure fault without ECS publication, release pool.
CCD, fixed joint/impulse, sensor begin/end, native volume/ray and reuse
pass; serial and actual placed supported-body regressions preserved.
Two real shared demos (floor/sensor) and all previous tests.

Final one-barrier candidate, Release CPU2,4, 3 interleaved pairs per
10k/100k sphere-floor180 ticks, warmup20, median of process percentiles:
10k p50/p95 1.213/15.762→1.433/8.602ms; 100k 18.180/208.508→
16.467/143.079ms. Actual settled positions verified by existing ECS demo;
100k core22,800,900B in both modes; median RSS174280→176412KiB.
Fully active CCD burst12 ticks, warmup5, 2 AB/BA pairs:
10k p50/p95 35.144/114.645→24.157/26.079ms (serial p95 noisy);
100k p50/p95 439.624/535.622→310.293/355.862ms; actual backend
p50 307.081→182.921ms, 1,200,000 validated real stops per run,
zero crossings, peak RSS149018→151078KiB. No per-body extra core memory,
not a blanket speedup (small settling p50 +18.2%); no 60Hz/FPS claim.

Final Linux Release Werror incremental81 tasks, CPU284/284 (63.18s),
actual SDL/Mesa OpenGL56/56 (300.62s), relocated SDK14/14, standalone Debug
instrumented native Jolt ASan/UBSan10/10 (15.83s), actual separately instrumented SDK TSan 1/1 (0.55s) +5/5 repeated runs (3.91s). LSan disabled;
no leak-free/owner GPU/native Windows/macOS/WAN/.NET runtime or binary
publication claim. River regression: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b; V305 0 / 614400 max 0.


## V307 — avoid shared Jolt helper dispatch on actual idle Update (2026-12-28)

ABI16 unchanged; reserve/validate exclusive scope prior to native mutation,
claim one step, check actual native active rigid/soft counts after native
flush/loads; no registered step listeners. Pinned FrameSync discards old
nodes and does not activate. Native Update always runs, including idle
maintenance, with no helper ranges in true idle; no second solver. Actual
Linux owner JobPool lock proof: empty/static-only and 1000 idle Updates on
64 native sleeping bodies per1/2 helper config, 2 pool locks per idle step
(reserve/end), body snapshots exact. Actual staged dynamic insertion,
impulse/teleport/removal of sleeping support wake and start helpers; second
raw native step per reservation rejected. Active join may execute queued
stop-only helper task on caller and add a lock, tested explicitly; no
duplicate work claim. Inject actual owner pool lock EIO during first/second
helper submit, staged native writes already happened: fault ECS, retain
pending load and last committed transform, finish partially admitted
tickets and allow pool reuse. Other native graph/sensor/CCD/load tests.

Paired exact V306 executable versus V307, actual Linux CPU2,4, shared1 helper.
3 settling interleaved pairs180 ticks (20 warmup), 10k p50/p95
1.219/9.166→1.128/8.762ms, native69.62→2.62us; 100k
15.829/148.032→15.301/136.494ms, native113.11→11.89us; all actual
support checks, 100k core22,800,900B unchanged, peak RSS176568→176516KiB.
One candidate process total p50 regressed but native idle improvement was
consistent. Active100k CCD12 ticks5 warmup2 paired processes
p50/p95 292.954/357.849→289.607/331.354ms, native177.778→175.869ms,
1,200,000 actual stops and zero crossings per run. Initial active10k
2 pairs p50 +20.9% noisy first candidate; 8 additional alternating paired
processes p50/p95 23.497/26.669→23.044/25.006ms, native14.361→14.331ms,
each120,000 validated stops. No reliable active speedup claim; no 60Hz or
whole-world exact digest claim.

Final Linux Release Werror CPU285/285 (52.51s), actual OpenGL56/56 (251.31s),
relocated SDK14/14, standalone actual native Jolt Debug ASan/UBSan11/11
(12.57s), separate instrumented Jolt TSan2/2 (1.19s), five repeats each
(5.21s). LSan disabled, no owner GPU or native Windows/macOS/WAN/.NET
runtime claim, binary unchanged. River: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b; V306 0 / 614400 max 0.


## V308 — AudioSystem authored transaction (2026-12-28)

Actual two PCM loop sources: V307 failed control update with later NaN
returned false but altered stereo PCM .0625/.0625→.25/.0625. Candidate
same failure leaves PCM exact. Owner-thread read-only preflight all
requested authored controls before callback lock/any mutation; same pure
validators as mixer, immutable bus budget, intentional hard reject malformed
even unavailable clip/new invalid bus; valid unavailable/voice limit still
per-source rejected. Exact retained binding proof removes redundant ready
asset lookup in same transaction; normal retire-before-admit order, asset
reload/failure, one-shot/revision, despawn preserved. Nine real malformed
requests preserve all playback fields, prior listener audible state, stats,
exact PCM; valid recovery, capacity and asset rejection, same-update
retirement/admission tested. No rollback claim on unexpected native device
lock failure. Actual dummy SDL callback test.

Real paired AudioSystem Release CPU2,4, 3 interleaved pairs per scene, 50
updates with actual 8-frame PCM blocks, warmup10. 10k/10k playing p50/p95
489.41/823.17→542.26/2199.38us (noisy tail); 10k/2500
209.91/1096.1→212.67/783.82us; 100k/100k
6192.32/10457.92→6434.29/8899.83us; 100k/25k
2755.04/5384.3→3083.16/5091.02us. Exact same PCM hashes
bcc5bae90fc18935,2179c609a6d969a5,3cf1d4c3eca79845,7f2d29d256a6ea4d
respectively and binding bytes/no extra per-entity storage. p50 cost
regression accepted for correctness; preflight occurs outside callback
lock but no actual lock-hold/hardware latency improvement claim.

Final Linux Release Werror CPU286/286 (60.30s), actual SDL/Mesa GL56/56
(249.52s), relocated SDK14/14, focused audio ASan/UBSan4/4 (0.87s), dummy
SDL callback. LSan disabled, no new TSan/owner GPU/native OS tests or
binary release. River regression: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3; V307 3 / 614400 max 78.

## V309 — actual SDL dummy control lock audit (2026-12-28)

Evidence only, no production source change. Exact V307 audio source
objects and current V308 static library, identical SDL/dependencies and
test-only outer SDL stream lock wrappers; actual dummy callbacks and
real ECS loop sources. 3 alternate AB/BA processes per scene, 80 ticks
20 warmup, CPU2,4, actual hierarchy for moving listener. Median hold
p50 (us) short clip 100 active13.46→9.44, 1000 80.33→72.12,
10k/2500 356.62→286.13, 100k/1000 2082.97→1246.49, moving10k/2500
359.65→305.62, 10k all769.40→668.47. Long48k frames 1000
86.55→76.75, moving10k/2500 383.16→344.23, all10k864.12→735.53.
All median hold p50s improve; p95/wait/total varies; no blanket claim.
10k active callback overload with device period1024/48000, actual
short-loop wait p95 ~83ms and ~10240 frames per ~1s, long-frame wait
p95 ~54ms and ~14336 frames per ~1s, no submit failures. Synthetic
PCM test signal, not real hardware audio, no output/latency acceptance.
Next exact matched-rate native mixing/clock optimization. Full V308
regressions remain latest; no user binary change.

## V310 — exact matched-rate PCM clock (2026-12-28)

- For the exact matching clip and mixer sample rate, the cursor starts
  at zero, step is one and integer position is invariant. Select once
  per voice, use exact integer wrap/retirement and direct finite normal
  PCM (admitted samples bounded to [-1,1]); preserve original arithmetic for zero/subnormal samples and gain
  ramp/accumulation/downmix/clip order. Inaudible matching-rate voices
  without ramps advance in O(1), exact modulo/one-shot retirement.
  Fractional clocks and pending gain ramps retain original recurrence.
  No additional voice storage, ABI changes or approximations.
- Independent actual mixer differential V309→V310: 400 cases, mono/stereo,
  one-shot/loop, 1–1024-frame clips, 1/44100/48000/96000/INT_MAX rates,
  ramps 0/17, signed zero/subnormal/finite extremes, mute/resume and
  65,537-frame blocks, bit-exact PCM, lifecycle and mix/bus statistics
  (digest ce693b74248562bb). Native focused5/5.
- Native offline mixing, CPU2,4, three alternating paired processes per
  workload, 50 x 256-frame measured blocks after 10 warmups and actual
  resumed block; exact PCM hashes in all cases. Median p50/p95 in us:
  1k short 2167.97/3115.76→572.93/2460.72; 1k long
  1360.62/2484.20→512.02/807.38; 10k short dense
  23571.55/56877.01→6420.25/11402.16; 10k long dense
  13984.45/19735.08→5488.99/9876.34; 10k long mixed
  8747.07/12209.60→2641.69/3562.44; 10k long silent
  3407.66/5664.23→124.69/1027.60; 100k long silent
  34491.94/53309.86→1611.03/2823.93. Fractional controls:
  44.1k mixed 7558.37/17275.19→8014.12/12743.61 (+6.03% median);
  96k short dense 30720.14/39213.65→30565.92/38786.69.
  No generic fractional throughput claim.
- Actual SDL dummy callback in overload, 10k active long clip:
  submitted callbacks per run median 14→24, frames 14336→24576,
  control lock wait p95 46.06→18.90 ms, missed control deadlines31→7.
  10k short clip callbacks9→21, wait92.80→26.40ms, misses45→14.
  Moving 10k/2500 long clip wait14.49→5.32ms but deadline misses2→4.
  1k long callbacks37→42. Still not real-time at 10k active voices,
  not a physical audio device latency measurement, not game FPS.

Release Werror CPU287/287 (60.50s), SDL/Mesa GL56/56 (264.46s), relocated SDK14/14,
Audio ASan/UBSan5/5 (0.77s). LSan disabled, no native TSan, physical audio
device, owner GPU, native Windows/macOS or binary revalidation.

## V311 — bounded native completion wait (2026-12-28)

- Actual audit: Veinbash synchronous startup used SDL_Delay(1) even if
  the worker had completed. Add asset_wait_completion(server, ms):
  owner-only, completed queue predicate under existing mutex, timed
  monotonic native wait, no publish/callback/ownership change.
  Zero probes; UINT32_MAX invalid; timeout/spurious/idle/foreign owner
  BUSY; caller owns overall deadline and pumps then checks exact result.
  New worker completion signals only if owner waits. No per-asset bytes;
  native AssetServer432→488B on Linux x64, old hot field offsets unchanged,
  waiter flag shares lifecycle padding. Native timed conditions use
  CLOCK_MONOTONIC on Linux, relative waits on Windows/macOS code paths
  (not native-tested there). Startup retains its original 5s deadline,
  rejection/cancellation and pending cleanup contract, no artificial sleep.
- Standalone Werror21/21 including actual timeout, idle/zero, foreign
  owner, ready-before/after-wait, no early publication, failed reload
  preserves old revision/value, 256 completion races, partial create
  rollback including both condition variables.
- Actual authored disk file through startup request_ready with real
  workers, five AB/BA paired processes on CPU2,4, exact digests:
  100 sequential requests median119.494→5.840ms (~20.5×);
  1000 1232.841→38.286ms (~32.2×). Real first rendered match/capture
  after ECS menu Start on same map seed0 generation2, seven paired
  warm-cache runs, Linux SDL/Mesa: process-to-marker median1266.934→
  1180.776ms (-6.8%, 5/7 paired improvements). 960×640; all 7 candidate
  RGB frames equal an actual baseline frame. Two baseline variants differ
  22/614400 pixels, max73; no new candidate variant. This is measured
  Cloud startup, not owner hardware FPS or general load speed.
- Actual interleaved request/pump stream 10k/100k typed raw/finalize assets,
  1/2 workers, windows64/256/4096, five pairs per condition. Exact digests
  for all 24 workloads; median elapsed changes mixed (-43.5% to +63.6%,
  latter 10k/two-worker typed window4096). Earlier layouts moved hot fields
  or showed noisy tails; final layout preserves old offsets and a cold
  condition. Eleven repeated pairs of the worst 10k/two-worker typed
  condition: 17.438→17.531ms (+0.5%, exact digest) versus same-binary
  V310 A/A medians14.912/12.233ms; 100k narrow-window typed
  261.810→174.917ms, but same-binary A/A178.574/297.598ms.
  This confirms substantial scheduling noise, not a general throughput gain.
  No claim of general async throughput improvement; serial
  startup only proven. Independent resource group batching remains open.

Release Werror CPU288/288 (287 in 73.19s + font fixture 0.04s), SDL/Mesa GL56/56 (363.89s), relocated SDK14/14,
AssetServer ASan/UBSan21/21 (1.54s), focused native TSan4/4 (0.77s), five repeated native wait tests (0.50s). LSan disabled; no owner
GPU, native Windows/macOS, .NET or binary revalidation.

## V312 — bounded grouped startup admission (2026-12-28)

- Core AssetServer exposes immutable configured pending capacity and worker
  count; no new queues, worker threads or resident metadata. Veinbash
  owner-only startup helper accepts stable caller-owned rows (null path
  explicitly omits optional resource) and requires all handle fields zero,
  no unrelated pending work. Admit chunks bounded by configured pending
  capacity and optional smaller caller limit, with one original 5s deadline
  per chunk. Reuse actual request/pump/native completion wait; finalize
  remains owner-only. Exact cache-hit/duplicate/type/variant refs retained
  once per row. On failure release every newly acquired reference in
  reverse order, including earlier chunks; reset outputs, preserve existing
  leases, no retry of ambiguous limits or extending deadline. Canceled
  workers drain under deadline or regular quiesce teardown. Admission
  BUSY is unavailable, not falsely reported as a wait timeout.
- Actual independent PBR texture rows (optional/layered channels), cursor
  textures and authored audio clip manifest use this helper; material
  encoded after its required handles are ready, cursor dimensions checked
  before publishing, audio clip rows copied only after success. All data
  stays authored, no second loader or persistent per-asset storage.
  PCM expands to full samples in staging and mixer finalize; explicitly
  restrict outstanding PCM group width to configured worker count. One
  worker serial by design, two workers can overlap. Transient request
  row array only, existing owned clip paths reused.
- New native test proves two workers begin actual disk decode before either
  completes and owner-only finalizes; 28 indexed decode/missing/throwing
  failures across chunks; exact preexisting cache refs, duplicate keys,
  type/variant identity, capacity1/2/3, explicit admission bounds, budget
  and resident limit rollback, unrelated pending/foreign owner, timeout
  and quiesced rejection. Existing startup and actual recorded-audio
  tests pass. No broad dependency graph or automatic hot reload claim.
- Paired real disk raw typed loads (pre-diagnostic B success path unchanged),
  CPU2,4, five pairs per 20 workload conditions; exact bytes/digests and
  resident requests in all. 1000 client.lua variants, native capacity8:
  one worker59.015→31.645ms (-46.4%), two40.692→25.308ms (-37.8%);
  one-worker peak10695634 unchanged; two-worker peak10695634→10706268B.
  64 licensed font variants two workers/cap8:42.456→27.883ms (-34.3%),
  transient peak49385320→50145040B, same resident48625600B. Mixed
  cap1 controls and one-worker 16-font/cap8 +42.7%, scheduling noise
  and tradeoffs, no generic throughput claim.
- Actual recorded audio source through client_audio_load, seven pairs:
  production one worker/cap8 37.197→40.405ms (+8.6%, same peak4323540B);
  two workers/cap8 49.951→37.155ms (-25.6%) peak4323540→8643438B.
  Exact stats49 ready,66 requests,16 hits,50 publications,3443B
  resident. Aggressive earlier PCM group cap8 (one worker) peak10083505B,
  only modest speedup; rejected to limit staging. No generated audio.
- Actual SDL/Mesa first rendered same map (seed0/generation2) after
  ECS menu Start and captured frame, nine paired warm runs, process-to-
  marker median1110.255→1173.598ms (+5.7%, 4/9 pair wins).
  No proven whole startup speedup; rendering dominates and timings
  vary. All 9 candidate frames match one of the two actual baseline
  RGB variants (960x640, variants differ22/614400 pixels max73).
  These are Cloud measurements, not user hardware or game FPS.
- Exact final diagnostic-B repeat: 7 pairs first frame 948.904→971.652ms (2/7 wins), baseline A/A 965.807/969.215ms. No full-startup speed claim.
  disk, 1 worker(s), cap8: 45.972→27.922ms; peak 10695634→10695634B, exact payload/identity counters.
  disk, 2 worker(s), cap8: 37.708→18.604ms; peak 10695634→10695634B, exact payload/identity counters.
  audio, 1 worker(s), cap8: 46.152→40.477ms; peak 4323540→4323540B, exact payload/identity counters.
  audio, 2 worker(s), cap8: 44.927→33.607ms; peak 4323540→8643438B, exact payload/identity counters.

Release Werror CPU289/289 (60.84s), SDL/Mesa GL56/56 (271.92s), relocated SDK14/14,
ASan/UBSan4/4 (2.56s), actual native AssetServer group TSan1/1 +5 repeated passes. LSan disabled; no owner GPU,
native Windows/macOS, .NET or binary revalidation.

## V313 — ECS particles (2026-12-28)

- Independent particles module, ECS-first: native authored Emitter
  requires actual scene local/global transform and EmitterState; runtime
  Motion requires Lifetime and Visual. One presentation-world owner
  system, explicitly configured fixed step, max emitters/particles, actual
  dense columns, native archetype reserve and bounded reusable scratch.
  No GL, sound, game categories or persistent parallel particle array.
  Authored emitter Schema includes all scalar fields, validated canonical
  wire roundtrip and actual registry binding; installed SDK core consumes
  the new module and creates real ECS particles.
- Native fixed tick: deterministic shared SplitMix64 output permutation
  for per-axis velocity range, explicit seed and sequence; overflow-safe
  period quotient/remainder, disabled pauses phase, dropped births still
  advance sequence. Old particles survive emitter removal; deterministic
  stable entity-index admission, bulk spawn and expired row retirement
  outside the query. Existing particles integrate finite world-space
  constant acceleration/size/angular changes; invalid authored enabled
  emitter rejects before mutation, invalid runtime particle retires.
  Newborns age zero at end of tick, no arbitrary-delta deterministic claim.
  Owner structural scope only, no per-particle steady-state heap.
- Real renderer3d ECS extraction into the existing ParticleSprite type
  and existing sorted/culling pass, no changed GL shader or ABI type.
  Actual two-emitter smoke/spark test fixture (not production art), 64x64
  SDL/Mesa framebuffer: 172 changed pixels, exact RGBA independent reference
  and expiry/zero submission. Focused capture RGBA SHA256 5e8289ccbc36ff464e9f4ebd74588ed00628328cb147aea7ac5a5905475f3ed5.
- Deterministic replay across identical ECS worlds, stable capacity,
  overflow/wrap, pause/removal, malformed emitter and native lock rejection,
  invalid runtime retirement, actual 10k/100k dense tick test with
  unchanged requested ECS bytes over 60 ticks. Final native CPU2,4:
  Actual ECS particles n=10000 spawn_ms=1.055 tick_p50_ms=0.566 p95_ms=1.158 world_bytes=1322224 scratch_bytes=80176 digest=0a3e2176611ad61e;
  Actual ECS particles n=100000 spawn_ms=52.559 tick_p50_ms=4.887 p95_ms=7.734 world_bytes=13202224 scratch_bytes=800176 digest=e4649bd4ff8b3f60.
  These are actual particle-only CPU workloads, not game FPS or general
  100k unit simulation. No per-particle allocation added per steady tick.
  Veinbash existing impact FX not migrated; generic one-shot bursts,
  advanced effect curves, asset atlas binding, production art, and
  game integration remain open. No user hardware test.

Release Werror CPU290/290 (107.12s), SDL/Mesa GL57/57 (425.11s), SDK14/14,
standalone particles ASan/UBSan1/1 (3.19s), actual GL sanitizer1/1 (0.30s).
LSan disabled; no new TSan or owner GPU/native OS tests.
