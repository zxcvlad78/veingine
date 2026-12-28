# Veingine — roadmap

Это активный план, не полный журнал закрытых этапов. Исторические критерии,
отчёты и детальные чек-листы сохранены в [истории](docs/history.md).
Архитектурные требования — [CODING_RULES.md](CODING_RULES.md), результаты —
[PROGRESS.md](PROGRESS.md). Editor после стабилизации ядра.

## Ближайшие приоритеты

- [x] Обновить документацию, разделить текущее использование и исторические замеры.
- [x] **Jolt Physics, первый проверенный срез:** независимый opt-in 5.7.0
  backend рядом с Bullet/Box2D, ABI 11 и resource budgets, primitive
  rigid bodies, layer/filter, ray, forces/impulses, kinematic/replacement,
  capacity failure preflight/rollback и real 100k comparison.
- [x] Jolt: native fixed-pose volumes/sweeps, exact filters/ignore, bounded
  transactional result, shared primitive interior witness; differential test.
- [x] Jolt: primitive sensors, final-pose raw overlap and Begin/Persist/End,
  common filters and bounded atomic history.
- [x] Jolt: native point/fixed joints, local frames, exact linked pair
  exclusion and joint/body lifecycle.
- [x] Jolt: cold startup, native batched broadphase insertion and original
  dynamic activation order; actual 10k/100k before/after + lifecycle tests.
- [x] Jolt: AssetServer native convex hull at zero outward margin, shared
  shapes, staged native validation, authored COM and real reload/query tests.
- [x] Jolt: static front-face triangle mesh, AssetServer shared BVH, explicit
  face policy, quantization preflight and sleeping-support lifecycle.
- [x] Jolt: остаточный sphere/triangle ghost contact, реальный native repro,
  консервативный выбор подтверждённого face contact только в той же плоскости.
  Исходная сетка 100k тел / 131072 triangles: 0.000000m lateral drift,
  1mm критерий сохранён. Истинные углы/края и overflow tested; не означает
  универсальную гарантию всех mesh/shape workloads или 60Hz игры.
- [x] Jolt: native compound roots, primitive/zero-margin AssetServer hull
  children, authored COM/inertia, shared mesh lifetime and transactional
  native preflight (ABI 14), actual gaps/sensors/sweeps/volume/joints.
- [x] Jolt: native full-primitive translational CCD, отдельный marker/policy
  ABI15, legacy Bullet proxy сохранён, реальные solver/Schema/ECSDB тесты.
- [x] Shared 3D adapter: reuse exact validated live descriptor for reconciliation,
  one coherent native Jolt read lock, direct primitive mesh staging,
  exact unit-quaternion fast path, no additional body memory. Actual 100k
  sleeping-grid median overhead reduced; exact per-tick state digests and
  active 10k CCD benchmark. Active tick target and p95 remain open.
- [x] Shared 2D/3D physical slot index: direct exact ECS capacity when no
  larger than original hash; sparse fallback and exact generations.
  One million mixed operations, 7.7m oracle lookups, 12 actual 100k
  comparisons show core memory reduction; native lifecycle and full
  regressions.
- [x] Actual 2D end-to-end/native phase profiling: Box2D2.4.1 global
  TOI scan dominates one large settling tick, not ECS startup/teardown.
  Pinned Box2D3.1.1 single-worker continuous native feasibility fixture,
  100k real shapes and thin-floor CCD control verified. No legacy
  default/semantics change.
- [x] Optional independent Box2D3.1.1 primitive backend: exact dependency,
  explicit native-substeps ABI 9, ECS/native ownership, loads, rays,
  static/dynamic continuous collision and native registry lifecycle.
  Native 2.4.1 remains separately selectable, no competing implicit pool.
  Actual 100k ECS fixed loop verified by transforms and native support rays.
- [x] Box2D3: actual native fixed-orientation shape casts and fixed-pose
  volumes, circle/box/strict polygon query sources, shared ECS result
  transaction, external/native tolerance, global visitor termination and
  independent exhaustive differential tests (20k). Actual 100k queries.
- [x] Box2D3: native non-response sensors and final-pose overlap snapshots,
  generation-qualified ECS history, native static/static and sensor/sensor
  eligibility, three query modes, bounded adaptive sensor index and scratch.
  Actual 64 native differential snapshots and 100k-sensor workload.
- [x] Box2D3: native final solid manifold witnesses matched to exact stored
  native solver feature IDs; nonpositive final separation, stored normal
  impulse, canonical ECS contact pair history. Real primitive oracle and
  100k contact-history workload; no fake first-CCD-frame event.
- [x] Box2D3: native rigid rods and revolute motor/limits, exact ECS
  relation lifecycle, native solid filtering and linked sensor witness
  filtering, bounded slots and admission rejection of native clamps.
- [x] Box2D3: strict native convex polygon and finite two-sided edge fixtures,
  exact hull fidelity, native mass/COM representability, actual finite
  edge/polygon contacts, casts/volumes/CCD/sensors and ECSDB roundtrip.
- [x] Box2D3: native compound fixtures with actual aggregate mass/COM/inertia,
  separate authored child geometry, multi-shape root query/sensor dedup,
  native shape adjacency/impulse witnesses, mixed fixture CCD and ECSDB.
- [x] Box2D3: native AssetServer chain body fixtures, exact native one-sided
  geometry/ghost semantics, shape/adjacency budgets and real witnesses.
  Native loop minimum4, ray one-sided versus v2 two-sided, explicit
  representation limits (no fake compatibility fallback).
- [x] Box2D3: optional exact root-pair contact-history traversal (ABI10),
  raw fidelity unchanged, actual native and twin-world differential, paired
  100k results mixed. Do not equate this with a general performance gain.
- [x] Profile shared pair history and native capture; allocation-free exact
  generation-qualified radix sorting for unordered snapshots with existing
  ordered fast path. Actual interleaved 100k native fixture and exact
  differential; p50 full tick improved 12.11%, p95 nearly unchanged.
- [x] Jobs/Box2D3: optional bounded asynchronous scope in existing persistent
  JobPool, stable worker indices, shared range queue, exclusive pre-step
  admission/ABA-safe tickets and actual native barrier groups (ABI11).
  Actual 100k ECS state/contact/load differential and performance, native
  ASan/UBSan and TSan. Small scenes remain serial by default.
- [x] Actual 2D demo opts in to shared native jobs with SDK-derived public
  capacity helper, exact CLI rejection, separate native/adapter/consumer
  p50/p95 timings and actual 100k floor/sensor workloads. Internal profile
  identifies exact contact/overlap capture as the remaining dominant cost;
  no 100k 60Hz claim or extra per-body memory.
- [x] Box2D3 exact final native contact geometry reuse within a synchronous
  visit; generation-qualified scratch, raw/representative feature parity,
  pose edits and shape generation reuse. 100k lane capture p50 −27%, no
  retained per-body storage; mixed/compound gains, chain and dense tail
  tradeoffs measured, 100k shared active-world 60Hz remains open.
- [x] Jolt: optional shared engine JobPool (ABI16), native dynamic
  dependencies/barrier, exact pre-step admission and drain before ECS
  publication; no second thread pool. Actual serial/shared 100k floor and
  fully active CCD burst, native error and reuse controls, sanitizer tests.
- [x] Jolt: reserve shared scope pre-mutation, start helper tickets only
  after actual native wake/body/joint/load synchronization, zero active
  bodies use actual native idle Update with no dispatch. Exact wake/lifecycle,
  late partial-admission failure, 10k/100k active/settling differential and
  native sanitizer verification, no per-body state.
- [ ] Shared physical job budget across other backends and active-world
  scale remain open; stable 100k active physics at 60Hz is unproven.
- [ ] Jolt: расширять заявленные capabilities только реальными операциями
  (additional CCD source geometry/rotational semantics, positive outward hull margin).
  Public solid contacts/actual normal impulses are explicitly unsupported by
  pinned Jolt 5.7.0 (pre-solve listeners, private solver cache); see
  [capability verification](docs/physics-jolt.md#v196-contact-capability-verification).
  Revisit when a supported post-solve impulse API is available.
  Уменьшить
  overhead adapter на 100k (stable compound topology/child gathering included),
  измерить активную нагрузку, shared immutable compound geometry,
  multithread scheduling в общем CPU budget. Bullet/Box2D сохраняются.
- [x] LuaJIT ECSDB read-only runtime query над общим V184 query kernel:
  V185 native work budget, restricted revocable closure/lifetime,
  bounded scratch/rows/bytes, protected callback errors после unlock,
  canonical typed fields (включая точные 64-bit), реальный ScriptSystem и
  100k benchmark.
- [x] ECSDB query: ABI V3 native/CLR multi-component and selected-field
  projections, actual-size reusable native scratch, explicit PROJECT grant,
  preserve V1/V2 binary ABI; benchmark dense/mixed 100k actual rows.
- [x] ECSDB Lua: multi-column/selected-field projection over V3 shared kernel,
  adaptive scratch layouts, explicit host component/field grants and entity
  scope, convenient Lua API; benchmark and lifecycle tests. Native PROJECT
  capability is not per-component authorization.
- [x] Повторить .NET runtime на официальном проверенном SDK после восстановления
  окружения; совместимость ABI, native/managed/Lua lifecycle и диагностика.

## Core quality and developer experience

- [ ] Закрывать подтверждённые замечания [архитектурного аудита](docs/architecture-audit-2026-12-23.md)
  и отдельного локального Astra review; сверять статус с текущим кодом, не
  объявлять все дефекты закрытыми по одному CTest.
- [x] Separate authored SchemaFile parser/ownership from native property
  and portable codec implementation; private shared descriptor primitives,
  exact existing public symbols, direct/heap/rooted/memory/packed bytes,
  standalone ASan/UBSan and relocated SDK.
- [x] Shared deterministic integer finalizer across nine existing
  callsites, explicit standalone ECS/scene dependencies, exact fixed and
  million-value native/SDK oracle, unchanged seed/identity semantics;
  AssetCatalog reuses shared lexical heapsort with 1024 real file keys.
- [x] ECS/scene: reusable checked sparse read view over existing pools, exact
  generational lookups, version/scope lifetime and measured 100k visibility
  traversal; no additional per-entity storage.
- [x] Portable aligned buffers: one native allocation/free pair, explicit
  ownership across seven modules, over-aligned typed scratch and failure
  tests on Linux; Windows/macOS native verification still open.
- [x] Native validator failure containment: shared Schema callback boundary
  and ECS resolved/explicit initial preflight; reject without scratch leaks,
  partial entity publication or wire/output changes in tested cases.
- [x] ECS: exact bounded per-cursor mixed sparse table predicate cache,
  reuse idle counters without added bytes; actual 100k interleaved archetypes
  16.8× at 32 terms, fallback and full main/optional regression.
- [x] ECS: cache small resolved sparse membership predicate lists
  independently of total query terms; arbitrary sparse-count fallback.
  Exact mixed query order/columns, actual 100k broad 72/70 term fixture,
  +16B/cursor only and no additional world storage.
- [x] ECS: omit empty sparse exclusion predicates within a versioned query;
  checked declarations remain intact. Actual 100k rows and Veinbash actor
  collector exclude corpses without per-item component reads; native
  movement/fog/stock equivalence and measured workload.
- [x] ECS: exact retained dependency admission for exchange/remove-many/
  reserve-exchange traverses actual archetype and active sparse pools,
  shared generation-qualified sparse lookup. Actual 100k native handles
  with 4096 registered types, 200k exchanges per sample: 56.08× p50,
  256 additional active foreign pools: 3.93×, unchanged ECS bytes.
- [x] ECSDB live snapshot: bounded actual ECS membership projection,
  canonical shared encoding, no new per-row allocation, checked-scope and
  dense/foreign fallback. Real 100k rows/4096 schemas p50 3162.839→15.158ms,
  exact size/digest/data, modest small/dense tradeoffs recorded.
- [x] ECSDB Draft: compact canonical presence bitmap, shared set-bit
  traversal for encoding and native composition, exact native/canonical
  wire, real 100k rows/4096 schemas draft encode 1014.148→16.958ms,
  visit+spawn 391.119→74.112ms, 4096→512 flag bytes, dense caveats recorded.
- [x] Level V3 save: actual bounded authored membership projection and
  fallback, exact legacy wire order, required/parent/runtime exclusion,
  shared sorted insertion. 100k authored/4096 custom save p50
  4804.276→137.744ms, verified actual roundtrip and transient budget.
- [x] AssetServer atomic writer: native callback error cleanup, first
  failure status across I/O and cleanup, real and injected failure tests.
  Existing publication semantics retained.
- [x] Shared strict UTF-8 scalar decoding with distinct asset path,
  schema text and UI recovery policies; differential native checks,
  lexical path/I/O separation, no platform portability claim.
- [x] Consolidate native file snapshot comparisons and high-resolution
  metadata handling; preserve the distinct chosen/confined file contracts.
  All production timestamp comparisons share one native helper; 10
  consumers built, native nanoseconds, exact field and GPU smoke checks.
- [x] Consolidate exact native descriptor read/positioned read/write
  loops; preserve partial progress, EINTR, bounded spans and error mapping.
  Native fault and true file tests, actual pack/PCM paired results,
  no file ownership/publication changes or platform portability claim.
- [x] Optimize actual UI glyph lookup while retaining sorted custom-font
  first-match, missing-glyph fallback and exact layout geometry.
  Dense first/mid/tail probes, sparse admission, no extra allocation,
  actual HUD label and exact draw-stream comparisons.
- [x] Improve UI typography: optional native font kerning with explicit
  pair/query budgets and shared measure/draw/wrap/caret rules;
  full shaping, bidi and IME remain separate capabilities. Native FreeType
  oracle, exact legacy draw, bounded opt-in pair memory and installed SDK.
- [x] Level V3 load/staging: bounded actual decoded custom ordinals,
  shared native insertion, dense and legacy/history fallback, atomic
  replacement and stable parents. Actual 100k authored/4096 custom
  2236.119→232.819ms, exact roundtrip and world bytes.
- [x] Portable already-open native file metadata value and exact shared
  comparisons across AssetServer/readers, with native Windows HANDLE
  implementation cross-compiled (full ID, logical size, 100ns write/change)
  and POSIX seconds/nanoseconds. No path-admission changes. Actual Linux
  metadata64B vs stat144B, native/SDK/sanitizer and PE compile checks.
- [ ] Continue native filesystem portability without weaker chosen-path/
  confined guarantees. Atomic callback failure containment completed
  above; native Windows/macOS file backends remain open.
- [x] ECS: sorted native archetype query membership with adjacent matches
  and adaptive wide merge; exact 100k entities/1025 tables/4096 types,
  same ordered row/batch traces, cursor and world allocation, broad
  narrow/wide and mixed sparse measurements plus checked native regression.
- [x] ECS: rare sparse index reuses at most four existing dense handles,
  one-way transactional promotion and atomic explicit range reservation.
  Actual 100k/4096 types, four values/type 70.37→0.197MB additional
  requested bytes; ordinary dense lookup tradeoffs measured, exact native
  generation/closure/bulk/16 allocation failure controls and SDK regressions.
- [ ] ECS: уменьшение cache miss/памяти, профилирование реальных запросов,
  безопасные structural phases, typed system access, scheduler/jobs и
  нагрузочные тесты без fake work.
- [x] AssetServer: adaptive arena reserve for actual small resource demand,
  geometric growth and explicit eager policy; fixed alignment/budget invariants
  and allocation/memory benchmark.
- [x] AssetServer: contain native C++ callback exceptions at decode/finalize/destroy,
  precise phase diagnostics, old revision preservation, deterministic worker
  cleanup/cancel/shutdown, one-time resource destruction.
- [x] Asset-backed mod schema bundles: owner-only pin/destruction, retry-safe
  foreign/reentrant rejection, immutable pinned graph registration without
  mutable AssetServer lookups, actual session and concurrent world tests.
- [x] Jobs/Schedule: native C++ callback containment, drain ranges/batch,
  recover pool and checked access/structural lock, explicit failure status,
  actual serial/nested/worker and standalone Debug/Release/TSan tests.
- [x] AssetServer/vngpck: direct exact TOC read, borrow canonical packed key
  and entry across loads/reloads without duplicate payload memory; real 20k
  request/read/CLI comparison and tight budget/lifecycle regression.
- [x] AssetServer/vngpck: compact validated mounted TOC key storage, retain
  native metadata once; actual 20k fixture removes 480,000 bytes with exact
  payloads/lookups, unchanged wire format and real packed runtime.
- [x] AssetServer: explicit atomic native-tag dependency lease groups,
  exact duplicate/reference rollback, owner/callback admission, reverse
  teardown; SchemaBundle uses shared kernel with unchanged row footprint.
  Actual 10k/100k resident resources measured.
- [x] AssetServer: enforce immutable lease destruction guard; terminal
  worker join followed by normal dependent release, no discard-after-free
  path, O(1) pinned-slot count without additional server/slot bytes.
  Actual canceled startup decoder, installed SDK and root/sanitizer tests.
- [x] AssetServer: compact resident ownership, disjoint free/live metadata,
  ready revision/status in existing hot slot; exact cold diagnostics,
  no format/API changes, actual 100k memory and lookup measurements.
- [x] AssetServer: compact arena allocation header, exact native alignment
  and budget fallback/one-byte-less tests, actual 100k payload measurement
  and authored game scene pixel-equivalent native reference.
- [x] AssetServer/Graphics: immutable typed shader source (disk/memory/
  vngpck), shared chosen-path compatibility IO and GL stage lifecycle,
  explicit ready dependency revisions and transactional program replacement;
  real GL pixel and reload failure tests, standalone/SDK/headless checks.
  Built-in shader algorithms remain source-based; general authored custom
  material binding and automatic dependency graph remain open.
- [x] AssetServer: opt-in bounded disk source checks over existing workers,
  native metadata comparison skips all source bytes/decode/publication when
  unchanged; exact handle/pin/retry lifecycle, hash index by watch capacity,
  actual 512-file comparison, 4096-variant index stress and real GL shader
  revisions. Host-driven cadence; OS file events/dependency graph separate.
- [x] AssetServer: native bounded owner completion wait, no startup polling
  sleep, second condition rollback, exact real disk loads and first
  rendered match, measured 24 concurrent streaming controls; no generic
  throughput claim or per-asset storage. Independent batching remains open.
- [x] AssetServer: immutable pending/worker capacity and bounded grouped
  startup admission using existing native queue, exact rollback/refs,
  actual material/cursor/audio consumers, real disk and first-frame tests;
  separate PCM staging budget policy, no claims for full startup speed.
- [ ] AssetServer: custom types/leases, безопасная загрузка и единая
  schema/codec, async/hot reload diagnostics, зависимые asset references,
  portable mounts, packaged mod pipeline and version compatibility.
- [x] Audio: skip PCM interpolation for exactly inaudible live voices,
  preserving exact fractional sample clock, loops, gain ramp and bus
  accounting. Paired 128/512/2048 spatial workload, matching output digest
  and bytewise resume reference, no extra per-voice bytes.
- [x] Audio: compact active/reusable slot masks and smallest-free-word hint,
  exact ordered callbacks, free/retired lifecycle and no callback allocation.
  Measured dense startup plus sparse 100k capacity; matching PCM/stat digests.
- [x] AudioSystem: transactional authored preflight before callback lock,
  exact failed-tick PCM/playback/listener preservation, shared validation,
  retained binding proof removes repeated ready asset lookup, actual
  10k/100k active/mixed PCM parity and explicit CPU tradeoffs.
- [x] Audio: actual SDL dummy callback lock wait/hold paired V307/V308,
  100–100k sources and actual100–10k voices, moving listener and short/long
  loop native workloads. Median hold p50 lower across measured scenes;
  real callback overload remains, no hardware latency claim.
- [x] Audio: exact matched-rate sample clock and direct PCM mixing, O(1)
  inaudible no-ramp advance, no extra voice storage, native differential
  400 cases and paired 1k/10k/100k PCM and SDL dummy callback measurements.
- [ ] Audio: real hardware/device queue latency, further efficient source
  selection and optional audio features only with actual reference tests.
- [x] 2D extraction: exact finite planar projection, no unused Z work; measured
  math/render timing, differential and real GPU pixel comparisons; unsuccessful
  alternate texture-cache experiment discarded.
- [x] 3D: explicit shared PBR transparency, sorted object pass, correct alpha,
  depth state, opaque/cutout compatibility, no extra per-row scratch, rigid and
  skinned, Lua authoring, real GL color/depth and failure checks.
- [x] 3D: ordered adjacent transparent instancing without reordering, exact
  rigid/skinned overlap, material gaps and measured real mixed workloads.
- [x] 3D: exact compact stable transparent depth order, ordered fast path,
  inverse permutation without allocation; real 100k varied depths/overlap and
  differential signed/tie tests.
- [x] 3D: optional shared LOD hysteresis without extra per-entity state;
  real rigid mesh pixel reference and measured 100k camera jitter.
- [x] 3D: optional orthographic ECS camera, picking, affine LOD, transparent
  depth order, parallel PBR/fog, CSM overlap, actual renderer/CPU regressions.
- [x] Veinbash presentation: preserve native attachment/section mesh LOD across
  animation updates, optional authored hysteresis, exact handle and stale
  regression; 2000 spurious transitions eliminated per 1000 distant frames.
- [x] 3D particles: shared compact stable depth ordering, direct already-ordered
  upload, 56B GPU instance stride, exact alpha frames and 100k CPU comparison.
- [x] 3D: shared scoped alpha state for mesh and particle draws, actual indexed
  core/ARB/shared state restoration, destination alpha and real error path.
- [x] 3D particles: opt-in lateral clip/zero-alpha compaction before shared
  indirect stable sorting and upload; no new per-row allocation, conservative
  bounds and native depth clamp, actual 100k mixed/all-hidden and exact RGBA.
- [x] 3D: portable typed VMAT authored PBR definitions through AssetServer,
  canonical kind/path/variant references, shared runtime factor codec,
  bounded owner-thread typed binding/release and real disk/VNGPCK PBR
  differential; no GPU objects in definition loader. Native material
  import and automatic dependency graph remain separate.
- [x] Viewer: asynchronous typed VMAT PBR/terrain inspection through shared
  ECS MeshRenderer and native material binding; explicit configurable kind
  mappings, actual SDL input/orbit, cancel/failure/recovery and remount.
- [x] 3D: configurable bounded unshadowed PBR point sources, single native
  sparse ECS extraction, conservative range/frustum culling and required
  scene Transform. Actual GL mixed directional/point, shadow independence,
  HDR, alpha/skin/orthographic, preview isolation and capacity rejection;
  one uniform upload, measured 100k sparse source extraction.
- [x] 3D: portable authored PointLight through one owning schema and shared
  native invariant; actual LuaJIT/ECSDB canonical cross-world data,
  required Transform/optional light, invalid publication guard and
  typed AssetServer native rendering including HDR and scene visibility.
- [x] 3D: optional tiled local PBR source selection, explicit GPU/CPU
  capacities, conservative actual viewport projection and stable compact
  index lists including implicit full tiles. Actual GL exact linear/tiled
  frames for perspective/ortho/offset/skin/alpha/shadow/HDR; measured
  spread speedup and dense regression, no universal FPS claim.
- [x] Particles: independent ECS fixed-tick module, authored emitter schema,
  bounded deterministic capacity/lifetime/seed, dense actual 10k/100k work,
  renderer3d extraction with exact actual GL reference and SDK use.
  Existing game impact_fx migration and burst/atlas features remain open.
- [ ] 3D: further LOD/particles and advanced material/lighting features.
- [ ] 2D/3D: advance batching, materials, lighting/shadows, culling, animated
  assets, transparent rendering, particles, LOD/streaming, profiling actual
  frame and owner-visible tests only with consent.
- [x] UI: sparse capability collection from actual ECS pools, bounded alternate
  traversal, unchanged memory and visible geometry, measured layout improvement
  plus real menu/inventory/console/widget checks.
- [x] UI text editing: common explicit clipboard adapter for immediate/ECS fields,
  reliable copy/cut/paste, shared SDL shortcut bridge and actual isolated SDL test.
- [x] UI: opt-in ECS semantic keyboard activation; actual menu focus/navigation,
  repeat suppression, modal/pointer arbitration, theme-accent focus.
- [x] UI: opt-in reveal of offscreen Tab focus for ordinary nested scroll
  containers, explicit relayout route, virtual-list separation and real UI demo.
- [x] UI text editing: common scalar-safe Ctrl+word movement, selection and
  deletion, one SDL keyboard event adapter for demo/Viewer/menu/console/
  inventory, exact immediate/ECS/installed-SDK tests and actual SDL GL.
  Token policy explicitly not Unicode language-aware segmentation or IME.
- [x] UI text editing: bounded optional shared UTF-8 undo/redo deltas,
  exact selection/replay and circular eviction, immediate/ECS focus,
  SDL shortcuts, installed SDK and actual demo/Veinbash console;
  command submit/completion/history invalidates local edit stack.
- [x] UI: opt-in parent-anchored ECS popup placement with preferred side,
  automatic flip, inherited clipping, independent scroll extent and shared
  computed hit/draw geometry. Nested dismissal/focus restore, actual
  scrollable content navigation, two SDL/OpenGL dropdown sizes and unchanged
  authored absolute/default closed UI verified.
- [x] UI: shared bounded scalar/kerning-aware wrapped line traversal for
  retained text and passive tooltip, opt-in content-box clipping/alignment,
  authored tooltip max width, one measured-line reuse, actual long-text
  workload and SDL/OpenGL narrow light/dark fixtures. No auto-height,
  bidi, shaping or IME claim; ordinary label geometry remains exact.
- [x] Retained ECS UI: order only actual sibling/root ranges in reserved
  paint scratch; common heap sort, deterministic hit/paint order, real
  10k mixed hierarchy p50 improvement17–24%, identical geometry and bytes.
  Ordinary flat/ordered full layout remained approximately neutral.
- [x] UI: optional shared bounded preedit and exact scalar offsets,
  immediate/ECS retained focus cancellation, commit/history isolation,
  logical clipped candidate area, native SDL adapter + actual demo preview.
  Root CPU274/274 and GL46/46; game/Viewer consumer opt-in and native
  OS IME, shaping/bidi/grapheme remain open (consumer opt-in completed V297).
- [x] UI/SDL: one retained console TextField with shared commit/history,
  focus-scoped Viewer/menu/quantity composition, native candidate area,
  first outside-click cancellation and guarded raw shortcuts; actual
  SDL/OpenGL consumer smoke, CPU274/274, GL52/52, UI ASan/UBSan13/13.
  No native OS IME or complete physical-transfer/UX claim.
- [x] Retained ECS Scrollbar: explicit world-local target+axis, actual
  proportional thumb/style, captured pointer/keyboard/wheel and virtual
  list rebind with single ScrollPosition. Exact ordinary geometry/draw,
  real 100k-item SDL sample, disabled/stale/popup/recycled target cases;
  no per-node scratch increase, consumer-wide UX still open.
- [x] Viewer and PathPicker reuse a single authored shared ECS virtual
  scroller: actual SDL thumb capture/drag/Home, bounded 64/24 pooled rows,
  4098/1031 logical entries, no selected-item mutation or idle rebinds,
  3840×2160 logical layout, all Viewer GL + ASan/UBSan. V304 actual game
  physical grid and V305 console log also share this control; see game
  roadmap. Broader game UI open.
- [ ] UI: improve retained layout, focus, editing, sliders, popup, drag/drop,
  keyboard/accessibility, shaping, themes and usability; editor features
  explicitly deferred until stable engine APIs.
- [x] Typed RPC: local descriptor access policy, admission before dispatch,
  exact endpoint/peer/call/method response binding, bounded retry of rejected
  requests under transmit congestion; actual Veinbash role gating and TCP/TLS tests.
- [ ] Networking: further high/low-level RPC lifecycle and permission review, authoritative
  N-player server, interest/fog filtering, reconciliation/prediction,
  measured bandwidth/latency, malformed-input tests, WAN and security
  validation. Native scripts never network-provided executable code.
- [x] Linux development SDK install/export: relocatable CMake package, enabled
  module targets, installed headers, external consumer runtime and rejection tests.
- [x] SDL3: common config-first/fallback CMake discovery for independent
  platform/audio modules and relocated SDK, actual both producer/consumer
  modes, headless exclusion and Linux GL/audio/runtime tests.
- [x] LuaJIT portable dependency discovery and native Fontconfig targets;
  actual no-pkgconfig full 269/269, native/static LuaJIT, cross SDK,
  headless optional physics/.NET and sanitizer verified on Linux.
- [x] Compiler warning policy: one target-private CMake helper, 49 projects,
  exact 706 Linux compile commands, MSVC-style branch fixture, standalone
  and optional regression; no native Windows build claim.
- [x] Loop: actual Windows QPC/relative waitable timer backend; portable
  integer conversion, real POSIX regressions and native MinGW PE cross-build.
  Scoped Linux/Windows/macOS CI workflow prepared; native Windows/macOS
  execution pending (Wine startup unavailable); full engine port not claimed.
- [x] Threading: independent native POSIX/Windows primitives and jobs
  integration, explicit join retry and fail-stop synchronization invariants,
  native Linux tests and actual Windows PE cross-build; SDK and native CI
  matrix prepared. Other engine POSIX threading/atomic consumers remain open.
- [x] AssetServer uses shared native worker/owner lifecycle and checked
  synchronization; Linux fault-injection startup/shutdown and metadata
  accounting, TSan/ASan/UBSan verified. Filesystem confinement and portable
  atomics remain separate blockers to full native Windows/macOS support.
- [x] Shared LuaJIT VM/native ECSDB owner identity and actual foreign-thread
  tests; independent CMake builds/installed SDK plus MinGW COFF compile.
  Managed process mutex, other tool workers, atomics and native Windows/
  macOS linkage/runtime remain.
- [x] Shared native lock-free 64-bit identity atomics, no repeated
  monotonically allocated owner-ID loops; concurrent exhaustion, actual
  MinGW PE, Linux SDK and sanitizer checks. Other atomic widths/orderings
  and reference-count/publication semantics remain.
- [x] AssetServer uses shared native 32/64-bit budget and cancellation
  atomics; no direct compiler atomics in production asset code, exact
  cache/storage layout sizes and release/acquire/TSan validation. Other
  publication and reference-count users and filesystem port remain.
- [x] Shared native Fog scratch acquire/release and TLS context refcount
  primitives, actual concurrent TLS owners and independent Fog oracle,
  TSan, Linux SDK and MinGW PE checks. Native socket/filesystem port and
  remaining tool/managed atomics remain.
- [x] PathPicker and Viewer worker ownership uses shared native threading
  and publication, checked consuming join, actual tool fault controls,
  TSan, and software SDL/OpenGL Viewer round-trip/preview tests. Native
  filesystem portability remains separate.
- [x] Managed host cold-runtime ownership uses shared native static mutex;
  actual .NET SDK/CLR concurrent sessions, recoverable lock error and
  fail-stop unlock control, Linux ASan/UBSan, real C# example and MinGW
  compile-only. Native Windows/macOS managed runtime remains separate.
- [x] Jolt process runtime uses shared native static mutex; recoverable
  initial acquisition and checked admitted teardown, eight actual native
  worlds across four concurrent process-lifetime cycles. Physics demo
  component capacity derives from actual module registration counts;
  standalone and full optional Linux regression, 58 native demos and
  21 sanitized Box2D demos pass. Native OS linkage/runtime remains.
- [ ] Versioned public release docs, dependency graph/header checks, CI,
  Windows/macOS actual build/runtime,
  fuzzing, TSan/LSan where supported and reproducible performance checks.
- [ ] Tooling: vngpck/Viewer asset inspection and packaging/unpacking,
  practical authoring diagnostics, convenient language bindings and examples.
- [ ] Stabilize all modules before editor development; editor only calls core,
  arbitrary components/levels, schema-driven editing/undo, Adwaita themes.

## Veinbash

Game-specific implementation and priorities live in
[examples/veinbash/ROADMAP.md](examples/veinbash/ROADMAP.md). No game content
or special-case logic in the engine. Full game-scale 100k simulation,
production gameplay, visual acceptance and robust public multiplayer are
still open; core microbenchmarks alone cannot close them. V228 verifies a
100k-entity actual CPU MatchRuntime fixture with group orders, fog and
resource/combat updates. V282 exact group assignment improves median
dense command issue 205.806→181.475ms without new retained memory;
dense weighted active tail still misses 20Hz and first tick regresses.
See the game roadmap, not a closed core-scale claim.

## Definition of done

Clean code and ownership, no hardcode/OOP/STL/duplicate authority; each
milestone has its actual executable test, regression/sanitizer as appropriate,
measured baseline comparisons, updated progress and local Git commit.
Respect owner thermal limits and stable binary cadence; no unattended GPU.

After the applicable roadmap is complete, conduct a fresh full honest review
of source, module boundaries and architecture (including unsafe code, leaks,
memory duplication, dead code, hardcoding, SRP, unnecessary work). Verify
claims against actual code and tests, profile representative workloads,
fix confirmed problems, and refactor only where the measured/structural
benefit justifies it. Repeat regressions after fixes. Report unresolved
capability/platform/performance limitations explicitly; passing one test
suite is not a substitute for complete review.
