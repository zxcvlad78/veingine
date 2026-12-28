# Veingine — прогресс

Текущий проверенный срез: V313 — ECS particle simulation (28.12.2026). Ранее записанные
проверки, этапы, полные измерения и незавершённые детали сохранены в
[истории документации](docs/history.md). Этот файл ведётся по проверенным
изменениям; активные цели находятся в [ROADMAP.md](ROADMAP.md).

## Состояние ядра

- 28 независимых CMake-модулей, гибридная ECS (archetype/SoA и sparse set),
  required components, fixed loop и scheduler/jobs.
- AssetServer, typed assets, Schema/ECSDB — единая композиция и кодек;
  нативный C ABI v1/v2/v3, C/C++ shared libraries, опциональный .NET и LuaJIT.
- 2D/3D renderer, atlas/skeleton animation, batching/instancing, culling,
  CSM, UI и пространственный звук. Editor существует, развитие отложено.
- Опциональные реальные Bullet 3D и Box2D 2.4 2D с query/contacts/sensors,
  constraints/CCD/compound/asset geometry; Box2D 3.1.1 — самостоятельный
  opt-in 2D backend (native substeps, box/circle/strict polygon, finite static/kinematic edges, native compound roots, native one-sided terrain chains, loads, ray/sweeps/volumes, sensors, solid contacts, rigid rods/revolute constraints, CCD; остальные
  capabilities ещё не реализованы), Jolt 5.7.0 — opt-in 3D backend, primitive sweeps/volumes/sensors, point/fixed constraints, batched native insertion;
  asset convex hull and explicit static CCW triangle surfaces at zero outward margin;
  actual primitive/zero-margin convex compound roots;
  actual full-primitive native linear cast CCD, отдельная ECS policy;
  public contact manifold, positive outward hull margin, hull/compound CCD sources и rotational CCD ещё не реализованы.
  проверенный 100k sphere/mesh planar-grid fixture теперь проходит без
  измеренного дрейфа; активные кадры 60Hz и общее 100k RTS не доказаны.
- Networking/session/RPC, отдельный Veinbash dedicated server, сохранения,
  vngpck и Viewer. WAN, Windows/macOS и полноценные 100k юнитов не доказаны.
- Последний full verified build V313: Linux Release Werror CPU allowlist
  290/290 (107.12s), actual SDL/Mesa GL57/57 (425.11s), relocated SDK14/14;
  standalone particles ASan/UBSan1/1 (3.19s), actual SDL/Mesa
  particle ECS GL sanitizer1/1 (0.30s). LSan disabled; no new native
  TSan, native Windows/macOS, owner GPU, .NET runtime or binary revalidation.

### 28 декабря — V313: ECS particle simulation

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
- Full Werror CPU290/290 (107.12s), actual SDL/Mesa GL57/57 (425.11s),
  relocated SDK14/14, standalone particles ASan/UBSan1/1 (3.19s)
  and actual renderer ECS particle GL sanitizer1/1 (0.30s).
  LSan disabled. River: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3; V312 0 / 614400 max 0.

### 28 декабря — V312: ограниченная групповая загрузка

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
- Full Werror CPU289/289 (60.84s), actual SDL/Mesa GL56/56 (271.92s),
  relocated SDK14/14, focused ASan/UBSan4/4 (2.56s), actual native AssetServer group TSan1/1 +5 repeated passes.
  LSan disabled. River: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3; V311 0 / 614400 max 0.

### 28 декабря — V311: завершение загрузки без polling sleep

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
- Full Werror CPU288/288 (287 in 73.19s + font fixture 0.04s), actual SDL/Mesa GL56/56 (363.89s),
  relocated SDK14/14, standalone AssetServer ASan/UBSan21/21 (1.54s),
  focused native TSan4/4 (0.77s), five repeated native wait tests (0.50s). LSan disabled. River: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3; V310 3 / 614400 max 78.

### 28 декабря — V310: точный native PCM clock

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
- Full Werror CPU287/287 (60.50s), SDL/Mesa GL56/56 (264.46s),
  relocated SDK14/14, Audio ASan/UBSan5/5 (0.77s); LSan disabled and
  no new TSan/hardware device/owner GPU/native OS tests. River: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b; V308 3 / 614400 max 78.

### 28 декабря — V309: фактическое время блокировки SDL (evidence only)

- Exact V307 audio source objects (12 source/header hashes verified) vs
  V308 root library: real SDL dummy playback, same CPU2,4, 60Hz control
  deadline, 80 updates (20 warmup), 3 alternating AB/BA pairs per workload.
  Test-only outer SDL_LockAudioStream/UnlockAudioStream wrappers separate
  lock wait and hold, no production instrumentation/callback changes.
  actual retained PCM loop sources, spatial/nonspatial, moving listener
  uses actual hierarchy. Four-frame short loop and one-second PCM clip.
- Median per-run control hold p50 (us), V307→V308, short clip:
  100 active 13.46→9.44; 1000 active80.33→72.12; 10k/2500 active
  356.62→286.13; 100k/1000 active2082.97→1246.49 (-40.2%);
  10k/2500 moving359.65→305.62; 10k all769.40→668.47.
  Long clip 1000 active86.55→76.75; 10k/2500 moving383.16→344.23;
  10k all864.12→735.53us. All nine paired median hold p50s improved;
  lock wait, total and p95 vary. No blanket latency/FPS claim.
- Overload bottleneck actual mixer callback, not just ECS lock: 10k
  simultaneously active short-loop voices wait p95 ~83ms, ~10 callbacks/
  10240 frames per ~1s; one-second loop wait p95 ~54ms, ~14 callbacks/
  14336 frames per ~1s, dummy period1024 frames at48kHz (21.3ms).
  1000 active long clip ~36 callbacks/36864 frames; no hardware
  underrun/end-to-end latency claim. No submit failures. Actual mixer
  output rate is unchanged, overload is measured not accepted as real-time.
- No production code, existing V308 full CPU/GL/ASan remains latest.
  Next: exact matched-rate integer native cursor/mixer specialization,
  preserve fractional resampling, gain ramp, clock/loop/one-shot/PCM,
  test real offline+dummy paired workload. User binaries untouched.

### 28 декабря — V308: атомарная валидация authored audio state

- Actual V307 defect: two real ECS loop voices, first valid volume
  .25→1, second invalid NaN, update returned false but actual stereo
  PCM changed .0625/.0625→.25/.0625 (partial publication). V308
  identical proof returns false and actual PCM .0625/.0625 unchanged.
- Read-only ECS preflight of every requested control before locking
  SDL callback stream and before any listener, binding, playback or
  voice mutation; shared owning native gain/distance/listener validators,
  immutable mixer bus capacity. Malformed requested data hard-rejects
  entire tick even for unavailable clip or new voice with invalid bus
  (intentional tighter invalid-input contract); valid unavailable asset
  or exhausted capacity remains ordinary per-source rejection. Disabled
  sources do not require valid audible controls. No extra per-source
  storage. OS/device synchronization failures are not promised rollback.
- Preserve retirement-before-admission, exact generation/voice/index
  match proves retained live clip validated within same owner transaction,
  skip duplicate AssetServer ready lookup only for that match; no cached
  asset pointers between frames. Existing hot reload/failure/replay/
  despawn tests pass. Nine malformed controls: gain/pan, changed listener,
  invalid listener right axis/matrix, invalid spatial distance/bus for
  both old/new source, invalid missing-asset request; exact playback IDs,
  pending state, PCM and stats unchanged; valid recovery, capacity/asset
  rejection and retirement order pass. Actual SDL dummy playback callback
  (no hardware audio) verified.
- Actual paired V307/V308 Release CPU2,4, three interleaved pairs per
  workload, 50 real control updates and actual PCM mix each, warmup10,
  identical PCM digests and core binding bytes in all four cases:
  10k active p50/p95 489.41/823.17→542.26/2199.38us (+10.8%,
  noisy tail); 10k/2500 active209.91/1096.1→212.67/783.82us;
  100k active6192.32/10457.92→6434.29/8899.83us (+3.9% median);
  100k/25k active2755.04/5384.3→3083.16/5091.02us (+11.9% median).
  Correctness improvement, not a measured total CPU speedup; validation
  moved outside callback lock but lock duration/hardware latency not measured.
- Full Werror CPU286/286 (60.30s), actual SDL/Mesa GL56/56 (249.52s),
  relocated SDK14/14, Audio ASan/UBSan4/4 (0.87s). LSan disabled,
  no new TSan/hardware device/owner GPU/native OS tests. River: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3; V307 3 / 614400 max 78.

### 28 декабря — V307: Jolt idle без лишних helper tickets

- V306 резервировал worker scope и запускал все helper ranges ещё до
  native body reconciliation, даже если настоящий Jolt fast path не
  создаёт native jobs. В V307 reserve/validate capability и task/range
  budgets остаются до мутации; actual native helper tickets создаются
  только после flush bodies/joints + loads и проверки действительных
  native active rigid/soft counts. Adapter не регистрирует step listeners;
  pinned FrameSync удаляет старые broadphase nodes, не будит тела.
  Даже при zero active count всегда вызывается настоящий Update для
  broadphase/contact maintenance, не fake skip/second solver. Owner-only
  step state (idle/reserved/claimed/dispatched) rejects second raw step;
  queue guard rejects publication without admitted helpers.
- Ошибка позднего submit после native mutation => backend_failed, fault
  world, drain already submitted helper tickets, release reservation, no
  partial ECS pose/load publication; actual failed lock status/error trace.
  Rejected busy/config/input preflight remains pre-mutation. ABI16 and
  public ECS/config unchanged; one state byte, no added per-body storage.
- Actual production native Linux lock probe: empty/static only, staged
  dynamic wake after reserve, 64 spheres fall/sleep81 ticks, 1000 actual
  idle Updates for each 1 and2 helpers, exactly two owner pool locks
  (reserve/end), zero helper tickets and exact body states. Actual
  impulse/teleport/remove support wakes, native CCD/sensor/constraint and
  dynamic graph unchanged. Injected real pool lock EIO on first and second
  late submission: partial ticket drained, load still pending, pool reusable,
  ECS world faulted. Initial test assertion corrected after observing
  native owner helping queued stop-only task may re-lock once per helper;
  idle exact lock count preserved.
- Actual paired same-CPU2,4 V306/V307 Release (both real shared1 helper),
  3 AB/BA-like settling pairs180 ticks, warmup20, median of process
  percentiles: 10k fixed p50/p95 1.219/9.166→1.128/8.762ms
  (-7.5%/-4.4%), native backend p50 69.62→2.62us (-96.2%);
  100k 15.829/148.032→15.301/136.494ms (-3.3%/-7.8%),
  native backend113.11→11.89us (-89.5%). 100k core22,800,900B unchanged,
  peak RSS176568→176516KiB; one candidate settling p50 regressed, native
  idle cost consistently reduced. Active CCD100k×12 ticks, warmup5,
  2 AB/BA pairs fixed p50/p95 292.954/357.849→289.607/331.354ms;
  native177.778→175.869ms, each1,200,000 validated stops/zero crossings.
  Initial active10k 2 pairs had a noisy +20.9% fixed p50; repeated 8
  alternating AB/BA pairs fixed p50/p95 23.497/26.669→23.044/25.006ms,
  native14.361→14.331ms, each120,000 stops. No reliable active speedup
  claim, no stable60Hz or whole-game FPS claim.
- Full Werror CPU285/285 (52.51s), actual GL56/56 (251.31s), relocated
  SDK14/14, actual instrumented Jolt ASan/UBSan11/11 (12.57s),
  TSan2/2 (1.19s) +5 repeats each (5.21s). LSan disabled.
  River regression: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b; V306 0 / 614400 max 0. No owner GPU/native OS/binary change.

### 28 декабря — V306: общий физический worker budget для Jolt

- ABI16: optional borrowed JobPool + capability physics_shared_jobs,
  paired begin/end admission prior to native mutation. No second thread
  pool: one count=1 task per actual borrowed helper, max31 additional
  workers from pinned SDK cMaxConcurrency, exact task/range capacity.
  Jolt native SDK JobSystemWithBarrier adapter is the only required virtual
  surface; one native job system (serial OR shared), one barrier (the
  pinned PhysicsSystem uses exactly one), bounded SDK-size native ready
  pointer queue with owned references. Native dependency fanout is allowed
  from any participant; queue synchronized, Execute/Release outside lock,
  native atomic once-only execution; FP scope restored on borrowed threads.
  Join before native readback and release exclusive scope even on failures.
  Default serial and Bullet unchanged. Unexpected native allocation/job
  invariant or exception cannot safely unwind dependency graph: fail-stop,
  never silently discard native work; native documented Update status
  faults world and preserves last ECS/loads. Legacy ABI15 rejected.
- Actual production native graph 100 rounds each with 1 and 2 helpers:
  6400 parents/children/batch, guaranteed helper-created independent
  children and verified native barriers; busy/undersized/reopened pool,
  invalid load and staged failure prior to Update, genuine native solver
  budget exhaustion after Update, all release pool and preserve ECS/load.
  Shared ECS CCD, fixed joint/impulse, sensor begin/end, native ray/volume,
  actual small floor/sensor demos and all serial regressions pass.
- Linux Cloud CPU2,4, final one-barrier Release, 3 interleaved pairs
  sphere-floor180 ticks (20 warmup): 10k p50/p95 1.213/15.762→
  1.433/8.602ms (p50 +18.2%, p95 -45.4%); 100k 18.180/208.508→
  16.467/143.079ms (-9.4%/-31.4%). Real all-body support checks pass,
  core memory identical 22,800,900B at100k, median peak RSS174280→176412KiB.
  Active CCD burst12 ticks (5 warmup), 2 AB/BA process pairs:
  10k p50 35.144→24.157ms; 100k p50/p95 439.624/535.622→
  310.293/355.862ms (-29.4%/-33.6%), native backend p50 307.081→
  182.921ms (-40.4%); 1,200,000 real stops and zero crossings per run;
  median peak RSS149018→151078KiB. Native physical tolerances, no bit-exact
  whole-world or FPS claim; active 100k far from 60Hz. Small/idle scenarios
  remain serial by default; opt-in is caller's explicit CPU budget.
- Final Werror CPU284/284 (63.18s), actual GL56/56 (300.62s), relocated
  SDK14/14, actual Debug ASan/UBSan10/10 (15.83s), actual separately instrumented SDK TSan 1/1 (0.55s) +5/5 repeated runs (3.91s).
  LSan disabled; no owner GPU/native OS build/binary replacement.
  River regression: 1411 ticks/9 draws/48556 triangles/payload904200B scratch1027776B; (960, 640) RGB SHA 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b; V305 0 / 614400 max 0.

### 28 декабря — V305: история консоли через ECS

- Убран ручной shown_rows/scroll, обновление каждой строки на каждом
  draw. ConsoleModel хранит только реальный ограниченный лог-кольцо и
  64-bit monotonic sequence (clear не переиспользует ID); VirtualList
  определяет логические oldest→newest rows, единственный ScrollPosition
  и реальный sibling Scrollbar. Bounded row pool derives from existing
  authored scrollback_rows, no string copies, idle layout/rebind skipped.
  Adds one 64-bit sequence and three UI nodes plus sparse VirtualRow metadata;
  no extra row string storage or general memory/speedup claim.
  When following the latest output, append/submit stays at end; when
  inspecting older rows, ring overwrite preserves available anchor,
  expired anchor clamps to zero. Resize follows bottom if at end.
- Первый actual SDL regression обнаружил stale focus query при изменении
  Scrollbar: исчерпывающий route now relayouts/rebinds перед focus/reducer.
  Actual pointer/window/keyboard tests: thumb drag, track, wheel/Home/End,
  arrow focus, revision during captured drag cancels, clear removes all
  bindings/range, exact row pointer and ring sequence, resize1280×800/
  960×540. TextField command history, IME preview/commit, undo/redo, keyed
  typed native/Lua save/debug paths unchanged. Rail focus keeps SDL text
  input inactive and cannot submit the command.
- SRP: console_overlay.cpp 441→333 lines, existing and new actual smoke
  diagnostics isolated in console_overlay_smoke.cpp (244 lines); private
  shared state/accessor header28 lines. No change to network/authority.
- Cloud reset: restored exact V304 source (1879 files) and verified pinned
  signed dependencies/native SDKs; cold Release Werror1206 tasks, final
  incremental after source split, focused model/save/console/debug4/4
  (23.44s), full CPU281/281 (73.89s), GL56/56 (292.02s), relocated SDK14/14,
  focused ASan/UBSan4/4 (37.11s). LSan disabled, no native OS IME/owner GPU
  validation or user binary replacement. River1411ticks/9 draws/48556 triangles, payload904200B scratch1027776B; known V303 RGB variant exact, 3/614400 max78 vs V304. Actual console frames inspected;
  no UI redesign or throughput claim.

### 28 декабря — V304: scrollable физический инвентарь

- Удалён старый декоративный track/thumb и ручной расчёт range/clamp/
  proportional thumb в InventoryGridView. Теперь frame — строка, настоящий
  Scrollbar является sibling для scrollable grid; единственный ScrollPosition
  принадлежит grid. Width/min thumb derived from existing authored two-gap
  gutter, keyboard step row+gap, existing palette, no duplicated offset.
  Reduced authored node budget by one and removed one stored entity handle.
  Legacy nonembedded grid unchanged, selected-compartment reveal retained.
- Isolated actual authored grid fixture: three mounted real compartments,
  one exact fourth unique item stowed using native MatchRuntime. No changes
  to shipped content or physical/network profile. Real SDL thumb grab/motion/
  release, Home/End/wheel at 1280×800 and 960×540 (ranges288/428); tail visible,
  item selection, body/bag revisions, exact identity/durability/placement
  unchanged. Real item drag after scroll moves the same instance to cell(2,0),
  only intended placement committed; empty second actor hides the rail.
  Actual screenshots inspected; diagnostic art not game visual acceptance.
- Root Werror CPU281/281 (54.09s), GL56/56 (227.55s), relocated SDK14/14,
  focused ASan/UBSan4/4 (22.28s) including real grid and legacy UI smoke and
  inventory native tests. LSan disabled. No owner GPU/native OS tests;
  user binary untouched. River1411ticks/9 draws/48556 triangles, payload904200B scratch1027776B, known V301 exact RGB variant, 3/614400 differing pixels vs V303 max78. Game UI/UX and content remain open.

### 28 декабря — V303: реальные скроллбары Viewer и PathPicker

- Оба инструмента строят одну и ту же retained ECS-композицию через
  shared virtual_scroller в tools/common/virtual_widgets.hpp: горизонтальный
  контейнер с ограничением высоты по существующему row pool, scrollable content
  и самостоятельная вертикальная rail с authored tool palette. ScrollPosition
  списка остаётся единственным источником истины; не добавлены отдельная
  позиция, обработчик drag или копии данных. Переиспользуются 64 и 24 строки.
  Pagination, поиск, wheel, keyboard navigation и выбор файлов сохранены.
- Реальные SDL thumb press/motion/release на 4098 ассетах и 1031 записях
  каталога; точный max offset, grab без скачка, Home возвращает к началу,
  не меняя выбранный ассет/файл. При idle 0 rebinds / 3 обычных layout,
  wheel 15/12 rebinds соответственно; 3840×2160 logical layout в обоих
  инструментах (не 4K GPU benchmark). Проверены actual 1120×700 кадры
  обоих инструментов, rail не перекрывает item hitboxes; unchanged preview
  behavior across actual texture/mesh/skin/atlas/material/waveform operations.
- Root Werror CPU281/281 (49.38s) plus Viewer/PathPicker CPU5/5 (.09s),
  actual GL55/55 (205.35s), relocated SDK14/14. Standalone Debug
  ASan/UBSan12/12 (23.97s), including all seven actual Viewer GL smokes
  and path-picker/model/worker/waveform tests; LSan disabled.
  Actual river metrics unchanged 1411 ticks/9 draw calls/48556 triangles,
  payload904200B scratch1027776B, RGB exact V302 (0/614400).
  No owner GPU/native Windows/macOS or performance improvement claim.
  Бинарники пользователя не заменялись. Next: remove duplicate passive
  inventory-grid thumb, use same core control in game and verify transfers.

### 28 декабря — V302: ECS Scrollbar / ScrollbarStyle

- Opt-in sparse component binds an explicitly positioned control to another
  scrollable Node in the same popup layer. Actual ScrollPosition on the
  target is sole authority; proportional thumb with authored minimum,
  horizontal/vertical axis, no mirrored Slider value or automatic overlay.
  Requires Node/Interaction/FocusTarget. Thumb grab preserves initial offset,
  track click centers thumb, captured mouse drag/keyboard Home/End + axis
  arrows, wheel on bar or bound pane. Changes invalidate layout and require
  real VirtualRow rebind; ordinary unbound wheel policy unchanged.
- Authored optional style (palette fallback), false click suppression,
  target visibility/disabled/zero range and stale generations, conflicting
  controls/invalid axis/self/target ancestor/popup scope validated. Capture
  canceled on release/Escape/pointer loss/stale layout/viewport change,
  target geometry or virtual revision/rebind, no reinterpreted old drag.
  Actual nested virtual list/recycled target, exact thumb vertices in both
  axes, pending external offset preservation and modal route tests.
- Record376B unchanged using two existing padding bytes; UiTree544→600B
  (+56B total including two registry IDs/gesture; no per-node allocation).
  Sparse gather only marks actual authored bars; no ECS lookup per ordinary
  node for the new capability. Layout/draw remain bounded. Actual 10k order fixtures final AB/BA p50: ordered 3.914→3.537ms, flat 10.504→6.466ms, groups 6.902→5.541ms, small-groups 6.113→5.761ms; layout/draw p50 3.744/1.780→3.873/1.794ms. Scope validation only on actual sparse bars, exact geometry/commands. Tail variability and fixed registration bytes recorded in validation; no universal speedup.
- Actual SDL/Mesa demo 100,000 logical items with existing bounded row pool,
  drag, Home/Down/End, final rows visible without accidental click.
  Dark1120×700 and light720×560 (inspected actual frames); unchanged prior
  default demo 172 nodes/7992 vertices/30 commands, 0/784000 RGB pixels
  different, SHA946012f5f03d0aef04f2d974c2a9099b2a0def5268051d432be3ebc423f757dd.
  This is the general UI demo, not final Veinbash UI art.
- Standalone Werror UI+deps29/29, ASan/UBSan29/29 (8.18s), root
  CPU281/281 (49.29s), GL55/55 (206.59s), installed SDK14/14 includes
  exact same scrollbar fixture. River1411 ticks/9 draws/48556 triangles, payload904200B scratch1027776B; known V298 RGB variant exact; 3/614400 differing pixels vs V301, max78, SHA 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b. LSan disabled, no new TSan,
  no owner GPU or native Windows/macOS claim. User binaries unchanged.
  Next apply the generic scrollbar to real Viewer/file picker and game UI
  with explicit consumer layout; preserve virtual row authority.

### 28 декабря — V301: reuse точной геометрии нативных контактов

- V300 identified capture bottleneck. Out-of-tree phase measurements on
  actual 100k dynamic floor/sensor fixture, native contacts+capture median
  29.626–33.099ms, overlaps1.567–1.796, canonical commit.189–.203ms. No
  reason to rewrite canonical event sorting or drop contact precision.
- Reuse two last native shape geometry+transform records **inside one
  synchronous visit only**, keyed by full generation-qualified shape ID.
  Actual native primitives, final transforms, solved-feature matching,
  impulse values, raw witness order, root-pair dedup and failure semantics
  unchanged. Two stack records344B total (172B each), no retained world/body
  arrays or allocations. Native shape validation still occurs for every
  candidate. Exact new native lifetime test: move same floor without solve,
  retained stored feature but no current collision, restore exact witness,
  recreate same root slot with new native shape ID; two exact new supports.
  Existing independent circle/polygon/edge/chain/compound and twin-world
  oracles exercised. Final production .text and relocation records byte
  identical to measured experimental object.
- Two AB/BA pairs (180 ticks, 20 warm-up, CPUs2,4, shared jobs, actual
  contact and sensor history). 100k lane contacts capture p50/p95
  30.587/36.714→22.328/27.556ms (−27.0/−24.9%), whole tick
  57.454/81.298→49.987/85.160ms: tail worsens. 10k mixed edge/polygon
  capture p50 2.652→2.412ms, compound polygon5.381→4.626ms;
  chain3.357→3.373ms (no median improvement, p95 4.629→3.888ms).
  Exact event digests and core/ECS bytes all four workloads. Real final
  supports verified, no change to physical state or content.
- Separate dense moving ECS AB/BA2 pairs (120 ticks) preserve exact
  per-tick state, load consumption and canonical events, 100k digest
  `7006b9cdd2ebaff3`, 9,178,654 pairs, phases225304/8953350/143274,
  core32,195,156B both. 100k whole serial p50/p95
  116.701/176.240→117.626/159.517ms, shared92.279/143.023→89.996/119.338ms.
  10k shared p95 +8.5%; no universal speedup or stable 60Hz claim.
- Actual standalone Release14/14 (.54s), native ASan/UBSan14/14 (7.65s),
  fully instrumented native TSan3/3 (2.66s), root Werror CPU280/280
  (46.88s), GL52/52 (202.35s), relocated SDK13/13. LSan disabled.
  Actual river 1411 ticks, 9 draws/48556 triangles, payload904200B,
  RGB exact vs V300 (0/614400 differing pixels). Owner GPU, native Windows/macOS and full game scale
  not established. Binary unchanged; no publication.

### 28 декабря — V300: shared physics example / точный профиль

- `box2d3_required_job_capacity(additional_workers)` exposes one SDK-derived
  `W+2` calculation for callers and backend validation (W includes caller).
  Zero or more than 63 additional workers rejects; tested 0/1/63/64/MAX.
  Existing 2D example opts in via `--jobs-workers N`, owns the shared pool,
  closes it after physics, default serial unchanged. Unsupported legacy and
  query-only modes reject before creating a world. Exact CLI status2 tests.
  Installed SDK consumer links the helper, no ABI/schema/wire change.
- `--profile-solver` separates real native solve, ECS adapter and event
  consumers (previous residual included history traversal by the demo).
  Additional timing/storage only in explicitly profiled demo, not engine.
  Two serial/shared and shared/serial pairs on pinned CPUs2,4, 180 ticks,
  20 warm-up, actual floor contacts and 10% sensors, final body tests:
  100k fixed p50/p95 88.544/133.825→70.247/114.435ms (−20.7/−14.5%);
  native p50 17.268→8.835ms, adapter51.206ms shared, event consumer2.282ms.
  10k p50/p95 5.372/10.771→5.166/10.991ms: tail regression, no universal gain.
  All four runs per workload same canonical contact/overlap event digest,
  100k `56582770b8a66e42`/`cc750bfe19a8723f`, 100k support contacts, 10k
  sensor overlaps, core24,114,736B / ECS21,317,912B exact (no extra per-body
  memory). Final body geometry verified within existing fixture tolerances;
  V299 remains the separate per-tick bitwise state comparison.
- An out-of-tree measurement translation unit (not part of engine/build)
  isolates preflight/reconcile/native/read/capture/publish on the same
  100k fixture. Shared p50 capture_pairs34.084ms versus preflight4.760,
  reconcile3.285, read3.151 and publish1.190ms. Serial capture32.857ms.
  Same event digests. This is diagnostic evidence, not an engine speedup.
  Next target exact native contact history traversal; retain final geometry,
  stored solved-feature validation and canonical pair semantics.
- Release Werror CPU280/280, GL52/52 actual SDL/Mesa, relocated SDK13/13,
  standalone legacy demo23/23 (including exact CLI rejection), actual
  native ASan/UBSan v3 demo5/5 + 64 shared joints/max error0.000692m +
  helper boundary/native jobs1/1. Actual river frame identical to V299
  (0/614400 RGB pixels differ), 9 draws/48556 triangles, payload904200B.
  No LSan, owner GPU, new TSan or stable
  100k/60Hz game claim. User binary unchanged; no publication.

### 28 декабря — V299: shared asynchronous JobPool for Box2D3

- Native solver separately enqueues barrier-participating worker tasks;
  synchronous parallel-for adapter is invalid. Exact pinned Box2D3.1.1
  feasibility two participants vs caller alone: 100k dynamic bodies/120
  ticks, same native transforms/velocities/contact counts + event indices,
  native p50/p95 50.998/70.263→28.0945/48.352ms (four AB/BA pairs).
- Actual production async scope in existing `JobPool`: optional bounded
  task capacity, reuse range storage/mutex/conditions/persistent workers;
  stable native worker index, unique scope+serial task handle, all-or-none
  submission, caller helps any admitted task, callback errors consume
  finished ticket, stale/foreign/over-capacity rejected, scope close waits
  for explicit ticket consumption. Original sync dispatch shared balanced
  partition/policy/nested serial unchanged. No extra physics worker pool.
  Opt-in async heap272B (4 tasks/ranges), native adapter200B, worker launch
  context +16B per actual helper. No per-body memory/format change.
- Box2D3 ABI11 optional borrowed pool, explicit native W≤64/required W+2
  task and range budget from pinned SDK concurrent tree/split/solver groups.
  Pre-step admission before any native/ECS mutation or load consumption;
  busy/invalid pool can retry, on all admitted outcomes release scope.
  Reject silent native clamp or legacy Box2D use; single caller remains
  default. Actual busy before body creation, retained impulse, mismatch
  reopen, two native worlds, native CCD/queries and old backend contract;
  separate reused joint/sensor/fault fixture with shared pool passes Release,
  ASan/UBSan and full native TSan. No silent serial fallback after admitted native task.
- Final same-source ECS AB/BA pairs (120 ticks, two physical CPUs2,4):
  10k p50/p95 7.811/12.2855→6.751/9.143ms;
  100k 120.670/170.577→98.4295/140.490ms (−18.4/−17.6%). Exact
  per-tick transforms, velocities, loads and canonical event trace;
  100k digest7006b9cdd2ebaff3, begin/persist/end225304/8953350/143274,
  cumulative pairs9178654, core32,195,156B identical. Previous four pairs
  p50/p95 115.431/159.3495→92.6045/129.008ms, same exact trace.
  Small256-body p50 regressed .188→.255ms in initial control; opt-in
  large worlds only, no dynamic native worker count or 60Hz claim.
  V298 vs candidate sync opt-out benchmark large p50 parallel988→1011µs
  (+2.3%), p95 1218.95→1157.84µs; variable, not universal speedup.
- Jobs Release2/2 (0.17s), native legacy13/13 (0.51s), Box2D3 Release14/14 (0.51s);
  checked ASan/UBSan Jobs2/2 (0.38s), actual instrumented Box2D3 14/14
  (7.80s), TSan jobs1/1 (0.02s) and fully instrumented official native
  Box2D3 SDK shared paths2/2 (2.20s); LSan disabled. Root Release Werror
  CPU278/278 (47.71s), GL52/52 (194.26s), relocated SDK13/13. River1411
  ticks/9 draws/48556 triangles, V298 3/614400 pixels; max 78;,
  same known RGB variant SHA f2fa819a8273550f22545ba604777a796b57dad9d8ac3fd16858ff9a2a573db3 (V295 exact; V298 3 pixels).
  Actual scene payload 904200B vs earlier904144B (+56B), no causal memory
  claim. Jolt shared jobs,
  100k full-game scale and native Windows/macOS/owner GPU remain open.

### 28 декабря — V298: bounded disk AssetServer source checks

- V297 explicit reload of 512 actual disk files (4096 B each) repeated
  decoder and owner publication on every unchanged call. New optional
  `AssetConfig.max_watches`, `assets/watch.hpp`: host-driven bounded
  round-robin probes through existing worker queue, no extra threads or
  owner-thread file IO. Native identity+size+mtime+ctime observation from
  the same confined regular descriptor; unchanged source skips all bytes,
  decode, finalize, destructor and publication. Explicit reload remains
  forceful. Comparison baseline comes only from successful publication;
  late attach first refreshes, attach during pending captures initial load.
- Dense watch index sized by watch count, shared key-table capacity/hole
  removal, no `Slot/Metadata/Work` layout change (40/48/72 B), +16 B per
  server opt-out. Opt-in 100k configured slots with8 watches/16 jobs adds
  1848 B instead of rejected direct index401776 B. At512 watches/64 pending,
  metadata54888→100512 B; payload2111378 B unchanged. Same-binary pinned
  CPUs2,4 AB/BA8 runs/mode x15 rounds of512 files: median run p50
  2.7395→1.662ms (−39.3%), run p95 3.6005→2.047ms (−43.1%). Per run
  7680 decodes/pubs and 31,457,280 decoded bytes→0. Actual wrapped native
  read count remains unchanged on metadata hit; not a disk bandwidth or
  full game FPS claim. Changed files still decode normally.
- Exact handle release/removal, pending revival, immutable pin, queue,
  foreign/callback, quiesce, missing/malformed/finalize-retry, successful
  publication with destroy-callback diagnostic, stale/capacity, packed
  and memory exclusion;4096 actual variants and65536 index mutations.
  Startup fault injection all10/14 allocation failures plus mutex,
  condition,3 worker failures each, retry verified. Actual shader GL
  watched red→green→blue→packed red, invalid source/compiler/linker
  preserves previous executable; unchanged source does not relink.
- Final standalone Release20/20 (0.48s), ASan/UBSan20/20 (0.78s),
  focused TSan1/1 (0.30s), actual shader GL ASan/UBSan1/1 (0.29s); LSan disabled.
  Root Werror259 incremental (initial578), CPU275/275 (45.93s),
  GL52/52 (179.06s), relocated SDK13/13. Actual Veinbash river1411 ticks/
  9 draws/48556 triangles, 0/614400 pixels; max 0; vs V297,
  RGB SHA 564b119ef4e233ffea1458e32a418700033cf8a7fd8832c0b51f240351e00c3b. No native OS file events, automatic dependency
  graph/rebind, public game hot-reload UI or owner GPU/Windows/macOS claim.
  Host chooses cadence; pins never revoked. Recompile C++ config consumers.

### 28 декабря — V297: shared SDL text composition in Viewer and Veinbash

- Console switched from an immediate borrowed editor plus retained focus
  to one ECS TextField. The existing ConsoleModel remains the only line,
  command/history and submit authority; no second buffer or duplicate editor.
  The existing configured line budget reserves one preedit buffer for the
  router. Only committed changes reach completion/history/model updates.
- Viewer path/search, Veinbash menu address/port/seed and inventory quantity
  opt in with budgets derived from their actual fields. Shared SDL bridge
  maps editing and commit independently, starts/stops native text input on
  actual editable/window focus, updates logical candidate rectangle only
  when it changes, clears native composition or stops/restarts on failure.
  Escape, Enter, raw completion/history/toggle and combined key/text cannot
  bypass composing field authority. The first outside-click gesture clears
  preview and consumes its release; second click acts normally.
- Actual SDL Viewer conversion/search/package tests, console preview and
  explicit commit/submit (1280×800), real menu seed/connection and refusal,
  legacy quantity dialog (960×540) with Enter/first Confirm suppression,
  actual commit/Escape cancellation and unchanged ledger. Quantity fixture
  proves input isolation, not a successful physical-grid transfer UI;
  native inventory tests remain separate. Screenshots visually checked
  selection/underline; no visual redesign or native OS IME claim.
- Final Linux Werror incremental41 targets, exact CPU274/274 (47.09s),
  GL52/52 (187.98s), nested relocated SDK13/13, checked UI ASan/UBSan13/13
  (1.40s), actual client ASan/UBSan3/3 (console, quantity, seed;
  LSan disabled). River1411 ticks/9 draws/48556 triangles,
  0/614400 different RGB pixels against V296 (3 against known alternate,
  max78). No owner GPU, native OS IME, Windows/macOS or WAN validation.
  Full shaping/bidi/graphemes and broader UI/UX remain open.

### 28 декабря — V296: opt-in UI preedit and logical IME caret

- Real V295 SDL editing event was ignored by the shared demo/Viewer
  adapter while committed UTF-8 input worked. Native OS UI may still
  handle composition by default; this change adds engine-rendered preview.
- Shared bounded router-owned composition buffer, explicit opt-in
  `UiConfig/UiTreeConfig.max_preedit_bytes`, no per-field/component
  allocation. Strict UTF-8 scalar offset mapping, reject malformed or
  oversized preedit without truncation. Selected committed bytes are
  replaced only visually; editing preview cannot mutate caller text,
  history or submit. Real commit uses the existing reducer/history.
  Escape first cancels composition; editing/activation keys while
  composing do not modify committed text. Focus changes centrally clear
  retained composition, explicit cancel covers focus loss. Immediate and
  retained both use the same painter and logical clipped caret area.
  Independent prefix/preedit/suffix runs retain native kerning within runs;
  full shaping, bidi and graphemes remain separate capabilities.
- SDL adapter translates editing events and candidate area into logical
  window coordinates; only the real UI demo opts into the native
  composition hint (native candidates still provided by OS). Actual
  synthetic SDL editing/commit/cancel/undo/Enter-guard events and GL preview
  at 1120×700 dark / 720×560 light, visual review selected Cyrillic preedit
  and underline; explicit DejaVuSerifCondensed fixture with 125 native
  kerning pairs produces caret314,377. SDL candidate rectangle/caret
  round-trip tested; native OS IME itself not tested. No claim that all
  game/Viewer consumers already opt in.
- Standalone Werror UI28/28, actual SDL/Mesa UI demo9/9 (7.11s), checked
  ASan/UBSan UI13/13 (1.36s), LSan disabled. Root CPU274/274 (47.37s)
  incl procedural_style/module_boundaries and relocated SDK13/13.
  Root software GL46/46 (162.82s). Veinbash river1411 ticks/9 draws/
  48556 triangles, same known V294 primary RGB variant (3/614400 pixels
  vs V295 alternate, max78; no new image variant). Owner GPU, native
  Windows/macOS, native IME and full game-scale tests remain open.
  Appended C++ config/input fields require recompiling consumers.
- Next: safely opt in Viewer and Veinbash immediate console + retained
  menu/inventory routes; preserve raw keyboard authority and actually
  validate no unintended console submission, transfers or gameplay actions.

### 28 декабря — V295: compact rare sparse index

- Native V294 allocated a directory plus 4KiB page for the first
  member of each sparse component, even if a type never became populated
  beyond a handful of handles. Actual 100000 entities/4096 independent
  sparse uint32 types with widely separated members per type: additional
  bytes for 1/2/3/4 members 20,008,064/36,795,008/53,631,104/70,370,304.
- V295 uses the existing dense handles for at most four live rows
  (32 B of handles), shared exact index lookup between native access and
  borrowed view, no new pool/view/per-entity fields or duplicate index.
  First fifth member or explicit nonempty index-range reservation stages
  every existing row in the ordinary paged sparse index before publication.
  Dense reserve alone does not promote. Paged capacity stays allocated
  on removal. Atomic explicit range reserve (including existing rows
  outside the range), ordinary preflight version and retained-capacity
  semantics, tags, generation reuse and swap removal verified.
- Same actual native test: 49,152/98,304/196,608/196,608 additional B,
  exact world base 2,426,184 B, value digests and 56 B read view unchanged.
  Four-member incremental storage reduces 99.72%; 272.8x–407.1x lower
  additional memory across the four tested populations (requested ECS
  bytes, not RSS). Eight AB/BA old/final process pairs each pinned CPU2/4,
  exact native get/membership and borrowed views. CPU2 rare1 2.304→1.457ms,
  rare4 3.962→1.736ms; CPU4 2.355→1.458ms and 3.984→1.741ms.
  Dense 100k actual sparse query/get/read-view memory 4,788,580 B unchanged.
  Dense native +1.68–1.99%, view +2.79–2.90%, query +1.04–4.02% p50;
  honest tradeoff, not universal speedup. Out-of-line small scan rejected
  after worse dense and rare timings; final inline bounded scan retained.
- Real tests include required-component and bulk spawn promotion, exact
  read view parity, swap-removal and stale generations, partial last page,
  no allocation in an already reserved range; deterministic 6/7/3
  allocation failures for ordinary add/new-range/existing-range with retry
  (16 total). Full root Werror incremental779, CPU273/273 (44.43s),
  SDL/Mesa GL44/44 (145.53s), relocated SDK13/13, standalone Release15/15,
  checked ECS/deps ASan/UBSan13/13 (6.00s), game navigation/movement/
  world/save/schema/map6/6 (8.18s), LSan disabled. River1411 ticks/9 draws/
  48556 triangles and exact previous alternate RGB frame, 0 pixels
  against alternate or 3 against primary (V294 establishes both variants).
  No new render difference observed. No owner GPU/native OS tests.
- C++ view layout unchanged; inline header consumers must recompile with
  the new static ECS library. ECSDB wire/ABI unaffected. No full RTS FPS or
  leak-free claim. The wider ECS/physics/core/game roadmap remains open.

### 28 декабря — V294: ordered archetype membership, native profiles

- Actual table predicates previously searched each required/excluded ID
  independently and repeatedly inspected registry metadata. Short queries
  now reuse adjacent sorted dense matches (no redundant metadata lookup);
  wide queries use adaptive ordered intersection while small lists retain
  native lookup. Missing required sparse IDs are ignored by table
  membership only; generation/actual sparse matching remains authoritative.
  Exclusions compare actual table IDs. The wide path stays out of the
  hot short-query instruction body; measured technical crossover, not a
  content-specific rule. Derived dense predicate flags occupy one existing
  padding byte (all previous field offsets, cursor88B/batch48B unchanged).
  Pure sparse queries skip table matching entirely; ordered merges avoid
  scanning the impossible suffix. No added world/per-entity storage,
  allocation, batch ordering changes or signature width limit.
- Actual independent native ECS: 100000 entities, 1025 archetypes, 4096
  registered components, wide256 and small16 common dense tags, actual
  interleaved sparse memberships, two CPU cores separately pinned;
  16 same-binary AB/BA old/final observations per shape. Counts, ordered
  row digest, batch counts, world allocated bytes and cursor88B exact.
  Wide mixed query 51.490→10.923ms /
  51.334→10.962ms; dense257
  2.139→0.479ms / 2.129→0.478ms;
  excluded128 1.941→0.182ms /
  1.813→0.176ms. Small common/mixed cases and misses
  reported individually in docs/ecs.md; far small terms show modest
  regression. A separate actual 100k world with 4096 interleaved sparse
  driver rows exposed a severe regression in the rejected initial hybrid
  for sparse-only exclusions. Final dense-flag/suffix correction:
  pure sparse required1/excluded32 0.120→0.015ms /
  0.130→0.016ms, required2..64 also improved. This is native
  query throughput, not complete 100k RTS FPS.
- Native regression: 96 populated archetypes plus actual empty table,
  interleaved dense/sparse IDs, wide/mixed/fallback and no-term queries,
  independent exact membership and order, checked access and staleness.
  Root CPU273/273 (44.93s), real SDL/Mesa GL44/44 (136.70s),
  installed SDK13/13, procedural_style/module_boundaries PASS.
  Standalone ECS/deps ASan/UBSan13/13 (6.01s) and actual
  headless game navigation/movement/world/save/schema/map6/6
  (7.85s), LSan disabled. River 1411 ticks/9 draws/48556 triangles,
  same two preexisting frame variants (0 or 3/614400 differing pixels, max78). Actual V293 query re-linked into the same client:
  six legacy vs five final samples have the same two RGB hashes, exact
  metrics. The small render nondeterminism predates this ECS change.
  No owner GPU or native Windows/macOS run.
- Broader 100k active physics/AI and other core/game roadmap items remain
  open; no blanket game scale/performance or full release claim.

### 28 декабря — V293: immutable lease shutdown and native worker join

- Reproduced actual V292 error: destroying a server with a live immutable
  lease returned ASSET_OK (no access to the consumed pointer). V293
  refuses ASSET_BUSY before stopping workers or releasing any storage.
  A derived owner-local count of slots with at least one pin is maintained
  only at first/last pin transitions, including group rollback. No scan or
  extra per-asset allocation: native x64 AssetServer416, Slot40,
  Metadata48, Work72 bytes all unchanged vs pinned old header.
- Terminal owner-only asset_server_quiesce idempotently joins workers
  without publishing pending staging. Reclaims abandoned work immediately,
  retires entries already released, and preserves live resident values and
  revisions. Canceled first loads become FAILED; canceled reloads keep
  READY with appended ASSET_CANCELLED diagnostic. Ordinary release can
  therefore run the old resident destructor before its dependencies are
  unpinned. New work/references rejected; read/info/release/unpin and final
  destruction remain possible. Foreign/reentrant rejection preserved.
- Actual Veinbash client/server shutdown now joins before releasing the
  Content/schema leases even on canceled startup. Removed obsolete
  metadata-only discard-after-destroy API and its caller wrapper;
  normal release after quiesce is authoritative. Actual delayed canceled
  decoder fixture validates a live immutable schema while owner joins,
  normal release and final destroy; no dangling bundle discard.
- Native API test covers busy no-side-effect refusal, duplicate pins,
  rollback (including limit), stopped admission, canceled initial and
  ready-reload staging, ordinary destruction and exact release, callback
  refusal. Actual focused tests2/2
  (0.05s), root CPU272/272 (44.86s), real SDL/Mesa GL44/44
  (142.23s), installed SDK13/13 including terminal lease lifecycle,
  procedural_style/module_boundaries PASS. Standalone Level/dependencies
  ASan/UBSan41/41 (6.65s) and headless session schema/V3 save/
  dedicated/TLS admission4/4 (5.84s), LSan disabled.
  Native focused pin/worker-join TSan2/2 (0.09s).
  Actual river 1411 ticks/9 draws/48556 triangles, 0/614400 differing RGB pixels, maximum per-channel difference 0 vs V292.
- No new owner binaries, native OS or game-scale FPS claim. Broader
  AssetServer dependency/hot reload features and final audit remain open.

### 28 декабря — V292: native opened-file metadata boundary

- Actual eight already-open readers (AssetServer worker, shader source,
  PCM, vngpck, SchemaFile, Level, match save and admission credential
  file reads) now consume one portable FileMetadata value rather than
  retaining native stat records. Shared comparisons keep identity separate
  from size/write/change time. POSIX compatibility helpers preserve
  native type/mode and path checks outside this boundary; no changes to
  opening, rooted traversal, publication, permissions or error policy.
  Linux one fstat with exact seconds/nanoseconds, macOS native timespec
  member selection (not native-runtime validated).
- Windows implementation borrows a real HANDLE; full 128-bit file ID and
  volume from FileIdInfo, exact native 100ns LastWriteTime and ChangeTime
  from FileBasicInfo, logical size from FileStandardInfo. No path string,
  creation-time substitute or coarse fallback. Unsupported queries return
  failure, native error retained; output unchanged. Multiple queries
  are not atomic and underlying FS precision still applies. Independent
  native fixture cross-compiled with pinned GCC14 MinGW (PE x64 subsystem
  6.2, actual Win32 imports); native Windows/macOS execution unverified.
- Linux native observation duplicate handle vs distinct equal-size file,
  exact native field oracle, high identity half, one-nanosecond mtime
  difference, change timestamp, size, malformed descriptor/output
  preservation; same policy for existing native stat callers. Actual
  installed/re-located SDK exercises file observation too.
- Native x64 stat144→compact64 B; actual one-entry mounted vngpck metadata
  223→143 B (−80 B), byte-identical pack and payload. Eight paired
  100k observations of a real open fd, AB/BA median 17.594→18.107ms (+2.92%); a
  microbenchmark, not a game/runtime acceleration claim.
- Root cold Werror build plus incremental final rebuild, CPU272/272
  (55.56s), actual SDL/Mesa GL44/44 (199.38s), nested SDK13/13,
  procedural_style/module_boundaries PASS. Standalone Level/dependencies
  ASan/UBSan41/41 (7.49s) and actual headless V3 save/dedicated
  TLS admission3/3 (5.72s), LSan disabled. River
  1411 ticks/9 draws/48556 triangles and 0/614400 differing RGB pixels, maximum per-channel difference 0 vs V291.
- Whole Windows/macOS filesystem backend, positioned I/O and native
  runtime remain open; no owner build/GPU, no release claim.

### 28 декабря — V291: authored schema file responsibility separated

- Audit: schema.cpp combined native descriptor/property/wire operations
  with cold authored file/AssetServer ownership, TSV parser, file IO,
  and schema file budget/lifetime. Split 936-line implementation into
  schema.cpp 505, schema_file.cpp 382 and private schema_detail.hpp 83
  lines. File-specific align/lifetime/limits/comparison stay with parser.
  Native/wire/file use the same private exact width/key/decimal primitives,
  not duplicate descriptor validation. Inline helpers have internal
  linkage, no public header or native/wire API changes.
- Before/after native Release object check: exact set26 strong public
  function symbols from the pre-split V290 source to the new pair;
  no externally linked private schema helpers. Explicit own CMake source,
  installed SDK public headers unchanged. Compile/link verification does
  not claim arbitrary binary compatibility beyond the unchanged tested API.
- Actual independent direct-path, bounded heap decode, rooted AssetServer,
  memory AssetServer and mounted vngpck after original source deletion:
  descriptor key/label/type/order/offset/size/alignment/storage/version,
  signature and 40 canonical default bytes all exact. AssetServer payload
  zero after release, common parser/default validator still authoritative.
  Existing required-edge v2/pinned bundle/parallel world registration,
  malformed input, lifetime, wire and game save regressions pass.
- Final Werror incremental201 steps, root CPU allowlist272/272
  (45.18s), real SDL/Mesa GL44/44 (163.26s), nested SDK13/13,
  procedural_style/module_boundaries PASS. Additional focused authored
  parser/registry/save9/9 (1.07s); standalone Schema
  + dependencies ASan/UBSan36/36 (6.79s), LSan disabled.
  Actual river 1411 ticks/9 draws/48556 triangles, scratch1027776B/
  asset payload904144B; 0/614400 differing RGB pixels, maximum per-channel difference 0 vs V290. No owner GPU
  or native Windows/macOS test, no speedup or release claim.
- Remaining native filesystem portability now has a more explicit file
  boundary. Other core/game goals and full final review remain open;
  stable user binaries untouched.

### 28 декабря — V290: shared deterministic integer finalizer and catalog order

- Audit: nine identical SplitMix64 output permutations in AssetServer,
  ECS table, scene hierarchy, UI tree, physics mesh cache, actor appearance,
  anatomy, weather and world identity replaced by one constexpr algorithm
  primitive. Distinct input accumulation/encoding, collider margin input
  coefficient, generation/index masks, RNG advance, appearance/weighted
  sample semantics stay in the original owners. No crypto/security or
  wire hash change, no new state. ECS and scene name algorithm as a
  direct private dependency independently; Release ECS archive has no
  out-of-line new mixer/threading calls.
- Independent Python integer oracle: 10 fixed vectors plus 1,000,000
  values, explicit modulo 2^64 and canonical little-endian digest
  f07cf2a785f774fb. Native Release and installed SDK check same digest;
  optimized legacy/new leaf instruction bodies identical in separate
  controlled codegen fixture (no performance speedup claimed).
  Existing environment, recruitment, anatomy, seeded map and save
  regressions exercise actual callers; no alteration to authored seeds.
- AssetCatalog removes its local heapsort, uses common allocation-free
  algorithm with same bytewise strcmp ordering; zero-count/ordered behavior
  preserved. Native 1024 permuted actual filesystem keys independently
  checked exact complete order in addition to prior catalog regressions.
  No catalog latency/whole-game FPS claim.
- Fresh isolated verified dependencies, cold Werror1186 steps,
  CPU allowlist272/272 (57.22s) and actual SDL/Mesa GL44/44
  (199.76s), procedural_style/module_boundaries PASS. Additional
  installed relocated SDK13/13 (new native mixer fixture), actual
  deterministic targeted tests; standalone scene+dependencies
  ASan/UBSan37/37 (6.61s), LSan disabled. Veinbash river reference
  1411 ticks/9 draws/48556 triangles, scratch1027776B/payload904144B,
  0/614400 differing RGB pixels vs V289. No owner GPU, native OS or
  release-level performance claim. Stable binaries untouched.
- Remaining audit: isolate cold authored schema file/AssetServer parser
  ownership from the combined validation/codec translation unit;
  other larger architectural and roadmap directions remain open.

### 28 декабря — V289: parent-grouped ECS UI ordering

- Audit: tree.cpp still had a private heap sort comparing unrelated parents
  and their children. Preserve earlier fast path for already ordered rows.
  Otherwise count/prefix/fill actual parent groups in existing paint scratch
  with temporary paint-group counts/cursors, sort only root/sibling ranges
  by (authored order, entity index) via algorithm::heap_sort. Consume
  that index stream to link children and run the same preorder/layout.
  No new allocations/fields/per-node bytes; popup paint grouping owns the
  same scratch later. No change to layout or widget semantics.
- Independent native reference sorts compact authored test records,
  verifies every computed rect and emitted vertex position/tint in exact
  sibling order, actual pointer hit; separately swaps overlapping roots'
  authored order and tests topmost hit. Mixed archetypes and authored
  ties, grouped/flat/ordered rows, exact paint digest and memory.
- Four final alternating AB/BA process pairs, 51 process-CPU-time samples
  with 5 warmups each, full actual ECS UI layout (not a sort-only microbench):
  ordered10k p50/p95 3.686/4.651→3.711/4.697ms (roughly neutral);
  shuffled flat10k 6.569/7.792→6.406/7.381ms;
  128 parents/10240 children 6.222/8.117→5.139/6.219ms (−17.4% p50);
  2048 parents/10240 children 6.809/9.618→5.174/6.321ms (−24.0% p50).
  Earlier three alternating pairs corroborate grouped gain; noisy ordered
  tails, not a blanket speedup. Test digests respectively
  5588cfaee33f0df9 / 1c8ca9a0c3ac7e81 / 6a20deba3cbb98d7 /
  9b408713fcb8484f. Scratch3972448/3972448/4113376/4850656B unchanged,
  ECS allocation3533316/4174388/4303588/4971268B unchanged; no game FPS claim.
- Final Werror incremental25 steps, CPU allowlist271/271 (45.63s),
  real SDL/Mesa GL44/44 (147.40s), nested SDK12/12,
  procedural_style/module_boundaries PASS. Standalone UI ASan/UBSan
  13/13 (1.51s), LSan disabled. Actual Veinbash river reference:
  1411 ticks/9 draws/48556 triangles, scratch1027776B/payload904144B,
  0/614400 differing RGB pixels, maximum per-channel difference 0 vs V288. No art or owner GPU acceptance claim.
  Original stable binaries untouched; editor remains deferred.

### 28 декабря — V288: typed shader source ownership and transactional GL reload

- Targeted P2 follow-up from the user-named Astra audit and
  [architecture audit](docs/architecture-audit-2026-12-23.md): Graphics
  still independently opened/read/allocated shader files. Now the shared
  assets module owns exact, NUL-free nonempty shader source validation,
  rooted disk/packed/memory requests, configured source/arena limits and
  one resident source payload. The historical chosen-path shader API
  delegates to shared regular-file admission, exact descriptor transfers
  and metadata comparison; its existing per-file budget remains explicit.
  Distinct owning ShaderSourceFile vs borrowed ShaderSource prevents
  mixing file-buffer and resident lifetime APIs.
- Split compile/link/destroy into shader.cpp; graphics.cpp 619→458 lines.
  String, chosen-path and typed-source programs share one sequential
  stage lifecycle and cleanup. Internal generated shader strings retained.
  New ShaderAssetProgram stores only GL executable + source handles/
  revisions, not borrowed pointers; owning context and caller's retained
  handles required. Both requested stages must settle successfully.
  Pending, wrong type, stale/foreign source or failed reload, compilation
  and linking leave the old executable and revisions unchanged. Changed
  successful pair builds then replaces; unchanged pair does not call GL
  or recompile. No automatic file watcher or uniform rebinding claim.
- Native assets fixture verifies identical file/memory/pack bytes,
  independent mounted bytes after source deletion, exact source budget,
  one-byte-less measured payload limit, empty/NUL rejection, shared
  typed identity, references, failed reload preservation and zero payload
  after release. Actual GL disk/pack rendered red→green→blue→red; failed
  decode of one stage alongside successful reload of the other, bad
  syntax/link, wrong tag and stale/cross-server handle all preserved
  previous output. Linked stages detached, replaced programs destroyed;
  10,000 no-op revision updates in one Release GL fixture 0.300450ms
  (no baseline FPS claim), same GL id, 316B AssetServer payload and 1344B
  metadata, unchanged publications. Debug sanitizers also executed it.
- Final Werror root incremental239 steps, CPU allowlist270/270 (46.49s),
  nested SDK12/12 including installed typed shader source and native GL;
  actual SDL/Mesa GL44/44 (144.10s), procedural_style/module_boundaries
  PASS. Independent assets Debug ASan/UBSan19/19 (0.61s), graphics actual
  GL2/2 (0.42s); LSan disabled, not leak-free assertion. Dedicated linked
  program has no dynamic GL/SDL/audio dependency. Real Veinbash river:
  1411 ticks, 9 draws, 48556 triangles, 1027776B scratch, 904144B asset
  payload, 0/614400 differing RGB pixels vs V287. No owner GPU test or
  game graphics acceptance claim; stable user binaries untouched.
- Remaining: full AssetServer portability/dependency graph/watcher,
  authored shader integration for application-defined material pipeline,
  UI and gameplay review; V288 is one concrete audit closure, not the
  full final review. Editor remains deferred.

### 28 декабря — V287: optional bounded tiled PBR point lights

- Реальный GL3.3 preflight: Mesa llvmpipe texture-buffer capacity
  134217728 texels, fragment32/combined192 texture units; actual
  RGBA32F point records + RG32UI ranges + R32UI indices, pixel64/0/0
  и64/128/0. Новый opt-in tiled program (old zero/linear API retained),
  explicit source/tile/index budgets and driver limits, CPU scratch
  and GPU stores allocate once; no per-frame heap/GL allocation.
  Actual program capacity2049 exceeds uniform-only cap2048;
  this verifies resource capacity, not 2049 rendered lights.
- Conservative world sphere clip interval, double support + binary32
  pad, positive-W division; eye-plane fallback all tiles. Actual viewport
  x/y/partial edge tiles, packed ranges stable prefix/fill in source
  order. All-source tiles implicit ascending index (no payload/fetch);
  fullscreen sources counted once, entirely implicit lists skip second
  projection. Overflow rejects before mesh draw, no truncation.
  One packed upload per ECS world pass; direct nonempty uses linear,
  empty direct/explicit previews reset. Native CPU25,132 visible
  sphere sample differential, no false-negative, stable order and capacity.
- Actual GL linear vs tiled RGBA byte-exact: orthographic spread,
  perspective, positive/negative offset, eye-plane crossing, directional
  shadow independence, transparent PBR and posed skin. Actual unclamped
  RGBA16F sample45.656250/11.429688/2.296875 matches. All-overlap
  frame3d6f00315cf24a15 exact. 64 sources/256 tiles: sparse900 stored
  references vs full16384; all overlap packed indices0, even one-index
  budget actual render. Missing scratch/overflow rejects before draw.
- Three serialized process pairs,31 alternating native draw+glFinish
  samples/mode, 256×256 one actual PBR plane; software Mesa p50/p95
  spread6.349131/9.832734→2.375329/3.115214ms, all-overlap
  21.262330/23.971763→24.882860/26.828263ms (17% p50 regression,
  still no per-tile index payload). Optional mode, no automatic speedup
  claim. CPU scratch fixture3120→70776B for explicit64 sources/256 tiles/
  16384 max packed indices; actual GPU tile buffers69,632B reserved.
  No extra per-entity storage; legacy fixed pointer/stats fields.
  Not 100k simultaneously shaded lights, owner GPU, game FPS or art claim.
  Portable SDL performance-counter recheck (same actual draw code, 3
  additional paired processes): spread5.996320/6.455466→2.314770/2.573753ms,
  overlap21.419923/23.716748→24.814787/28.422419ms. Same tradeoff.
- Root Release Werror incremental155 steps, CPU269/269 (54.49s),
  real SDL/Mesa GL42/42 (188.25s), nested relocated SDK12/12,
  procedural_style/module_boundaries pass. Portable benchmark-clock
  fixture rebuild and targeted CPU/GL2/2 (0.50s) rechecked, production
  code unchanged. Standalone renderer3d Debug ASan/UBSan CPU12/12
  (14.89s) + actual GL11/11 (11.26s); LSan disabled. Native Veinbash
  river1411ticks/9 draws/48556 triangles, payload904144B, scratch
  1027760→1027776B (+16B fixed fields, no per-entity), native image
  3/614400 differing RGB pixels vs V286. No new game content and
  no owner GPU/binary changes.
- [API contract](docs/scene.md#optional-tiled-point-light-lists-v287)
  and [validation](docs/validation.md#v287--bounded-tiled-point-light-lists).
  Next: return to remaining concrete core architecture review findings
  and broader roadmap quality; editor deferred.

### 28 декабря — V286: portable authored PointLight

- Native renderer3d optional sparse `point_light_schema()`, owning stable
  schema of five f32 properties (`intensity.r/g/b`, `range`, `source_radius`),
  no raw native handles, position only in shared scene Transform. Component
  PointLight moved to point_light.hpp (layout unchanged, 20B on x86-64),
  shared pure source invariant point_light_valid / point_source_valid used
  for schema, pack and actual native renderer (no second validation authority).
  Nonfinite/negative/invalid radius/range/peak reject. No valid implicit zero
  default; zero intensity is explicitly allowed with valid radius/range.
  Native registration retains required scene Transform; bind descriptor
  to exact world-local ID rather than register duplicate storage.
- Actual LuaJIT2.1.1737090214: same 20B component, complete canonical
  entity84B, native IDs8/9 in two independent worlds, byte-exact
  encode/decode/spawn/re-encode; Transform identity/global/parent closure.
  Missing/invalid radius, range, negative, NaN, wrong type, unknown position,
  subnormal values reject Lua; wrong native binding rejected, every
  truncated wire length rejected. Mutated canonical binary range/radius
  invariant rejects decoder; invalid direct native write preserves bytes;
  staged field edit invalid rejects encode/spawn and output handle preserved,
  repair succeeds without ghost rows. Omitted component doesn't create a light.
- Actual 128×128 SDL/OpenGL example: unbound Lua authored catalog → canonical
  ECSDB bytes → actual bound draft/spawn, typed AssetServer mesh/PBR, explicit
  two-source budget, actual orthographic cameras/global transform. Warm/cold
  frame left123/34/6 right8/63/123, hide warm left3/3/3 right unchanged,
  move cold left8/63/123 right3/3/3. Actual brighter authored HDR
  RGBA16F left2.701172/.683105/.077759, not clamped; optional native PPM
  captures checked. This is a controlled fixture, not production
  graphics/automatic Veinbash lighting or network authorization.
- Same actual source extraction benchmark at 100k sparse points one
  visible/no meshes, three serialized interleaved pairs61 frames each:
  V285 p50/p95 2.899689/4.384630→2.701368/3.265365ms. ECS16,404,740B
  and renderer scratch1,184B exact; native validation shared, no new
  retained allocation. Modest difference, no universal speedup or
  100k simultaneously shaded lights/FPS claim.
- Final root Werror incremental152 + final2 steps (only integration
  fixture expanded), CPU268/268 (45.57s), real SDL/Mesa GL41/41
  (140.95s), nested relocated SDK12/12, procedural_style/module_boundaries
  pass. Standalone renderer3d Debug ASan/UBSan CPU11/11 (14.38s)
  and real GL10/10 (2.82s); independent examples/renderer3d Debug
  ASan/UBSan actual Lua/GL2/2 (0.23s); LSan disabled. Native Veinbash
  river1411ticks/9 draws/48556 triangles, scratch1027760B/payload904144B,
  final 960×640 image0/614400 differing RGB pixels vs V285. No owner GPU
  or native Windows/macOS claim; no stable binary changes.
- [API contract](docs/scene.md#portable-authored-point-lights-v286) and
  [validation](docs/validation.md#v286--authored-point-light-schema-and-portable-scene).
  Next: optional tiled local light lists for bounded per-fragment work,
  real GL texture-buffer capability preflight. Editor deferred.

### 28 декабря — V285: bounded ECS PBR point lights

- Реальный baseline SDL/Mesa GL3.3/llvmpipe64×64: no-light RGB0/0/0
  digest6927fac75e74a325; directional68/39/20 digest77fd67cdecb4c92d.
  Новый optional native shader budget (нулевой по умолчанию), driver uniform
  limit + actual link, 2 vec4/light. PointLight sparse ECS runtime component
  с required Transform; позиция из GlobalTransform, world range/radius,
  linear RGB intensity. Unshadowed softened inverse-square range fade,
  shared GGX/Smith/Schlick, directional shadows only sun. Общая валидация
  finite/negative/range/radius/peak, dedicated point_light.cpp/hpp; snapshot
  списка один раз на world pass, без per-frame heap, per-object light upload
  или второго состояния камеры/сущности. Explicit capacity overflow
  (GPU или scratch) rejects before any mesh draw; previews explicitly reset
  zero, direct validates before upload. Legacy no-light shader omits branch
  and skips extraction. No portable schema, spot/point shadows, clustered
  selection, actual Veinbash torches or owner GPU acceptance yet.
- Actual SDL/Mesa GL: default and positive-capacity empty program black
  and directional frame byte digests exact; near red154/0/0, far31/0/0,
  outside black, two colored lights154/0/116. Actual shadow-depth target
  blocked directional green while red-only frame exact; alpha .5 red77
  vs154, depth/blend state restored; RGBA16F actual HDR value2.414062.
  Animated skinned mesh point frame exact rigid translated reference
  9b80eb378f25bafd (0 differing bytes). ECS orthographic, visible/cull,
  outside-origin overlapping sphere, actual parent move/visibility,
  hidden-invalid behavior, visible invalid and both budgets fail before
  draws, despawn/reset/preview no stale lights; data test invalid radii,
  intensity, NaN and overflow preserves packed output.
- Culling refinement preserves exact native frames/counters and moves valid
  off-frustum rejection before ancestor visibility lookup. Five serialized
  AB/BA process pairs, 61 render_pass samples, actual sparse PointLight+scene
  world, one visible source, no meshes (extraction + uniform bind only).
  At 100k actual sources p50/p95 6.160862/7.036893→2.698521/2.970481ms;
  10k .604651/.644036→.261369/.303087ms; 100 .006533/.006633→.003287/.003346.
  ECS16,404,740B and renderer scratch1,184B exact vs trial (4 packed lights
  128B); no retained extra allocation. Shader disabled ~.0007ms independent
  of source count. This is query/collection cost, not 100k simultaneously
  shaded lights or complete game FPS.
- Initial root GPU regression обнаружил семь Viewer smoke failures: скопированная
  ёмкость ECS8 не оставляла места пятому renderer component. Viewer теперь
  использует scene_component_count + runtime_component_count, test limit
  вычисляется из тех же деклараций, no hidden extra reservation.
- Final actual three additional 100k extraction runs 2.785395/3.250786ms
  median p50/p95; one run p95 6.287533ms, so tail not universally bounded.
  Real one full-screen RGBA16F plane with draw+glFinish, cloud software GL
  256×256 medians p50/p95 ms: capacity0 1.012/1.606; enabled0
  1.072/2.118, one1.423/2.186, four2.369/3.806, 16 6.273/9.576,
  32 11.252/17.838. Shader fragment cost grows with visible local lights;
  budget not chosen for owner GPU, clustered selection still open.
- Final root cold Werror1088 + final42 шагов, CPU267/267 (44.77s),
  actual GL40/40 (148.61s, all seven repaired Viewer tests pass),
  SDK inner12/12 (new public header present in relocated install).
  Standalone Debug ASan/UBSan11/11 CPU (14.53s) +10/10 real SDL/Mesa GL
  (5.52s), LSan disabled. CPU preset includes point_light_data test; actual
  procedural_style/module_boundaries pass. Native game river1411ticks,
  9 draws/48556 triangles/payload904144B unchanged; render scratch
  1027736→1027760B (+24B fixed descriptor/stats, not per entity); actual
  960×640 image compared to V284: 3/614400 RGB pixels differ, art unchanged.
  No owner GPU, native Windows/macOS or game FPS claim.
- [API contract](docs/scene.md#optional-bounded-pbr-point-sources-v285) and
  [measurements](docs/validation.md#v285--bounded-ecs-pbr-point-sources).
  Next: portable authored PointLight via shared ECSDB schema + example,
  then further measured renderer/core work. Editor deferred.


### 28 декабря — V284: bounded multiline retained text и tooltip

- Реальный native preflight60×80: старая tooltip из16 glyphs отправляла
 9 в одну строку (panel y18..34), хотя место по высоте есть. Shared
  WrappedMetrics/WrapBudget на ui_wrap_text_line, без второй UTF-8/kerning
  реализации. Tooltip измеряет и рисует те же bounded lines, one-line
  повторно использует измеренный prefix. Граница ширины/высоты из viewport
  и theme padding/border, опциональный authored max_width для компактного
  hint; zero viewport default, nonnegative finite. Tooltip16/16 в две
  строки y21/31, panel y18..44. При высоте25 — 8 glyphs одной полной
  строки; скрытый хвост не обходится. Никаких heap allocation на строку;
  Tooltip native48B→48B (использует прежнее padding).
- Optional retained TextLayout.wrap_words, mutually exclusive с прежним
  ellipsize. Actual resolved content-box clip, per-line left/center/right,
  vertical center видимых полных строк. CR/LF/CRLF, final blank line,
  scalar-safe split overlong word, overwide glyph clipped/consumes scalar,
  zero width/tiny height no glyph, Cyrillic and malformed fallback, actual
  kerning line reset. Invalid finite input scaled line overflow/underflow,
  negative tooltip width, conflicting wrap/ellipsis properly reject.
  TextLayout sparse3→4B x86-64, C++ users rebuild; no intrinsic auto-height,
  last-line ellipsis, bidi, shaping, multiline editing or IME claim.
- Actual SDL/Mesa GL720×560 retained label57 glyphs and tooltip139,
  both verified glyph streams, viewport-constrained authored360px tooltip,
  dark/light + native kerning (130 pairs). Existing selective ellipsize
  in narrow central labels removes sibling overlap; some captions still
  abbreviate; not responsive UI redesign. Normal1120×700 closed capture
  exact0/784000 RGB pixels vs V283, 7992 vertices; opt-in scissor commands
  12→30 (all-label65 command trial rejected). No art or owner GPU changes.
- 7 serialized interleaved native CPU pairs on CPUs0,1. Actual passive
  tooltip draw p50/p95 ms: 4B .000762/.000792→.000821/.000832 exact 4 glyphs,
  hash e5ce11c0e16ca2a8; 4095B .180658/.298590→.001102/.001172;
  1048575B49.831294/54.938789→.001092/.001252. Long workload intentionally
  9 clipped glyphs→8 full-word glyphs under one-line height; this is bounded
  text work, not general FPS or equal long pixels. UI reserve135344B exact.
  Actual 10k ordinary retained labels240000 vertices/one command hash
  9265ef21936aea7f exact; layout4.553889/5.672213→4.538760/7.167854,
  draw3.960537/5.778051→3.849089/5.677182ms. Layout tail regression measured,
  p50 effectively unchanged; exact tree3972064B, ECS3958662→3968663B
  (+10001 B for sparse TextLayout stride, not every Node). No universal
  performance claim.
- Root Werror cold1158 steps + final2, CPU266/266 (55.59s), actual
  SDL/Mesa GL28/28 (183.35s), SDK inner12/12. Standalone UI Release12/12
  (0.15s), Debug ASan/UBSan12/12 (0.72s), LSan disabled, standalone
  real GL7/7 (5.86s). Actual game river1411ticks/9 draws/48556 triangles/
  payload904144B/scratch1027736B frame3/614400 RGB pixels difference;
  stable owner binaries and owner GPU untouched.
- [API contract](docs/ui_tree.md#bounded-multiline-text) and
  [measurements](docs/validation.md#v284--bounded-multiline-retained-text-and-tooltips).
  Next: configurable bounded unshadowed PBR point-light pass and ECS
  extraction (not yet implemented); actual Mesa preflight GL uniform
  budget and baseline directional image recorded. Editor deferred.

### 28 декабря — V283: ECS popup — привязка, flip, область прокрутки

- Actual V282 100×100 scrolling parent, 20px content, authored absolute
  popup y70 h80: closed and open added max_scroll=50; scrolling translated
  popup; closing retained extent. This is documented legacy behavior,
  not a breaking fix. New opt-in sparse Popup placement Below/Above,
  horizontal Start/Center/End and validated finite gap. Node computes
  authored sizes; direct parent's actual visible rectangle and inherited
  clip determine placement. Prefer side, flip when needed, largest side
  if neither fits; clip oversized content without resizing/portal.
  Anchored overlay only excludes its own parent scroll extent. No second
  position authority, no additional per-Node storage or hot allocation.
  Sparse native Popup12→20B x86-64; default aggregate initialization
  source-compatible, C++ clients rebuild for component ABI.
- Anchored unavailable/hidden/outside ancestor clip closes through shared
  popup lifecycle; prior focus restored if valid, nested popup closes,
  no invisible modal blocker. ComboBox disables trigger if anchored list
  can't be placed. Tab reveal only scrolls internal content, not outside
  the anchored boundary (where a scroll could flip placement); virtual-row
  rebound cancellation retained.
- Actual dedicated CPU fixture: legacy popup and ordinary absolute extent
  unchanged; preferred/flip, top/bottom/edges, oversized width/height,
  partially visible ancestor, scroll follow, outside anchor/resize close
  and reopen, nested click/Escape/focus restore, exact single draw/hit
  geometry, NaN gap and invalid offset/root placement, inner/outer
  Tab reveal ownership. No new layout scratch.
- Real ECS example ComboBox no handwritten popup offsets; uses actual
  option children for Auto height. Actual SDL/Mesa GL1120×700 anchor
  871,399,220,36 popup879,439,204,108 (below); 720×560 fixture anchor
  471,453,220,36 popup479,341,204,108 (above), complete visible list,
  actual relocated click selects High, keyboard opens/dismisses,
  focus restored. Existing default closed-frame geometry unchanged.
  Narrow example's old unrelated label overflow still needs improvement;
  no general responsive/game art redesign claim.
- Initial anchored implementation measured 10k ordinary-node layout
  p50/p95 3.524/3.944→3.635/5.157ms; discard unconditional checks.
  Validated sparse tree flag now selects templated positions pass once.
  Final seven alternating native pairs: layout3.557/4.069→3.541/4.068ms,
  draw1.684/1.916→1.730/2.091ms (small draw regression; no changed draw
  algorithm or speedup claim). Exact tree3,972,160B and ECS3,531,923B,
  60,000 vertices/one draw command every frame. Native tree_layout
  object text30,236→33,885B, +3,649B code for two position paths.
- Root cold Werror1156 build steps, final incremental36; CPU265/265
  (53.91s), SDL/Mesa GL26/26 (150.03s), SDK inner12/12. Standalone UI
  Release11/11 (0.14s), Debug ASan/UBSan11/11 (0.75s), LSan disabled;
  standalone actual UI GL5/5 (3.92s). Default closed UI1120×700
  screenshot 0/784000 RGB pixels changed relative to legacy authored.
  Actual game river1411ticks/9 draws/48556 triangles/payload904144B,
  scratch1027736B, frame3/614400 differing RGB pixels; no owner GPU
  tests/changes, stable binaries unchanged.
- [API contract](docs/ui_tree.md#parent-anchored-popup-placement) and
  [measurements](docs/validation.md#v283--anchored-retained-popup-placement-and-focus).
  Next: shared wrapped multiline tooltip/retained label geometry; real
  constrained tooltip clips 7 of16 source glyphs although more vertical
  space is available. Keep Editor deferred and broader UI roadmap open.

### 28 декабря — V282: групповые приказы Veinbash без повторной проверки выбранных строк

- В реальном actors_move_formation бинарный поиск полного generational
  handle выполнялся для каждой live row в claims loop и повторно при
  spatial overlap slot candidate. Теперь уже найденная принадлежность
  записывается в существующий accepted byte scratch на время команды,
  grid keys указывают тот же immutable snapshot row. Single-access
  path без этого cache, stale access check intact; plan_moves заново
  заполняет каждую строку. No extra retained allocation or authority.
- Copied selection canonical order preserved; skip qsort only if exact
  less_entity says already nondecreasing. First inversion falls back
  immediately to original full sort, duplicate and ownership checks
  unchanged. Exact priority/distance/lateral and slot ordering retained.
- Actual 100k native actors, 80k selected on occupied map, 20k outsiders,
  one separate pending reservation; 7 paired pinned process pairs.
  Membership-only sorted/reversed p50 67.786/70.819→64.842/62.219ms;
  independent sort admission with early break 70.198/69.975→62.455/63.209
  (no claim reverse sort itself became faster). Direct final pair
  84.989/78.798→62.101/64.563ms (−26.9%/−18.1%). Timing noisy;
  all exact digest46f423ff8debb736, ECS25,207,072B, command scratch
  14,600,472B, routes8,913,088B, spatial3,697,236B. Small 127 native
  mixed owner/unselected friend/enemy, pending claim, duplicate/stale/
  foreign handles; repeated group, 8 exact compared ticks; existing
  single access and actual narrow gap regression retained.
- Actual expanded 100k MatchRuntime two participants, 7 interleaved pairs
  per map, group issue simple123.321→117.193ms (−5.0%), dense205.806→181.475
  (−11.8%). Active p50/p95 simple29.195/42.800→29.554/41.898, dense
  42.653/133.975→43.069/123.081; first active ticks61.908→75.004 and
  135.587→157.022ms (regression). All 28 state and tracked bytes exact,
  no overall FPS or stable20Hz claim; this improves command issue only.
- Root Werror incremental79 steps, CPU264/264 (44.81s), actual
  SDL/Mesa GL23/23 (145.55s), SDK inner12/12. Standalone Veinbash
  checked ASan/UBSan movement+MatchRuntime2/2 (1.16s), both actual100k
  maps and mixed100k exact, LSan disabled (no leak-free claim).
  Actual river smoke1411 ticks/9 draws/48556 triangles, payload904144B,
  scratch1027736B, 960×640 image3/614400 differing RGB pixels;
  visually inspected, no intentional graphics or UI change, no owner GPU.
- [Detailed paired measurements and reproduction](docs/validation.md#v282--formation-membership-and-canonical-order).
  Next: retained UI popup layout ownership/anchoring and actual demo
  interaction; editor remains deferred, owner stable binaries unchanged.

### 28 декабря — V281: ECS — исключения пустых sparse-пулов и сбор акторов

- При query_begin ранее даже пустой excluded sparse pool включал
  фильтр по каждому archetype row. Теперь cached native predicates
  пропускают только действительно пустые sparse-пулы. Declared excluded
  lists целиком остаются в checked access/table match; structural version
  invalidates cursor on add/remove. >2 actual predicates fallback unchanged.
  No extra per-cursor/world bytes; native cursor88B. Sparse-driver mixed
  singleton table shape, optional columns и storage order preserved.
- Actual 100k native rows, 7 alternating pairs of20 scans:
  no excludes .031/.037→.031/.037ms p50/p95,
  one empty .436/.529→.031/.037,
  six empty .913/1.118→.033/.056; native rows/digest4999950000
  and world3616552B exact. Fresh/reserved/emptied sparse pool,
  populated predicate outside inline prefix, 3 actual fallback, scope
  denied even empty, stale add, singleton optional columns covered.
  Additional 5 paired 13-shape 100k populated queries all exact; p50
  variations ~−7% to +4%, one populated exclusion .624→.649ms,
  72/70 .581→.564, both fallback5.469→5.460. No universal speed claim.
- Реальный consumer: actor detail::collect использует declared Corpse
  sparse exclusion вместо вызова world_corpse на каждом actor row.
  Optional Health и прежнее hp<=0, unaddressed/addressed identity,
  canonical actor row order unchanged. Actual movement regression
  with empty/populated/emptied Corpse pool, positive-HP retained corpse
  retaining Motion/MoveOrder, unhealthy actor, healthless live actor;
  exact stationary retained/dead bodies; 2 living moved.
- Actual 100k MatchRuntime 2 participants, pinned CPUs0,1,7 alternating
  process pairs per map, 20 idle/20 fog-stable/20 active ticks:
  simple idle p50/p95 3.883/4.348→3.364/4.091ms,
  stable fog2.399/2.671→1.997/2.306, active32.860/47.437→32.520/43.259;
  dense idle4.816/5.357→4.031/4.312, stable fog3.169/3.936→2.650/2.905,
  active48.252/147.574→49.014/152.635. Group issue simple134.407→127.060,
  dense236.943→177.744ms, first active simple87.476→90.558,
  dense175.437→170.227. Exact movement/fog/stock/health/moved and
  tracked bytes all28 runs. Dense active median and p95 slightly regress;
  no general game FPS or stable20Hz claim.
- Root Werror371 steps CPU264/264 (47.76s), actual SDL/Mesa GL23/23
  (141.52s), SDK inner12/12. Standalone ECS Werror4/4,
  Debug checked ASan/UBSan4/4 (3.19s); native game sanitizer143 steps
  movement and MatchRuntime2/2 (1.22s) + both actual100k modes exact,
  leak detector disabled. Real Veinbash river fingerprint unchanged:
  1411 ticks, 9 meshes/9 draws/48556 triangles, scratch1,027,736B,
  payload904,144B. Actual960×640 frame3/614400 differing RGB pixels,
  visually inspected, no intentional art edit or owner GPU/build.
- [Measured workload](docs/validation.md#v281--empty-sparse-exclusions-and-actor-collection).
  Next: measure command-side repeated formation membership against real
  selected/unselected grid points and reuse existing phase scratch only
  if exact and beneficial. Stable owner binaries untouched.

### 28 декабря — V280: компактный заголовок блока AssetServer

- Удалено лишнее поле total size из ArenaBlock: фактически выделенный
  размер всегда sizeof(header)+capacity, проверен на overflow при
  allocation. Shared release loop вычисляет ровно тот же budget, без
  дублирования. Native x86-64 header32→24B; actual header alignment
  используется в старом расчёте padding, growth/fallback/over-alignment
  и ownership unchanged. Public API/format неизменны.
- Реальный отдельный regression: alignment 1/2/4/8/16/32/64/128/
  256/1024/4096, корректные native pointer и payload, каждое значение
  на exact budget (проверен eager reserve fallback), one byte less
  отклоняется корректно, mixed multi-block reload, stable data/reclaim.
  16B alignment single case остался58B (padding компенсирует saving),
  остальные измеренные single cases −8B. No universal savings claim
  for every possible multi-allocation layout.
- Actual 10k tiny resources payload+keys 508,890→428,890B; 100k
  5,188,890→4,388,890B (−800,000B, −15.42%), metadata9,869,776B
  unchanged. Combined V279+V280 same 100k native fixture:
  metadata+payload 17,458,666→14,258,666B (−3.2MB, −18.33%).
  Seven alternating pairs: 100k lookup p50 19.830→18.856ns,
  release22.027→18.823ms, load86.486→86.815ms; 10k lookup
  13.420→13.598ns. No general speed guarantee; exact native checksums
  and zero residual payload in all runs.
- Actual authored Veinbash river map, exact fingerprint
  cc8e76659112ed9c, real ordered unit reaches deck1411 ticks,
  9 submitted/9 draws/48,556 triangles, scratch1,027,736B unchanged.
  Payload905,928→904,144B (−1,784B, 0.20% in small scene);
  actual 960×640 SDL/Mesa game frame 0/614,400 differing RGB pixels,
  screenshot inspected. No intentional art changes, no owner GPU.
- Root Werror230 steps CPU263/263 (43.82s), actual SDL/Mesa GL23/23
  (129.09s) plus explicit baseline/final river smoke1/1 each,
  SDK12/12. Standalone18/18 Release, ASan/UBSan18/18 (.54s, leak
  detection disabled), separate TSan4/4 (.21s). Stable owner binaries
  untouched, no owner build/native Windows/macOS/WAN claims.
- [Allocator ownership and measurements](docs/assets.md#compact-native-arena-blocks).
  Next: benchmark omission of empty sparse ECS excluded predicates
  under exact version/scope constraints and actual actor collector
  usage if beneficial. Representative 100k game simulation checks,
  continue core roadmap before editor.

### 28 декабря — V279: компактные metadata/resident AssetServer

- Подтверждённое дублирование: каждый live slot хранил полную
  AssetArena (owner pointer и staging-only allocation status), хотя
  после публикации нужен только block chain. Shared arena_clear_blocks
  освобождает точный payload budget; direct decode/finalize, failed
  reload и callback ownership unchanged. Resident head и free-list
  link теперь в явном union (несовместимые live/free lifetimes, без
  type punning). Hot ready revision/status в прежнем 40B Slot; cold
  signed detail только при presence flag в бывшем padding, даже если
  ASSET_OK вернул ненулевой diagnostic. Native API/AssetInfo/handles,
  canonical keys, variant, pins, queued cancel/revival, public formats
  unchanged. x86-64 metadata72→48B, Slot40B unchanged.
- Actual 10k resources: metadata1,272,272→1,032,272B (−240k),
  payload508,890B unchanged. Actual 100k: metadata12,269,776→9,869,776B
  (−2,400,000B, −19.56% metadata), payload5,188,890B unchanged.
  Exact native values, handles/revisions and release budget; requested
  bytes exclude allocator bookkeeping. Three measured intermediate/final
  variants: head-only 56B; head + hot revision 56B, cold full error;
  selected final with inline status/nonzero detail indicator48B.
- Seven counterbalanced process triples, 12 interleaved rounds per API
  ×1m actual native visits per round. 100k median of run p50 ns:
  raw23.118→22.520, typed ready37.702→24.841,
  native tag ready with optional type omitted38.562→25.481,
  full AssetInfo27.098→13.518. Observed highest sample/12 medians
  34.935→29.577, 48.744→35.036, 54.211→36.274,30.626→17.592.
  Candidate B tag ready21.985ns faster in this paired set, but info
  27.135ns and 800k more metadata. 10k raw9.479→9.825 (+3.65%),
  typed14.599→14.019, tag14.066→13.923, info13.832→12.979;
  noisy upper tails, no claim of universal speed or hardware cache
  counters/game FPS. Exact digest across all hot API modes.
- Actual new regression: separate staging and finalize multi-block
  resources, invalid optional allocation followed by valid success,
  exact INT_MIN/INT_MAX success detail and clear after subsequent
  publication, wrong tag/type no revision output mutation, revision
  exhaustion, failed decode and failed finalize with old ready
  identity/budget, exact destroy counts, pinned unpin, stale/reused
  handle, teardown with pending/ready assets. Final Werror root246 steps,
  CPU262/262 (44.10s); actual SDL/Mesa GL22/22 (134.99s) including
  existing Veinbash and Viewer/VMAT fixtures, SDK inner12/12.
  Standalone Release17/17; ASan/UBSan17/17 (.48s, leak detection
  disabled); separate TSan3/3 (.19s), worker/callback/pin contract.
  No owner build/GPU, stable binaries unchanged, no Windows/macOS claim.
- [Ownership and measured table](docs/assets.md#compact-resident-metadata).
  Next: inspect redundant arena block size accounting with exact
  alignment/budget tests; then representative other core/MatchRuntime
  bottlenecks. Editor remains deferred.

### 28 декабря — V278: Veingine Viewer — просмотр реальных VMAT

- UI PreviewType теперь возвращает единый ready/waiting/failed с typed
  AssetError; output image публикуется только после ready. Ошибка
  освобождает candidate preview, не показывает устаревшие пиксели.
  Existing texture/PCM/waveform/atlas/rigid/skinned callbacks migrated;
  не добавлена отдельная VMAT ветка в generic preview_poll.
- VMAT loader, native factors и typed binding целиком из V277.
  Explicit mount catalog для sRGB/linear 2D и array; четыре реальные
  CLI mappings (--material-kind-*) можно переопределять, no extension
  inference for dependency type, shared settings by colour space.
  One name per supported native format, not arbitrary plugin loaders.
  Source/texture leases, one native diagnostic sample and runtime asset.
  Bounded max_pending=2*(map_count+3), allowing old cancelled requests
  to drain; bounded asset/type budgets account for actual registrations.
- Existing one ECS MeshRenderer inspection subject, shared orbit/camera,
  PBR HDR+post framebuffers. Native UV sphere and horizontal terrain
  patch generated just for diagnostic inspection, not game graphics.
  Runtime material created through AssetServer on selection only, not
  per frame. Actual authored roughness/metallic and readable typed
  errors by role. Reset clears ECS subject, releases runtime/sample,
  then definition/dependency binding. No extra GL target, duplicate
  codec/renderer, game-content edits or placeholder texture.
- Actual VNGPCK fixture with custom declared kind project_color, nonzero
  64-bit variant, native regular and layered PBR textures. Real SDL UI
  select, unknown kind/missing dependency, cancel before runtime ready,
  select ordinary texture (entries exactly 1 after pending drain),
  recovery and real package remount repeat identical pixel signature
  04b254c78db9b675. Drag/wheel different framebuffer digests; native
  terrain 4ba2a0483b73973e, independent sphere. Final screenshot
  1120×700 inspected and RGB byte-identical to earlier run for both
  diagnostic previews; zero row rebinds in idle 3 frames. No claim
  about game-art quality or owner GPU.
- Root Werror build + selected full CPU261/261 (45.62s); targeted
  SDK/architecture/Viewer17/17 (23.66s); final updated actual
  SDL/Mesa Viewer7/7 (11.41s), including new remount test;
  standalone Werror ASan/UBSan 125 build steps and material two-case
  actual GL smoke1/1 (1.63s), identical viewport digests, leak detector
  disabled. SDK inner12/12. Stable owner binaries untouched.
- [Viewer usage](tools/viewer/README.md#authored-pbr-material-inspector-vmat).
  Material editing/import/automatic dependency graphs, native
  Windows/macOS/WAN and game graphics remain separate. Next:
  inspect AssetServer dependencies/reload ownership and choose a
  representative core optimization based on measurements, then broader
  roadmap and full honest review. Editor remains deferred.

### 28 декабря — V277: переносимые PBR-материалы VMAT

- Раньше native `PbrMaterialAsset` сериализовал process-local AssetHandle
  только для in-memory runtime. Новый VMAT v1 — собственный typed AssetServer
  формат: общий canonical 308B scalar block и девять intrinsic semantic
  map references (kind, canonical key, u64 variant), без pointer/runtime ID
  на диске. Один arena allocation для definition и строк, без resident
  дубликата runtime descriptor или GL объектов. Явные kind/path/AssetServer
  budgets; проверка версий, scalar flags, layer/normal/control presence,
  канонических путей, UTF-8/NUL, размеров, truncated/trailing data.
- Common PBR factor codec/validator вынесен из shader draw implementation
  в `material_asset.cpp` и внутренний `material_codec.hpp`, одна таблица
  map members и общий draw-factor conversion; runtime v6/v7 wire unchanged.
  Baseline/final четыре native descriptors (opaque, alpha blend, normal
  motion/bend, layered patch), все 1808 bytes идентичны; SHA256
  e668af6d9291037da861bf6f4f6215757eb4b0639584ab2d44ae906c6515b3cf.
- Explicit caller-owned `PbrMaterialBinding` через существующий
  AssetKindCatalog/Schema typed leases: pin actual ready definition,
  validate every declared kind/tag before first request, ordinary native
  texture leases, atomic destination/rollback при отказе после первого
  запроса. No recursive worker load. Read checks exact revision and
  path/variant/type, same renderer material resolver for native payload
  compatibility; wait/failure leaves output unchanged. Source pin prevents
  reload until release; texture reload supports existing ready revision and
  revalidation. Release runtime consumers before binding; owner-only release,
  foreign BUSY confirmed. Не автоматический dependency graph/hot-reload.
- Native test: disk/memory/VNGPCK byte round-trip, nonzero 64-bit variant,
  wrong kind before requesting dependencies, ten corrupt wire cases,
  missing asset, actual exhausted asset slots rollback, empty payload after
  release. Actual SDL/Mesa GL: ordinary and layered PBR, duplicate refs,
  real sRGB/linear/array textures from disk/pack, independent manual native
  handles and material asset draw exactly equal RGBA 64×64, layer/normal
  visuals differ; wrong color space rejected, reload and foreign release.
  No graphics on owner PC. Standalone Werror GPU 2/2; GPU OFF CPU-only
  configure/build and test 1/1 without SDL dependency. Root Werror build
  43 steps, CPU261/261 (47.25s), actual SDL/Mesa GL15/15 (126.18s),
  SDK inner12/12, final expanded material tests root and standalone2/2
  each, ASan/UBSan actual CPU+GL2/2 (0.33s, leak detector disabled).
  Procedural-style, dependency graph/module boundaries pass.
- [Format and lifetime](docs/assets.md#portable-authored-pbr-materials-vmat).
  Veinbash authored content and stable owner binaries unchanged, no native
  Windows/macOS/WAN/FPS claims. Next: practical Viewer support for VMAT
  through the same typed core binding (explicit catalog mapping, staged
  loading, cancel/release, actual preview), no independent parser/editor.

### 28 декабря — V276: прямые ID sparse-условий смешанных ECS-запросов

- Проблема: V224 cache избавил mixed sparse driver от повторного
  сравнения archetype signatures, но `sparse_matches` всё ещё
  сканировал полные required/excluded lists и storage-флаги для каждого
  кандидата. Теперь на query_begin независимо кэшируются до двух
  actual non-driver sparse required IDs и до двух sparse excluded IDs.
  Количество dense/archetype terms не ограничено вообще; более двух
  sparse predicates на одной стороне сохраняют точный прежний scan
  этой стороны. Это не mask по component ID или positional 64-term limit;
  структура 72→88B/cursor x86-64, no additional world/per-entity
  storage/allocation or additional module dependency. Shortest driver,
  table predicate cache, tie/order, mixed singleton batch columns,
  archetype filtered contiguous runs, version/checked scope/type list
  lifetime remain unchanged. Native C++ SDK consumers rebuild.
- Real 100k actual ECS rows, authored dense tags, up to 4 sparse
  requirements and 3 excluded pools, exact independent expected
  handles/order, payload columns and digest, no query world growth
  (10,263,452 bytes same). Five interleaved process pairs of 12 scans:
  median of run p50 ms, required/excluded:
  32/32 2.955→.617; 64/64 5.402→.604; 65/65 5.562→.638;
  72/70 5.924→.623 (9.51×); archetype-driven exclusion 1/65
  7.171→.795 (9.02×). Single/dense queries .033→.030,
  2/0 .750→.764; 1/1 .630→.654; both sparse-count fallback
  73/71 5.398→5.595ms (~4% slower). Mixed independent fallback
  35/32 2.875→2.312 and 34/33 3.105→1.491. Explicitly not a
  universal speedup or a full 100k simulation/FPS claim.
- Native tests 513 and 100k rows; new checked read-scope test
  refuses an undeclared exclusion even with cached predicates, succeeds
  with exact declarations and then rejects stale cursor after structural
  mutation. Existing randomized ECS/required/read-view tests pass.
- Root Werror incremental366 steps, CPU260/260 (48.48s);
  actual cloud SDL/Mesa GL11/11 (140.35s); installed SDK inner12/12;
  standalone ECS3/3, Debug checked ASan/UBSan3/3 (3.24s, leak detector
  disabled); final updated lifetime fixture rerun1/1. No owner GPU
  hardware or stable binary changes, no native Windows/macOS/WAN claims.
  Next: inspect portable authored PBR asset descriptor and material
  dependency resolution; otherwise verified core/Viewer feature.

### 28 декабря — V275: общая ограниченная история редактирования UI

- Explicit `UiTextHistory` reserve (one allocation) with caller-defined
  record/byte budgets: circular removed/inserted UTF-8 deltas, old/new
  caret and selection; no second authoritatively stored text. Oldest
  records evicted without memmoving history; real edits that do not fit
  clear history (Budget) but still edit the buffer. No implicit memory
  for callers that don't opt in, no per-edit allocation. The shared
  text_edit reducer supports both immediate overloads and ECS TextField
  borrowing a history (source-compatible aggregates, native rebuild).
- Replay validates exact affected bytes/bounds, restores geometry and
  updates text before reveal. Explicit reset/rebind contract plus current
  pointer/capacity/length and shared text fingerprint guard accidental
  external edits; no hash on idle/draw or disabled history. One pre/post
  fingerprint per actual input even when several mutations are recorded.
  Undo/redo don't replay clipboard callbacks, other keyboard events, raw
  text or submission; identical replacement/empty/failed edit doesn't
  add a record or clear redo. Ambiguous history/clipboard and outside
  pointer old-focus shortcuts suppressed. Ctrl/Cmd+Z, Shift+Z and Y
  through shared SDL bridge, no repeat for these actions. History is
  native owner-thread data, not saved/replicated; not for password fields.
- Native test: 3000 actual random ring edit/replay operations against
  independent full-snapshot oracle, exact selection/caret and received
  UTF-8 deltas, wrapped four-byte scalar, record and byte eviction,
  stale external edits/rebind, no-op redo preservation, multi-action
  frame, copy/cut/paste failure and replay, independent immediate/ECS
  fields and Tab/disabled/pointer routes. Linux linker wrap verified one
  malloc-equivalent reserve, zero observed malloc/calloc/realloc during
  3000 operations. Config validates optional authored history budgets
  including absence and malformed/out-of-range fields.
- Opt-in actual same-build 5 paired Release samples, 1000 input frames
  (delete and insert same byte), median history off→on:
  32B text .944→1.019ms, 1024B 25.521→27.714ms,
  8192B 207.383→226.253ms; exact same final text digests, explicit
  128 records and 4096B delta arena reserve=14,424B on 64-bit.
  This is overhead of optional editing history, not overall UI FPS.
- Actual UI demo enables history; actual Veinbash console opts in via
  `console.edit_history={records=64,bytes=16384}`, independent from command
  history. Omission disables; bounds parsed from data. Completion,
  Up/Down replacement and successful submit clear it. Real SDL Ctrl+Z
  and redo verified exact text/no command output/dispatch; after submit
  undo cannot revive executed line. No new Lua/network authority.
- Root Werror incremental 139+100+27 + final test wrapper; CPU 259/259
  (48.39s), additional runtime/startup assets2/2 (0.29s), real SDL/Mesa GL
  14/14 (136.15s) including UI demo/kerning, actual console/debug/typed
  schema rejection and gameplay. Actual packed runtime1/1 (81.80s). Installed SDK inner12/12;
  standalone UI10/10 and final focused ASan/UBSan10/10 (0.65s),
  additional final wrapper fixture rerun1/1. Leak detector disabled;
  no owner GPU/device validation, native Windows/macOS or WAN claim.
  Only selected tests of397, not complete release readiness. Stable user
  build assets/binaries untouched; new authored source config requires
  current source build. Next: measured mixed sparse ECS membership scans.

### 28 декабря — V274: компактный индекс активных аудиоголосов

- Проблема: каждый play линейно искал первый свободный slot; listener,
  unload и оба mix passes читали всю максимальную таблицу, даже если
  активных голосов несколько. Теперь два 64-bit masks (active/reusable)
  в одной аллокации и first-free-word hint. Самый ранний reusable slot
  и порядок смешивания строго прежние, tail bits и retired generation
  недоступны. Active bit заменил bool, а не дублирует его. В callback
  только traversal; no allocation/sort. VoiceSlots internal header,
  shared first_bit64 extracted to algorithm (ECSDB uses the same helper).
  Slot index cost 16*ceil(max_voices/64) bytes (25,008 B for 100k);
  фиксированные поля mixer, no per-active allocations. Public API unchanged.
- Dense full-word loop avoids per-voice bit scans; sparse words visit
  only live bits, one-word snapshot permits current one-shot removal.
  Exact same float summation order for peak/bus/PCM and gain/clock semantics.
  Native 1/63/64/65/129/1025 slots, filling/capacity refusal, deterministic
  random replacement, stale/lowest-free, clip unload, ramp/spatial/one-shot
  and internal retired-tail tests. 18 paired contract digests and 54
  paired workload PCM digests identical; no claim of bytewise comparison
  beyond hash equality.
- Actual Release 3 interleaved process pairs × 3 rounds, baseline V273
  vs final, median: 10k dense voice creation 62.484→0.509ms; 128 active
  of 100k slots listener 143.312→3.556us, 32-frame mix
  324.480→27.384us; idle100k 288.189→2.595us mix. Dense 128/512/2048/10k
  32-frame mix 24.130/95.429/384.568/2156.247→
  24.718/101.179/402.884/2197.907us (roughly +2–6%);
  dense listener +1–10%, no universal speedup claim. First cursor-only
  candidate had higher dense cost; contiguous full-word traversal reduces it.
  Same slot/PCM workloads, no physical device latency or game FPS claim.
- Root Werror incremental 114+6+12 steps; actual final CPU 258/258
  (45.93s), actual SDL/Mesa GL 11/11 (127.23s), installed SDK inner12/12.
  Focused sanitizer audio 3/3 including SDL dummy, ECSDB 10/10 (native/LuaJIT, managed SDK not rerun).
  Initial dense compile typo rejected by Werror build; corrected before
  final verification. First sanitizer audio dummy invocation environment
  overrode SDL_SetHint; rerun with SDL_AUDIODRIVER unset, 3/3.
  Leak detector disabled; no claim of leak freedom, physical speakers,
  owner GPU, native Windows/macOS or WAN. Stable binaries unchanged.
- Next: a bounded explicit text-field undo/redo history if justified by
  common editing kernel, then broader core roadmap.

### 28 декабря — V273: атомарные группы native-tag asset leases

- Проблема: SchemaBundle повторял для каждого файла asset_info, проверку
  type_tag и owner-only pin, вручную сохранял/откатывал те же дескрипторы.
  Новый явный `asset_pin_ready_many` принимает массив borrowed handles,
  общий native tag и caller-owned `AssetPinned` rows, без аллокаций.
  Compatible loader types с одним tag допустимы; context-bound ресурсы
  по-прежнему используют точный type/context. Каждое вхождение (включая
  дубликаты) владеет отдельным pin. Одна owner admission; tentative
  reference/pin counters откатываются без callback, retirement и revision
  changes; результат публикуется только после успеха всей группы.
  No changes to Slot, AssetHandle, wire/pack format.
- `asset_unpin_many` в обратном порядке потребляет все валидные pins,
  возвращает first error; BUSY foreign/reentrant не потребляет ничего.
  Caller-owned arrays обязаны пережить весь вызов. Shared single/batch
  pin_live и release_live_reference, один путь final release. SchemaBundle
  использует общий код, original 24 B/row on 64-bit unchanged;
  metadata still freed on admitted teardown, even if a pin is stale.
  Не автоматический dependency graph или sandbox native loaders.
- Native actual 10k/100k distinct asynchronously decoded resident
  resources, 6 paired samples per path, same build, exact payload digest,
  verified every ref count, same payload bytes, all reclaimed after final
  release (AssetStats, not process-wide leak proof). Baseline prior
  consumer-style info/tag/single-pin loop vs batch, median:
  10k pin 0.1815→0.036ms, unpin 0.059→0.019ms;
  100k pin 1.951→0.4795ms, unpin 0.7625→0.2655ms.
  100k result rows 2,400,000B on both paths; resident payload 4,988,890B
  unchanged and 0 after final release. No additional persistent per-slot
  index, no claim of game FPS or general load-time improvement.
- Contracts: pending/failed/stale/foreign/type mismatch, duplicate counter
  limit and rollback, unchanged output/alias rejection, compatible
  registered types, exact retained value across unrelated pump, pin-only
  ref, best-effort stale-middle teardown, owner/finalizer refusal.
  Schema bundle native tests (including graph/registry/defaults/requirements
  and foreign/reentrant rollback) passed unchanged.
- Complete clean root Werror Release 1131 build steps, selected CPU
  257/257 (58.24s), additional asset/package/dedicated CPU 7/7 (9.42s),
  actual cloud SDL/Mesa GL 11/11 (149.08s) + real custom-schema/mod menu,
  native ECS save/load and loopback schema-match/refusal, Ashbound author
  mod, packed runtime and console rejection 4/4 (110.52s). SDK inner12/12.
  Standalone AssetServer 16/16, focused ASan/UBSan assets16/16 and schema3/3
  (leak detector disabled; no leak-free claim). Selected suite, not all
  395 configured tests. Owner GPU/binaries, Windows/macOS/WAN untested.
- Next: profile audio control/callback full-capacity voice scans and
  preserve exact slot/accumulation order; continue remaining core roadmap.

### 28 декабря — V272: opt-in 3D particle visible compaction

- Добавлен `particle_pass_draw_visible`, существующий draw сохраняет exact
  прежнюю семантику. Проверяем весь вход, включая невидимые данные, затем
  исключаем alpha == 0 и заведомо полностью за lateral clip plane. Реальные
  camera right/up и VP те же, что в vertex shader. Консервативный
  rotation-independent support, double и binary32 cancellation margin;
  extreme/uncertain rows остаются. Z-only cull специально не выполняется
  из-за caller depth clamp/clip-depth convention. Renderer не владеет
  симуляцией, atlas и sprites принадлежат вызывающему.
- Shared indirect radix/comparison sort теперь принимает уже заполненные
  original row IDs (mesh tail/legacy wrapper сохраняют исходную политику).
  Keys индексируются original row, compacted index list занимает
  существующие 2×count arrays; stable ties по исходному порядку, no new
  per-row memory (72B CPU scratch, 56B GPU stride). Ровно одна gather
  при необходимости; полностью retained ordered input uploads original,
  0 retained не вызывает GL и не меняет caller state. Submitted — actual
  retained count, исходный draw API не изменён.
- Native CPU differential 100,003 rows × perspective/orthographic/identity, 271,961 verified lateral rejects (plus legacy 1,222,032 exact full ordered sprites):
  независимый four-corner observer проверяет every lateral rejection,
  sparse exact order with native/portable sort, guards, original immutability,
  invalid invisible rejected, ordered/all-culled paths. Actual GL exact
  RGBA legacy vs visible identity, perspective, orthographic, depth clamp;
  invalid invisible rejected and no GL submission on incomplete target
  when zero rows retained. Release focused 3/3, ASan/UBSan 11/11
  (12.29s, leak detector disabled) including native SDL/Mesa GL.
- 100k actual particles, 3 interleaved CPU runs (11 samples each):
  final legacy→visible median p50/p95, ms: all visible 6.069/8.280→
  8.674/15.586; 80% offscreen 7.371/11.859→2.299/3.726; all offscreen
  6.941/12.595→1.491/1.853; 80% alpha0 6.104/9.709→2.158/2.514.
  Original V271 vs final legacy all-visible 6.150→6.069ms, noisy variation
  across workloads, no generalized speedup claim. All-visible classification
  costs more, deliberately explicit opt-in rather than globally enabled.
- Actual same-process 100k SDL/Mesa GL draw+glFinish p50/p95:
  all visible 64.152/101.544→61.730/72.343ms (driver variance);
  80% offscreen 35.102/43.922→13.074/17.311ms, 100000→20000 instances
  (5.6→1.12MB payload); all offscreen 27.091/29.430→1.430/2.230ms,
  zero draw/upload; 80% alpha0 60.753/65.717→15.554/20.201ms.
  Exact all 4 RGBA digests. Native software GL, not owner-GPU or game FPS.
- Root Werror incremental 46 steps; CPU 256/256 (57.80s), installed SDK inner12/12, actual SDL/Mesa GL 11/11 (159.56s), additional particle fixture GL4.5 core, GL3.3 ARB and GL3.3 shared-factor all exact RGBA. Source-only update, owner binary/push unchanged;
  existing Veinbash caller stays opt-out. Next: broader core roadmap,
  alternate physical backend capability, asset leases or 2D/3D features
  according to real measurements and confirmed issues.

### 28 декабря — V271: нативный горизонтальный кернинг UI

- Опциональная таблица `UiKerningPair` (12 B/пара, сортировка по двум
  codepoint) принадлежит атласу; два явных бюджета ограничивают реальные
  FreeType queries (число загруженных глифов²) и nonzero pairs. Оба нуля
  сохраняют прежнее поведение; один нулевой бюджет invalid. Построение
  использует собранные при rasterization FT glyph indices, не делает
  дополнительных runtime обращений к FT; rejected build не публикуется,
  выход и предыдущий ресурс неизменны. Освобождение pixel buffer оставляет
  pairs; destroy освобождает весь ресурс. Cold atlas ownership выделено в
  font_atlas.cpp (SRP). C++ aggregate source-compatible, rebuild native
  clients; C ABI не изменён.
- Общий шаг размещения glyph для measure, fit, wrap, draw, mouse caret:
  signed x adjustment по фактическим глифам (включая fallback), сброс
  на newline, отдельный suffix run. Invalid finite/negative adjusted
  advance не публикует draw stream. No per-frame allocation. Без
  кернинга шаблонный путь measure выбирается один раз на строку;
  предыдущий glyph не записывается для отключённой возможности. Демо
  opt-in `--kerning`. Game HUD по умолчанию не меняется.
- Independent FreeType oracle: 159 glyphs, Serif 93 pairs (1116B),
  Sans 110 pairs (1320B), AV −1 px at 18px; сравнение всех пар и
  file/memory atlas, exact budgets/rollback, custom signed placement,
  CRLF, fallback, wrap/fit, click caret and invalid external table.
- Actual authored Veinbash Serif HUD (22px, 287 glyphs): 493 pairs =
  5916 B, actual atlas build примерно 3.7–5.6 ms enabled vs ~1.2–1.5 ms
  clean runs disabled. 100k actual labels median of three p50:
  V270 15.065ms, final disabled 15.500ms (+2.9%, noisy p95),
  enabled 28.643ms; expected cost optional pair lookups, не заявка
  об ускорении. Initial disabled regression 18.33 vs 14.66ms устранена
  специализированным общим шагом; exact label digest 109ecbfab2793d25.
- Standalone Werror UI 9/9, ASan/UBSan 9/9 (0.20s, leak detector disabled),
  initial actual GL standalone 3/3 including kerning, full clean root
  1129 build steps, final root incremental Werror; independent installed
  SDK fixture initial failed because native oracle directly includes FT
  headers: fixed direct test dependency (no production public include).
  Root selected 256/256 (60.78s), installed SDK inner 12/12. Actual SDL/Mesa GL 10/10 (156.42s), including new opt-in demo and existing gameplay/editor smoke. Final legacy draw exact 58,368 vertices, 32 commands in 32 frames; digest b563f32e4540b210, allocated 2,212,528B unchanged.
- Full shaping/bidi/IME/grapheme support remains separate; no claim of
  owner GPU performance or platform native runtime. Source-only update;
  stable owner binaries and origin unchanged. Next: continue core roadmap
  with native rendering/audio/physics and architecture priorities.

### 28 декабря — V270: быстрый поиск глифов UI

- Hot UI measure/draw/edit used binary lower-bound for every glyph.
  Actual atlas glyphs often form contiguous codepoint runs. Data-derived
  unit-stride probes from first, midpoint/tail now resolve verified
  dense hits directly. Only fonts with an observed contiguous leading
  pair enter the extra probe path; all uncertain/sparse cases retain
  sorted lower-bound. Every probe checks exact codepoint and first-match
  predecessor to retain custom duplicate semantics, explicit fallback
  policy, no Unicode language lists, extra table, allocation, cache,
  resident bytes, shape or API layout changes.
- Permanent custom-font test independently scans sorted dense/sparse/
  duplicate glyph arrays, empty/singleton/out-of-range/fallback cases,
  exact first-match and measured width. Actual FreeType DejaVu Sans
  atlas 422 glyphs: all 1,114,112 possible Unicode codepoint values
  (including non-scalars as lookup queries), synthetic sparse duplicate
  oracle; exact public lookup results and 100k actual label measures.
- Cloud GCC Release CPU1, five paired AB/BA runs; p50/p95
  per 1 million actual public lookups (ms), exact digests:
  - ASCII 12.133→4.138 /14.195→4.453 (-65.89% p50);
  - Cyrillic 11.990→5.000 /13.174→5.177 (-58.29%);
  - mixed including missing/fallback 16.048→5.004 /17.788→5.329;
  - synthetic sparse/duplicate384 17.091→16.104 /18.898→17.099;
  - 100k actual multilingual label measurements 23.424→14.815 /
    25.956→15.614 (-36.75% p50).
  First ungated candidate regressed the sparse case (15.999→19.323ms);
  actual leading-pair gate retains ordinary lower-bound for that case.
  Timings CPU only and data-dependent, not a game FPS claim.
- Separate actual Veinbash authored DejaVuSerifCondensed.ttf, exact
  HUD memory-build config (22px, 287 glyphs), three paired AB/BA CPU1
  runs. ASCII p50 10.993→4.409ms; Cyrillic 12.225→4.803ms;
  mixed 14.414→4.689ms; 100k actual label measures
  22.432→14.416ms (-35.74%), p95 22.931→14.890ms.
  Exact label digest677b8cd89f739925, all glyph query digests equal.
  Sparse synthetic p50 16.465→15.774ms, p95 17.542→17.892
  (+1.99%); not a universal glyph lookup speed guarantee.
- Actual 32 CPU UI draw frames with multilingual/fallback/malformed
  text and multiple scales: exact 58,368 vertices, 32 commands,
  geometry/UV/color/command digest b563f32e4540b210 and allocated
  2,212,528 B both versions. No visible UI redesign or image changes.
- Root Werror Release actual optional Bullet/Jolt5.7.0/Box2D3.1.1,
  SDL/Mesa render/audio/TLS/examples/client ON, editor ON for
  existing integration only: 256/256 CPU (48.18s),
  relocated SDK12/12; standalone Debug Werror ASan/UBSan UI9/9
  (0.13s; LSan disabled). Actual SDL/Mesa GL9/9 (141.33s), including
  inventory, Scarred Roads native combat/MatchSave reload, client
  and existing editor smokes. Owner GPU and installed binaries not
  tested or modified.
- [Glyph lookup contract](docs/ui.md#glyph-lookup). Next: typography
  improvements with explicit pair-data budgets and common metrics/
  drawing/caret semantics; no unverified shaping/IME claim.

### 28 декабря — V269: общие exact descriptor transfers

- AssetServer worker, vngpck, native PCM, Schema, MatchSave and the
  existing admission file reader shared duplicated read/pread/pwrite
  loops. New small public `assets/file_io.hpp` and native
  `file_io.cpp` own exact transfers; one compile-time loop, no
  dynamic dispatch, extra allocation or syscall. Native signed offset
  and span preflight, bounded count, EINTR retry, short positive transfer,
  early EOF/zero write progress EIO, native errno unchanged on failure.
  Immediate success after a complete positive transfer avoids additional
  loop work. Zero byte operations are no-ops; null nonempty buffers
  fail EINVAL. Caller retains descriptors, file/type/path/security checks,
  byte budgets, snapshot and atomic publication logic. Existing admission
  EOF check, PCM memory path and caller error policies retained. Not
  transactional I/O or a native Windows/macOS backend.
- Actual private regular-file regression exercises partial read/write,
  EINTR once, exact offsets and current-position preservation, native EOF,
  injected mid-transfer errors and zero progress, prefix contents,
  EOVERFLOW/EINVAL before I/O, native EBADF. No network/external test.
- Cloud GCC Release CPU1, five paired AB/BA runs of final candidate:
  100k actual 64-byte packed reads p50 55.052→55.503ms (+0.82%),
  p95 56.835→59.174ms (+4.12%), exact digest and 227 B metadata.
  Native WAV numerical fixture decoding (no game audio asset):
  128-frame stereo ×1000 loads p50 3.906→3.785ms,
  p95 4.116→4.095; one million stereo frames p50 3.333→2.825ms,
  p95 6.469→4.984; exact decoded sample values/digests
  f9a095831c30a325 and 7d5d1a3dc0e2a725.
  First generalized loop candidate had pack +6.18% and small PCM
  +17.21% p50; measured final near parity and improved PCM medians
  after immediate full-transfer completion path. Mixed VM timings,
  no universal performance claim.
- Broad Level V3 exact-format regression, three paired runs
  4096 schema /100k load p50 293.199→262.004ms,
  p95 333.524→299.527; exact wire 38,450,024 B,
  digest6f0b5779b88f43d6, world56,805,196 B.
  Not attributed to the file transfer kernel (Level uses stdio).
- Root Werror Release actual optional Bullet/Jolt5.7.0/Box2D3.1.1,
  SDL/Mesa render/audio/TLS/examples/client ON, editor ON for
  existing integration only: 256/256 CPU (48.53s), relocated SDK12/12;
  standalone Debug Werror ASan/UBSan assets15/15, schema3/3,
  Level4/4 (22/22; LSan disabled). Actual SDL/Mesa GL9/9 (131.91s),
  including inventory, native combat/replacement and MatchSave reload,
  client and existing editor smokes. Owner GPU and installed binaries
  not tested or modified.
- [Exact native descriptor transfer contract](docs/assets.md#exact-native-descriptor-transfers).
  Next: measure and optimize actual UI glyph lookup without extra
  per-frame allocations or changing custom font/fallback semantics.

### 28 декабря — V268: единые native file metadata comparisons

- Eight size/mtime/ctime comparisons and two identity checks were
  repeated in AssetServer worker/PCM/pack, catalog and regular reopen,
  Schema/Level/MatchSave and existing editor/server file checks.
  `assets/file_metadata.hpp` now owns three small inline operations:
  identity only (dev/inode), file size + mtime/ctime sec/nsec, or their
  composition. Caller-specific regular type and editor mode checks,
  exact existing I/O status, admission and save-confirmation behavior
  remain unchanged. No new allocations, syscalls, file opens, or
  format changes. Native Linux stat fields centralized; no native
  macOS/Windows implementation or content-equality/CAS guarantee.
- Native metadata test uses private regular-file descriptors, duplicate
  handle, distinct same-size file, ordinary read, actual same-second
  mtime nanoseconds and truncation. Independent field checks verify
  dev/inode/size, both seconds and both nanoseconds, ignored access
  time/mode fields and symmetry.
- Cloud GCC Release CPU1 three paired AB/BA runs:
  real 100,000 packed reads of 64 bytes per sample (5 timed samples)
  p50 52.314→51.704ms, p95 53.350→53.110;
  exact digest e874611c63d68825 and 227 B pack metadata.
  Actual 4096 schema /100k Level loads (3 timed samples)
  p50 270.542→244.772ms, p95 275.520→268.034;
  exact file 38,450,024 B, digest6f0b5779b88f43d6, world
  56,805,196 B. Timing variation, not a general speedup claim.
  Pack compiled .text binary-identical to V267.
  Recompiled V267 exact source objects with actual Release flags:
  all .text sections identical for PCM, pack, schema, Level, MatchSave
  and editor app (6/10). Other four object code layouts changed,
  total .text sizes unchanged except worker +3 bytes. Timing differences
  are not attributed to the metadata comparisons themselves.
- Root Werror Release actual optional Bullet/Jolt5.7.0/Box2D3.1.1,
  SDL/Mesa render/audio/TLS/examples/client ON, editor ON solely to
  compile and verify the existing consumer (no editor feature work):
  255/255 CPU (46.36s), relocated SDK12/12 inner native checks;
  standalone Debug ASan/UBSan assets14/14, schema3/3, Level4/4
  (21/21; LSan disabled). Actual SDL/Mesa GL9/9 (138.41s), including
  inventory, Scarred Roads native combat/MatchSave reload, client
  and existing editor viewport + three theme smokes. Owner GPU and
  installed binaries not tested or modified.
- [Native metadata contract](docs/assets.md#native-file-metadata-comparisons).
  Next: unify exact native descriptor read/positioned read/write loops
  preserving caller-specific bounds and failure mapping.

### 27 декабря — V267: единый строгий UTF-8 scalar decoder

- Три отдельные реализации (AssetServer paths, Schema labels/text, UI
  font) заменены одним bounded allocation-free scalar decoder в algorithm.
  Width zero distinguishes invalid/empty input from a valid NUL.
  Shortest-form validation, surrogate/range checks, exact byte consumption.
  Native lexical path normalization and validation extracted to
  `modules/assets/src/path.cpp` from Linux native I/O, explicit byte counts
  reused by actual catalog and pack callers. Existing per-consumer policy
  preserved (pack ASCII controls, schema C0/C1, UI one-byte invalid recovery).
  No wire/file or public UI API change. No new resident allocations;
  direct private CMake dependencies and docs updated.
- Native algorithm test separately encodes every Unicode scalar
  (1,112,064) and checks every truncated prefix, all surrogate values
  and malformed boundaries. Actual catalog/schema/UI policy fixtures
  extended. Differential against V266: 18,891,584 sequences, UI
  54,300,460 steps, exact digests UI41bc51ad796a8dfa,
  schema34f40b0f0bdc933e, path16d3cef74a51cb8b.
  Five paired AB/BA CPU1 Cloud GCC Release runs of the mixed short-byte
  corpus p50 563.294→601.222ms (+6.73%); earlier loop candidate +11.94%,
  reduced by width-specialized decoding and policy-specific ASCII checks.
  This corpus is mostly malformed, the candidate path uses an explicit
  byte length (fixture computes strlen; actual catalog/pack already know it).
  Not a general speed improvement or game FPS measurement.
- Separate valid-string workload, exact V266 native source objects and
  candidate Release libs, five paired AB/BA CPU1 runs; one million actual
  UI+schema+path calls per workload, both variants obtain byte length:
  ASCII filenames/labels p50 166.459→140.407ms (-15.65%);
  mixed Cyrillic/CJK/Latin/supplementary 181.819→173.541ms (-4.55%).
  Exact digests c7d586f1a52500a5 and b7617cbf51c076fe. This narrower
  benchmark shows valid-input gains, not universal decoding speed.
- Root Werror Release actual optional Bullet/Jolt5.7.0/Box2D3.1.1,
  SDL/Mesa render/audio/TLS/examples/client ON editor OFF:
  253/253 CPU (45.09s), relocated SDK12/12 inner native checks;
  standalone Debug ASan/UBSan algorithm6/6, assets13/13, schema3/3,
  UI9/9 (31/31; LSan disabled). Actual SDL/Mesa GL5/5 (123.19s),
  including inventory, native combat/replacement and MatchSave reload,
  client smoke. Owner GPU and installed binaries not tested or modified.
- [Shared scalar decoder contract](docs/architecture.md#unicode-scalar-decoding).
  Next: consolidate repeated native file snapshot comparisons while
  retaining all existing admission, ownership and timestamp semantics.

### 27 декабря — V266: AssetServer — надёжное атомарное сохранение

- Local native callback writing a partial temporary file then throwing:
  actual previous API propagated the exception and retained the open
  descriptor and temporary file. Exact same fixture now returns false,
  closes the descriptor, removes the temporary file and preserves the
  original destination. Native callback exceptions map to EIO;
  callback false without errno maps to ECANCELED. Preserve first failure
  through cleanup; inspect stream errors even if callback returns true.
  Existing publication mode and destination checks remain unchanged.
- Standalone failure test: 32 throwing create-only and 32 replacement
  callbacks, exact destination preservation, retry, real EFBIG from
  scoped file-size limit, injected allocation/open/flush/sync/close
  failures, first errno preservation. No new resident allocation;
  no claim of crash durability or general leak-free process.
- Three paired AB/BA CPU1 Cloud Release real Level save workloads:
  100k /4096 authored schemas p50 126.541→139.137ms (+9.95%),
  p95 160.219→145.394ms; other p50 cases 0/10k -5.84%,
  4096/10k -8.23%, dense96/10k -14.50%. Exact file byte counts,
  content digests and requested native ECS bytes unchanged. Mixed
  filesystem variation, not a general speed improvement.
- Root Werror Release actual optional Bullet/Jolt5.7.0/Box2D3.1.1,
  SDL/Mesa render/audio/TLS/examples/client ON editor OFF:
  252/252 CPU (49.56s), relocated SDK12/12 inner native checks;
  standalone AssetServer Debug Werror ASan/UBSan13/13 (0.53s,
  LSan disabled). Actual SDL/Mesa GL5/5 (121.82s), including inventory,
  native combat/replacement and MatchSave reload, client smoke.
  Owner GPU and installed binaries not tested or modified.
- [Contract and measurements](docs/assets.md). Next: unify strict UTF-8
  scalar decoding while preserving the distinct path/schema/UI policies.

### 27 декабря — V265: Level V3 — загрузка реальной authored-композиции

- Actual `document_load` распаковывал только present schemas, но затем
  сканировал весь registry для required admission, уплотнял flags
  отсутствующих компонентов и при insert снова обходил все custom
  descriptors. Instrumented 10k/4096: read 177.689ms, из них
  required/compact 155.294ms; native insert 45.547ms.
- Required admission теперь считает только actual unique validated schemas,
  сравнивая с preplanned required_count. Bounded `DecodedComponent`
  view (до 64 authored custom ordinals и borrowed native payload pointers
  в существующий codec snapshot), одна reused stack array ~1024B x64
  на load, no per-row allocation, no resident memory or second payload
  copy. Actual file membership and relative budget (min64,schema_count/4,
  small catalogs skip) decide admission; sufficiently dense records
  skip view construction before decoding. Existing shared heap_sort
  restores receiving schema order for V2/V3, same shared `insert` native
  object initialization, same required defaults/V1 and compact
  history/undo representation, wide fallback. No version/wire changes,
  stable parent resolution and atomic staging-world publication retained.
- Existing Level test extends cases across exactly64/65 actual custom
  values, reversed registry, forward parent, sparse record after dense,
  truncated later record with old world/revision intact, V1 required
  default and V2 missing required rejection/valid scalar. Independent
  `examples/level` fixture now accepts mode `... 0 load`; shares same
  actual authoring, readback and save-roundtrip checks, no duplicate fixture.
- Cloud GCC14 Release three paired AB/BA CPU1 process runs, 100000 actual
  objects or 10k smaller sets, one warmup, three timed real document_load
  calls (staging, hierarchy, world replacement; verification outside time).
  Median per-run p50/p95 before→after (ms):
  - 0 custom /10k: 13.998→14.895 /14.536→14.947 (small +6.4% p50);
  - 64 /10k: 27.111→20.459 /31.606→20.847;
  - 1024 /10k: 66.956→23.231 /69.665→24.660;
  - 4096 /10k: 215.181→25.019 /228.561→26.968;
  - 96 dense /10k: 244.292→222.568 /258.388→267.189 (p95 tradeoff);
  - 4096 /100k: 2236.119→232.819 /2289.483→240.238 (9.60× p50).
  File 38,450,024B digest6f0b5779b88f43d6 and requested native ECS
  bytes56,805,196 unchanged, actual native values/parents/mesh and
  roundtrip verified for all cases. Instrumented read 10k/4096
  177.689→17.852ms, required/compact155.294→0.291ms,
  insert45.547→7.464ms, parent/hierarchy near parity. Mixed small
  and dense instrumentation explicitly not universally faster.
  [Full measurement and contract](docs/level.md#bounded-actual-component-loading-v265).
- Root Cloud GCC14 Werror Release actual optional Bullet/Jolt5.7.0/
  Box2D3.1.1 + SDL/Mesa render/audio/TLS/examples/client ON editor OFF,
  incremental4 jobs after targeted build, exact allowlist 251/251
  (45.41s), relocated SDK12/12 inner native checks, procedural_style,
  module_boundaries. Independent Level example5/5 (0.48s);
  Debug Werror ASan/UBSan Level checked access4/4 (0.07s,
  LSan disabled). Actual SDL/Mesa GL5/5 (120.61s):
  render/UI, inventory interaction, Scarred Roads native combat/
  replacement + exact MatchSave reload, client smoke. Fresh inventory
  and restored frames inspected. Software GL, no art change or
  owner GPU/FPS, .NET rerun, native Win/macOS/WAN claim.
  Owner build/GPU and stable binary untouched.
- Next: verify native atomic FileWriter callback failure cleanup and first
  failure status across file-close/unlink, preserve existing chosen-path
  and create-only semantics; then continue core portability/roadmap.
  No editor feature work. Full roadmap and subsequent honest review open.

### 27 декабря — V264: Level V3 — запись реальной authored-композиции

- Actual `document_save` делал два полных прохода по codec entries и
  `ecs_has` на каждый зарегистрированный тип для каждого объекта.
  На 100k actual document objects и 4096 custom schemas p50 исходно
  около 5 секунд. Сохранены V3 format/signature, stable object ID,
  authored schema order, Parent adapter (stable authored ID),
  runtime-only exclusion и обязательная domain validation.
- Codec preplans native component IDs (40B CodecEntry unchanged).
  Для широкого каталога временный sorted pointer index маппит actual
  dense/active sparse membership через existing bounded
  `ecs_entity_components` к authored ordinals. Required count
  проверяется до записи. 64 ordinal stack slots (256B), проекция
  не более четверти registry и candidate budget не более половины;
  small schema/foreign active/wide/checked scope/optional index OOM
  используют original declared scan. Fallback повторно использует
  bounded row buffer после required admission, второй scan лишь для
  >64 actual authored schemas. Один `write_component` использует
  тот же shared Schema codec и parent adaptation. Без per-row heap
  или нового resident index; 4100-entry codec временно 32,800 B
  pointer index, 128→136B transient Codec, world bytes unchanged.
- Вынес уже повторявшуюся bounded sorted insertion в
  `algorithm::insert_sorted_u32` для Level и live ECSDB; не
  добавлял вторую сортировку/registry. Shared heap_sort prototype
  measured 64 custom/10k p50 13.644→15.272ms vs insertion,
  поэтому verified common sorted-insert primitive вместо него.
  Actual ECSDB live parity at 4/64/4096 and 64/63:
  4096 p50 14.804→15.229ms, small4 9.120→9.432ms,
  p95 near parity; exact digests/data/world allocation.
- New `writer_projection_test`: actual mixed dense/sparse/tags,
  wide >64 authored composition, runtime tags/native-only entity,
  high active foreign fallback, same file byte-for-byte, missing
  required or invalid native value leaves existing save intact,
  read phase; Debug checked scope fallback excludes runtime reads
  and rejects missing required declaration, reordered custom schema
  load and stable parent. New standalone `examples/level` fixture
  and algorithm sorted insertion unit test.
- Actual save includes atomic file write and sync on Cloud filesystem:
  3 paired AB/BA CPU1 GCC14 Release process runs, 3 timed saves after
  warmup. Real document add/property/hierarchy, native load and
  roundtrip verified; median p50/p95 before→after (ms):
  - 0 custom /10k: 9.770→9.268 /10.094→9.572.
  - 64 /10k: 19.785→14.367 /22.400→15.919.
  - 1024 /10k: 117.185→13.677 /121.147→15.104.
  - 4096 /10k: 477.497→13.205 /514.134→13.709.
  - 64 /10k +256 foreign: 22.877→14.975 /28.248→15.531.
  - 1024 /10k +256 foreign: 125.908→21.042 /134.168→23.961.
  - 96 dense /10k: 165.305→150.912 /206.509→156.084.
  - 4096 /100k: 4804.276→137.744 /4953.498→142.351
    (34.88× p50). Exact file sizes/digests, requested world bytes
    and actual authored data across all paired runs; large case
    38,450,024 wire B, digest6f0b5779b88f43d6, world56,805,196 B.
  - Separate actual instrumented writer phase (10k /4096) membership
    preflight 240.902→1.764ms, component write + old second scan
    271.696→10.125ms; remaining file work not in these phases.
    For 0 custom preflight 0.486→0.606ms, component loop
    8.207→7.487ms; measured clock overhead, no claim of pure I/O.
    [Level guide and full measurements](docs/level.md).
- Root Cloud GCC14 Werror Release incremental 102 jobs, actual Bullet,
  Jolt5.7.0/Box2D3.1.1 + SDL/Mesa render/audio/TLS/examples/client ON,
  editor OFF. Exact named allowlist 249/249 (46.72s), relocated SDK
  12/12 inner native checks, procedural_style, module_boundaries.
  Standalone Level example 3/3 (0.19s); Debug Werror ASan/UBSan
  Level 4/4 (0.07s), Algorithm 5/5 (0.61s), ECSDB 10/10 (0.27s),
  checked access enabled (LSan disabled).
  Actual SDL/Mesa GL 5/5 (131.61s): render/UI, inventory interaction,
  Scarred Roads native combat/limb replacement + exact MatchSave reload,
  client smoke. Fresh inventory/restored frames inspected. Software GL,
  not owner GPU; no art change, FPS, .NET rerun, Win/macOS or WAN claim.
  Owner build/GPU and stable binary untouched.
- Next: profile actual Level V3 load/staging and schema-wide record passes;
  preserve old reader compatibility, required membership, stable parent
  conversion, compact history representation and atomic world replacement.
  Full roadmap and subsequent honest review remain open.

### 27 декабря — V263: ECSDB — компактная битовая карта Draft

- Профилирование actual `snapshot_encode_drafts`, `snapshot_visit`
  и composed spawn показало повторный проход по полному registry
  при кодировании Draft и два при создании native composition.
  Draft хранит одну bitmap presence по canonical schema ordinal вместо
  одного byte на тип, без второго списка IDs или per-row allocation.
  Один cursor проходит только ненулевые слова и установленные биты,
  повторно используется в обоих passes composition и shared codec.
  `draft_reset` очищает только bitmap. Native IDs по-прежнему
  сортируются для ECS, required validation и stable wire unchanged.
  GCC/Clang bit-index intrinsic, portable six-step fallback (исходный
  portable candidate тоже измерен и дал exact data).
- Память flags: 4096 → 512 B (−87.5%), 64 → 8 B; маленький каталог
  4 types: 4 → 8 B, явно отмечено. Actual compiled sizeof(Draft)
  48/align8 both versions, остальное native storage unchanged.
  Ни отдельного mutable registry scratch, ни второго authority.
- `draft_presence_test`: native IDs reversed, actual sparse/dense
  across 63/64/65,127/128/129,192 including tags, neighboring absence,
  overwritten native value/duplicate rejection, invalid validator,
  actual reserve/spawn, catalog-only Draft, all short wire boundaries,
  full reset and reuse after dense, exact live/draft/catalog wire.
  `examples/ecsdb/draft_demo.cpp` uses actual draft snapshot encode,
  validated visit and visit+spawn, presized world; every decoded row
  and actual spawned native payload is verified, then despawn.
- 100k actual rows, 3 paired AB/BA Cloud GCC14 Release processes CPU1,
  3 samples+warmup; median per-run p50/p95 before→after (ms):
  - 4096 schemas/4 reflected: encode 1014.148→16.958 /
    1018.473→17.206 (59.80×), visit 36.341→31.941 /
    36.875→32.394, visit+spawn 391.119→74.112 /
    421.185→74.652 (5.28×).
  - 1024/4: encode 286.637→13.972 /286.817→16.612,
    visit+spawn 146.830→67.786 /160.418→70.928.
  - 64/4: encode 26.097→11.973, 256/32: 151.544→89.011,
    4/4: 12.365→12.475 (near parity).
  - 64/63 near-full: encode 174.767→181.881,
    visit 424.579→457.008, visit+spawn 904.124→940.642;
    p50 +4%, +8%, +4% tradeoffs; 256/32 visit p95 increased.
    All wire sizes/digests, real values and requested ECS allocation
    bytes identical (4096/4: 6,000,040 B, 8146ba0ddd4cb190,
    world 6,509,864 B). Separate live V262/V263 tests at 4/64/4096
    and 64/63: same data/digests, no median p50 regression.
    [Full measurements and caveats](docs/ecsdb.md#compact-draft-presence-v263).
- Root Cloud GCC14 Werror Release incremental 170 jobs, actual Bullet,
  Jolt5.7.0/Box2D3.1.1 + SDL/Mesa render/audio/TLS/examples/client ON,
  editor OFF. Exact named allowlist 244/244 (46.90s), relocated SDK
  12/12 inner native checks, procedural_style, module_boundaries.
  Standalone examples 5/5 (0.97s); Debug Werror ASan/UBSan standalone
  ECSDB checked access 10/10 (0.24s, LSan disabled).
  Actual SDL/Mesa GL 5/5 (125.49s): render/UI, inventory interaction,
  Scarred Roads native combat/limb replacement + exact MatchSave reload,
  client smoke. Fresh inventory/restored frames inspected. Software GL,
  not owner GPU, no art change, FPS, .NET rerun, Win/macOS or WAN claim.
  Owner build/GPU and stable binary untouched.
- Next: profile real Level V3 writer's two schema-wide membership scans;
  preserve required-component admission, exact file order and stable
  parent adaptation, runtime-only exclusion. Reuse shared ECS projection
  only if measured; no second serializer. Full roadmap and subsequent
  honest review remain open.

### 27 декабря — V262: ECSDB — кодирование фактических компонентов

- Профилирование `entity_encode_status` / `snapshot_encode` обнаружило
  линейный обход полного immutable schema registry для каждой сущности.
  100k actual ECS rows, четыре reflected u32 (mixed archetype/sparse),
  обратный порядок native IDs, unreflected runtime tag: 4096 schema
  исходно p50 3273.886 ms. Не оптимизируем формат wire или доменную проверку.
- `ecs_entity_components` копирует реальные dense + active sparse IDs
  с общей generation-qualified проверкой; unsigned candidate traversal
  budget и bounded output. Нет дополнительных per-entity данных,
  mutable registry scratch, heap alloc или заимствованного storage.
  Проверяемый scheduler scope не разрешает broad membership projection;
  original scan выполняет исходные declared checks, включая absent
  schemas. Read phase, stale handles и limit сохранены.
- ECSDB переиспользует binary registry_find_component/registry_index,
  compact + canonical ordinal insertion sort в одном 256B stack buffer.
  Общая encode-функция для scan и упорядоченного projection, тот же
  portable field codec, signature, version, status и validation.
  Большие/плотные actual compositions и дорогой scan active foreign
  sparse pools не принуждаются к projection: output <= min(64,total/4),
  candidate visits <= total/2, registry <=16 remains direct scan.
  Initial candidate with dense 63/64 regression 208→340 ms and
  32 schemas +256 foreign active 35→64 ms was rejected and bounded;
  final paired results below instead.
- `codec_projection_test`: reverse native/canonical IDs, reflected
  sparse tag, actual unreflected dense/sparse tags, foreign active
  pool, exact unique bounded membership, capacity/work limits, every
  short buffer, empty/mixed full snapshot equals independent draft
  envelope byte-for-byte, wide 256-type actual composition fallback,
  invalid native domain value, read phase, checked access with all
  reflected reads/not runtime reads and undeclared-access violation,
  stale reused entity. Standalone example project
  `examples/ecsdb/snapshot_demo.cpp` uses real native snapshot_encode,
  verifies every decoded row and foreign control. No duplicate codec.
- Cloud GCC14 Release, 3 AB/BA process pairs pinned CPU1, three timed
  samples after one warm-up, 100000 actual rows + foreign control.
  Median per-run p50/p95 before→after (ms):
  - 4 schemas/4 reflected: 9.636→10.256 /11.212→10.950;
  - 16/4: 19.608→17.267 /19.616→19.185;
  - 32/4: 29.892→12.639 /30.943→15.151;
  - 64/4: 58.424→12.972 /71.499→13.616;
  - 64/63 dense: 168.784→177.266 /172.051→179.478;
  - 256/32: 336.964→130.567 /350.123→131.300;
  - 1024/4 +256 foreign: 812.088→59.250 /868.921→70.672 (13.71×);
  - 32/4 +256 foreign: 35.081→29.678 /46.805→34.705;
  - 4096/4: 3162.839→15.158 /3206.932→16.595 (208.65×).
  Exact sizes/digests/requested ECS allocation bytes agree across all
  pairs; 4096 case 6,000,040 wire B, digest 8146ba0ddd4cb190,
  world 6,510,052 B. Small and almost fully composed cases modest
  p50 regressions +6.4%/+5.0% noted, not universal speedup.
  [Full measurement and contract](docs/ecsdb.md#bounded-snapshot-encoding-v262).
- Root Cloud GCC14 Werror Release incremental 532 jobs, actual Bullet,
  Jolt5.7.0/Box2D3.1.1 + SDL/Mesa render/audio/TLS/examples/client ON,
  editor OFF. Exact named allowlist 241/241 (54.09s), relocated SDK
  12/12 inner actual runtime checks, procedural_style, module_boundaries.
  Native standalone example 3/3, Debug Werror ASan/UBSan standalone
  ECSDB checked access 9/9 (0.27s; LSan disabled).
  Actual local SDL/Mesa GL 5/5 (132.84s): render/UI, inventory interaction,
  Scarred Roads native combat/limb replacement + exact MatchSave reload,
  client smoke. Fresh inventory/restored frames inspected. This is
  software GL; no art change or GPU FPS claim. No owner GPU/build,
  no binary change, no .NET or native Win/macOS/WAN rerun.
- Next: profile draft-only presence traversals in `draft_encode_status`,
  `draft_composition` and reset/visiting. Do not introduce a second
  component database; measure actual draft/level consumers and preserve
  bounded validation, memory, stable schema ordinals and fallback.
  Full roadmap and subsequent honest review remain open.

### 27 декабря — V261: ECS — точная проверка зависимостей обмена

- Проблема в `exchange_components`: `ecs_exchange`,
  `ecs_remove_many` и `ecs_reserve_exchange` при удалении делали
  полный обход всех зарегистрированных компонентных типов, даже если
  они не принадлежат сущности (например, большой каталог модов).
  Проверка retained direct requirements переходит на настоящее
  sorted archetype signature и уже существующий список active sparse
  pools. Один внутренний `sparse_entry` подтверждает generation
  принадлежности и применяется также в `ecs_has`/`ecs_get`;
  не создаём дополнительный sparse reverse index, копию schema,
  аллокацию, per-entity память или изменение public ABI. Промежуточный
  вариант с повторным public ecs_has дал 314.274 ms на 256 active
  foreign pools; общий внутренний lookup в трёх парных runs — 130.755 ms.
  Final отдельное сравнение с исходной версией ниже. Проверки
  транзакции до reserve/commit, порядок приоритетов required values,
  atomic failure/retained membership и structural lock сохранены.
- `retained_dependency_membership`: 1024 зарегистрированных types
  (включая inactive guards), actual dense/sparse guards, foreign
  active pool в той же архитектуре, reserve и отказ удаления
  retained dependency, удаление root+dependency вместе, обратный
  exchange, сохранность exact handles/payload/foreign rows.
  Existing required tests включают OOM injection, runtime alignment,
  capacity failure, stale version и read/access guards. Standalone
  Release ECS 2/2 (0.18s); Debug Werror ASan/UBSan 2/2 (3.79s),
  LSan disabled; standalone example 4/4 (0.07s).
- Новый `examples/ecs/exchange_demo.cpp`: 100000 действительных
  ECS handles, 200000 native exchanges в каждой измеряемой паре
  (sparse old → dense next → sparse old), actual payloads,
  retained dense/sparse roots; 2 warmup и 5 timed cycles.
  Вне timing каждый row проверяется на точное значение,
  membership и checksum; foreign pool и world allocations
  проверяются после каждого цикла. Без дополнительных per-row bytes,
  прыжков через проверки и имитации работы. Четыре AB/BA process
  pairs на Cloud CPU1, GCC14 Release, median per-run p50/p95:
  - 6 types 26.658→25.735 /31.639→32.294 ms (почти паритет);
  - 64 types 46.562→25.624 /53.922→31.335 ms;
  - 1024 types 350.877→24.372 /414.495→27.556 ms;
  - 4096 types 1317.494→23.491 /1421.592→27.343 ms (56.08× p50);
  - 1024 types +256 extra active foreign pools 542.964→138.194
    /598.514→168.003 ms (3.93× p50).
  Все actual payload/guard/foreign checks, checksum 5000050000
  и requested bytes совпали; 4096-type scenario 7325332 B.
  Active sparse scan остаётся зависимым от active count, p95
  малого registry немного выше; не выдаём benchmark за FPS,
  whole-game 100k или прямой замер hardware cache misses.
- Cloud GCC14 Werror Release: полный root build 1075 jobs,
  render/audio/TLS/examples/client ON, реальные Bullet/Jolt5.7.0/
  Box2D3.1.1 ON (legacy Box2D2.4 и .NET в этом срезе отдельно не
  повторяли), editor OFF. 237/237 exact named tests (70.96s),
  включая 97 native physics tests/demos/bridge, ECSDB, jobs/schedule,
  Veinbash inventory/match, procedural_style, module_boundaries и
  relocated SDK 12/12 inner actual runtimes (три physics adapters,
  software GL и dummy SDL audio). Actual SDL/Mesa integration 5/5
  (161.93s): ECS render, UI demo, inventory popup/drag, Scarred Roads
  actual combat loss/replacement with exact save/restore, полная
  client interaction. 1280×800 inventory и restored prosthesis
  frames визуально проверены. Измерение Cloud software renderer,
  не производительность GPU владельца и не художественная приёмка.
- Без изменений игрового баланса/содержимого, no owner build/GPU,
  cap60 и стабильные бинарники сохранены. Повторный полный проектный
  аудит остаётся открытым после завершения дорожной карты.

### 27 декабря — V260: исключение лишней работы тихих голосов

- Подтверждённая причина: `modules/audio/src/audio.cpp` продолжал
  читать и интерполировать PCM каждого активного голоса, даже если
  источник вне дальности слышимости или bus/master gain точно нулевой.
  Один template-проход `mix_voice<Audible>` сохраняет прежний exact
  per-sample floating-point position/step, fmod loop wrap, one-shot
  completion и dezipper; silent variant только исключает PCM
  read/lerp/accumulation. Нет остановки или перезапуска голоса при
  телепорте камеры, умножения phase на block length, новых выделений
  или resident bytes; bus conservative peak/scale/count и порядок
  audible mixing сохранены.
- `--benchmark-spatial` использует существующие диагностические PCM
  fixtures (не новые игровые звуки): 48k stereo, 256 output frames,
  реальные 32/44.1/48k clips, 64-frame ramp, два source clusters,
  перемещение listener каждые 32 блока; после transition 1/8 voices
  слышимы, остальные остаются live. Сравнение baseline/candidate
  4 AB/BA native releases на одном Cloud CPU1 со всеми одинаковыми
  inputs. Время listener update исключено из mix timing. Median
  per-run p50/p95:
  - distant128 135.665→49.483 / 341.560→95.032 µs;
  - distant512 567.949→184.501 / 947.635→429.193 µs;
  - distant2048 2348.860→774.626 / 3940.401→1504.032 µs
    (p50 −67.02%; block budget 5333.333 µs).
  - dense16 21.175→21.309 µs, dense64 71.314→71.128,
    dense128 135.319→137.523 (+1.63%, p95 251.101→277.370).
    Не выдаём за ускорение всех workloads. Все шесть output digests
    exact во всех 8 runs; bytewise resumed samples совпали с continuously
    audible reference в regression.
- Тест `silent_clock`: 6 source rates (32/44.1/48/96k, 1, INT_MAX),
  loop, one-shot, irregular blocks, listener teleport, exact resume,
  generation/finish/unload, bus peak/scale/count, master/bus mute при
  активном gain ramp. Проверены реальные SDL dummy callbacks, ECS audio
  system, Veinbash client audio. Werror incremental full Release
  132/132 named aggregate (36.14s, включая SDK actual consumer), сначала
  targeted 8/8. Standalone audio ASan/UBSan 2/2 (0.36s), LSan disabled.
  Actual SDL/Mesa environment/client integration 2/2 (207.16s):
  126/121 draw starts, 4/31 rig stance contacts и 0/10 transfer poses,
  audio timing и cap 60 FPS PASS; это software renderer, не FPS GTX.
- Никакой новый игровой звук не генерировался; PCM fixture только
  числовой тест. Микс на Cloud измерен отдельно от game FPS и реального
  speaker/device queue; аппаратную задержку и качество слышимого звука
  не объявляем исправленными. Owner GPU/build не запускался,
  стабильные бинарники и cap60 не изменены. Документация актуализирована:
  standalone CMake, точная gain-ramp semantics и пределы проверки.
  Следом дальнейшая стабилизация ядра по ROADMAP, editor отложен.

### 27 декабря — V259: редактирование текста и единый SDL input adapter

- Проблема: common immediate/retained text reducer уже проверял UTF-8 по
  скалярам, но длинные строки, пути и команды редактировались по одной
  позиции; отдельные таблицы SDL клавиш в demo/Viewer, menu, console и
  inventory расходились. Добавлен один modifier bit `UI_WORD`: Ctrl+Left/
  Right, Ctrl+Shift+Left/Right и Ctrl+Backspace/Delete. Обе public widget
  траектории используют один allocation-free reducer, прежние буферы,
  cursor/anchor в byte offsets и один проход по скалярам. Существующая
  выделенная область удаляется целиком; без Shift движение сворачивает
  выделение. Unicode White_Space, ASCII identifier/punctuation runs:
  это явная token policy, не полноценный language-aware word/grapheme
  segmentation. Ни новых resident bytes, ни изменений размера UiInput,
  ни новой зависимости или копии текста.
- Один SDL adapter в существующем `examples/ui_input.hpp` заменяет
  три локальные карты клавиш и старую example-таблицу. Caller сохраняет
  разрешённый набор действий: menu Escape остаётся внешним Back, console
  Tab/up/down — completion/history, quantity popup — единственное место
  inventory clipboard. Keypad Enter, Ctrl+Shift, отказ от word modifier
  при Ctrl+Alt/GUI, repeat для движения/удаления и запрет повторного
  Enter/Space/clipboard проверены; никаких дополнительных OS clipboard
  обращений. Ядро UI по-прежнему не зависит от SDL.
- Один общий regression fixture для real immediate widget и ECS text
  field: ASCII punctuation, Cyrillic, emoji, NBSP, ideographic space,
  movement from middle, selection collapse, word delete и empty boundaries.
  Дополнительно fixture включён в тест установленного relocatable SDK.
  Первый aggregate обнаружил, что новый test-only include отсутствовал
  в SDK fixture; исправлен его явный copy list. Повторный запуск с
  SDL_AUDIODRIVER=dummy выявил конфликт с собственным SDL hint аудиотеста;
  штатный запуск без этого process env прошёл, без изменения аудиомодуля.
- Cloud GCC14 Werror Release: весь root build (render/audio/TLS/examples/
  client/Viewer ON, optional physics/editor OFF); 126/126 выбранных root
  и Veinbash CTest (34.80 s, в SDK также 9 actual consumer runtimes,
  включая software GL/SDL audio dummy), procedural_style, module_boundaries,
  dependency fixtures. Ещё 12/12 actual SDL/Mesa integration (77.24 s):
  UI GL, UI demo и focus-scroll, два Viewer, connect menu с отдельным
  локальным сервером, save menu, inventory popup, native console/debug,
  exit и seed menu. Actual demo SDL event structures проверили
  Ctrl+word selection/deletion и keypad Enter, итоговое имя Rune А,
  1120×700 framebuffer визуально проверен. Также проверены реальные кадры
  Connect (1280×800), Console (1280×800), Seed (960×640, 314159265 Ready).
  Console реальной игры
  проверяет редактирование команды echo и отправку keypad Enter;
  seed menu — исправление невалидного draft через Ctrl+Shift+Right/Delete.
  Inventory smoke проверяет обычный popup/drag, отдельный физический
  quantity dialog не заявляется проверенным end-to-end.
- Standalone UI Release Werror 9/9 (0.05 s), Debug Werror ASan/UBSan 9/9 (0.17 s), включая реальную
  FreeType atlas fixture и обе edit paths. LSan disabled из-за ограничений
  Cloud; это не подтверждение отсутствия всех утечек. Реальные кадры —
  software Mesa, не GTX владельца, не измерение FPS. Нет заявлений
  о native IME/preedit, bidi, shaping или Windows/macOS. Editor отложен.
  No owner build/GPU run; стабильные client/server binaries и лимит
  60 FPS не изменены. Следом продолжить широкое улучшение модулей ядра,
  а не объявлять весь roadmap закрытым. Оригинальный локальный Astra
  review от 23.12 сохранён отдельно, SHA256 сверена; полное повторное
  ревью после выполнения плана остаётся открытым, старый review не заменён.

### 27 декабря — V258: общая сортировка физических событий

- Изолированное профилирование реального Box2D3 fixed loop, 100000 тел × 180
  ticks, четыре исходных arranged fixtures: capture (native traversal +
  callback/hash) p50 34.468–73.424ms, сортировка уже упорядоченных 100000
  контактов p50 0.225–0.250ms. Не оптимизировали этот дешёвый случай.
  Новый benchmark `--interleave-lanes` создаёт те же реальные тела
  попеременно в разных рядах; упорядочивание стало существенной затратой.
- 2D/3D общий `pair_history.cpp`: точный ordered fast path, сравнение
  для маленьких наборов, существующий in-place radix по полному 64-bit
  ключу первого EcsEntity, затем второму внутри каждого равного run.
  Оба index и generation участвуют в порядке, без второй копии
  пар/дополнительной памяти на тело и изменения ABI. Hash/capacity,
  positive-gap existing-only policy, atomic commit и merge неизменны.
- Из полного реального native trace в tick 121: 100000 пар, 316
  adjacent inversions. 31 AB/BA replay: heap p50 20.448ms → radix
  10.612ms, p95 28.353 → 14.112ms; shuffled replay — только отдельный
  контроль перестановки, не игровой benchmark.
- Actual same-executable paired AB/BA, обе сцены 100000 dynamic octagons,
  180 ticks, raw final contacts 199683, exact ordered event digests,
  counts and core/ECS byte totals unchanged. Mean of two measured
  p50/p95 values (ms):

  | Fixture | sort p50 raw → radix | sort p95 | tick p50 | tick p95 |
  |---|---:|---:|---:|---:|
  | Interleaved native lanes | 17.934 → 9.455 | 24.997 → 13.299 | 105.306 → 92.557 | 162.756 → 162.205 |
  | Arranged lanes | 0.236 → 0.225 | 0.411 → 0.493 | 80.377 → 78.093 | 146.987 → 130.654 |

  Interleaved sort -47.28%, fixed tick p50 -12.11%, p95 essentially
  unchanged. Arranged sorting remains cheap; p95 slightly worse there.
  Не 60Hz и не полный игровой FPS. Native capture остаётся основной
  затратой, дальнейшие speculative physics micro-optimizations
  отложены в пользу broader core roadmap.
- Новый shared regression: 1/255/256/1024/100000 exact pairs, repeated
  a keys and unique a keys, both generations, reversed duplicate,
  shuffled and ordered snapshots, generation replacement Begin/Persist/End,
  positive-gap existing-only and capacity/step bounds.
- Проверки: Linux Release Werror/TLS core 84/84 (23.96s), standalone
  25/25 (2.47s); ASan/UBSan actual instrumented Box2D3 SDK core 84/84
  (37.82s), standalone 25/25 (43.34s), LSan disabled. Legacy
  Box2D2.4/Bullet/Jolt Werror/TLS 106/106 + standalone 22/22.
  No owner GPU/build or push;
  stable binaries unchanged; no LSan/cross-platform claim.

### 27 декабря — V257: pair-only 2D contact history

- Backend2D ABI10: optional `contact_pairs` capability with raw callback
  prerequisite; Box2D2.4 and custom backends without it use ordinary raw
  traversal. Shared native feature evaluation; after an exact matching
  stored solver feature at nonpositive final separation, skip remaining
  witnesses for the same root. Public raw geometry/normal/impulse remains
  complete. The existing lazy root epoch map is reused (one uint32 per
  configured root only when needed), no extra per-body storage; table +8B
  on the tested 64-bit platform. No 3D or component ABI change.
- Real primitive, edge, compound and chain native oracles compare every
  pair to an actual full solved witness, including generation wrap in
  the epoch map. Twin worlds exact for 300 ticks, including reuse of
  entity generation, sensor toggle and motion: Begin 5, Persist 593,
  End 3, 897 raw points and 905 overlap events. Both raw and pair-only
  paths preserve positive speculative rejection and atomic overflow.
- Identical executable, raw fallback vs pair-only, AB/BA repeated four
  scenarios, each 100,000 dynamic bodies for 180 ticks. All raw point
  counts, exact ordered event digests and core/ECS byte totals match.
  Mean of two measured p50/p95 values (ms), **not game FPS**:

  | Fixture | p50 raw → pair | p95 raw → pair |
  |---|---:|---:|
  | Edge + octagons | 99.387 → 98.732 | 161.834 → 166.754 |
  | Chain + octagons | 103.328 → 98.753 | 185.923 → 172.788 |
  | Compound octagons | 235.711 → 236.270 | 399.568 → 434.916 |
  | Circles + 20k sensors | 89.287 → 93.996 | 133.480 → 175.665 |

  Mixed performance: no general speedup claim. Chain improved; circle
  and compound tails worsened on this noisy Cloud run. Investigate
  isolated history cost before adopting more aggressive optimization.
  Raw final points respectively 199683, 199810, 227262, 100000;
  100000 generation-qualified final roots in each. 60Hz remains open.
- Release Linux Werror/TLS: 83/83 core (24.98s), standalone 24/24
  (2.47s). Actual instrumented native SDK ASan/UBSan core 83/83
  (41.89s), standalone 24/24 (43.61s), LeakSanitizer disabled.
  Legacy Box2D2.4/Bullet/Jolt Werror/TLS aggregate 105/105 and independent
  physics2d CMake 21/21.
  No owner GPU/native build, binary or push; no Windows/macOS/WAN claim.

### 27 декабря — V256: native terrain chains Box2D3

- Реальные b2CreateChain, авторские ghost vertices, открытые/замкнутые
  цепочки; static/kinematic, общий AssetServer/ECSDB, единый root shape
  budget. Native closed loop требует минимум 4 vertices; loop из 3
  отклоняется без подмены формы. Ray односторонний, shape casts
  двусторонние в SDK 3.1.1; CCD с передней стороны, проход с обратной.
- Native oracle: 195+250 плоских и 195+100 наклонных circle/polygon
  witnesses; 0 unmatched, положительные separation не выдаются за контакт.
  Проверены швы, ghost geometry, root dedup, stale ID, reload, sensor,
  kinematic chain и совместимость joint.
- 180 ticks, 10k/100k реальных dynamic bodies и цепочек:
  circle+sensor p50/p95 4.761/10.150 ms (10k), 88.909/139.657 ms (100k);
  polygon 7.231/13.877 ms и 98.733/157.843 ms. Все 100k тел проверены,
  polygon final native points 199810; contact begin 100k, persist 13.6m,
  end 0. 100k circles: 10k sensors, 1.48m overlap persists.
  Это не 60 Hz. Wide volume остаётся дорогим.
- Одна цепочка из 100k native segments: 100k sweeps p50/p95
  0.82/1.04 µs; 128 wide volume queries 28.312/42.025 ms.
  Asset payload 800131 B, core 900/912 B (не включает native SDK).
- Linux TLS Release -Werror 83/83 (25.16 s), ASan/UBSan 83/83 (38.03 s),
  standalone native demo 24/24 Release (2.23 s), 24/24 ASan/UBSan (42.98 s);
  legacy Bullet/Jolt/Box2D2.4 TLS 105/105 (28.23 s), demo 21/21 (2.34 s).
  LSan отключён; GPU, Windows/macOS и реальная RTS производительность
  не проверены. Следующий шаг: точная оптимизация contact history без
  потери native raw manifold.

### 27 декабря — V255: native multi-fixture compound roots Box2D3

- One actual native body per ECS compound root, real authored circle,
  oriented box, strict convex polygon and static/kinematic finite edge
  children. Shared shape admission, reusable geometry scratch only
  sized by highest actual compound, no retained per-root geometry
  copies. Actual native uniform density/COM/inertia with one mass
  update after all fixtures; preserve authored origin/COM velocity.
  Native reverse-list float aggregation checked before publication;
  SDK recentered integral guards ≤1% relative COM inertia error.
  Independent native C17 probe:2671 positive but inaccurate (>1%)
  aggregate cases among90×41 offsets/radii. Actual fixture rejects
  offset4m/radius10mm example (1.725%), no silent SDK clamp.
- Native C17 cold construction A/B (three alternating paired samples,
  identical actual mass/COM/inertia): 1000 shapes on one body native
  update per fixture5.636ms→single batch.881ms (6.39×);
  10000 shapes629.228→11.917ms (52.80×). This measures native cold
  construction policy, not game frame speed.
- Actual mass5kg, unequal circles COM .4m, inertia3.73125; mixed rotated
  triangle/circle COM .50344/.14934 and inertia10.01671 against analytic
  geometry. Native CCD mixed compound control x=.90000 vs enabled−.19500,
  momentum vx1.46918 on next solve. Joint retirement/recreation, native
  wake on moved fixture, actual gap/ray/cast/volume, exact generation.
- Native contacts use actual shape-pair adjacency (max8 with body cap4);
  720 exact compound final feature witnesses,240 dynamic/dynamic, no
  duplicate pair traversal. Root history dedups actual pairs. Actual4
  SDK sensor shape pairs→one root pair, volume four shapes→two roots,
  sensor-only/ignored/early stop, native joint suppression marked once.
  Lazy shared root-epoch map only for actual multi-proxy worlds; exact
  epoch rollover and stale historical native shape snapshots after
  last compound removal validated. Primitive worlds no root stamp.
- Actual 100k circle compound roots (200k fixtures),316 floors,
  10k sensors;180 ticks,200k final witnesses, actual support both
  sides every root, Begin100k/Persist13.6m/End0 and sensor Begin10k/
  Persist1.48m/End0; p50/p95 122.284/256.526ms, native solver p50
  19.385ms, adapter90.492ms, full29.426s. All transforms/roots verified.
  100k polygon compounds (200k actual octagons):227,262 final features,
  13,631 roots both support sides/86,369 one side; all100k supported,
  root pairs Begin100k/Persist13.6m/End0; p50/p95 203.120/352.874ms,
  native sleeping solver p50 5.98µs, adapter188.056ms, full39.286s.
  Independent actual SDK at coordinate y258/1800 has two positive
  final separations (1.9–5.84µm) on one child despite stationary root,
  so verifier reports actual nonpositive witnesses rather than
  fabricating four points. Stable60Hz is not established.
- Linux Cloud -Werror TLS Release82/82, ASan/UBSan82/82 instrumented
  native 3.1.1, standalone v3 demos17/17 both. Legacy Bullet/Jolt/
  Box2D2.4 TLS105/105 and legacy demos21/21. ABI9 unchanged; LSan
  disabled; owner binary/GPU, native Windows/macOS and actual game
  FPS untouched. Next: native AssetServer chain terrain fixtures;
  after parity, measure/optimize actual root-pair history cost.

### 27 декабря — V254: точные нативные 2D polygons и finite edges

- Один owning native shape admission path, C ABI/ECSDB schema unchanged.
  Native 3.1.1 hull may weld or drop vertices; accept only exact cyclic
  CCW authored vertices, use actual SDK zero-radius polygon. Genuine
  finite two-sided static/kinematic segment, no dynamic zero-area body.
  Native final segment/circle and segment/polygon features use actual
  stored solver impulses (no fabricated second feature).
- Independent C17 SDK probe: native COM inertia from origin subtraction
  can stay positive yet inaccurate. In 90×40 authored offset/width
  candidates, 1618 with positive unit and actual COM inertia deviate
  >1% versus the same SDK integral at a translated near-COM origin.
  Example .025m triangle offset 2m: .00041008 vs .000416668 kg·m²
  (1.581%). Reject native cancellation/inaccuracy rather than silently
  change authored mass/geometry. Cold native recentering check is skipped
  for exact centered geometry; no resident duplicate shape. Native
  exact triangle mass6kg, COM(2/3,1/3), inertia5/3; COM velocity restored
  after shape creation. Actual ECS native welded-hull rejection retains
  prior published pose and pending load, with explicit world fault.
- Native contact oracle with finite edge above/below: 639/638 exact
  stored-feature final witnesses, 105/104 multipoint pairs, 149/150
  positive points excluded (both circle and polygon contacts), prior
  primitive oracle unchanged712. Native segment ray from both sides,
  finite endpoint miss, rotated actual cast fraction .4025 (native slop),
  real volume and sensor overlap/end, kinematic movement and generation
  retirement. Actual polygon CCD control x=.90000 vs enabled−.19500,
  real target momentum on next native solve. Shared Lua→ECSDB canonical
  polygon restores real triangle and empty AABB corner.
- Actual single-worker Release four substeps,180 ticks, every dynamic
  octagon/resting transform and final contact witness verified:
  10k polygons+100 box floors p50/p95 6.693/13.437ms (20,000 final
  witnesses); same with finite edges 5.623/11.713ms (19,916).
  100k polygons+316 box floors 93.495/149.829ms (200,000 witnesses)
  and finite edges 78.961/141.400ms (199,683 witnesses), all 100k
  root pairs and Begin100k/Persist13.6m/End0 in both. Native 3.1.1
  finite edge may have one valid feature rather than two; no fake count.
  Full process19.354s box,16.508s edge; core37,352,192B, ECS26,890,776B
  (excludes SDK and backend buffers). Different solver geometry/witness
  count, no equivalent speed ratio. Same 100k edge case with history
  disabled but identical final raw witness count: p50/p95 30.601/98.375ms,
  full10.655s, core32,703,560B. Contact history cost diagnostic, not an
  equal-feature speedup; adapter dominates sleeping workload, stable60Hz
  not proven.
- Linux Cloud -Werror TLS Release80/80, ASan/UBSan80/80 instrumented
  native 3.1.1, standalone v3 demos14/14 both. Legacy Bullet/Jolt/
  Box2D2.4 TLS105/105 and demos21/21, additional actual legacy edge smoke.
  CPU preset and relocated SDK consumer included. ABI9 unchanged; LSan
  disabled; owner binary/GPU, Windows/macOS and actual game FPS untouched.
- Next: actual native compound and chain multi-fixture bodies; dedup
  root-level volume/sensor results, correct bounded native shape adjacency,
  native mass/COM aggregation, no unsupported capabilities advertised.

### 27 декабря — V253: нативные 2D joints Box2D3

- Native rigid rod and revolute motor/limits, authored both local anchors
  and reference angle through existing Constraint2D schema; no synthetic
  transform changes. Bounded native ID slots allocated only when requested,
  explicit native dependency retirement; same ECS generation-safe relation
  lifecycle, body replacement, capacity and failed-publication tests.
- Native joint destruction alone does not buffer broadphase proxies.
  Re-enable native collision before destruction to restore actual solid
  contact discovery; other suppressing joints remain authoritative.
  Independent native C17 probe confirms a live suppressing joint still
  gives one exact sensor overlap. Native 3.1.1 sensors ignore joint filtering: apply common authored
  collide_connected semantics to authentic sensor witnesses through
  actual native joint adjacency, reusable bounded scratch, no per-body
  duplicate registry. Reject native rod/angle clamps.
- Shared actual ECS fixture: rod 2.00018m at authored 2m, reauthor 1.5m,
  replace body, stale endpoint and exact explicit rebinding. Revolute
  motor at reference .2 rad hits actual +.70025/-.30025 rad; both local
  anchors and free impulse checked. Raw native solid suppression with
  two links, restoration without moving endpoints, slot reuse, sleeping
  endpoint wake and unrepresentable ranges pass.
- Actual single-worker Release 10k dynamic +10k anchors+10k rods,180
  ticks: maximum length error .709mm, full p50/p95 12.098/18.117ms,
  native solver p50 9.562ms. 100k dynamic+100k anchors+100k joints
  (300k ECS entities): all verified, max length error .739mm, p50/p95
  147.682/188.679ms, native solver p50 119.833ms, adapter p50 27.639ms,
  end-to-end53.300s. 100k core46,000,640B; ECS63,681,672B, excludes
  native SDK and backend allocations. This active joint workload is not
  60Hz, and neither core timing nor count means full game scale.
- Linux Cloud -Werror TLS Release77/77 and ASan/UBSan77/77 native v3
  (instrumented 3.1.1); standalone v3 demos11/11 both, legacy
  Bullet/Jolt/Box2D2.4 TLS Release105/105, legacy demos21/21. LSan disabled, native
  owner GPU and stable binaries not touched. ABI9 unchanged.
- Next: actual native convex polygon/edge body fixtures, then compound
  and chain. Do not silently weld authored hull vertices or fabricate
  multi-shape root witnesses; review high-degree linked-sensor adjacency
  cost when scaling multi-fixture sensor traversal.

### 27 декабря — V252: реальный native solid contact в Box2D3

- Native probe establishes stored manifold geometry is from before
  integration (rotated box: max point delta3.144cm, separation delta5.617cm).
  Positive speculative contacts are real SDK candidates, not penetrations.
  First CCD frame can have final overlap without a stored solver feature.
  Native 3.1.1 totalNormalImpulse is distinct from stored normalImpulse.
- Native actual circle/box final-pose collision manifold, only nonpositive
  separation points with exact matching stored native feature ID, actual
  stored normalImpulse scalar; no invented impulse, not a native hit event.
  Dynamic contact index only on history config or explicit raw visitor;
  dormant worlds no extra body index. Bounded reusable native adjacency
  scratch, dynamic/dynamic once, multipoint shared ECS pair history.
- Native oracle across240 steps: 712 exact matching witnesses, 150
  multipoint pairs, 76 positive points excluded, 191 dynamic pairs, max
  actual final point correction11.046mm. Contact begin/persist/end,
  exact stale and reused generation, sensor switch, speculative positive
  gap, budget fault atomicity tested.
- Actual ECS fixed loop: 100k circles+316 floors,180 ticks, all100k
  final native contact witnesses verified; Begin100k / Persist13.6m / End0.
  End-to-end11.704s; p50/p95 49.045/91.478ms, native sleeping median p50
  5.63µs, adapter p50 45.038ms; core21,903,576B excluding native SDK.
  No stable60Hz or numerically identical comparison to legacy2.4.
  Final cloud Release Werror/TLS76/76, ASan/UBSan76/76; native demos9/9
  both, legacy103/103 and21/21. Instrumented SDK; LSan disabled.
  No owner build/GPU/new push. Next: genuine native constraints, edges,
  polygon/compound/chain.

### 27 декабря — V251: настоящие нативные 2D-сенсоры Box2D3

- Actual native non-response shapes, both sensor/visitor event flags,
  native final-pose overlap snapshot, shared canonical ECS Begin/Persist/End.
  Native 3.1.1 permits static/static, static/kinematic and sensor/sensor
  pairs; no artificial v2 eligibility fallback. Bilateral filters,
  dynamic sensor mass/inertia, no physical response or sensor CCD,
  non-waking edit/removal of sleeping neighbour, native generation reuse
  and faulted history capacity without partial ECS pose/load commit tested.
- Lazy adaptive dense uint32 sensor slots, one shared native shape-ID
  scratch with short-read fast path and exact refill on truncation. No
  ordinary per-body cache, no world walk for raw overlaps. Cold swap
  removal validates actual native dense index; invalid native shape
  generations skipped, live root identity exact. Native SDK memory
  separately owned; bounded ECS history does not cap SDK internal allocations.
- Actual independent geometry differential: 64 final-pose snapshots,
  91,648 eligible native candidate pairs, 1,615 exact matches (172
  sensor/sensor), no duplicate emissions. 10k casts (7,111 hits/2,889
  misses) and 10k volumes (2,174 matching roots), all three sensor modes
  tested against native exhaustive geometry.
- Actual lane tests 100,000 dynamic circle bodies +316 floors, 180 ticks,
  including 10,000 and 100,000 real sensor fixtures, no fake manifold or
  contact history. Every committed transform and every actual overlap pair
  validated; max lateral drift0, max vertical error0.244mm, final speed0.
  Begin10,000/100,000, Persist1.48m/14.8m, End0. Active 60Hz still not
  reached; controlled before/after details in validation.
- Isolated alternating raw snapshot benchmark, 100,000 actual native
  pairs ×128 scans per run, 6 runs with exact root sequence checks:
  median p50 14.532→5.870ms (−59.6%), p95 19.589→8.285ms. No extra
  per-body query state. Full scheduled scene does not show speedup:
  median core p50 108.657→115.396ms, p95 191.277→202.969ms;
  adapter p50 49.118→49.316ms, native solver variability.
  Do not extrapolate raw enumeration timing to whole frame.
- Final 10k-region scene tick p50/p95 33.357/112.030ms; 100k-region
  final maximum ticks392.158–458.235ms. Final cloud Release Werror
  with TLS75/75, ASan/UBSan75/75; demos8/8 both, legacy103/103 and21/21.
  Instrumented native SDK, LSan disabled. No owner build/GPU/new push.
  Следующий этап: точная семантика реального solid contact / impulse.

### 27 декабря — V250: реальные query shape cast и volume в Box2D3

- Native `b2World_CastShape` / `b2World_OverlapShape` for actual circle,
  oriented box and strict convex polygon sources at authored poses;
  targets remain real native primitive bodies. Shared query slot resolution,
  filtering, exact ignored generation, bounded transactional sorted
  publication, stale/overflow controls; no extra per-body cache or
  temporary physics bodies. Native 0.5mm overlap tolerance explicitly
  verified. Global early stop preserved across the three native trees.
- Independent exhaustive native geometry oracle: 10,000 casts
  (8,392 hits, 1,608 misses) and 10,000 volumes (3,203 actual matching
  roots), exact sets/nearest native witness checked. All three native body
  motion types, source orientation and category/mask filtering.
- Actual scheduled ECS lane fixture: 100,000 dynamic circles +316 floors,
  180 ticks, 100,000 local sweeps p50/p95 1.00/1.39µs and 100,000 local
  volumes .43/.73µs; all actual roots/witnesses verified. One-hit stage
  increases core allocation by exactly12B versus V249 (no per-body query
  data). Actual 99,541 static bodies, 1,000 long diagonal sweeps p50/p95
  16.94/23.19µs. Broad volume of all99,541 roots costs p50/p95
  47.187/54.827ms (16 complete sorted sets). No stable60Hz whole game claim:
  lane core tick p50/p95 10.479/74.372ms, max214.952ms.
- Native query backend code isolated from body lifecycle by responsibility.
  Backend ABI9 unchanged; native contact/sensor history, body polygon,
  edge, compound, chain and joint capabilities still explicitly unsupported.
  Final cloud Release -Werror with TLS 74/74 and ASan/UBSan 74/74;
  native demos7/7 both, legacy root103/103 and standalone21/21.
  Sanitizer native SDK instrumented; LSan disabled. No owner build/GPU,
  Windows/macOS/new push. Next: genuine native sensor final-pose semantics
  and contact data.

### 27 декабря — V249: нативный Box2D 3.1.1 через ECS

- Optional exact 3.1.1 dependency, mutually exclusive with 2.4.x in the
  same build. Native Backend2D ABI 9 adds explicit native substeps;
  legacy iterations still required for 2.4, no silent conversions.
  Source API, installed SDK consumer and explicit CPU presets tested.
- Actual native world/slot lifecycle, static/kinematic/dynamic box/circle,
  mass/inertia, loads, rays and ordinary static plus opt-in dynamic CCD.
  Generation-qualified ray hit, ties, high filter bit, sleeping support
  move/remove, separate concurrent native worlds and exhaustion/reuse
  of the pinned SDK's world registry verified. No new native worker pool.
  Native 3.1.1 dynamic CCD control x=.900m vs bullet x=−.075m
  (no claimed same-tick transfer of impulse).
- Actual ECS fixed-loop profile: 100,000 dynamic circles +316 real
  floor boxes, 180 ticks, explicit four native substeps, one worker.
  All three runs verified each body and each supporting floor by native
  surface rays, max horizontal drift0, vertical error0.244mm, final speed0.
  End-to-end 7.525/7.026/6.255s; median core tick p50 12.043ms,
  p95 88.293ms, max239.940–272.219ms. Core allocation17,254,944B,
  ECS allocation18,864,712B, native SDK memory separate. Unlike V248's
  legacy history workload, native manifold/history is not enabled/available;
  not a numerically equivalent solver or stable60Hz proof.
- Final cloud Release -Werror 73/73 with TLS; ASan/UBSan 73/73 using
  separately instrumented upstream 3.1.1; legacy Bullet/Jolt/Box2D2.4
  Release 103/103, standalone legacy demos21/21, v3 demos3/3 Release +3/3 ASan/UBSan.
  Native SDK conflict / wrong version fail configure; relocated SDK tests
  pass. Leak detection disabled, no owner build/GPU/Windows/macOS/new push.
  Next: genuine native swept/volume queries, sensors and contact semantics;
  no false capabilities for unsupported shapes/assets/joints.

### 27 декабря — V248: native Box2D TOI stall diagnosis and v3 feasibility

- Actual 2D 100k dynamic +316 floors,180 ticks and contact history.
  Temporary phase profiling: registration/create/spawn/schedule ~110ms,
  cleanup ~9ms, total142.898s, fixed loop142.747s; one tick130.703s.
  A second run with official b2Profile measurements identifies tick43:
  native108.286s, SolveTOI108.239s (99.9565% of that native step).
  Not ECS cold startup or teardown. Box2D2.4.1 scans the global contact
  list repeatedly for ordered TOI events; see official sources in
  [validation](docs/validation.md). Do not silently disable CCD.
- Pinned official Box2D3.1.1 release, single worker, continuous enabled,
  actual native-only 100k +316 floors/180 ticks/4 native substeps.
  Three repeats: total native steps4.512/3.913/4.023s; worst tick
  416/317/236ms (not stable60Hz), p95 median65.479ms. All three
  verify 100,000 bodies/floor contacts, Begin100,000/End0 and max
  horizontal drift0, vertical error0.000244m, final speed0.
  Raw native fixture only, not a numerically identical solver or integrated
  Veingine backend. Existing 2.4.1 backend unchanged.
- Standalone explicit [diagnostic example](examples/physics2d_box2d3_probe/README.md)
  exact SDK with native lane smoke and a thin-floor CCD control:
  continuous y=.105000049, discrete y=−.666666746 (actual tunnel).
  Both tests2/2 with -Werror. Default engine does not build the probe.
  Next optional Box2D3 adapter must implement and test actual complete
  contracts without replacing existing backend or introducing hidden
  native thread pool. Live production semantics not yet integrated.
  Temporary profiling restored, existing engine sources byte-identical
  to V247; full Release -Werror root106/106 (26.07s) after restoration.

### 27 декабря — V247: adaptive physical body index

- Shared native 2D/3D body index chooses direct entity-index storage only
  when exact ECS capacity is no larger than the original bounded hash map.
  Larger sparse ECS domains retain the original hash/backshift; generational
  equality, dense swap/free-list and stable per-world allocation retained.
  No API/ABI change, no added per-body bytes. Actual C++ x64 layouts:
  3D world648/slot124/row96B, 2D world592/slot92/row72B unchanged.
- Actual Bullet/Box2D tests with entity capacities 9 and128, same body
  capacity5, highest actual index, removal/swap, reused generation,
  stale ignore before sync and exact native overlap after sync pass.
  Exact core allocated-byte reduction28 in compact domain; sparse storage
  stays the original 16 entries. New independent shared slot index
  test: 1,000,000 operations and 7,714,024 exact oracle comparisons
  across both dimensions, compact/equal/sparse configurations; pass.
  Standalone physics with all three native backends disabled: actual
  -Werror index test1/1; executable runtime dependency libc only.
- Real 100k Jolt first paired run: core24,249,673→23,601,101B
  (-648,572 bytes exactly), final y=.38 and zero lateral drift.
  Actual 100k Box2D plus316 lane floors (180 ticks, contact history):
  core22,550,888→21,903,576B, exactly647,312 bytes saved. All100,000
  bodies and contacts verified, Begin100,000/Persist13,700,000/End0
  identical. Three alternating Jolt pairs: median total p50
  17.794→14.085ms, adapter/consumer 15.194→12.686ms, p95
  190.727→168.312ms; ranges overlap (final p95 up to211.460ms).
  Native solver median .01129→.01042ms. Three alternating Box2D
  pairs: total p50 46.384→40.310ms, adapter 22.592→22.198ms,
  p95 183.465→166.540ms; native solver 20.603→17.747ms changes
  too, so no attribution of total timing to the index. All six
  runs per dimension retain exact memory/fixture outcomes.
  Actual release -Werror index/native tests3/3, demos/registration
  59/59 (7.38s), full root106/106 (26.52s). ASan/UBSan index/native
  3/3, demos/registration59/59 (100.20s), root106/106 (52.37s).
  No LSan, owner GPU/build, native Windows/macOS or stable 60Hz/game FPS
  assertion.

### 27 декабря — V246: measured native 3D adapter hot path

- Real 100k sphere + triangle-floor workload, temporary per-phase
  instrumentation (restored, not a production dependency): median gather
  7.296ms, authored matching 2.186ms, native sync 1.954ms, staged
  output read/validation 7.736ms, final commit 1.983ms; native step .013ms
  in this mostly sleeping workload. Independent phase medians do not sum.
- Actual Jolt native read now takes one locking BodyLockRead and captures
  pose plus both velocities under that lock; staged bodies are supported,
  invalid native body refuses without output mutation. Three alternating
  pairs baseline/candidate: adapter/consumer p50 median 20.888→19.816ms,
  total p50 23.828→22.292ms, p95 210.716→193.958ms; variation and physical
  active-tick misses remain. Not a game FPS claim.
- Common 3D gather reuses exact previously validated authored descriptor
  from the same generational live slot and immutable world limits, using
  the same comparison for reconciliation; new or changed descriptors
  receive full validation. Velocity/pose/sensor/asset/compound validation
  remains independent. No added per-body memory; one duplicate collider
  comparison removed. Native Jolt and Bullet tests passed.
- Fused step: mesh staging borrows existing row storage once; primitive
  rows write the existing sentinel directly, actual mesh rows still use
  AssetServer validation, source-count checks and revision equality.
  Exact unit quaternion normalization skips the identical multiply/divide.
  Five alternating actual 100k pairs baseline→fused: p50 24.567→19.167ms
  (-22.0%), adapter/consumer p50 22.497→18.105ms (-19.5%),
  p95 217.353→217.156ms (essentially unchanged), core24,249,673B unchanged.
  Zero measured lateral drift, height .38. Active 10k half-CCD burst
  (five pairs), p50 27.582→27.724ms (+0.51%; no speedup), p95 variable
  44.343→36.070ms, 60k actual stops and 60k discrete crossings per run;
  core2,371,944B unchanged. Not stable 60Hz or game FPS.
- Temporary per-tick digest of exact bit fields for every actual body:
  baseline/fused identical across 180 grid ticks (100,001 bodies), 600
  compound mesh ticks (1001), 180 Bullet triangle ticks (65) and 12 active
  mixed native CCD ticks (1001). Restored production instrumentation.
  Final real native demonstrations and registration 59/59 (8.63s),
  ASan/UBSan 59/59 (109.82s), full optional root Werror105/105
  (24.83s), ASan/UBSan105/105 (47.79s). Leak detection disabled; no
  owner hardware, Windows/macOS or game FPS assertion.

### 27 декабря — V245: Jolt process runtime ownership and physics demo registration

- Official Jolt5.7.0 release tar hash matches pinned source, independent
  isolated profiler-disabled/assert-enabled x64 SSE2 build. Global SDK
  runtime uses shared native constinit mutex; initial lock failure returns
  without world, admitted unlock/release failure diagnoses and stops before
  continuing. Guard nonzero runtime users and actual factory before
  decrement; preserve separate native worlds and last-user teardown.
- Actual standalone Jolt9/9 (.38s), eight concurrent native worlds across
  two owner threads and four complete process-runtime cycles; independent
  gravity and exact cleanup, initial-lock error plus two child admitted
  lock/unlock failure controls. Existing native solver/queries/CCD/compound
  tests intact; no physics algorithm change.
- Native full optional aggregate before demo fix105/105 Werror (16.36s),
  ASan/UBSan105/105 (29.05s) with instrumented official profiler-disabled
  Jolt SDK, Bullet3.24, Box2D2.4.1 and actual .NET. Broader demo sweep
  found all21 2D demos failed before solver creation: stale component
  capacity24, actual scene4 + physics21 =25. Fixed by exposing module
  component counts statically checked against owning registration tables;
  both dimension demos size exactly from those counts. Exact-capacity
  and one-short atomic-refusal regression added. After fix: 59/59 native
  demonstrations and registration (8.78s), 21/21 actual Box2D demos under
  ASan/UBSan (19.86s), full root Werror105/105 (18.67s) and ASan/UBSan
  105/105 (27.77s). Actual Jolt 100k spheres + floor, 180 ticks, final
  y=.38; core23,449,448 B, tick p50/p95 21.408/197.524 ms, median native
  step .01121 ms and adapter/consumer20.54484 ms. Not stable60Hz; no
  claimed speedup. ASan leak detection disabled, no Windows/macOS or
  owner hardware runtime verification.

### 27 декабря — V244: managed runtime native process mutex

- Restored verified official .NET SDK10.0.405/CoreCLR10.0.16 in isolated
  Cloud directory with writable process-local HOME/XDG; no owner SDK or
  NuGet package download. Shared threading native static mutex initializer
  avoids copying/moving native synchronization objects. Managed host uses
  this process-lifetime mutex, checks ordinary first lock failure before
  runtime initialization, diagnoses impossible unlock failure before
  continuing. Only cold hostfxr work is serialized, not ECS callbacks/ticks.
- Actual Linux standalone ECSDB9/9 (.29s), including real CLR V1/V2/V3,
  simultaneous first/warm opens eight sessions on separate owner
  threads/worlds, exact lifecycle and ECS ticks, injected first-lock
  recoverable error and child unlock failure after real runtime load.
- Root actual managed Werror72/72 (14.34s), ASan/UBSan72/72 (15.35s),
  relocated SDK and local TLS/RPC included. Native C/C# demos2/2 (.08s),
  C# actual1,000,000 ticks = exact ECS counter1,000,000. Native static
  mutex TSan1/1 (.31s). Actual MinGW threading2 PE and managed.cpp COFF
  with SDK host headers, compile-only. Native Windows/macOS CLR runtime
  not claimed. No game code changed, no owner build/GPU/push/binaries.

### 27 декабря — V243: PathPicker and Viewer native worker ownership

- Both tool workers now use the shared native Thread and AtomicWord32
  completion publication. No separate active flag: the owned handle is
  the source of truth; private owner queries are explicit. Native joins
  are checked before moving results, freeing listing storage or dropping
  a borrowed package. Ordinary thread-start failure still returns error;
  impossible consuming join failure diagnoses and fails-stop.
- Actual directory and package-worker tests2/2 (.02s): failed start retry,
  duplicate start, outstanding scan destroy, real pack/verify/unpack and
  exact payload; three injected native join failures terminate before
  continuing. No filesystem confinement/policy change; tool filesystem
  operations remain Linux-specific. ASan/UBSan2/2 (.04s), TSan2/2 (.05s),
  standalone path picker1/1 (.01s), architecture checks4/4 (4.10s).
- Actual SDL/Mesa Viewer tool suite11/11 (12.93s), package picker and
  round-trip operations, waveform, virtual list, skinned preview, OBJ
  conversion and atlas; inspected actual1120×700 picker/package screenshots.
  DirectoryScan8232→8240B, PackageJob12368→12376B (+8B per worker, no
  per-entry cost). No production game/engine code changed in this slice.
  No owner build/GPU/push/binaries.

### 27 декабря — V242: shared Fog publication and TLS references

- FogScratch leases use shared native word acquire CAS/release store;
  unchanged serial fast path and jobs completion barriers. TLS context
  retain uses shared relaxed load/CAS and release uses acq_rel sub-fetch.
  No transport, wire or authority change; document live-reference contract.
  Native CI requires actual nonempty tests.
- Actual independent fog differential 1,420,080 cell comparisons, exact
  serial/parallel results, revisions and scratch budget; native publication
  test plus fog2/2 (.16s). Five alternating real dense100k pairs exact
  moved1905792, hashes b87acbab1d0aadb6/8bcbb2879a4797a7, stock0+3+0=3,
  health81,20 gather/20 combat, tracked bytes incl fog27704256 unchanged.
  Median active p50 46.525→50.233ms (+8% regression); p95 121.729→122.217ms;
  stable fog2.944→3.322ms; no speedup claim, dense not stable20Hz.
- Linux Werror root71/71 (16.83s), actual TLS tests include 200k concurrent
  retain/release pairs with independent last-owner releases. ASan/UBSan
  71/71 (17.39s); focused TSan3/3 (12.01s) actual atomic, TLS and Fog.
  Verbose TLS test confirms all 200k retain/release pairs. Native MinGW
  toolchain recovered from identical signed Debian packages; two threading
  test PEs compiled, atomic executable imports only Kernel32/msvcrt.
  Windows native execution not claimed. Standalone game/client62/62
  (4.54s), focused ASan6/6 (2.44s), simple/dense100k Release+ASan exact.
  Actual SDL/Mesa GL renderer2/2 (14.16s), dedicated60 ticks/2405 entities
  dropped0,196 pack verified. Packed client9 timber/27.7s,9 events/99 particles,
  756/25 draws,121 starts min563.081ms cap60, inspected1280×800 frame
  2/1024000 RGB pixels different vs V241. Native CTest zero-case control
  exits8. No owner build/GPU/push/binaries. Next tool worker lifecycle.

### 27 декабря — V241: AssetServer native budget/cancellation atomics

- Shared threading atomics extend native 32/64 relaxed CAS/load/sub and
  32-bit acquire/release publication. Windows uses exact native LONG
  storage for the word (no same-width unrelated C++ type alias) and
  Interlocked stronger ordering. AssetServer payload accounting and
  cancel/reset flag use these APIs, no remaining direct GNU atomics in
  production asset code. Work72B and AssetServer416B unchanged on Linux
  x64; cancellation word placed in old padding, input offset16 unchanged.
- Actual standalone threading2/2 and new MinGW x64 atomic test PE,
  native publication fixture100k producer/consumer handoffs plus 32/64
  CAS/subtraction. No Windows native runtime claim.
- AssetServer Werror12/12 (.18s), ASan/UBSan12/12 (.24s), TSan12/12
  (.69s), threading TSan2/2 (.37s). Root Werror71/71 (14.21s),
  ASan/UBSan71/71 (15.61s), installed SDK/local TLS tests included.
- 20k real asynchronous assets in seven alternating baseline/candidate
  pairs: exact payload1268890B, metadata4102744B, digest81dc3b59951b5532.
  Median total21.034→19.864ms; request13.696→15.838ms regression, mixed
  phase timings. No strong speedup claim. Work/AssetServer size exact.
- Standalone game54/54 (4.24s), focused ASan5/5 (1.15s) and actual100k
  simple/dense Release+ASan exact. Dense active48.425/122.839ms (not20Hz).
  Cloud volume reset after these observed checks; source restored by
  exact manifest/checkpoint. Fresh Werror SDL/Mesa build, GL2/2 (20.10s),
  dedicated60 ticks/2405 entities/dropped0,196 rebuilt packed assets verified.
  Packed client9 timber/27.7s,9 events/99 particles,756/25 draws,121 starts
  min573.873ms cap60, inspected1280×800 frame88/1024000 RGB pixels different
  versus V240. No intentional art change. Filesystem confinement, other
  atomic consumers and native Windows/macOS runtime remain.

### 27 декабря — V240: shared native identity atomics

- Shared threading 64-bit relaxed load and strong CAS (Windows native
  Interlocked stronger ordering), naturally aligned lock-free storage.
  Existing algorithm::next_identity now uses these operations. Removed five
  duplicate allocation loops (assets, audio, level, session, Veinbash map);
  independent owning counters and non-wrapping exhaustion preserved.
- Dedicated identity test: actual worker+caller100k unique contiguous IDs,
  final1000 IDs under contention, permanent exhaustion and high-bit CAS.
  Standalone Linux4/4 (.08s); root Linux Werror70/70 (12.17s), installed
  SDK also runs the same identity test. MinGW x64 cross-built all4 real
  PE executables; identity imports only Kernel32/msvcrt, not native runtime.
- Root ASan/UBSan70/70 (17.37s), identity TSan1/1 (.04s), standalone
  AssetServer12/12 (.19s). Actual optimized Linux caller .text byte-exact
  versus V239 (SHA978972c7d55d01005609ed2455033c21110e94fd825f273e54aa0eacbfa199c9).
  No extra per-counter storage or Linux instruction overhead claimed beyond
  the measured function; Windows load deliberately stronger.
- Standalone game54/54 (4.08s), focused ASan5/5 (1.39s), both actual100k
  Release/ASan exact. Dense active45.917/134.052ms, not stable20Hz.
  Actual audio3/3 (1.04s) and SDL/Mesa GL renderer2/2 (1.63s), dedicated
  60 ticks/2405 entities/dropped0,196 pack verified. Packed client9 timber
  /27.7s,9 events/99 particles,756/25 draws,121 starts min559.018ms
  cap60, inspected1280×800 frame94/1024000 RGB pixels different vs V239.
- Next: other atomics/refcount/publication, filesystem/network port and
  managed/tool ownership; native Windows/macOS runtime remains separate.
  No owner build/GPU/push/binaries.

### 27 декабря — V239: shared script/session thread identity

- LuaJIT VM and native ECSDB session owner IDs and checks use the existing
  native threading layer, private declared dependencies. Public owner-thread
  and live creating-thread ownership contracts explicit; no native ABI
  table, per-entity data or scripting behavior changes intended.
- Existing six real cross-thread tests migrated to common native thread
  creation/join. Managed host process mutex still separate, pending actual
  SDK verification; no false full Windows/macOS support.
- Linux Werror root69/69 (14.99s), ASan/UBSan69/69 (16.57s), independent
  no-pkgconfig script3/3 and ECSDB8/8. Actual MinGW x64 cross-compile of
  both changed native translation units with LuaJIT headers (COFF only).
- Seven alternating pairs of 100k actual Lua callbacks, same checksum and
  peak tracked Lua bytes. Restricted median32.306→29.905ms, trusted
  15.093→13.422ms; timing ranges overlap, no general speedup claim.
- Standalone game54/54 (3.83s), focused ASan5/5 (1.44s), actual100k
  Release/ASan exact simple and dense fog/movement hashes, stock, health,
  moved count and tracked bytes. Dedicated60 ticks/2405 entities/dropped0
  and SDL/Mesa GL renderer2/2 (1.32s),196 pack verified. Packed client
  delivered9 timber/27.7s,9 events/99 particles,756/25 draws,121 starts
  min574.232ms (60FPS cap). Inspected frame1280×800 differs in 48/1024000
  RGB pixels from V238; no intentional art change.
- Next: consolidate repeated atomic identity allocation and remaining
  native atomic/worker dependencies. No owner GPU/build/push/binary.

### 27 декабря — V238: AssetServer native workers

- AssetServer owner ID/worker handles/mutex/condition now use the same
  native `threading` module as jobs, private CMake dependency. Shared
  fail-stop diagnostic for unrecoverable admitted synchronization invariants.
  Worker joins checked before freeing any worker-visible memory, invoking
  resident cleanup or closing captured root/pack. Ordinary resource-create
  failures still unwind; failed native join in raw-pointer consuming teardown
  or partial startup rollback diagnoses and fails-stop, preserving existing
  callback-exception consumption and ASSET_BUSY/INVALID contracts. No fake
  Windows file portability: confined file APIs and atomics unchanged.
- Actual Linux failure matrix10 allocation/1 mutex/1 condition/3 worker
  acquisition failures all recover; child negative controls inject failed
  join during partial creation and resident destruction (sentinel) and
  require SIGABRT before release. Werror standalone assets12/12 (.35s),
  ASan/UBSan12/12 (.45s), TSan12/12 (.61s). Root no-pkgconfig CPU
  Werror69/69 (19.63s), ASan/UBSan69/69 (25.62s).
- 20k real asynchronous memory resources, 7 alternating pairs in one
  worker+caller, before/after exact digest81dc3b59951b5532, payload1268890B,
  metadata4102736→4102744 (+8B per worker, no extra per asset). Total median
  19.535→20.247ms (regression), request15.447→16.067, drain.480→.472,
  get/release1.470→1.398, destroy.629→.651. No performance gain claim.
- Standalone Werror game54/54 (8.07s), focused ASan5/5 (6.28s), actual
  100k simple/dense Release and ASan exact fog/movement/stock/health/moved
  and tracked bytes. Windows threading/jobs cross-build updated for shared
  sync diagnostic; full AssetServer Windows still blocked by file/atomic APIs.
- Actual SDL/Mesa GL renderer2/2 (2.70s), dedicated60 ticks/2405 entities
  dropped0 (transport disabled),196 packed assets verified. Packed client
  delivered9 timber/27.7s,9 extraction events/99 particles,756/25 draws,
  121 draw starts min610.951ms (60FPS cap). Inspected frame1280×800 differs
  in 88/1024000 RGB pixels versus V237; no intentional art change.
- Next: portable owner identity/atomics; no owner binary/build/push or native
  Windows AssetServer runtime claim.

### 27 декабря — V237: native threading and jobs ownership

- New independent `veingine::threading` leaf, real POSIX pthreads or native
  Windows CRT `_beginthreadex`, SRW exclusive lock/condition variables and
  explicit join/identity. Correct finished-ID reuse semantics (inspect native
  handle before live self-join), stable callback/context, no detached thread,
  explicit consumed handle; native-sized storage. Linux Thread16B vs native
  pthread_t8B: +8B per persistent worker, no per-dispatch allocation.
- Jobs uses private shared dependency, retains queue/dispatch API and policy.
  Partial startup/close native join error preserves stopped worker-visible
  state; retry closes only unjoined handles and refuses dispatch/re-open.
  First native lock failure before admission returns system error. Broken
  synchronization invariant after admission is diagnosed and fails-stop,
  never silently writes a shared queue or frees uncertain worker memory.
  Linux native fault injection covers initial lock errors, partial startup,
  retry after later join failure and explicit SIGABRT child negative test.
  Consuming MatchRuntime/demo teardown refuses to free dependent world
  if pool close did not succeed.
- Actual 2-thread contention/predicate/fast lifecycle and self/duplicate join
  tests; portable jobs harness uses native threading/loop clocks and real
  atomic probes. Standalone Werror threading1/1 + jobs1/1, TSan2/2
  (.28/.29s). Both actual Windows x64 MinGW PE tests link Werror, real native
  SRW/condition/_beginthreadex/wait/close imports, Kernel32/msvcrt only.
  Native Windows/macOS execution unverified; expanded native CI 3 OS × 3
  independent modules prepared, not pushed/run.
- Same driver, seven serial alternating before/after pairs on2 cores,
  exact output hash in each of14 runs. Median serial p50/p95 then parallel
  p50/p95 (µs): 64 items .170/.171→.170/.171 and .190/.201→.190/.210;
  16384 items1911.209/2376.741→1857.559/2479.434 and
  1020.862/1293.763→1049.015/1262.816; 100k items832.510/1280.037→
  800.540/1113.125 and689.171/761.166→681.757/727.403. Mixed, no broad
  speedup or FPS claim; measured synthetic independent kernels only.
- Linux CPU core Werror69/69 (18.91s), ASan/UBSan69/69 (24.77s), no-pkgconfig,
  module/procedural/dependency checks, relocated SDK actual threading/jobs,
  TLS/RPC. Standalone Veinbash54/54 (7.64s), focused ASan5/5 (6.21s), both
  actual100k fixtures Release/ASan exact fog/movement/stock/health/moved and
  tracked bytes. No stable dense20Hz or whole-game FPS claim.
- Actual loop/jobs demo60 frames/ticks with1 worker + caller, 60 serial/60
  parallel batches, ECS440488B unchanged; dedicated60ticks,2405 entities,
  dropped0, transport disabled. Actual SDL/Mesa GL renderer2/2 (2.44s),
  196 packed assets, final game9 timber/27.7s,9 events/99 particles,
  756 meshes/25 draws,121 starts min576.424ms cap60. Actual1280×800 frame
  inspected,28/1,024,000 RGB pixels differ over V235; no intentional art
  change. No owner GPU/build/binary/push; no optional physics/.NET rerun.
- Next: migrate real AssetServer worker lifecycle and owner identity to shared
  threading; preserve confined file/asset semantics, fix unsafe join failure
  handling and validate original allocation/memory/worker tests. Windows/macOS
  entire AssetServer still blocked by distinct filesystem/atomic work.

### 27 декабря — V236: Windows native loop backend

- Current tree had only the POSIX backend. Added native Windows QPC clock
  in independent `loop` module; same integer nanosecond `LoopDriver` ABI,
  cached immutable boot frequency, overflow-safe exact rational conversion
  with portable rare overflow path (no compiler-specific integer extension
  in production). Native waitable timer uses rounded-up100ns relative
  interval, rechecks absolute QPC deadline before/after waits, explicit
  handle cleanup and optional high-resolution timer with ordinary fallback.
  No SDL, global timer-resolution/power change, per-entity storage or busy spin.
- Portable arithmetic regression:17 explicit boundary vectors,
  200,000 deterministic differential comparisons with independent 128-bit
  oracle (plus exact deadline ceiling), fixed-vector path separately tested
  without wide-integer support. Native Linux POSIX and forced relative
  backend tests exercise real short/elapsed/interrupted deadlines/pacing.
  Standalone Release Werror3/3 (.09s), ASan/UBSan3/3 (.11s; no LSan claim).
- Actual signed Debian MinGW-w64 14.2/headers12.0.0 extracted privately,
  no system installation. Windows x64 cross-CMake Werror builds both
  PE test executables; verified imports QPC/QPF, waitable timers,
  wait/close and only Kernel32/msvcrt in statically linked test. Wine10
  startup aborted before executing tests, also on independent `cmd /c ver`
  control; native Windows/macOS runtime NOT verified. No fake success.
- Added scoped native loop CI matrix Linux/Windows/macOS, read-only
  checkout pinned to verified official v7.0.1 commit, no credentials
  retained; YAML and Linux commands validated, GitHub jobs await authorized
  push, not claimed executed. Whole Windows/macOS build still requires
  file/thread/socket/other platform work. See
  [portability audit](docs/portability-audit-2026-12-24.md).
- Fresh aggregate Linux CPU-only Werror, no-pkgconfig68/68 (19.20s),
  SDK consumer/procedural/module/dependency checks, real local TLS/RPC.
  Existing dedicated server finite actual60 ticks,2405 entities,
  dropped_ns=0, transport disabled, no SDL/GL/audio link. No owner GPU,
  owner build or stable binary changes. Next portable platform threading
  primitives and shared atomic/ownership lifecycle, then native validation.

### 27 декабря — V235: shared live-motion predicate

- Actual MatchRuntime100k: 99,999 active queue rows, 99,997 Move
  observations per active tick. Ownership checks median instrumented
  simple5.574→5.091ms, dense5.640→5.300ms. Whole order-phase timing
  varied/regressed with instrumentation; no claim of general speedup.
- `world_live_motion` removes repeated Corpse/entity generation lookups
  from 8 native simulation call sites, shares optional Health semantics
  with `world_alive`. Existing Motion is generation-checked and excludes
  retained corpses. No additional cache, memory or ownership authority;
  actor/owner checks, FIFO and transfer policies retained. Experimental
  one-player membership cache gave no reliably beneficial full-match
  result and was discarded, not shipped.
- Actual 100k native ECS rows, seven runs of20 alternating passes, old
  separate predicates vs combined: homogeneous2.964→2.439ms (−17.7%),
  mixed1.834→1.610ms (−12.3%); exact native pointers and 100000/40000
  live results, allocation unchanged. Regression covers optional/zero/
  negative/nonfinite Health, missing Motion, corpse with positive Health,
  stale/reused handle, live healthless FIFO vs dead/retained-body
  interruption; existing owner-transfer and stale-Player tests retained.
- Full actual100k, seven strictly serial alternating pairs per map:
  simple active p50/p95 36.318/52.365→35.351/49.151ms, first89.793→78.898;
  dense49.499/164.056→52.337/139.198, first182.414→165.663; dense
  median regressed. Group issue148.402→140.577 and191.708→173.584ms.
  Exact movement/fog/stock/health/moved and all tracked bytes in 28 runs.
  Final Release binary matches measured candidate byte-for-byte after
  profile removal. Stable dense20Hz and whole-game100k FPS not achieved.
- Werror standalone game54/54 (7.85s), ASan/UBSan54/54 (28.99s) plus
  both actual100k configurations, exact hashes. LSan disabled due Cloud
  limitation. Actual SDL/Mesa GL renderer2/2 (19.74s), 196 packed assets
  verified; game9 timber/27.7s,9 events/99 particles, 756/25 draws,
  121 starts min560.165ms cap60. Actual1280×800 frame inspected,52/1,024,000
  RGB pixels differ over V234, no intentional art change. No owner GPU,
  owner build/binary, optional physics/.NET re-test, Windows/macOS or WAN
  claims. [Detailed measurements](docs/validation.md#v235-shared-live-motion).
- Next: return to portability/core developer ergonomics; native platform
  clock missing on Windows in current tree (see portability audit), cross
  build and integer/deadline validation before claiming any native support.
  Dense collision/scheduling tail remains explicit game roadmap debt.

### 27 декабря — V234: exact bounded fog transform

- Actual dense100k on 1024² map: changed player0 vision bound median
  544,768/1,048,576 cells, player1 only1,089. Restrict exact separable
  distance transform to positive source extrema expanded by ceil(max
  physical radius). Keep *absolute* envelope coordinates and arithmetic
  for exact ties; expire old visible cells outside the box to EXPLORED,
  retain history. Empty source and checkpoint force supported. No new bytes.
- Actual instrumented player0 rows/columns median2.268/8.058→2.872/
  5.544ms plus bounds.956/expiry.326ms; player1 rows/cols1.198/7.069→
  .010/.007ms plus bounds.734/expiry.655. Temporary code removed.
- 1,420,080 independent full-raster cell comparisons in serial/parallel
  on 97×61 fractional-grid fixture, moving/disjoint rectangles, zero and
  huge radius, overlapping variable sources, out-of-map and owner removal;
  exact fog revisions. Baseline passes same test. Negative no-expiry
  build fails actual checkpoint history regression.
- Actual 100k native fog sources on 512², seven alternating pairs:
  bounded first11.078→8.145ms, unchanged2.530→2.632, moving8.992→6.579;
  visible104353/remembered0 and7,226,208B identical. Full distributed
  coverage first16.427→16.432, moving12.333→12.298, visible262144,
  same bytes. No substantial full-coverage overhead in this fixture.
- Full actual100k MatchRuntime final seven serial pairs: simple active
  p50/p95 37.267/55.243→32.853/49.964ms, first83.595→74.265;
  dense51.699/148.708→50.699/139.921ms, first148.851→165.546ms.
  Exact movement/fog/stock/health/moved and tracked bytes. Dense first
  tick regression and stable20Hz still open. Werror standalone54/54
  (7.33s), ASan/UBSan5/5 (5.98s) + both actual100k modes exact.
  LSan disabled in Cloud. SDL/Mesa GL renderer2/2, verified196 assets,
  packed game9 timber/27.70s, 9 events/99 particles, 756 visible25 draw
  calls, 121 starts min577.726ms cap60, inspected1280×800 frame7/1024000
  differing RGB versus V233. No intentional art changes, no owner
  GPU/build/binary. [Validation](docs/validation.md#v234-exact-bounded-fog-distance-transform).

### 27 декабря — V233: exact narrow/wide detour reuse

- Actual dense100k, 20 active ticks: 63,379 detour calls, 51,666 wide
  fallbacks. Of 578,635 wide swept edges, 514,397 had already been
  checked during the narrow search (85,533 clear, 428,864 blocked).
  Cache immutable field/geometry in one bounded wide-window scratch;
  per cell two low state bits plus tested/clear bits for four cardinal
  edges and virtual actual start. Reinitialize visitation before wider
  BFS, preserve exact cardinal ordering and first-step decisions.
  State scratch +1,089B maximum, no additional persistent memory.
- Actual dense swept edges1,226,482→712,085 (−514,397), static field
  checks852,138→507,276. Simple177,235→103,998 (−73,237), checks
  129,150→77,110. Profiling code removed, exact rebuilt executable.
- Actual production detour function, real100k-body grid, 50k isolated
  queries/15 samples per variant: median266.718→212.648ms, range
  244.229–312.623→163.217–245.773, identical7,623 successes and exact
  goal/waypoint/steps hash53eb8e4c354a182d, grid9,988,692B.
- 600 actual small-world seeded scenarios exact trajectory/order digest
  versus V232. Wrong negative control (retain narrow visited bits in
  wider search) changes308/600; seed12 stuck120 ticks vs55. Added actual
  regression from seed; negative build fails specific wide-restart test,
  correct reaches exact goal safely. Preserve failed-edge retry test V232.
- Seven strictly serial alternating pairs, actual full 100k fixture:
  dense p50/p95 56.986/148.984→56.961/150.007ms, first182.617→164.256,
  group205.958→194.469ms. Simple37.454/52.210→39.337/57.519ms,
  first90.785→82.104. All fog/movement/stock/health/moved and tracked
  bytes exact. No dense20Hz or general p95 improvement claim.
- Standalone Werror54/54 (7.46s), ASan/UBSan5/5 (5.68s), final actual
  100k modes exact under ASan/UBSan, leak detection disabled. Actual
  SDL/Mesa GL2/2 (2.45s), verified196 assets, packed game9 timber/27.70s,
  9 events/99 particles, 756 visible25 draw calls, 121 starts
  min578.922ms cap60, inspected1280×800 frame17/1024000 differing RGB
  versus V232. No intentional art changes, no owner build/GPU/binary.
  [Validation](docs/validation.md#v233-reuse-exact-directed-edge-evidence-on-expanded-detours).

### 27 декабря — V232: exact local detour witnesses

- Actual dense100k profile, 20 active ticks: 115,045 local searches,
  1,226,482 sweeps, 380,766 repeated reachable-cell checks and 622
  repeated unreachable. Cache immutable reachability in the existing
  local byte. Remember the first actual overlapping body for a failed
  edge; revalidate it against the NEW segment and exact broad-phase
  circle/box, not the previous edge outcome. If it no longer overlaps,
  enumerate normally. Detailed blocker priority, BFS order and radius
  unchanged. Zero persistent bytes, up to 4,356B extra bounded stack.
- Actual dense revalidation attempts380,766, hits377,463, misses3,303;
  grid sweeps1,226,482→849,019. Simple48,085 attempts,37,159 hits,
  10,926 misses (177,235→140,076 sweeps). Exact actual state hashes.
  Temporary instrumentation removed; rebuilt Release exact binary match.
- Actual production sweep fixture on a real100k body grid: 300k grouped
  queries/15 samples per variant, median85.766→62.003ms, 299,287 blocked,
  identical digest f6484bd21baa7092 and grid9,988,692B. Explicit blocked
  first edge/clear other approach and occupied endpoint tested.
- 600 authored small-world seeded scenarios, exact tick/position/order
  digests against V231. Negative control (incorrectly mark failed edge's
  target inaccessible) changes 66/600, one never arrives. Added actual
  fixture from that seed; negative build fails the specific new test,
  correct build safely reaches exact target without moving blockers.
- Full 100k actual fixture, seven strictly serial alternating pairs:
  dense active p50/p95 58.045/163.603→60.421/149.790ms, first
  182.202→187.531, group236.307→218.209ms; simple45.213/88.957→44.327/
  77.992ms, first106.132→106.845. All hashes, stock, health, moved and
  tracked bytes unchanged. No general first/median gain or dense20Hz.
- Werror standalone54/54 (7.70s); ASan/UBSan and actual SDL/Mesa
  passed: ASan/UBSan5/5 (5.85s) and both actual 100k modes exact.
  LSan disabled in Cloud. SDL/Mesa GL2/2 (2.49s), verified196 assets,
  packed game9 timber/27.70s, 9 events/99 particles, 756 visible25 draw
  calls, 121 starts min567.780ms cap60, inspected1280×800 frame94/1024000
  differing RGB versus V231. No intentional art changes or owner
  GPU/build/binary. [Validation](docs/validation.md#v232-local-detour-reachability-and-revalidated-body-witnesses).

### 27 декабря — V231: exact crowd sweeps

- Actual 100k dense 20 active ticks: 1,646,578 boolean sweeps,
  2,013,782 detailed. Boolean-only sweeps no longer enumerate after a
  proven overlap; detailed repair still chooses stationary-first and
  lowest stable arbitration key among every overlapping actor.
  Actual boolean visited callbacks4,142,464→2,676,435 (−1,466,029),
  detailed2,157,422 unchanged. Simple500,828→358,466. Same query counts.
- Shared exact swept projection with finite comparisons; stationary
  queries reuse relative velocity and speed², no changed radius or
  collision boundary, no persistent bytes. 100,000 independent numerical
  comparisons (74,682 overlaps), exact tangency and next-float boundaries.
- Actual production `sweep_actors` baseline/candidate with a 100k body
  grid, 15 samples per variant of 300k queries on one pinned core.
  Boolean median197.742→91.854ms, detailed191.865→183.122ms; 263,509
  blocked, exact decisions and actual selected blockers/classification,
  same grid9,988,692B. Instrumented dense detour time across 20 active
  ticks (summed threads)392.71→313.69ms; profiling code removed.
- Full 100k MatchRuntime seven strict serial paired runs: simple active
  p50/p95 37.821/53.316→37.291/52.815ms, first92.349→77.061ms;
  dense52.927/138.352→54.268/131.279ms, first156.804→170.089ms,
  group184.051→176.665ms. Exact fog/movement/health/stock/moved and
  tracked bytes. Dense median/first regressions remain; no stable20Hz.
- Standalone Werror54/54 (7.31s); actual sanitizer/GL final verification
  passed: ASan/UBSan5/5 (5.82s) + both actual 100k modes exact hashes/
  stock/health/moved counts, LSan disabled in Cloud. SDL/Mesa GL2/2 (2.63s),
  verified196 assets, packed game9 timber/27.70s, 9 events/99 particles,
  756 visible25 draw calls, 121 starts min593.412ms cap60, inspected
  actual1280×800 frame52/1024000 differing RGB versus V230.
  No intentional art changes, no owner build/GPU/binary.
  [Validation](docs/validation.md#v231-exact-crowd-collision-queries).

### 27 декабря — V230: exact weighted segment queries

- Exact DDA belongs to navigation (`flow_line_cost`), shared with the
  existing swept-cell predicate. Validate the immutable field/map once;
  use already-known integer cell coordinates instead of repeated division,
  reject unreachable cells before endpoint math, compare finite DDA split
  values directly. Actual rounded binary32 endpoints, actual body radius,
  swept raster fallback, split/cost accumulation order unchanged. Uniform
  movement shortcut unchanged. No per-cell allocations or new bytes.
- 102,400 independent public-raster differential segments across 5 cell
  sizes (including fractional), mixed graph/physical radii, random offsets,
  corner/axis/point/boundary cases; 39,677 successful. Exact cost/boolean
  and failure output, stale/wrong map and invalid radius/output verified.
- Real 1024² weighted field, 15 samples per variant on a pinned core:
  dense100k segments (2,316 successful) median286.318→143.411ms;
  open weighted20k (all successful)635.431→285.636ms. All bitwise
  cost/state hashes and memory17,825,888B/field identical.
- Seven strictly serial alternating pairs per actual 100k MatchRuntime
  fixture: dense first active median281.472→143.398ms, p95
  146.294→130.382ms, p50 53.082→54.615ms. Simple first89.650→67.759ms,
  p50/p95 34.160/48.564→34.920/51.976ms. All actual fog/movement/stock,
  target HP and moved counts unchanged. Some latency regressions remain;
  no stable 20Hz dense or production 100k game claim.
- Standalone Werror54/54 (7.40s). Targeted ASan/UBSan5/5 (5.30s).
  Both actual 100k modes under ASan/UBSan preserve exact hashes/stock/
  movement/HP; leak checking disabled on Cloud. Actual SDL/Mesa GL2/2
  (2.32s), verified196 assets, packed game9 timber/27.70s, 9 events/99
  particles, 756 visible25 draw calls, 121 starts min583.674ms cap60,
  inspected1280×800 frame93/1024000 differing RGB versus V229.
  No intentional art changes, no owner build/GPU/binary.
  [Validation](docs/validation.md#v230-exact-weighted-segment-integration).

### 27 декабря — V229: weighted route construction

- Actual dense logistics spike: 109.170ms rebuilding a 1024² weighted
  field, 14.204ms tree preparation and 6.282ms access snapshot; total
  logistics130.005ms. Temporary instrumentation removed before changes.
- Integral clearance now traverses rows contiguously, using existing heap
  scratch as column rolling sums (count ≤ map.count). No extra arrays.
  Canonical cardinal parent byte ordering replaces repeated absolute
  index decode on equal weighted relaxations. Fractional path unchanged.
- Independent clearance oracle for non-square maps, physical radii
  crossing several cell boundaries, blocked-cell mutations/restoration;
  public graph digest 742e7a34ff116945 (2,066,364 queries) unchanged.
  Actual 1024² field, one core, 3 runs × 7 goals: cold60.008→52.117ms,
  warm54.441→47.208ms (row-only49.988ms), tree14.020→14.002ms,
  identical native parent/distance hashes and 17,825,888 bytes/field.
- Strict serial alternating seven pairs per full 100k MatchRuntime map.
  Simple active p50/p95 38.191/51.158→34.392/50.452ms, first
  76.874→95.233ms; dense active59.532/159.426→55.187/161.823ms,
  first259.576→269.056ms, group issue217.957→189.800ms. All hashes,
  stock, health and moved counts unchanged. No general first-tick/p95
  speedup or stable 20Hz dense claim; weighted LOS and collision tails open.
- Standalone Werror54/54 (7.30s), ASan/UBSan5/5 (6.25s) and both
  actual 100k native modes with identical hashes/stock/movement/health.
  Leak detection disabled in Cloud. SDL/Mesa renderer2/2 (11.42s),
  verified 196-asset pack and actual client 9 timber/27.70s, 9 events/99
  particles, 756 visible25 draw calls, 121 starts min567.263ms cap60;
  inspected actual1280×800 frame, 93/1024000 differing RGB versus V228.
  No intentional visual change or owner GPU/build/binary.
  [Validation](docs/validation.md#v229-weighted-flow-construction-on-real-dense-sim).

### 27 декабря — V228: 100k MatchRuntime

- Actual full CPU MatchRuntime existing scaled Lua-prefab fixture: 100k
  live entities, 2 owners, 2 participants, 20 idle/20 fog-stable/20 active
  ticks, group formation + actual resource extraction/combat, exact stock
  conservation, stable movement/fog hashes. Synthetic content/capacities,
  not a production 100k game or FPS guarantee.
- Profile first unweighted moving tick: long direct LOS DDA dominant.
  Conservative new separating-axis proof only for unweighted zero-dilation
  field, outside expanded unreachable bounds; existing per-cell DDA fallback,
  weighted comparison, route state/authority unchanged. 36k tested segments,
  28,431 exact DDA comparisons, 4,737 new sufficient proofs.
- Fog collector hoists immutable map diagonal/cell size and reads const
  ECS columns, actual old read-lock failure reproduced and fixed.
  Standalone native 100k emitters, seven paired runs median unchanged
  3.923→2.653ms, moving10.709→8.725ms, same fog bytes and visibility.
- 7 alternating 100k pairs/map, pinned CPUs0,1; exact movement/fog/stock.
  Simple first active median641.416→97.772ms (6.56×), active p50/p95
  40.077/54.612→37.482/55.881ms; dense weighted active p50/p95
  58.699/160.910→55.185/147.457ms, first245.954→256.796ms.
  Stable fog simple3.696→2.579ms, dense4.400→3.307ms.
  No additional tracked bytes. Dense 20Hz not stable; weighted route and
  logistics spikes still open.
- Werror standalone CPU54/54 (7.45s), stricter DDA roundoff test rebuilt
  and passed; targeted ASan/UBSan5/5 (5.31s), both actual 100k modes
  also pass with identical hashes/stock/health/moved counts. Leak checking
  disabled on Cloud; not a leak-free claim. Actual authored initial map
  13 live actors/128 cap, 2405 ECS entities; not 100k production content.
- Actual SDL/Mesa GL renderer2/2 (20.53s), 196 packed assets, actual
  game 9 timber/27.70s, 9 events/99 particles, 756 visible25 draw calls,
  121 starts min568.530ms cap60, inspected 1280×800 frame (53/1024000
  differing RGB pixels versus V226). Owner GPU/build/binary untouched.
  Reproduction and before/after: [validation](docs/validation.md#v228-actual-100k-matchruntime-cpu-workload).

### 27 декабря — V227: единая политика предупреждений компилятора

- 49 независимых CMakeLists, 235 повторявшихся target warning calls заменены
  одной target-local PRIVATE функцией. GNU/Clang/AppleClang сохраняют
  прежние flags, MSVC-style frontend получает /W4, неизвестный компилятор
  не получает неподдерживаемые флаги; Werror остаётся CMake policy.
- 706/706 generated GCC compile commands из V226 идентичны; Werror
  build no actual compilation/link. Configure-only fixture проверяет
  ветки и PRIVATE scope (не native MSVC build). Targeted10/10 (11.43s),
  SDK/real SDL/Mesa render/audio included. Standalone ECS2/2 (0.18s),
  script3/3 (0.04s). Standalone dedicated no-pkgconfig actual build,
  authored headless ticks/invalid options and ELF no-presentation
  dependencies passed. Optional physics/.NET100/100 Release (24.47s),
  100/100 ASan/UBSan (37.95s), включая новый policy fixture.
  No runtime code/owner binary change; native Windows/macOS unverified.

### 27 декабря — V226: portable LuaJIT/Fontconfig

- One LuaJIT link interface for script and deployed SDK: package metadata
  preferred, native installed header/library search fallback or explicit
  root/paths. Actual Lua 5.1/LuaJIT symbol compile/link preflight, no
  configure-time execution, no generic Lua substitution, invalid pair
  rejects before publishing target. UI demos/editor use CMake Fontconfig.
- Standalone Werror LuaJIT native direct3/3, pkg3/3, explicit static
  archive3/3, real shared library identity and static symbols verified.
  Explicit wrong native library and missing paths rejected. Main Werror
  full build with PkgConfig disabled succeeded; relocated SDK direct
  1/1 incl missing LuaJIT rejection. Full no-pkgconfig Werror main
  266/266 (617.49s) + SDK/audio3/3 (7.30s) = 269/269. Default pkgconfig
  producer Werror build + regression23/23 (9.94s); cross-discovery
  direct→pkg SDK6/6 and pkg→direct SDK6/6 (0.51s each).
- No-pkgconfig ASan/UBSan19/19 (1.36s), actual 196-asset verified packed
  SDL/Mesa game 9 timber/27.70s, 9 events/99 particles, 121 draw starts
  min658.759ms cap60, 1280×800 RGB frame exact V224. Optional no-pkgconfig
  physics/.NET 99/99 Release (23.50s) and 99/99 ASan/UBSan (37.86s),
  real native and managed tests. No owner GPU, Windows/macOS/WAN,
  LSan or whole-game FPS claim; stable binary untouched.

### 27 декабря — V225: SDL3 CMake discovery

- Platform/audio and relocated SDK now share the same imported link target,
  config-first official SDL3::SDL3 with pkg-config sdl3.pc fallback.
  No producer paths exported, no SDL target/helper in headless SDK.
  Standalone config route with PkgConfig disabled: platform1/1 and audio2/2;
  forced pkg-config route: platform1/1 and audio2/2. Missing both fails with
  exact diagnostic. All four executables link the same actual libSDL3.so.0.
- Aggregate main Werror build + SDK/GL/audio/module checks10/10 (11.75s).
  Forced pkg-config producer also passed 10/10 (8.21s), both installed
  SDK consumers passed; cross-discovery separately config→pkg6/6 (0.50s)
  and pkg→config6/6 (0.49s), actual runtime against relocated SDK.
  Headless physics SDK consumer1/1 (5.06s) with SDL config disabled,
  SDL target/helper absent. Actual packed runtime1/1 (80.27s); targeted
  platform/audio/SDL/Mesa GL ASan/UBSan5/5 (1.10s). No code runtime
  changes, LuaJIT pkg-config remains. Native Windows/macOS unverified;
  no owner GPU/binary or LSan claim.

### 27 декабря — V224: cache mixed ECS query

- Sparse-driver cursor раньше переоценивал immutable table predicate при
  каждом чередовании архетипов. Переиспользованы два неиспользуемых в этом
  режиме счётчика для exact checked/matched masks первых 32 table IDs.
  Last-table fast path и exact fallback для остальных сохранён. Размер
  курсора 72B, world allocation и порядок результатов не меняются.
- 100k real entities, 13 alternating sets 31 measured/5 warmup rounds,
  exact true counts/payload sums. 8 tables/4 terms p50 2.806→0.741ms;
  32 tables/32 terms 25.124→1.499ms (16.8×), 128 tables 24.672→18.927ms.
  Single table slight regression 1.253→1.285ms, pure sparse 0.011→0.010ms;
  p95 and exact allocation figures [в ECS guide](docs/ecs.md#interleaved-sparse-driven-table-predicates-v224).
- Mixed 64-table regression (fallback), independent cursors, exact order,
  sparse exclusion and two required sparse, native columns and version
  invalidation passed targeted 2/2. Full Werror configured SDL/Mesa main suite
  266/266 (556.53s), separately SDK/audio without dummy env3/3 (6.58s),
  total 269/269 incl actual SDL/Mesa render, client/dedicated and local
  TCP/TLS multiplayer up to 32 real test clients. ASan/UBSan targeted
  43/43 (11.97s); actual verified 196-asset packed sanitizer SDL/Mesa
  game 9 timber/27.70s, 9 events/99 particles, 121 starts min613.653ms,
  cap60, 1280×800 RGB frame exact V223. Optional physics/.NET aggregate
  99/99 Release (22.26s), 99/99 ASan/UBSan (33.21s), actual Jolt/Bullet/
  Box2D and managed runtime. No owner GPU, LSan, Windows/macOS/WAN
  or whole-game FPS claim. Stable binary untouched.

### 27 декабря — V223: компактный TOC

- После проверки общего CRC и каждой записи пакета ключи уплотняются
  в существующем буфере, без перезаписи ещё не прочитанных записей.
  До публикации immutable TOC буфер уменьшается, указатели восстанавливаются;
  при неудачном shrink остаётся исходная валидная аллокация, учтённая целиком.
  Пустой пакет не выделяет фиктивные массивы.
- Actual 20k fixture, 13 alternating trials: 2,980,184→2,500,184B metadata
  (−480,000B, −16.1%), all actual payloads and 200k lookup identities
  verified per trial. Mount median 6.620→6.726ms, lookup 67.607→66.048ms,
  12th observation 72.360→76.330ms; no reliable speed claim.
  Repeat 13 pairs: mount 6.278→6.474ms, lookup 64.591→65.437ms,
  12th observation 74.072→74.204ms; same exact memory saving.
  [Замеры](docs/assets.md#compact-mounted-package-metadata).
- Empty/two/variable-length incl. UTF-8 compact keys, immutable borrowed
  entries, checksums, order and snapshot unchanged. Werror targeted 39/39
  (90.78s), SDK1/1 (6.00s), standalone assets12/12 (0.36s), ASan/UBSan15/15
  (0.60s). Real 196-asset packed sanitizer SDL/Mesa game: 9 timber/27.70s,
  9 extraction events/99 particles, 121 draw starts, minimum 626.202ms,
  cap60; final 1280×800 frame exactly matches V222 (0 different RGB pixels).
  No owner GPU/full aggregate/LSan/whole-game FPS claim. Binary unchanged.

### 27 декабря — V222: vngpck без повторных key lookup и копий

- Реальный baseline AssetServer/CLI перечитывал TOC после уже найденного
  immutable PackEntry и копировал каждый canonical key в payload budget.
  Новый `asset_pack_read_entry` проверяет exact membership текущего TOC
  (без dereference непроверенного указателя), использует общий size + pinned
  file snapshot + CRC32C kernel; key API/format неизменны. CLI verify/unpack
  используют exact borrowed entry. Packed server на первом distinct request
  резолвит запись один раз, хранит union owned key/borrowed PackEntry и
  повторно использует на worker/reload. Missing key по-прежнему async IO
  failure; disk/memory own key. No extra per-slot bytes measured, no
  metadata lifetime change, pack lives until after final worker/resource.
- Actual 20k unique 16B resources, 93B canonical keys, 2,660,040B real
  package, one actual worker, all payloads and publish/release verified.
  Two alternating 13-sample runs p50: direct sequential 13.755→10.524ms /
  14.034→10.894ms; random find+read 25.030→19.944 / 25.691→21.031ms;
  actual AssetServer request+publish 34.900→20.051 / 45.843→25.678ms
  (1.74–1.79×). Resident requested payload budget 3,140,000→1,280,000B
  (−59.2%, exact 1,860,000B duplicate keys removed), metadata unchanged
  7,083,304B. Warm cached small files; no claim about large assets/game FPS.
  CLI verify p50 21.876→20.484 / 23.110→19.202ms; upper-tail first run
  regressed, recorded in evidence. 12th of 13 samples, not p95 claim.
  Important tradeoff: separate paired owner enqueue-only timing for 20k
  requests p50 12.340→17.710ms (more work on owner, +0.27µs/request);
  12th observation 21.706→19.967ms. Total request-to-publication improved,
  but not an unqualified owner latency win; next improve lookup/cache.
- Exact measured 80B resident+source budget: baseline ASSET_LIMIT before
  request (93B key alone), candidate actual ready with 64B resident. Tests
  direct/copy/foreign/misaligned/one-past/null/size, concurrent read, pinned
  snapshot + CRC, aliases/variants, separate memory key, missing async IO,
  native reload, canceled/revived borrowed generations and complete cleanup.
  Werror39/39 (86.08s) incl actual packed runtime (73.43s), Viewer/CLI;
  SDK consumer1/1 (5.71s); standalone assets module12/12 (0.35s).
  ASan/UBSan15/15 (0.69s); actual verified 196-asset package, real SDL/Mesa
  game under sanitizer 9 timber/27.70s, 9 events/99 particles, 121 starts
  minimum620.148ms cap60, 17/1024000 RGB pixel difference vs V219 default
  screenshot (inspected; art unchanged). No owner GPU/full269/LSan/whole
  game performance claim. Stable owner binary untouched.

### 27 декабря — V221: reveal клавиатурного фокуса

- Реальный baseline ordinary scroll ECS fixture: 0/1, `Tab must reveal next
  offscreen control`, прежде Tab перебирал только видимые элементы.
- `FocusTarget.reveal_on_tab` opt-in, default false (так же видимая навигация
  для старых клиентов). Общий focus-код вынесен из tree_render в отдельную
  TU. Tab/reverse идут циклически по paint order, программный focus и modal
  initial focus видимые как прежде. При completely clipped opted-in target
  симуляция nearest scroll по двум осям от inner к outer: actual clamped
  offsets, authored content clips, no unbounded/virtual rebind. Проверяется
  весь путь прежде, чем повторная детерминированная traversal пишет offsets;
  невозможный внешний clip не оставляет частичных writes. Pending scroll
  не перезаписывается, чужой modal ancestor не скроллится.
- Успешный reveal возвращает pending focused entity + layout_required,
  keyboard_consumed; caller relayout/rebind; stale input отклоняется. Не
  запускает второй typed reducer, fake click или скрытую layout фазу. При
  route == null, active pointer/wheel gesture, disabled/hidden/unreachable
  или виртуальных rows generic reveal не применяется. Нет нового ECS ID,
  per-node retained scratch/allocations, только один sparse bool (+1 native
  byte для FocusTarget; C++ clients rebuild).
- Actual core regression: nested x/y, reverse/wrap, oversized, rollback no
  partial scroll for impossible clip, disabled/hidden/default policy, pending
  scroll, stale route, pointer priority, modal trap + typed slider after
  relayout. VirtualList100k existing navigation/rebind with reveal flag still
  passed. Actual OpenGL pixel fixture before/after clipping and focused style.
- Demo standard controls panel теперь scrollable, typed controls and button
  use explicit policy. Actual SDL Tab sequence reveals Name (scroll128px)
  in deliberately overflowing panel; real 1120×700 screenshot inspected.
  Ordinary 1120×700 demo prior/new pixels identical, 7992 vertices; draw
  commands 10→12 due explicit panel clip. Not a performance/visual quality
  claim. Werror32/32 (41.94s) incl UI, Viewer/editor, actual game menu,
  connection/refusal, inventory, saves and console. ASan/UBSan14/14 (4.06s)
  incl real SDL/Mesa GL; complete actual 128×128 RGBA fixture + 1120×700
  SDL demo focused BMP exact Release/ASan/UBSan. Stable user binary untouched;
  no owner GPU, native Win/macOS, full269 rerun, game FPS or LSan claim.

### 27 декабря — V220: клавиатурное управление ECS-кнопками

- Реальный baseline Veinbash `veinbash_menu_exit_smoke` с новым SDL regression
  воспроизвёл отсутствие FocusTarget у кнопок: pointer down не устанавливал
  focus, а Tab/Enter не могли активировать меню. Before 0/1; actual error
  `pointer did not establish Quit focus`.
- `FocusTarget.activate_on_keys` opt-in (default false keeps raw route).
  Enter/Space create one existing semantic `Interaction.clicked`, no fake
  pressed/released/held or extra command channel. Requires Interaction;
  typed controls/radio groups cannot opt into a second reducer. Disabled,
  modal, stale and Tab handling unchanged; pointer gesture wins over mixed
  keyboard event. No new ECS type/registry ID or retained Record memory;
  sparse FocusTarget gains one bool (source rebuild needed for C++ clients).
- All authored menu buttons opt in; keyboard highlight reuses pinned authored
  theme accent and ordinary image hover/held tint, no new color constants.
  Real SDL initial Tab, click outside, Shift+Tab, Tab, Space and repeat
  suppression, actual menu exit after resize. Real before1280×800 and
  focused960×640 captures inspected (gold Exit); explicit diagnostic
  `--menu-keyboard-capture`, restricted to exit smoke, parser negative tests.
- Release Werror30/30 (43.40s): UI core/GL, popup/virtual list/drag, Viewer,
  editor regressions, actual menu start/exit/settings/seed, connect/refusal,
  saves, inventory and console. Final option parser regression1/1 (0.01s).
  Actual core keyboard raw/activation, modal trap, typed conflict, one event,
  pointer priority; no extra retained tree allocation. ASan/UBSan11/11
  (2.97s), including actual menu Exit and Settings; final paced capture
  single-case checked both Release and ASan/UBSan, exact 960×640 RGB
  (0 pixels differ). Extra capture obeys existing config frame cap. Cloud
  SDL/Mesa only, no owner GPU/full267 claim or LSan claim. Stable owner
  binary untouched. Generic offscreen scroll-to-focus and
  accessibility/shaping remain open.

### 27 декабря — V219: единый scoped alpha-pass

- Реальный baseline V218 во всех трёх SDL/Mesa профилях (GL4.5 core,
  GL3.3+ARB, GL3.3 shared) воспроизвёл повреждение соседнего draw buffer:
  ParticlePass вызывал global blend setters/enables и восстанавливал только
  buffer0. Даже shared factors не означают shared indexed enables.
- Вынесен ранее проверенный PBR alpha capture/restore в общий приватный
  `alpha_pass.cpp/.hpp` (SRP). Native core/ARB capability и explicit
  indexed buffer0; shared factor fallback по actual context. RGB source-over;
  PBR alpha source-over, particle alpha сохраняет destination. Particle
  depth function/cull/program/VAO/array/texture ownership прежние, общие
  depth enable/write и blend восстанавливаются общим кодом. No public ABI,
  per-sprite memory/state или geometry change; capability queried once per
  contiguous scope, no performance improvement claim.
- 3/3 baseline fixtures failed at other buffer state. Fixed actual profiles
  3/3: both patterns of independent indexed enables, distinct equations and
  factors where supported, nonopaque destination alpha .25, actual incomplete
  framebuffer submission failure after capture (not preflight), original GL
  error retained, blend/depth/cull restored, submitted=0. 257 repeated-depth
  sprites actual complete RGBA exactly equal V218 in all 3 profiles.
- Release Werror39/39 (7.57s), ASan/UBSan11/11 (6.13s), and 9 prior V216 PBR
  ECS RGBA captures exactly equal across each of the 3 actual profiles.
  After final header cleanup: Werror5/5 (2.65s), actual sanitizer
  profiles 3/3 including ARB/shared; same exact RGBA SHA.
  Actual default Veinbash SDL/Mesa: 9 timber/27.70s, 9 events/99 particles,
  cap60 121 starts/minimum 531.735ms software GL. Actual final image
  differs 65/1024000 RGB pixels vs V218; inspected, art unchanged.
  No owner GPU, native Win/macOS, full 267-test rerun or leak-free assertion.
  Stable user binary not replaced.

### 27 декабря — V218: компактная сортировка частиц 3D

- Старый ParticlePass сортировал полные 72B Record (56B payload + depth,
  index и padding) собственной heap sort, затем отправлял все поля в GL.
  Теперь mesh alpha и particles используют единый compact stable index
  ordering: binary64 LSD radix, comparison для малых наборов/portable
  fallback. Particle source неизменен, сортируется только 4B индекс; один
  gather payload для unordered, ordered передаётся прямо из caller buffer.
- CPU scratch на native binary64 остаётся 72B/sprite (56+8+2*4), три
  bounded allocations на весь pass вместо одной; per-frame allocations
  отсутствуют. GPU instance stride/upload 72→56B (−22.2%, 1.6MB на 100k),
  без изменения shader, alpha/depth/geometry или дополнительных entities.
- Два сравнения с извлечённой из exact V217 фактической CPU preparation
  (31 alternating samples, все выходные sprites совпадают, forced fallback
  exact). 100k random p50 23.608→5.802ms и 23.843→5.899ms (4.04–4.07×),
  ordered 12.113→1.277ms и 12.060→1.290ms (9.35–9.49×), ties
  20.161→3.270ms и 21.060→3.496ms; reverse 3.42–3.54×. 99 sprites random
  3.386→2.433µs и 3.394→2.393µs. Small p95 varies, some regressions;
  isolated CPU preparation, no full-game FPS claim.
- Actual 257 overlapping tinted/rotated sprites: 1157 changed pixels,
  exact independent reference + before/after RGBA SHA, input immutable.
  CPU exact 1,222,032 complete particle payloads (native+forced fallback),
  existing mesh 3,220,290 complete records. Release Werror39/39 (7.64s);
  ASan/UBSan11/11 (5.82s), actual SDL/Mesa GL; RGBA byte-identical to V217.
  LSan unavailable in Cloud. Actual default Veinbash SDL/Mesa: 9 timber/27.70s,
  9 extraction events/99 particles, 121 starts/minimum 489.696ms cap60,
  final screenshot differs 66/1024000 RGB pixels vs V217; inspected, art
  unchanged.
  No owner GPU, native Win/macOS, full 267-test rerun or actual 100k full-game
  validation. Stable owner binary not replaced.
  Mesh shared sort: 100k random 4.595→4.544ms / 4.602→4.580ms;
  99 random 4.388→1.751µs (first run). Some larger-small data p95/median
  regressions recorded; no broad mesh FPS improvement claim.

### 27 декабря — V217: сохранение LOD модульных частей

- Воспроизведено на реальном presentation ECS с typed AssetServer mesh
  metadata и настоящим `lod_update_prepared`: animation update каждый
  раз возвращал authored high mesh у экипировки/анатомических частей.
  1000 дальних кадров → 2000 spurious LOD изменений; baseline fixture
  действительно упал. Сохранение high/low состояния V215 таким образом
  терялось в игровом визуальном pipeline.
- Общий attachment reconciliation различает authored base, актуальный
  set и выбранный native level по exact generational handles. При том же
  base/valid member нет повторного линейного поиска всех sets или записи
  уровня; реальная замена geometry или повреждённый handle переходит
  на правильную base, hidden choice сохраняется. Поза/материал/visibility
  управляются прежними компонентами; никакой новой памяти на юнита.
  Диагностика сопоставляет точный LOD binding вместо ошибочного равенства
  только high asset. Независимые LOD thresholds для частей ещё не являются
  синхронизированным group policy.
- Опциональный LuaJIT `VisualBinding.lod_hysteresis` [0,1) применяется
  к нативному MeshLodSet. Nil/0 прежнее; strict numeric finite, проверка
  после float narrowing; orphan property без levels отклоняется. Production
  visuals.lua не изменён; отдельный actual native SDL smoke fixture
  временно задаёт .2 через те же authored bindings и проверяет resolved
  policy.
- Werror targeted5/5: 1000 distant frames 2000→0 ложных изменений,
  1000 jitter frames 0, actual upper/lower/equipment/section/hide/stale
  handle transitions; exact entity identity, ECS allocated bytes unchanged.
  Parser valid/invalid tests and style/boundaries passed. Relevant Werror
  suite 18/18 (213.60s), including actual SDL/Mesa GL inventory, scars, joints,
  stains, mod and packed runtime. Targeted ASan/UBSan 2/2 (0.33s); LSan
  unavailable in this Cloud setup. Actual authored `.2` smoke resolved
  15 shared LOD sets, 10 optional policies; actual 9 timber/27.70s,
  121 draw starts/minimum 550.528ms software GL, cap60 verified. No full
  266-test rerun or owner GPU FPS claim; stable owner binary not replaced.
  Обычный actual screenshot: 1/1024000 RGB pixels differs from V216;
  15 sets, 0 optional policies, 121 starts/minimum 555.141ms software GL.
  Оба кадра просмотрены; art quality unchanged.

### 27 декабря — V216: ортографическая ECS-камера

- Cloud workspace был восстановлен из exact V215 (1731 archived paths,
  SHA-256 manifest); подписанные Debian snapshot пакеты CMake/Ninja/SDL3/
  GLEW/LuaJIT/Freetype восстановлены локально, без системной установки.
- `Camera3D`/`View3D`: optional positive full vertical world span,
  zero — прежняя perspective projection. Единый ECS camera resolver;
  projection-only API использует общий проверяемый math kernel. Orthographic
  pick rays start on near plane, parallel forward; affine projected size
  independent of camera depth. Near-plane conservative float evaluation
  bound; no new per-unit row state. Shadow projection CPU отделён от GL
  draw state; orthographic CSM slices/overlap and actual ground rays.
- Transparent ordering uses increasing clip Z for the orthographic case,
  perspective clip W remains unchanged. PBR parallel view direction and
  per-fragment fog ray origin; explicit mode for low-level lit_draw. Editor
  resolves the same ECS camera; game authored cameras remain perspective.
  New float per camera/view only, no extra render/LOD row allocations.
- Targeted Werror8/8 actual SDL/Mesa GL (10.11s), ASan/UBSan17/17
  including real GL (12.10s, driver external, LSan disabled; separate
  CPU LSan attempt blocked by ptrace, no leak-free claim). 2048 camera
  orientations/6144 near-mid-far projections, 2048 arbitrary affine
  eight-corner comparisons, 512+512 varied perspective/ortho cascade fits.
  Actual near/far cascade receiver RGB 242→26 in both tiles.
- 17 actual LOD captures: 13 previous perspective frames byte-identical
  to V215, 4 ortho frames equal independent explicit mesh draw reference,
  same image at two camera depths and real scale-driven transitions.
  Six previous actual ECS frame captures bit exact against rebuilt V215
  with same toolchain; nine current ECS captures exact across actual GL4.5,
  forced GL3.3 ARB and forced3.3 shared blend factors. 11 actual skin images
  byte-identical to V215. Opaque, parallel PBR/fog and reversed transparent
  overlap verified; not game-art acceptance.
- Seven paired pinned CPU processes (real 100k ECS, synthetic native mesh
  metadata): default V215→V216 median p50/max unprepared5.781/6.065→
  5.563/6.166ms, prepared5.214/5.493→5.147/5.666, production5.124/5.763→
  5.111/5.643. No material default regression claim. Orthographic varied
  affine fixture p50/max4.676/5.064ms; all 100k exact independent corner
  selections, no changes during depth-only movement; previous 200k
  perspective selections exact. ECS25603616→25603620B (+one float camera),
  no per-unit increase. Distinct projection workload, not FPS comparison.
- Five paired actual 100k visible SDL/Mesa GL submissions per mode,
  15 measured frames each, identical RGB/coverage/draw counts/scratch:
  opaque submit median p50/p95 61.508/71.387→61.229/68.370ms,
  complete62.253/72.886→61.715/69.172; PBR8 submit67.605/72.450→
  64.203/77.276, complete68.185/73.050→64.962/78.423. PBR tail worsened
  despite lower median; no general acceleration or 60FPS claim.
  Scratch20800200/20803784B unchanged; 1/8 actual draws.
- Full Werror build with graphics/audio/examples/tools/editor and TLS; 265
  exact registered tests exercised: first serial run262/265 (529.99s),
  three audio tests failed because SDL_AUDIODRIVER environment overrode
  their own SDL_SetHint; exact rerun with variable unset3/3 (6.50s),
  including relocated SDK render/audio. All 265 passed across the two
  runs, not a single 265/265 invocation. procedural_style/module_boundaries,
  native transport (including 32 TLS seats), editor and actual game
  client/packed runtime/environment/menu tests passed.
- Separate current game capture: menu1/614400, game43/1024000 differing
  RGB pixels vs V215, screenshots inspected (existing art baseline, no
  art improvement claim). Real9 timber/27.70s, harvesting/cargo/particles/
  skin/fog/audio contact checks, frame cap60 PASS, 121 starts min513.068ms
  Mesa software renderer. Dedicated60 ticks2405 entities/dropped0.
- [Camera contracts](docs/scene.md#perspective-and-orthographic-cameras).
  The full 265 profile disabled optional physics/.NET. Additional V216
  aggregate revalidation after Cloud restart: exact official Jolt 5.7.0
  and .NET SDK10.0.405/CoreCLR10.0.16 checksum verified, actual Bullet,
  Box2D, Jolt, native/managed/Lua, installed SDK consumer. Restored Jolt
  default built-in profiler ON: ordinary99/99, sanitizer88/99 (11
  failures, UBSan Jolt Profiler.h TLS access), retained repro stack.
  Official supported optional profiler OFF (both debug/release and
  distribution), no SDK source patch or sanitizer suppressions:
  ordinary99/99 (21.87s), ASan/UBSan99/99 (32.31s). Profiler-enabled
  sanitizer configuration remains failing/unverified, not a generic fix.
  Owner GPU, native Windows/macOS, WAN, and full-game100k FPS not verified;
  owner stable binary untouched.

### 27 декабря — V215: shared LOD hysteresis

- Опциональная data-driven fraction `MeshLodSet::hysteresis` [0,1).
  Нулевой default сохраняет существующее точное stateless selection;
  текущий `MeshRenderer.mesh` используется как retained level, без
  дополнительного состояния компонента/аллокации. Если target mesh уже
  совпадает или policy zero, нет поиска retained mesh. При истинной
  смене direction-aware normalized pixels/(1±fraction), binary search
  существующих thresholds, clamp к направлению; возможен multi-level
  jump. Unknown previous handle selects stateless; repeated handles
  choose closest matching level, tie finer. Near-plane crossing selects
  highest detail. Invalid fractions fail validation before renderer write;
  prepared revision semantics unchanged.
- Actual typed AssetServer + SDL/Mesa GL: 3 real meshes 4/2/1 triangles,
  distinct test colors; 13 captured frames each byte-identical to
  independent explicit mesh override reference at same camera. Red/green/
  blue diagnostic captures confirm retained geometry under jitter and
  true transitions. Near-plane selection, invalid fraction, duplicate
  retained handle/actual downgrade verified. No fake GPU claim for
  metadata benchmark, no art change in production game.
- Seven counterbalanced pinned process pairs, real 100k ECS and synthetic
  resident typed mesh metadata, V214→V215 default-zero policy:
  unprepared median p50/max 5.571/5.872→5.547/5.963ms,
  prepared5.122/5.429→5.157/5.352, production(stats off)
  5.075/5.381→5.079/5.352ms. Exact 200k reference selections and previous
  86870 lower meshes/131710500 theoretical triangles. No material default
  regression. 12 jitter frames ×100k real rows: 1,200,000→0 handle changes,
  p50/max5.204/5.570→5.522/6.085ms with enabled policy (~6.1% median
  selection cost in that fixture), both ECS25603616 bytes exact. Not
  render FPS or actual 100k game benchmark.
- Werror actual raster42/42 (6.47s incl LOD scale/math/GL), targeted
  LOD3/3, GPU ASan/UBSan12/12 (8.70s, LSan disabled, driver external).
  CPU Werror99/99 (21.84s), ASan/UBSan99/99 (34.34s); actual physics
  and .NET evidence as before, no LSan claim.
  Local transport16/16 (45.85s), SDL/Mesa GL3/3 (0.28s),
  11 skin RGBA exact vs V214; menu25/614400 and game44/1024000 differing
  RGB pixels. Actual 9 timber/27.70s cap60, 121 starts min517.023ms
  software GL; dedicated60 ticks2405 entities/dropped0.
- [Shared LOD policy](docs/scene.md#shared-mesh-lod-hysteresis), existing
  Veinbash authored content default 0 unchanged. This generic feature
  is ready for opt-in; independently authored modular geometry group
  synchronization not asserted. No owner GPU/binary replacement,
  Win/macOS/WAN/full-game 100k FPS claims.

### 27 декабря — V214: исключения нативных валидаторов

- Воспроизведён конкретный дефект исходной V213: контролируемый trusted
  native callback throws during aligned zero-default validation. Before:
  escaped=1, released=0, outstanding=1 (fixture explicitly cleans it).
  V214: false return, escaped=0, released=1, outstanding=0.
  Весь Schema::validate проходит одну exception-contained native invocation,
  включая descriptor initial, tag/default, value/full/selected wire
  validation. Примитивы и alignment проверяются как раньше, временный
  aligned buffer освобождается. False/exception используют existing rejection
  contracts, API/function types and wire layouts unchanged.
- ECS reserve/spawn initial validation: общая preflight процедура вместо
  двух повторённых explicit/required loops, false/exception до table/sparse
  capacity reservation и entity publication. Existing requirement traversal
  may prepare scratch; callback remains pure and must not reenter/mutate.
  Not arbitrary native-code isolation or rollback of callback side effects.
- Actual Release targeted 3/3 tests: aligned zero scratch freed once on
  false/throw via native allocator wrappers, explicit/tag/opaque initial,
  invalid alignment skips callback, full/selected wire sentinel unchanged,
  registry failure leaves ECS world unchanged and retry works. Actual ECSDB
  draft prior bytes and failed spawn output preserved; repaired retry spawns.
  Direct ECS reserve/spawn explicit and required+sparse cases false and
  throw preserve existing stats, available slots, output sentinel;
  successful retry verifies actual component values.
- Measured compiler/code-layout alternatives (9 paired single-core
  processes each, 100000 actual records, full/selected canonical bytes):
  initial inline EH variant medians full2.263→2.504ms, selected2.806→3.233ms;
  noinline whole schema wrapper full2.204→2.540, selected2.834→2.839.
  Final isolated indirect invocation with inline absent-callback fast path
  full p50/p95 2.168/2.551→2.257/2.447ms, selected2.778/3.029→2.832/2.916.
  Full/selected checksums 1411264780/937417100, registry bytes96 unchanged.
  Retained compiler noinline mark for the measured small exception boundary,
  not a speedup claim; residual median cost about 4%/2%, tail variable.
- Nine paired real 100k dense/25k sparse growth processes:
  identical 13257820 tracked bytes and checksum8749900000.
  ECS-only process peak RSS rises ~1.1MiB because C++ exception runtime
  now actually links (readelf/ldd: old libc only; new libstdc++/libgcc_s/
  libm). No STL API/containers or per-entity allocations added; full
  Veinbash already links this runtime. Controlled comparison with the
  same runtime mapped in baseline: growth median 7.622→7.693ms,
  verify .854→.835ms, destroy .346→.323ms, RSS15312/15312KiB.
  No material memory change in equal-runtime fixture.
  Werror CPU 99/99 (21.85s), ASan/UBSan 99/99 (32.00s), actual
  .NET/Jolt as before; LSan standalone both exit1 Cloud ptrace limitation,
  while native scratch exact release verified with allocation wrappers.
  Full installed SDK9/9, minimal4/4, CPU SDK7/7 both aggregate profiles,
  independent external project and standalone ECS2/2. Local transport
  16/16 (46.41s); SDL/Mesa GL3/3 (0.28s), 11 skin RGBA exact vs V213,
  menu4/614400 and game59/1024000 differing RGB pixels. Actual 9 timber/
  27.70s cap60, 121 starts min554.530ms software GL, dedicated60 ticks
  2405 entities/dropped0.
- [Schema failure contract](docs/schema.md#native-validator-failure-contract)
  and [ECS](docs/ecs.md). Native exceptions only; no owner binary/GPU,
  Win/macOS/WAN claims. Next: renderer LOD hysteresis with zero default
  preserving existing content, to avoid geometry churn at camera thresholds.

### 27 декабря — V213: единая пара для выровненной нативной памяти

- Закрыт portability audit item 2 на уровне исходников: leaf header-only
  модуль `memory` / `veingine::memory`, одна явная matched native pair
  `allocate_aligned(bytes, alignment)` / `free_aligned(pointer)`.
  POSIX posix_memalign/free, Windows _aligned_malloc/_aligned_free.
  Нулевой размер, невалидная степень двойки и непредставимые границы
  отклоняются до вызова allocator, корректное меньшее выравнивание
  приводится к pointer alignment. Никаких дополнительных heap blocks,
  runtime fields, спрятанного padding/rounding или state.
- Девять прежних мест вызова posix_memalign заменены в семи модулях:
  ECS (dense columns, sparse values, aligned required defaults и их
  rollback/lifecycle), schema zero-default validation, console arguments,
  ECSDB draft/native write scratch, level property editing/codec,
  replication decoded buffer, typed RPC scratch. У каждого прямой
  private CMake dependency; обычные malloc/free и AssetServer arena
  сохраняют своё владение. Native functions now only in memory header,
  plus Linux test wrappers. Windows branch uses documented CRT pair;
  фактические Win/macOS build/runtime пока не проверены.
- Standalone memory Release Werror 1/1 + ASan/UBSan 1/1: 91 реальный
  block/size/alignment combinations, 1..4096 alignment with nonmultiple
  sizes, integrity, reject invalid requests without native call,
  injected allocator failure, matching free/null. Standalone ECS 2/2
  (0.18s) + ASan/UBSan 2/2 (2.97s); existing required failure injection
  and sparse/archetype/default tests preserved.
- Strengthened real module regressions with 128-byte native schema
  default/level edit+codec/ECSDB C/C++/C# scratch, two staged replication
  records preserve unreflected native data, 64-byte typed RPC request/
  response, existing aligned console input. Canonical field bytes unchanged.
  Aggregate Werror 99/99 (21.39s), ASan/UBSan 99/99 (31.93s).
  Actual .NET and Bullet/Box2D/Jolt as before. LSan actual standalone attempts both exit1 (Cloud ptrace limitation); not leak-free claim.
- Nine counterbalanced pinned single-core process pairs, exact V212 vs V213:
  real 100000 dense 64-aligned records and 25000 sparse 128-aligned
  records grown without reserve; verify every record. Both
  13257820 tracked bytes and checksum 8749900000, RSS medians 14192/14188KiB
  (noise). Growth p50 7.536→7.540ms, verification .859→.852ms,
  destroy .315→.290ms; no material performance or memory regression
  observed in this fixture, not a speedup claim. No additional allocator calls or per-entity layout changes introduced by the pair.
- Installed SDK full 26 modules, 24 static archives, 154 headers
  (including both C ABI headers), external core now really uses aligned
  pair; relocation + all optional native backends/audio/GL 9/9. Minimal
  19 modules/17 archives/97 headers, 4/4; external outside checkout full
  and minimal runtime verified. Missing required component/version/
  dependency rejection preserved.
  Local transport 16/16 (46.63s), actual SDL/Mesa GL3/3 (0.38s),
  11 skin RGBA exact vs V212, menu18/614400 and game17/1024000 RGB
  pixels differ. Actual 9 timber/27.70s, cap60; 121 starts min
  520.380ms software GL. Dedicated60 ticks2405 entities/dropped0.
- [Memory contract](docs/architecture.md#aligned-native-buffers);
  no owner GPU/binary replacement, native Win/macOS/WAN unverified.
  Next: trusted schema native validation and ECS initial-value preflight
  callback failure containment, so accidental native exceptions do not leak
  scratch or escape existing failure-return contracts.

### 27 декабря — V212: устанавливаемый CMake SDK

- Корневой CMake теперь имеет явную development SDK version 0.1.0, exact
  version compatibility без обещания стабильного ABI. Опция
  `VEINGINE_INSTALL_SDK` включена для top-level сборки; отдельные CMake
  projects модулей сохраняются. Build/install include interfaces для всех
  25 модулей, реальные enabled aliases определяют exported target set,
  отдельный install component `VeingineSDK`: только библиотеки ядра,
  публичные заголовки, CMake config и LICENSE. Никаких ассетов игры,
  тестов, editor/tools или third-party libraries в SDK.
- Relocated `find_package(Veingine 0.1.0 EXACT CONFIG REQUIRED COMPONENTS ...)`
  находит actual transitive dependency graph: Threads, Freetype, LuaJIT,
  optional TLS/SDL3/OpenGL/GLEW/physics. Bullet FindBullet raw paths
  заменены общим imported link interface, recreated on consumer machine;
  остальные native targets unchanged. Раздельные production modules,
  standalone and umbrella target preserved. Jolt official 5.7.0 config
  не публикует версию; совместимый SDK/ABI/build options выбирает consumer.
  Не встроены paths исходной машины в installed CMake metadata.
- Actual independent SDK consumer after prefix relocation (space in path):
  full Release Werror, all 25 modules, 24 static archives, 153 public
  headers, 5 package CMake files, LICENSE; 9/9 actual runtime (1.55s)
  ECS, AssetServer, LuaJIT, umbrella, ECSDB, UI, Bullet, Jolt, Box2D,
  SDL/Mesa GL and SDL dummy audio. Header bytes exact, no source/build
  paths in metadata; reject missing required component, incompatible
  version, absent required dependency with QUIET. Actual external project
  outside checkout resolves via standard CMAKE_PREFIX_PATH and executes.
- Minimal Release Werror custom libdir, 18 modules, 17 archives, 96 headers,
  4 CMake files, LICENSE. 4/4 runtime (0.07s); external consumer with
  OpenSSL/GL/GLEW/Bullet/Box2D/Jolt explicitly disabled passes, TLS/render/
  audio/physics omitted. Standalone ECS 2/2 (0.16s).
- Aggregate CPU Werror 98/98 (21.21s), ASan/UBSan 98/98 (33.68s),
  actual .NET and instrumented Jolt as before; each includes relocated
  independent SDK 7/7 CPU runtime. Cloud LSan not verified.
  Local transport 16/16 (46.56s), actual SDL/Mesa GL3/3 (0.30s),
  11 skin RGBA exact vs V211. Menu42/614400 and game43/1024000 RGB
  pixels differ. Actual 9 timber/27.70s, cap60; 121 starts min
  516.950ms software GL. Dedicated60 ticks2405 entities/dropped0.
- [SDK usage](docs/build.md#installed-cmake-sdk). Linux verified, native
  Windows/macOS/owner hardware/WAN not proven, no stable binary replacement
  or public release. Next portability audit item: one matched allocation/free
  boundary for aligned buffers, with real failure/alignment/lifetime coverage.

### 27 декабря — V211: stable compact transparent depth ordering

- V210 one draw for 100k homogeneous transparent objects still spent time
  sorting whole MeshKeys by depth/extraction tie. Physical transparent tail
  starts in reverse extraction order. V211 first detects an already ordered
  extraction (including all identical depths), reverses in place; otherwise
  stable-sort compact source indices, then apply one inverse permutation by
  source-to-destination cycles (at most count-1 whole-record swaps). No new
  allocation or per-entity state. Existing upload scratch fits full double
  depth array, uint64 sortable keys and two uint32 permutations (<=24 B per
  visible slot); sorting completes before transform/appearance/skin uploads.
- Private shared `depth_order.hpp` uses stable LSD byte distribution on finite
  binary64 depth, descending unsigned representation with signed-zero
  canonicalization, skip uniform bytes, ties remain extraction order. Native
  value model + actual +/-1 bit representation checked; other layouts use
  exact finite comparison fallback. Input depths never modified. Opaque keys,
  sorted adjacency batching, alpha state, shared materials and skin pose
  streams unchanged. Not per-triangle/OIT sorting.
- Alternatives measured rather than retained: reverse-tail-only, compact
  comparison indices, and hybrid fast-path/indices. Five paired actual 100k
  software GL processes (5 warmup/12 measured), equal submit p50 baseline
  91.481ms vs reverse66.781/index70.725/hybrid69.032; depth64
  88.153 vs87.737/84.758/84.542; requested100k depth layers
  87.680 vs90.763/87.933/86.766. Radix vs hybrid paired follow-up:
  equal69.411 vs68.828 (essentially comparable), depth64 75.246 vs85.523,
  requested100k depth layers76.512 vs86.214ms. Measured diverse-depth
  improvement justified retaining radix + ordered fast path; other prototypes
  not shipped. Existing draw/scratch counts unchanged.
- Final production helper five paired pinned two-core processes, actual 100000
  transparent visible meshes and one draw, 5 warmup/15 measured frames.
  Median submit p50/p95 then complete p50/p95 (ms) V210→V211:
  equal88.281/96.495→69.768/80.907, complete89.768/100.137→71.709/82.655;
  depth64 85.970/102.347→73.711/94.669, complete92.643/109.872→78.235/96.790;
  requested100000 layers87.725/108.183→72.910/85.621,
  complete96.765/116.889→80.802/93.312. Submit medians -21.0/-14.3/-16.9%.
  Same scratch20800200B, 100000 visible, one draw, 19404 covered pixels.
  Actual 100000 depth-layer objects with 8 overlaps per screen cell exceed
  60Hz on Mesa; exact one draw, 19090 covered pixels, scratch20800200B.
  No general gameplay FPS or owner GPU claim.
- Deterministic reference `qsort` verifies 3,220,290 complete records across
  empty/singleton/small/100003 rows, finite extreme signed depths, signed zero,
  subnormal values, repeated/random/monotonic groups, exact payload permutation,
  unchanged depth storage, guard canaries around key/index/record scratch.
  Actual scene diagnostic depth layers and overlaps, five full RGBA captures
  equal1024/depth64/overlap10k/depth100k/overlap100k byte-identical to V210;
  existing rigid/skinned sorted reference and alpha state checks preserved.
  Werror CPU 97/97 (18.37s), ASan/UBSan 97/97 (25.10s), actual
  SDL/Mesa raster 39/39 (5.99s), GPU sanitizer 9/9 (5.04s; LSan
  disabled), eight ordinary render captures exact, forced GL3.3 ARB
  and shared six captures exact. Transport16/16 (46.09s), game SDL/GL3/3
  (0.27s), 11 skin RGBA exact, menu21/614400 and game51/1024000
  RGB pixels differ. Actual 9 timber/27.70s, cap60, 121 starts minimum
  549.713ms software GL. Dedicated60 ticks2405 entities/dropped0.
  No owner GPU/binary replacement, WAN or actual Windows/macOS claim.
  Next pivot to developer SDK install/export and remaining core roadmap.

### 27 декабря — V210: adjacent transparent instancing without reordering

- V209 correct transparency submitted one draw per object even for identical
  geometry/material. V210 batches only adjacent equivalent existing MeshKeys
  within the already depth-sorted tail; no second sort or crossing an A/B/A
  material gap. Preserve opaque order/grouping unchanged. Always gather
  transparent transforms in sorted key order (tail slots reversed even if
  opaque sort says unchanged), use existing appearance and native skin pose
  streams. Single rigid draw remains direct. No new runtime fields, allocation
  or duplicated rendering code. GL ordered instancing semantics documented in
  [scene](docs/scene.md#3d-transparent-shared-materials).
- Actual overlapping same-material meshes with independent RGB/alpha compared
  byte-for-byte to individual ordered GL draws: front/rear view, reversed input,
  equal-depth ties, exact mixed opaque+transparent scratch capacity with
  occlusion; separated A/B/A retains three draws/pixels. Two skinned entities
  same material and palette, independent pose/opacity, exact singleton
  reference with one draw and appearance stream. Mesa 4.5 / forced 3.3 ARB /
  forced 3.3 shared all pass; old cutout, shadows and failure restoration retained.
- Five matched counterbalanced pinned two-core software GL processes per
  mode, 5 warmup/15 measured frames, real visible transparent ECS meshes.
  Median submit p50/p95 then complete p50/p95 milliseconds, V209→V210:
  * 1024 homogeneous: 3.318/4.026→.736/.938; 4.710/5.765→2.003/2.408.
  * 10000 homogeneous: 34.705/44.257→9.178/9.815;
    38.516/49.795→13.051/15.988. 10000 draws→1, submit p50 -73.6%.
  * 1024 eight interleaved: 7.472/8.998→7.491/9.054;
    8.640/9.934→8.217/9.419. No grouping opportunity, count unchanged.
  * 10000 eight interleaved: 76.388/109.450→71.940/88.901;
    77.317/110.084→72.669/89.561. Variable tails; no count reduction.
  * 1024 runs16 of eight materials: 3.985/7.368→1.669/2.525;
    5.928/9.056→3.487/4.204. Draws1024→64.
  * 10000 runs16: 37.207/50.507→14.150/19.542;
    39.139/51.138→16.688/20.359. Draws10000→625, submit p50 -62.0%.
  Six whole frames exact RGBA. Same scratch (10000 homogeneous2080200B,
  eight materials2083784B); varying appearance uploads are needed only for
  contiguous compatible runs, using existing bounded GPU/CPU staging.
  Actual 100000 homogeneous transparent objects, one draw, 2800000B appearance,
  scratch20800200B and 19404 covered pixels: submit p50/p95 90.662/112.078ms,
  complete92.026/114.308ms. Not 60Hz, not 100k full game nor hardware FPS.
  Five paired 100k ordinary opaque (same scene/5 warmup/15 frames): plain
  submit p50/p95 66.202/83.287→64.714/92.173ms, complete67.230/84.507→
  65.815/93.368. PBR8 submit75.024/134.729→73.653/82.443, complete
  81.024/136.948→79.874/91.156. Same draws/scratch, medians comparable,
  variable tails (plain p95 worsened); no universal opaque speedup claim.
- Debug Werror97/97 (18.32s), ASan/UBSan97/97 (26.07s); actual SDL/Mesa
  raster36/36 (5.41s), eight exact ordinary color/depth captures, six alpha
  captures, GPU ASan/UBSan6/6 (2.78s; LSan disabled). Actual local TCP/TLS
  16/16 (46.15s), GL3/3 (.25s), 11 skin RGBA images exact. Actual menu42/614400
  and game24/1024000 differing RGB pixels versus V209. Harvest9 timber/27.70s,
  cargo/skinning/fog/particles/audio timing pass, 121 starts min447.811ms
  software GL, cap60 retained. Dedicated60 ticks2405 dropped0.
  No owner GPU/WAN/global performance claim; stable binaries unchanged.

### 27 декабря — V209: explicit transparent 3D materials

- Настоящий `PbrMaterialAsset::alpha_blend`, data-driven optional boolean in
  Veinbash visual Lua. Distinct from alpha cutout (same existing color/depth
  coverage), incompatible with cutoff, layer blending and manual LDR sRGB.
  Existing v6 memory descriptor output byte-compatible, explicit v7 flag
  fits existing header; validated v6/v7 flags, invalid reload preserves old
  revision. Native sizes unchanged: PbrFactors60, PbrMaterialAsset448, Material3D408 B; no
  additional entity state; scene bindings,
  native mesh assets, skin palette and asset generation ownership intact.
- Scratch collection partition: opaque/cutout at front, transparents at tail;
  exact capacity admission with disjoint boundaries. Existing opaque batch
  sort unchanged; transparent keys descending perspective clip W at transformed
  local bounds center (origin if no authored/native bounds), equal depth in
  extraction order. Sort depths borrowed from existing upload staging, sorted
  before reusing it for transforms/appearance. Initial 8B/key experiment
  replaced; exact 100k scene scratch bytes 20,800,200 plain/20,803,784 PBR8,
  no extra persistent allocation per entity. Skeletal meshes render native
  single-instance pose, rigid mesh draws individually, intentionally no
  claim of per-triangle/OIT or correctly compositing intersecting meshes.
- Straight source-over `tint.a * albedo.a`, linear RGB, draw-buffer 0 blend,
  depth tested without writes. Caller depth function preserved. Lazy state
  capture once per contiguous ECS transparent run, restored on success and
  actual OpenGL error (direct lit_draw has same local scope). Indexed GL4/ARB
  blend isolates buffer 1; GL3.3 without the extension uses shared factors.
  Found a real compatibility issue with `glewExperimental=true`: on Mesa
  forced 3.3 without ARB_draw_buffers_blend, both GLEW feature flags still
  claimed support; indexed call gave GL_INVALID_OPERATION. The final pass
  checks actual GL major and advertised extension plus entry points, not
  experimental flags. Mesa 4.5 / forced 3.3 ARB / forced 3.3 shared all pass,
  four transparency images byte-identical across the three profiles.
  Transparent meshes receive opaque shadows but no opaque depth silhouette
  in single and CSM atlas; cutout silhouettes preserved.
- Real SDL/Mesa pixel fixtures: front/back 128/0/64 vs 64/0/128, opaque
  occludes far layer 128/128/0, exact alpha multiplication 64/0/0, reverse
  input and equal-depth tie order, exact mixed scratch capacity and refusal
  before drawing on overflow; full ECS and explicit draw list, incomplete
  framebuffer GL error and state recovery; buffer1 independent. Actual GPU
  skin single and two shared-palette actors swap front/back independently.
  Lua parser 6 coverage variants, actual v6/v7 and invalid reload cases.
- Five matched pinned 2-core processes per mode, actual 100k opaque geometry,
  5 warmup/15 measured frames; final plain submit p50/p95 66.313/78.294→
  68.384/84.485ms, complete67.401/79.805→70.001/85.230; PBR8 submit
  70.948/95.778→71.868/93.078, complete76.996/103.856→76.889/101.272.
  Plain median ~3% slower in this sample, PBR complete essentially unchanged;
  not a universal no-overhead or FPS increase claim. Earlier PBR submit +6.4%
  in initial partition reduced to +1.3% with revised dual boundaries and compact
  collection state; variable tails. Counts, scratch, captures unchanged.
- Compared actual individual transparent state capture vs one lazy scope,
  five paired 2-core software GL processes, 5 warmup/15 measured frames,
  1024/10000 real translucent meshes, 8 material handles; p50/p95 submit
  7.272/8.922→7.215/8.405 and 79.086/88.624→68.195/75.382ms;
  complete8.753/9.932→8.268/9.758 and80.032/89.302→68.861/76.034.
  Exact alpha demo frame and scratch, 10k p50 ~13.8% faster than the experimental
  per-draw state capture, not than V208 (which lacked transparent mode).
  10k individual draws remain expensive; use selective transparent materials.
  Ordered adjacent batching is next planned improvement.
- Actual SDL/Mesa 34/34 (6.18s), including new renderer mode and config tests;
  eight ordinary 2D/3D color/depth captures byte-identical to V208. Debug CPU
  Werror97/97 (18.59s), ASan/UBSan97/97 (25.68s). Actual local network/TLS16/16 (46.28s),
  GL3/3 (0.27s), 11 original typed skin images bit-identical. Real menu
  25/614400 and game7/1024000 differing RGB pixels.
  Harvest9 timber/27.70 simulated seconds, cargo/skinning/fog/particles/audio
  timing pass; 121 starts min468.493ms software GL, cap60 retained. Dedicated60
  ticks2405 dropped0. Actual ASan/UBSan SDL/GL4/4 (2.05s); LSan disabled, driver not instrumented.
  No owner GPU/WAN/general RTS FPS claim; stable binaries unchanged.
  [Technical contract](docs/scene.md#3d-transparent-shared-materials).

### 27 декабря — V208: borrowed sparse ECS read view and scene visibility

- Реальный hot path: scene visibility repeated checked sparse requests for
  every entity and ancestor. Two experiments that only skipped the empty
  optional pool regressed nonempty traversal; both discarded. Instead a
  generic `EcsSparseReadView` borrows the actual sparse pages, dense entity
  identities and payload, with one checked acquisition per structural phase.
  One index helper shared with the ECS pool; bounds, exact generation,
  tag and empty pool handled. Existing payload writes remain visible; no
  allocation or copied per-entity state. Borrow invalid across structural /
  capacity mutation, scope exit and world destruction (like dense columns).
- Scene batch borrows both Parent and Visibility under declared Read access,
  requires the same world version, preserves direct query results, stale
  handles/cycles/parent traversal. Tests cover 2050 rows across three sparse
  pages, empty/tag/wrong kind, stale/reused generation, access scope, payload
  mutation and no allocation; scene parity and invalidation tested.
- Actual 100001 rows, five paired pinned single-core processes, four warmups
  and 48 measurements per mode. Median p50/p95 milliseconds, baseline→V208:
  roots empty .489/.631→.247/.315; roots1% hidden .497/.633→.322/.440;
  parented empty 1.630/1.876→1.163/1.476; parented1% hidden
  1.637/1.929→1.419/1.597. Exact visible counts 100001/99001 and unchanged ECS
  bytes 13201736/13611740. Isolated p50 -49.5/-35.2/-28.7/-13.3%.
- Actual 100k visible software GL render (five paired two-core processes,
  ten warmups/15 frames). Median submit p50/p95 ms: 2D 39.024/44.026→
  38.217/40.726; 3D 65.599/71.787→64.915/71.355; shadow
  53.699/64.834→52.849/58.522. Complete p50/p95 2D 43.341/48.767→
  42.315/44.767, 3D 66.631/72.726→66.141/72.825, shadow
  56.725/67.674→55.646/62.515. Only small end-to-end improvements,
  variable tails; no 60Hz or general gameplay FPS claim. Same scratch,
  draw counts, visibility and texture/mesh lookups.
- Debug Werror 97/97 (17.75s), ASan/UBSan 97/97 (23.61s), actual Jolt /
  Bullet / Box2D / .NET, actual local network/TLS 16/16 (46.61s). SDL/Mesa
  2D/3D raster 24/24 (6.32s), eight exact baseline color/depth captures.
  Actual SDL/Mesa GL3/3 (0.24s), 11 skin RGBA images identical, menu
  17/614400 and game 67/1024000 differing RGB pixels versus V207.
  Actual harvest9 timber/27.70 simulated seconds, cargo/skinning/fog,
  particles/audio timing pass; 121 starts min456.734ms software GL,
  cap60 retained. Dedicated60 ticks2405 dropped0.
  No owner GPU or stable binary replacement. See [ECS](docs/ecs.md)
  and [scene](docs/scene.md) for view and lifetime contract.

### 27 декабря — V207: finite XY plane projection in 2D extraction

- Сначала проверена гипотеза texture lookup cache: actual 100000 ECS
  sprites, one multi-texture draw, 1/4/8/16 distinct textures;
  повторные AssetServer calls 100000→4/8/16, но 5 paired измерений
  не показали устойчивого улучшения submit. Например 8 textures
  p50 60.321→61.019ms, 16 61.929→61.820ms. Эксперимент полностью
  отклонён, старые exact one-entry pass lookup и benchmark source
  восстановлены; дополнительный кэш не попал в код.
- Реальный другой hot path: `project_sprite` вызывал
  `matrix_affine`, `transform_point` и два `transform_vector`
  для каждого спрайта, вычислял неиспользуемый Z и нулевые слагаемые.
  Добавлен один общий scene::transform_xy_plane: полная проверка
  affine/finite, шесть реально используемых координат XY origin/basis,
  double intermediates и существующая функция finite_narrow.
  Вне диапазона float — signed infinity; invalid input не публикует
  output. Renderer сохраняет проверки corner overflow, camera/cull,
  texture lifetime, atlas, painter order, sorting, instancing.
  Нет второго состояния, per-sprite памяти/API изменений RenderScratch.
- Differential 20,000 finite arbitrary binary32 matrices/inputs
  (включая shear, signed scales, cancellation, subnormal and overflow),
  проверено численное совпадение всех шести координат с generic
  3D math. Отдельно FLT_MAX cancellation/axis overflow, invalid affine,
  nonfinite input/null output do not modify prior result.
- Isolated actual 100000 XY planes mixed rotated/reflected/nonuniform
  transforms: 5 counterbalanced pinned single-core runs, 4 warmups/48
  measurements per mode, every row compared. Median generic p50/p95
  4.957/5.665→2.067/2.360ms (~58.3% p50 reduction in projection math).
  Real SDL/Mesa render benchmark matching 100000 sprites and one draw,
  5 paired two-core processes, 10 warmups/20 measured frames, 1/4/8/16
  distinct textures and same slot budgets, median submit p50/p95 (ms):
  40.932/46.273→38.078/40.633; 60.207/62.451→55.402/62.017;
  60.590/67.092→58.694/62.312; 57.270/67.206→58.503/60.717.
  16-texture median did not improve, other medians improved ~7.0/8.0/3.1%.
  Software GL tails vary; no universal speedup or 60FPS claim.
  Same scratch7600080B, texture lookups/draw counts/checksums.
- Actual 2D GPU tests11/11 (2.21s), seven exact 256² RGBA baseline
  images ordinary/scrambled/sparse/slots/limit/animated/affine-overlap,
  inspected representative captures. Complete Debug Werror97/97
  (18.00s), ASan/UBSan97/97 (23.63s), real Jolt/Bullet/Box2D/.NET,
  actual local server16/16 (45.93s).
- Actual SDL/Mesa GL3/3, 11 skin RGBA images identical, menu
  17/614400 and game16/1024000 differing RGB pixels versus V206.
  Actual harvest9 timber/27.70 simulated seconds, cargo/skinning/fog,
  particles and audio timing pass; 121 starts min471.583ms software GL,
  frame cap60 retained. Dedicated60 ticks2405 dropped0. Inspected
  captured world. No new art or general 100k game claim, no owner GPU
  or stable binary replacement. [Technical contract and benchmark](docs/scene.md#ecs-2d-submission-benchmark).

### 27 декабря — V206: common clipboard editing for immediate/retained UI

- Реальный пробел QoL: Ctrl+A уже поддерживался, но C/X/V не имели
  общего редуктора и платформенного адаптера. Добавлены
  `UiClipboard`, `UI_COPY/CUT/PASTE`, typed `UiClipboardResult`.
  Одна реализация для immediate и ECS TextField. Core не зависит от SDL
  и не владеет clipboard; caller предоставляет adapter на время
  события. Clipboard read только при явном paste и разрешённом focus.
  Никаких запросов из draw/network/script и чтений на idle.
- Copy/cut пишет выбранные точные UTF-8 bytes; cut удаляет их только
  после success callback. Borrowed read bounded field capacity minus
  terminator, rejects oversized/aliased/null nonempty result and
  releases once after every successful read. Existing UTF-8 scalar
  filtering and bounded insertion shared with ordinary text input.
  Empty selection copy/cut, full unselected paste do not call backend.
  Failure/unavailable/empty preserves text; ordinary native read/write
  exceptions reported, read failure owns cleanup, release noexcept.
  Multiple clipboard bits rejected, clipboard gesture never also
  submits (including console) or inserts unrelated raw text.
- UiTreeRoute only grants to focused enabled TextField after modal,
  Tab and stale checks. Old immediate field cannot access clipboard
  during simultaneous pointer press outside it. One shared SDL
  shortcut adapter in examples/ui_clipboard.hpp, reused in UI demo,
  Veinbash menu/console/inventory quantity. Ctrl/Cmd+A/C/X/V, repeat
  and AltGr suppressed; menu deactivated window cannot access OS
  clipboard. OS allocations only on explicit gesture, UI core
  allocation unchanged except +8B per immediate UI context for input
  adapter pointer, no per-node storage.
- Actual fixture tests exact UTF-8 selection, copy/cut refusal/throw,
  release counts, bounded paste/invalid alias/oversize/filtered input,
  no submission, missing provider, ambiguous gestures, no focus,
  other/disabled/modal/Tab/stale TextField. Standalone Release Werror7/7.
  Isolated Cloud SDL offscreen test real SDL_Get/SetClipboardText,
  exact UTF-8 copy/cut/paste, replacement, repeat/AltGr/no focus.
  This tests local SDL clipboard, not another app/compositor on owner PC.
- Matched ordinary text input Release benchmark (V205 text sources
  SHA-identical to linked baseline), 5 interleaved pinned single-core
  runs, 16 warmups/256 measured events each, exact bytes checked:
  8B median p50/p95 .351/.361→.351/.361µs, 2048B
  53.260/126.207→53.199/93.926µs (variable tails, no speedup claim).
  UI context reserve135336→135344B; no new per-event core heap.
- Complete Debug Werror97/97 (18.23s), ASan/UBSan97/97 (24.51s),
  real Jolt/Bullet/Box2D/.NET; server/TCP/TLS16/16 (46.25s).
  SDL/Mesa GL3/3 plus actual UI runtime12/12 (26.34s): old demo
  UTF-8 selection, menu/seed/settings, console/debug, legacy inventory
  popup and drag, save. These are regressions, not separate interactive
  owner clipboard QA. Menu identical, game66/1024000 RGB pixels differ,
  11 skin RGBA identical; actual9 timber/27.70 simulated seconds,
  cap60 retained, 121 starts min511.054ms software GL. Dedicated60
  ticks2405 dropped0. Screenshots inspected. Owner clipboard/GPU and
  stable binaries unchanged, no public WAN/Windows/macOS/new art claim.
- [UI clipboard contract](docs/ui.md#lifetime-data-and-extension).
  Continue engine QoL/performance/core stabilization; editor deferred.

### 27 декабря — V205: ECS UI sparse capability collection

- Измеренный bottleneck: layout каждый раз пробовал 20 optional
  sparse-компонентов для каждого Node, даже когда их pool пуст.
  10000 children + root = 200020 обычных sparse lookups, независимо
  от наличия контролов. Новый отдельный `tree_components.cpp` отвечает
  только за сбор и validation этих данных. `tree.cpp` создаёт индекс
  настоящих Node из dense archetype columns; optional pool собирается
  через existing ECS single-component query, с полным generational
  entity lookup. Для pool крупнее дерева проверяются только его Node.
  Нет второго состояния, новых per-node полей, аллокаций или изменения
  публичного API; borrowed pointers обновляются каждый layout.
- Перенесена существующая validation (slider, text field, choices,
  drag/drop, virtual list, frame, popup), removed redundant slider
  conflict check уже проверенный общим control count. Non-node members
  игнорируются, пустой UI не обходит pools. Invalid values still fail
  before publishing geometry. Regression: sparse/dense larger-pool
  passage with unrelated entities, removal/dense relocation, actual
  mutable Interaction, invalid non-node and Node Frame validation,
  old published rect intact, reuse. Standalone Release Werror7/7.
- Matched Release benchmark same actual ECS setup, five counterbalanced
  single-core runs, 5 warmup + 101 measured frames each, 16/128/1024/10000
  children (mixed = visibility/disabled/interaction/focus on actual
  subsets, same visible geometry). Median of per-run layout p50/p95
  (ms): 16 simple .007/.007→.007/.007; 128 simple .048/.049→.041/.065;
  1024 simple .381/.467→.331/.397, mixed .392/.496→.337/.435;
  10000 simple 3.964/4.325→3.506/3.870 (~11.6% median), mixed
  4.044/4.540→3.602/4.280 (~10.9%). Draw emission roughly unchanged
  (10000 simple 1.686→1.690ms median); no broad FPS claim.
  Scratch3972160B, ECS3531913B simple/3847897B mixed unchanged.
  Separate exact geometry hashes equal across all eight workloads.
- Complete Debug Werror97/97 (18.10s), ASan/UBSan97/97 (24.85s) real
  Jolt/Bullet/Box2D and .NET, local TCP/TLS/server16/16 (46.26s).
  SDL/Mesa GL3/3 plus actual UI runtime12/12 (25.91s): font/glyph
  rendering, widgets, virtual list, legacy inventory popup and drag,
  actual menu/settings/seed/save, console and debug overlay.
  Actual dark/light ECS UI example screenshots (1120x700) pixel-identical
  to V204 after scripted interactions (172 ECS nodes, 100000 logical rows,
  7992 vertices/10 commands; 100000 logical rows are virtualized, not
  physical 100000 UI entities). Inspected both and legacy inventory.
- Actual Veinbash menu/game screenshots relative to V204 differ
  25/614400 and 26/1024000 RGB pixels respectively, 11 skin RGBA
  identical; actual9 timber/27.70 simulated seconds, animation,
  cargo, particles, fog, audio; 121 starts min522.137ms software GL,
  frame cap60 retained. Dedicated60 ticks2405 dropped0. No owner GPU
  tests, no visual redesign or production UI acceptance claim; owner
  stable binaries unchanged. Continue practical UI capabilities and
  engine module audit, see [ECS UI contract](docs/ui_tree.md).

### 27 декабря — V204: Jobs/Schedule native callback failure

- В точном V203 пять реальных subprocess-проверок воспроизвели ошибки
  обработки обычных C++ exceptions: исключение на worker завершало
  процесс; на serial caller и nested cross-pool оставляло pool BUSY;
  exclusive schedule оставался BUSY; checked serial schedule не снимал
  ECS structural lock. Исправление проверено на реальных callback.
- Job boundary возвращает `job_callback_exception` и фактическое число
  `JobStats.failed_ranges`. Выделенные диапазоны выполняются по одному
  разу и завершаются до возврата; nested/serial/running counters и
  thread-local guard восстанавливаются. +8B счётчик на pool, без новых
  per-range аллокаций. Значения успешных статусов и policy сохранены.
  Нет скрытого rollback/retry: уже сделанные изменения остаются.
- Scheduler ловит исключение на границе каждой системы, завершает
  checked access scope и освобождает structural lock после текущего batch.
  `SCHEDULE_CALLBACK_EXCEPTION` и failed_system в стабильном порядке;
  detected access violation имеет приоритет для этой же системы.
  Остальные независимые системы текущего batch выполняются, следующие
  batch не запускаются. Обычные false/STOP и checked access policies
  сохранены. Native callback остаётся trusted, не sandbox.
- Регрессии: worker+caller бросают одновременно в разных диапазонах,
  serial/nested cross-pool cleanup, повторное выполнение с точным coverage
  и close; exclusive/checked serial без pool/реальный parallel/serial pool
  schedule, точная остановка и повторный spawn/lock/run. 20 повторов
  Debug и Release каждого теста, standalone Release Werror jobs1/1,
  schedule1/1, targeted TSan обеих программ exit0. Полный Debug Werror
  97/97 (18.30s) + ASan/UBSan97/97 (24.79s), Jolt/Bullet/Box2D и
  реальный .NET. Не заявляется полное отсутствие гонок или LSan.
- Release A/B exact V203 vs candidate, 5 interleaved runs pinned 4 CPU,
  actual kernel проверяет совпадение всех результатов, 4 warmups/48
  measurements per mode. Median per-run p50/p95 (µs):
  64 items serial .170/.211→.170/.441, forced parallel .211/23.514→.221/20.659;
  16384 items serial 1754.687/2116.464→1731.342/1882.907,
  parallel 654.096/845.985→663.393/776.364. Variable tails and small
  forced-parallel scheduler startup variation; no general speedup claim.
  Auto policy stays serial for small, parallel for large.
- Actual local transport16/16 (46.40s), SDL/Mesa GL3/3, 11 skin RGBA
  identical to V203, menu identical, game25/1024000 differing RGB pixels.
  Actual 9 timber/27.70 simulated seconds, harvest, cargo, tool/skin,
  fog, particles, audio timing. Cap60 preserved, 121 starts min468.498ms
  software GL. Dedicated60 ticks2405 dropped0. Owner binary/GPU unchanged,
  Windows/macOS/WAN and full 100k RTS not validated. No art improvement.
- Contracts: [jobs](docs/jobs.md#native-range-callback-failures),
  [schedule](docs/schedule.md#native-system-callback-failures).
  Next: continue core audit and profile actual hot paths; editor deferred.

### 27 декабря — V203: schema bundle pin ownership and immutable registration

- Реальный baseline V202: foreign pthread вызвал schema_bundle_destroy;
  asset_unpin refused BUSY, metadata freed anyway, one pin permanently
  retained (556B), reload ASSET_BUSY. Fixture cleaned this lost pin
  manually after reproducing. Also pin previously read AssetServer info
  before owner admission. Fixed both before any asset lookup/allocation
  or bundle free, including reentrant finalizer calls.
- schema_bundle_destroy now returns AssetStatus; BUSY leaves exact bundle
  and pins intact for retry on owner. Admitted owner destroy attempts
  all exact pins once, consumes metadata and reports first unpin failure;
  deliberately invalid native pin test cleans every remaining pin.
  Null succeeds. SessionSchemas wrapper does not clear on BUSY, load
  checks owner before reading asset metadata; client/dedicated teardown
  guards owner before destroying match/assets. Trusted native lifetime
  contract remains: destroy all consumers before bundle/server.
- Each file record holds exact pin + its borrowed immutable SchemaFile
  pointer (+8B per file, no duplicate descriptor or per-entity memory).
  Second pass pin no longer performs asset_info/get; each registry
  requirement pass visits immutable pinned graph directly (4 mutable
  AssetServer lookups/file removed across two passes). Independent worlds
  can register in parallel while owner churns unrelated assets, provided
  bundle/server outlive all readers. No live schema mutation/hot-reload
  of an active pinned registry; release first, then reload.
- Actual fixture foreign pin/destroy and owner reentry BUSY preserve
  refs, owner subsequent release opens reload revision2. Deliberate
  invalid unpin reports failure but remaining independent pins reclaimed.
  64 owner asset churns during background independent real ECS world
  registrations, native/custom require/defaults verified: full Debug
  20200 worlds, ASan/UBSan 3546, targeted ThreadSanitizer 3301 (exit0).
  Debug20 and Release20 repeated fixture runs; standalone Werror3/3,
  complete Werror97/97 (18.04s), ASan/UBSan97/97 (24.33s) real CLR/Jolt.
  TSan targeted fixture only, not whole-project race-free or LSan claim.
- Matched Release benchmark actual 64 typed files, 63 transitive
  required defaults + explicit raw source zero, 16 warmups/256 measured
  per run, five interleaved two-core runs. Identical checksum651168,
  references all returned. Median of pin p50s 10.119→9.578µs;
  register24.345→23.684µs, p95 pin14.317→14.107µs, register42.830→41.939µs
  (variable tails; not game frame speed claim). Original benchmark
  expected raw explicit source default instead of zero, failed baseline;
  corrected fixture, not an engine behavior change.
- Actual Veinbash session schema + mod runtime 2/2 (20.33s):
  foreign startup/release owner-safe, exact typed assets (2 files,
  3 components, 2 required edges), real modded menu, native custom ECS,
  mutated field restored by MatchSave, local/dedicated save/load and
  matching remote TCP movement; schema byte mismatch refuses connection
  and saves, duplicate/missing/cycle/default no HEADLESS_READY.
  Actual mod/remote screenshots inspected. Network16/16 (46.51s),
  TLS 8/16/32 local seats; no WAN claim.
- Real SDL/Mesa GL3/3, 11 skin RGBA byte-identical to V202, menu
  42/614400 and game1/1024000 differing RGB pixels; actual gather9 timber
  27.70s, harvest/cargo/skin/fog/audio timing, cap60;121 draw starts
  min435.740ms software GL. Dedicated60 ticks2405 dropped0 transport
  disabled. No art improvement/owner GPU performance claim, owner binary
  unchanged. Next: job/schedule native callback failure and access scope
  lifecycle, clean reentrancy and measured normal dispatch.

### 27 декабря — V202: AssetServer native callback exceptions and lifecycle

- В точном Release V201 воспроизведены три дефекта custom native loader:
  decode throw после arena allocation завершал процесс (exit134);
  finalize throw оставлял guard заблокированным, pending1/entries1/
  payload80B; destroy throw оставлял retired entry и 44B, mutation guard
  blocked. Repro isolated Cloud processes, no owner crash.
- Decode/finalize exception now returns ASSET_CALLBACK_EXCEPTION with
  exact ASSET_CALLBACK_DECODE/FINALIZE phase in AssetInfo.error. Existing
  worker scratch+source reclaimed, finalizer's initialized arena-owned
  cleanup object gets destroy once, failed first load stays FAILED,
  failed reload preserves prior READY pointer/revision. Owner guard and
  work slot restored; canceled throwing worker drains without publication.
- Destroy exception: never retry potentially partly released external
  resources. Engine-owned bytes always reclaimed, AssetStats.destroy_exceptions
  increments. Successful replacement still publishes new revision; error
  ASSET_CALLBACK_DESTROY identifies failed previous cleanup. On failed
  finalize+destroy, original finalize phase retained, separate counter.
  Final reference release consumes handle (ASSET_OK); stale retry refused.
  asset_server_destroy returns ASSET_CALLBACK_EXCEPTION on completed
  teardown with cleanup failure, ASSET_BUSY/INVALID if not performed;
  remaining destructors attempted and workers joined. Ordinary C++ source
  calls may ignore status; rebuild module consumers for extended stats
  layout. No arbitrary native sandbox/external leak guarantee.
- Independent actual callback_failure fixture: worker throw after allocation,
  scratch reclaimed before pump, initial decode/finalize retries, preserve
  old pointer/revision, external resource count+one-time cleanup, guarded
  reentry/foreign destroy, cancellation during active decode, exact
  mutex-protected shutdown before throwing worker exits, remaining
  teardown destructors. 100 Debug repeats +100 Release repeats passed.
  Standalone Werror12/12 (0.34s), full Werror97/97 (17.92s),
  ASan/UBSan97/97 (23.62s) with actual CLR and instrumented Jolt SDK.
  Direct LSan attempted, Cloud ptrace prevented run (exit1); not leak-free claim.
- Matched V201/V202 Release, five interleaved two-core runs x10000 actual
  resources: uint64 resident508890B/malloc30k, nested5478890B/50k, native
  texture1308890B/30k all exactly unchanged, +8B server metadata. Median
  load ms 31.442→32.519, 30.814→27.128, 29.848→30.105; RSS medians
  +1024KiB in each process, no per-resource payload increase. Existing
  20x1M lookup fixture p50 median9.82→10.50ns, p95 12.40→13.05ns,
  variable shared Cloud; compiled asset_get 91B machine code byte-identical.
  No blanket performance improvement or no-latency-regression claim.
- Actual Veinbash network16/16 (46.62s) local TCP/TLS, 8/16/32 seats and
  actual two 4096-row snapshots; not WAN. Actual river same 1411 ticks,
  draws9/triangles48556/renderer scratch1027736/asset payload905544
  exactly identical, river RGB byte-identical. Real GL3/3, 11 skin RGBA
  identical; menu20/614400, game7/1024000 differing RGB pixels. Actual
  gather9 timber/27.70s, 9 events99 particles, skin/fog/audio timing and
  cap60; 121 draw starts min463.118ms software GL. Screenshot inspected,
  no visual improvement/owner GPU performance claim. Dedicated 60 ticks,
  2405 entities, dropped0, transport-disabled. No owner binary or GPU.
- Next: schema asset bundle pin lifetime, owner admission and removal of
  redundant mutable AssetServer lookups in immutable bundles. See
  [AssetServer callback contract](docs/assets.md#threading-and-memory).

### 27 декабря — V201: adaptive AssetServer arena reserve

- Реальная проблема: каждая маленькая arena удерживала минимум
  `arena_block_bytes` (в Veinbash 4096), даже если asset хранит 8 bytes.
  Новый default starts on actual demand, geometrically grows only on
  further allocations up to configured target; larger requests fit exact.
  New optional `arena_initial_block_bytes` <= target permits eager reserve
  for known workloads. Exact malloc-aligned padding for ordinary alignment,
  conservative over-aligned sizing, overflow and global budget fallback
  preserved. No relocation/extra per-asset metadata; +8B per server config.
- 128 genuine small typed resources fit 8192B budget, all values/alignment
  verified and reclaimed. Invalid reserve, explicit eager and low-budget
  exact fallback tested; existing async lifecycle, staged reload, cancel,
  custom types/native mesh/texture/PCM/pack tests preserved.
- Standalone Werror Release 11/11 (baseline 11/11), full Werror96/96
  (18.09s), ASan/UBSan96/96 (24.13s) actual CLR/Jolt SDK. LSan not claimed.
- Five interleaved identical Release runs, two pinned Cloud CPU cores,
  10k genuinely requested/decoded/live resources per fixture, 4096 target;
  all values and nested pointers verified, all bytes reclaimed:
  - uint64: resident 41,388,890→508,890 B (-98.8%), median RSS 42,752→2,688KiB;
    30,000 malloc calls unchanged, median load28.402→31.985ms.
  - aligned nested custom: 41,388,890→5,478,890 B (-86.8%), RSS
    42,624→8,064KiB; malloc30,000→50,000, load29.976→28.362ms.
  - native 4x4 RGBA textures: 41,388,890→1,308,890 B (-96.8%), RSS
    42,752→3,456KiB; malloc30,000 unchanged, load29.012→31.188ms.
  - Explicit eager target reproduces baseline resident bytes/malloc count;
    tradeoff is more allocations for nested adaptive resources, and
    variable load times; no overall speed claim.
- Actual same Veinbash river map, same real actor order 1411 ticks,
  meshes9/draws9/triangles48556/renderer scratch1027736 identical.
  Actual AssetServer payload 1,566,237→905,544B (-42.2%), only 3 of
  614400 differing RGB pixels. Real SDL/Mesa GL3/3, all 11 skin RGBA
  identical; menu22/614400 and game44/1024000 differing RGB pixels.
  Actual9 timber delivered 27.70s, harvest/cargo/skin/fog/audio timing,
  cap60 retained, 121 draw starts min445.128ms software GL. Screenshot
  inspected; no art or owner GPU FPS claim. Dedicated 60 ticks 2405
  entities dropped0. Owner binary unchanged, no Windows/macOS/WAN test.
- Next: profile further AssetServer resource dependency/lifetime and
  custom schema loading; no broad release-readiness claim.
  [AssetServer guide](docs/assets.md), [validation](docs/validation.md).

### 27 декабря — V200: typed RPC authorization, exact reply and bounded rejection

- Найдена проблема: typed decode при malformed request отправлял coarse
  error один раз; если TX ring заполнен, входящий слот оставался pending
  до timeout без обработчика. Теперь общий rejection path с unknown
  methods утилизирует тот же bounded slot, повторяет error автоматически
  через poll, не позволяет отвечать/допускать отклонённый слот. Timeout,
  cancellation, disconnect используют прежний lifecycle. Нет новых wire
  status/version/payload/queue или per-call allocation.
- TypedMethod access — локальная immutable metadata, не поле wire.
  Host authorizer после exact signature/direction/schema decode получает
  peer generation и native request; nonzero access без callback, false,
  exception → local rpc_denied + coarse application_error. No value/raw
  payload exposure for rejected/malformed request or malformed response;
  callback reentry into registry/endpoint mutations is rejected. Trusted
  native callback is not a sandbox. Typed reply now requires exact live
  admitted (endpoint, peer generation, call, method). Raw RPC preserved.
- Veinbash protocol14 unchanged. Method descriptors separate pending
  admission vs assigned-seat access. Actual server gate checks exact
  generation/current valid assigned seat *before dispatch*. Credential
  verification, rate/ownership/fog/visibility/desynchronization and
  canonical MatchRuntime rules remain authoritative. Wrong-phase and
  invalid/congested peer denied/revoked; repeat authentication cannot
  change seat. No generic remote ECS mutation or WAN-security claim.
- Standalone Werror RPC 2/2 with TLS and 1/1 without. Real local TCP and
  authenticated TLS regression: no grant/wrong generation/request value/
  exception/no authorizer, guarded reentry, malformed bypass prevented,
  exact wrong method/endpoint/stale/raw-only reply refusal, invalid error
  response bytes not exposed. Separate real TX ring fixture 128 B full:
  reject returns backpressure, one retained slot, normal reply/admit
  refused, later polling sends exactly one error and releases both slots.
- Final Werror core 96/96 (17.88s), ASan/UBSan 96/96 (23.68s) with actual
  CLR and instrumented Jolt SDK (not LSan claim). Actual Veinbash transport
  16/16 (46.38s): authoritative local TCP, TLS trust rejection, four
  authenticated principal reconnect/restart, 8/16/32 seats, actual
  two-player 4096-row projection chunks, bounded recovery and dependency
  check. First isolated Cloud LuaJIT path was absent from CMake runtime
  dependency resolution; explicit Cloud-only RPATH fixed the check, no
  source bypass. 32-seat Cloud server peak RSS 32,500 KiB, authentication
  staged 88–138ms; local integration only, not public WAN/100k units.
- Matched standalone raw RPC benchmark V199/V200: Release Werror, pinned
  CPU0, 3 interleaved runs x256 RTT samples (32 warmup), median of p50s
  5.801→5.741µs, p95 6.121→6.201µs; p99 highly variable (candidate
  8.687/83.857/13.014µs). No material p50/p95 regression in this fixture
  and no latency improvement claim. Idle capacity4096 p50 median
  .283→.267µs. sizeof(Rpc)120 and MethodSchema32 unchanged;
  RpcEvent160 unchanged, TypedEvent184→192B (endpoint identity); slot
  layout unchanged and no extra per-call allocation. Host policy cost
  depends on actual authorized application logic.
- Actual SDL/Mesa GL 3/3, all 11 skin RGBA frames byte-identical to V199;
  menu0/614400 and game17/1024000 differing RGB pixels. Screenshot
  inspected; no art change/quality claim. Actual 9 timber / 27.70s,
  9 extraction events, 99 particles, cargo/fog/skin/audio timing pass,
  121 draw starts min478.841ms software GL, strict cap60 retained.
  Dedicated60 ticks 2405 entities, dropped0, transport-disabled smoke.
  Owner GPU, binaries, Win/macOS, public WAN not tested/changed.
- Next: AssetServer memory use for small custom resources and
  loader lifecycle/diagnostics; measure baseline/candidate resource
  allocation/lookup and native mesh/texture regressions before adoption.
  See [typed RPC](docs/rpc.md#typed-methods-and-host-authorization) and
  [validation](docs/validation.md).

### 27 декабря — V199: scoped Lua multi-component projection

- Реальный restricted Lua query над общим V3 kernel без новой Schema authority.
  Legacy V196 single projection остаётся. Scoped host binding copies explicit
  component presence grants + all/selected reflected property permissions,
  mandatory required scope tag/component, host-owned membership. Lua map
  {component=true or dense field list}, field(i,component,key), canonical
  selected-field decode via same Schema codec, exact signed/unsigned64.
  Denied filters/whole projection/unselected field/unknown scope no visitor;
  no raw pointers, write or nested query. Not an automatic network ACL.
- Adaptive scratch: metadata and max_columns/max_fields bounded by explicit
  host budget, wire cache sized to actual row and available scratch; actual
  batch shrinks when needed. Query cache is VM-owned, no per-row allocation.
  Drop old cache before larger allocation, errors leave no stale wire pointer;
  VM counts unreachable buffers until collection. Scope grant/field arrays
  copied, huge ungranted schema does not govern actual row allocation.
  Native work includes full custom domain validation width as well as selected
  encode bytes, before actual work, with protected callbacks/unlock intact.
- Scoped fixture: copied host grant arrays, missing required scope, denied
  filter/whole/field/read, malformed selection, adaptive exact metadata
  792B cap879B and 8→2 actual rows, 12 rows and exact sum, scope-only identity
  query excludes outsiders, actual Fixed ScriptSystem AssetServer callback,
  stale accessors/revoke, nested query, OOM, instruction budget, native work
  repeated reads, row-too-wide and wide ungranted 32KiB component. Legacy
  100-cycle bind/revoke+GC unchanged tracked memory. Final standalone
  Release Werror 8/8 without .NET and 9/9 with .NET; full Werror 96/96
  (17.83s), ASan/UBSan 96/96 (23.27s) with actual CLR. After intentional
  OOM the test explicitly collects garbage through a protected host task
  before retrying. Lock release is verified before GC; immediate recovery
  is not promised if the allocator is still exhausted.
- Real Lua 100k actual 2 components, rich score 8 fields + sparse mark, 2
  field accesses/row, full57→selected8 canonical bytes (−86%). Initial
  two repeats per mode, 3 warmups+12 measured per run: full p50 39.055/39.388ms,
  selected34.705/36.504ms, p95 full40.036/40.973 and selected40.732/43.339ms.
  10k full3.901/4.041ms, selected3.636/3.480ms. Exact every row count/sum.
  Base4848B for batch256, high-water buffer reused (full wire14592B,
  selected wire2048B), VM peak up to103860B includes cache and closures.
  Final repeat after cache fix: 100k full p50 43.347/40.547ms vs selected
  35.719/36.135ms (median 41.947→35.927ms, −14.4%); p95 full119.471/47.815,
  selected38.285/37.821. 10k full4.076/4.058 vs selected3.831/4.891ms;
  p95 varies under shared Cloud load. No speedup claim at 10k.
  These are serial Cloud Release reads, not 60Hz game simulation.
- Final actual SDL/Mesa GL3/3 (0.33s), 11 skin RGBA images identical to
  V198, menu25/614400 and game17/1024000 differing RGB pixels. Actual
  9 timber / 27.70 simulated seconds, extraction9 events/99 particles,
  121 draw starts cap60 PASS, dedicated60 ticks/2405 entities/0 dropped time
  (transport disabled). No owner build/GPU/binary or push; CLR binary not
  instrumented, LSan not claimed, Windows/macOS/WAN unverified.

### 27 декабря — V198: ECSDB multi-component / selected-field ABI V3

- Новый version=3 table расширяет V2 prefix, исходный descriptor/plugin ABI
  и точные размеры V1/V2 без изменений. Отдельная PROJECT capability
  требует READ+QUERY+PROJECT, поле ищется по стабильному key через READ:
  descriptor ordinal и canonical width. Native grant не является
  per-component ACL или sandbox. C11 static/DSO и реальный CLR 10.0.16.
- Один общий query kernel с существующим ECS read phase и Schema codec.
  Канонически отсортированные unique projection components, каждая required;
  fields NULL/0 = whole component, иначе sorted unique property ordinals.
  Row-major concatenated portable little-endian columns без native padding.
  Component-major read внутри native storage batch. Adaptive host-owned
  reusable columns/field ordinal buffers растут только на фактическую
  проекцию, V1/V2 и ungranted sessions ничего не аллоцируют для V3.
  No per-row allocation, copied input layout, borrowed native column
  pointers cleared before unlock across success/failure/stop.
- Shared Schema selected encoder: selected fields use the same scalar/text
  encoder as full rows, exact u64/i64/text/boolean, no unreflected data.
  Without native domain validator only selected primitive fields inspected;
  with validator full value validated first (no bypass of native invariants
  or unsafe validator assumptions). Invalid selected encoding leaves output
  unchanged; invalid undelivered batch is not a result.
- Tests: actual mixed archetype/sparse 3 columns incl zero-byte required tag,
  selected and full wire match canonical entity_read, nonreflected fields denied,
  exact UINT64_MAX/INT64_MIN, 70 required and projected zero-byte tags,
  invalid bounds/order/duplicate/unknown fields and buffer overlap/size,
  no stale caller input alias (visitor overwrites original descriptor arrays),
  V3 V2 prefix query, capability refusal/foreign owner, actual fixed schedule,
  early stop/visitor fail/lock recovery and reused entity generation,
  native unselected NaN accepted only by selected noncustom projection,
  selected invalid text/domain validator reject with no output mutation.
  Exact prior V197 C/C++ DSOs and managed DLL run on new host unchanged.
- Actual C11 mixed/dense 100k × 4 runs/mode × 30 measured scans + warmups;
  two components (rich 8 fields and mark u32) and required tag, same exact sum
  15,098,635 in each scan. Full73 -> selected8 portable bytes/row (−89.0%),
  capacity128 wire scratch 9,344 -> 1,024 B. Median of run p50s:
  dense 8.545 -> 3.821ms (−55.3%), mixed sparse 12.838 -> 7.616ms (−40.7%).
  p95 across four runs dense full9.244–10.347 / selected4.370–6.893ms,
  mixed13.328–16.005 / selected7.844–16.651ms (Cloud scheduling tails vary).
  ECS storage unchanged, isolated serial Release, not 100k RTS FPS.
- V2 intermediate mixed projected regression 2.992 -> 3.362ms observed;
  retained single-full/identity hot path inside shared traversal. Final
  dense per-entity 3.364 -> 3.282ms/projected 1.477 -> 1.496ms,
  mixed per-entity 4.095 -> 4.159ms/projected 2.992 -> 3.038ms.
  Differences ~±1.5–2.5% on variable Cloud, no claim of V2 optimization.
  V2 Lua single projection 100k batch256 actual 27.122ms p50, 28.966ms p95
  (V196 29–33ms p50); no whole-game claim. Managed V2 comparable workloads
  dense projected 1.337ms/mixed2.751ms, exact rows. New native/CLR V3 works;
  scoped/adaptive multi-column Lua remains next.
- Standalone Werror 8/8 without .NET and 9/9 with .NET; exact V197 DSO/CLR
  compatibility, actual C# projected multi-column query verified.
  Full Werror 96/96 (17.70s), ASan/UBSan 96/96 (23.43s) with actual CLR,
  Jolt SDK instrumented; CLR binary not instrumented. LSan not claimed.
  Actual native/managed demos 2/2; 1,000,000 ticks = exact ECS counter.
  Actual SDL/Mesa GL 3/3 (0.26s), 11 skin RGBA images identical to V196,
  menu 0/614,400 and game 25/1,024,000 RGB pixels differed. Actual
  9 timber / 27.70 simulated seconds, extraction 9 events/99 particles,
  121 draw starts cap60 PASS, dedicated 60 ticks/2,405 entities/0 dropped time
  (transport disabled). No owner build/GPU/binary or push; Win/macOS/WAN unverified.

### 27 декабря — V197: повторная проверка actual .NET runtime

- Восстановлен официальный SDK 10.0.405 / CoreCLR 10.0.16 для Linux x64,
  SHA-512 из Microsoft release metadata совпал с полным SDK tar.gz.
  Установка исключительно в изолированное Cloud workspace, без NuGet
  package sources или SDK на ПК владельца. Первый запуск в read-only HOME
  блокировал NuGet-Migrations; исправлено только окружение HOME/XDG/CLI_HOME,
  без изменения кода, отключения проверки или обхода sandbox.
- На неизменённом V196 коде: standalone ECSDB Release Werror 8/8, включая
  реальный CLR с C# V1/V2, обязательные компоненты, сохранение unreflected
  native поля, разные session IDs, исключения create/attach/tick, fault
  без replay, отказ неверным capabilities/descriptor/runtime/method/path,
  actual fixed scheduler, canonical projection, запрет mutation при query.
  Native C/C++ DSO и Lua query в той же сборке проверены. Actual demos 2/2,
  C# plugin 1,000,000 ticks = точный ECS counter 1,000,000.
- Реальный C# 100k, два archetype и требуемый sparse tag. Один u32
  reflected field; 4 повтора × 30 измеренных scans плюс warmup на каждый
  режим; all 49.6m row checks including warmup, exact sum 4,999,545.
  Медиана из четырёх p50: dense per-entity 4.204ms vs projected 1.275ms
  (−69.7%); mixed sparse 4.943ms vs 2.667ms (−46.0%).
  p95 across runs: dense 4.498–14.919 vs 1.353–1.566ms; mixed 5.202–5.626
  vs 2.884–3.966ms. ECS 4,001,924 bytes unchanged; stack batch scratch
  2,560 bytes. No synthetic game FPS or direct comparison with Lua's richer
  eight-field projection. Isolated Cloud single logical CPU Release.
- Full CPU Werror 95/95 (18.75s) with Bullet/Box2D/Jolt/actual CLR;
  ASan/UBSan 95/95 (24.18s) including host instrumentation and real managed
  test (SDK/CoreCLR itself is not instrumented), LSan not claimed due ptrace.
  No rendering code changed; previous V196 SDL/Mesa GL remains the baseline.
  No owner build, GPU, binaries or push; Windows/macOS/WAN remain unverified.

### 27 декабря — V196: LuaJIT ECSDB runtime query

- Read-only synchronous restricted VM binding over the existing V184 native
  query kernel, not a second registry/serialization. Authored schema keys
  in dense include/exclude filters, optional single required column,
  actual sparse/archetype traversal, canonical wire payload. Lua callback
  consumes bounded batches; exact generational u32 identity, reflected
  scalar/text/bool fields, i64/u64 exact decimal strings. C ABI V1/V2 unchanged.
- Single owner-thread closure with explicit public name, registry borrow and
  private ScriptRef revoker. Revocation invalidates every captured accessor,
  releases ref and removes only its own unchanged global; same-name rebind
  works; overwriting a script replacement is refused. No per-row native heap
  allocation or pointer exposure; VM allocator caps actual buffers and
  retained closures. Explicit scratch cap plus max admitted result rows.
- Native budget charges sparse Lua filter-table slots using live allocator
  bytes (including deleted entries), schema lookups/sorting, candidate scan
  even on no match, component lookup depth, per-row wire encode and field
  decode/lookup/copy. Protected trampoline catches Lua errors under exclusive
  ECS read lock; unlock precedes error rethrow, preserving SCRIPT_MEMORY and
  SCRIPT_BUDGET. No nested queries/writable ECS getters/structural changes
  through query. Earlier Lua-side effects are not rolled back.
- Actual fixed ScriptSystem via AssetServer callback and scheduler verified.
  Tests include mixed sparse/archetype/tag filters, all 8 reflected types,
  exact INT64_MIN/UINT64_MAX, absent unreflected field, entity generation reuse,
  invalid indices/keys/filters/projection, early stop/row cap, stale accessors
  between batches and across rebind, foreign revoke/trusted VM refusal,
  no partial global at reference exhaustion, OOM/infinite instruction loop/
  repeated field native-work limit, oversized deleted-slot table, nonmatching
  100k-world work budget, read lock released after every failure.
  After 100 repeat bind/revoke + real full Lua GC cycles allocator accounting
  stayed exactly 25,168 bytes, zero private references remained.
- Actual isolated GCC Release, one pinned logical Cloud CPU, 3 warmups + 20
  measured scans, 8-field schema encoded per row and requested value decoded/
  summed in Lua (exact row count/sum verified in every scan, 23 scans × N).
  Batch1/64/256 at 10k p50/p95 ms: 5.151/5.642, 3.088/4.263, 2.967/3.751.
  100k p50/p95 ms: 54.383/67.091, 29.561/38.088, 29.517/30.588.
  Scratch 301/4,648/17,896 bytes respectively; at 100k VM peak
  61,322/70,005/96,501 bytes including VM/code/closures, not world RSS.
  Reverse-order repeat 100k batch1/64/256 p50/p95ms: 51.506/61.258,
  31.365/71.611, 32.726/37.013 (Cloud scheduling tails vary); 10k repeat
  5.534/23.269, 2.874/3.078, 2.845/2.951. Batch 256 reduces median by
  45.7% / 36.5% vs one-row callbacks. This is a new API,
  not a baseline comparison against V195 or a 60Hz game performance claim.
  Multi-column, selected-field/adaptive buffers and explicit grant scopes open.
- Jolt 5.7.0 public solver contact impulse capability checked against pinned
  headers: listeners pre-solve, estimate not genuine, removal on sleep,
  duplicate CCD events; actual lambdas private. Keep unsupported, no fake
  contact values; see docs/physics-jolt.md.
- Final CPU Werror 94/94 (17.75s), ASan/UBSan 94/94 (22.95s), standalone
  ECSDB 7/7. Scoped LSan attempted, Cloud ptrace prevented it (exit 1),
  not a leak-free claim. Actual
  SDL/Mesa GL 3/3, all 11 typed skin RGBA images bit-identical to V195;
  menu/game respectively 20/614,400 and 9/1,024,000 RGB pixels differed.
  Actual 9 timber / 27.70 simulated seconds, extraction 9 events/99 particles,
  121 draw starts cap60 PASS; dedicated 60 ticks/2,405 entities/0 dropped time
  (transport disabled). Final game/server relink verified byte-identical to
  tested binaries. No owner GPU/binary or .NET/Windows/macOS/WAN claims.

### 27 декабря — V195: native full-shape Jolt linear cast CCD

- ABI15 with separate capability physics_ccd_linear_cast, explicit PhysicsConfig::linear_cast threshold/penetration fractions (0/0 means disabled), reflective sparse zero-byte physics.ccd_linear_cast3d tag. 21 physical IDs + four scene IDs, previous registration order intact. Legacy Bullet Ccd3D metre-valued swept-sphere proxy unchanged, old/new policies mutually exclusive, unsupported backend rejects authoring/config before mutation. Native Jolt MotionQuality::LinearCast uses actual primitive geometry, inner-radius threshold and min(native solver slop .02m, authored penetration fraction×radius), not a proxy or late pose clamp. Only dynamic solid box/sphere/Y capsule sources admitted initially; hull/compound source, static/kinematic/sensor source rejected, actual hull/compound/triangle targets supported by native cast. No rotational arc CCD claim.
- Common preflight validates both sparse policies/actual body/collider, reachable representable threshold and finite fraction; actual native BodyInterface::SetMotionQuality only on tag switch/add/recreation, pending native body supported; removing tag clears actual native quality, stale slots never retain mode. No duplicated numeric value or extra native per-body array; one-byte derived slot mode instead of bool. Core faults atomically if native high-energy result exceeds authored bounds, no ECS output or load consumption. Old ABI14 and incorrect capability tables refused; C ABI languages unchanged.
- Actual thin wall: discrete x=1.00000, CCD x=-.18000; same native BodyID in-place toggle, no repeated configure; shape replacement to capsule retains tag, recycled ID discrete. Off-axis small obstacle: actual inscribed sphere sweep misses, long box native cast at x=-.15500 produces genuine eccentric angular speed 121.24352rad/s; 100rad/s declared budget refuses and preserves ECS, same actual geometry/timestep with explicit 180rad/s budget commits. Threshold fraction .25/.75 x=-.18000/-.16000, zero/.25 penetration x=-.20000/-.18000. Actual relative-moving pair x=-.13000/.15000 with zero total momentum and no swap; joint collision disabled/enabled x=.99848/-.17999; high-bit bilateral filters, sensor target ignores, no fabricated swept sensor events. Native CCW triangle front/back x=-.13000/-1.00000; true actual kinematic compound gap passes and child blocks. Actual native zero-margin tetrahedron target stops x=-.13000, trajectory through true AABB gap passes. Unsupported hull/compound sources, static/kinematic/sensor, wrong policy/invalid ratios/threshold underflow and native failure tested; no fake contact manifold/impulse capability.
- Actual Lua/ECSDB same legacy 160-byte proxy entity, unchanged old encoding/signature, new signature rejects old bytes, explicit migration preserves old component and absence of native tag; Jolt refuses old proxy, Bullet refuses new tag. Native zero-size reflected tag actual canonical 364B ECSDB snapshot roundtrip in separate candidate world with different local entity IDs; restored actual simulation x=-.18000. World ratios external content compatibility input, no second serializer. Existing Bullet legacy CCD result x=-.20000 and 148/160 bytes identical V194.
- Actual highly ACTIVE stress fixture, not sleeping-heavy: reset each root outside measured fixed callback to y=.6m, sphere r=.4m, thin .1m slab, speed -90m/s; each tick tagged body stops (first y=.38000), untagged crosses entirely (first y=-.90222). Pinned Cloud Release, same world ratios .75/.25 and resources, 5 warmup. 10k 40 ticks, two processes/mode: control 15.045/19.503ms p50/p95, 50% 23.547/33.057ms, all CCD 31.633/35.675ms. All 400k outcomes/each process verified, native solver median 5.588/13.843/21.639ms; core2371944B all modes, RSS18796–18800 /19596–19600 /20188–20292KiB. 100k roots, 12 ticks, two counterbalanced runs/mode: control 187.425/366.353ms, all CCD 399.598/599.418ms; every run 1.2m actual correct outcomes, 2.4m actual stops across both CCD runs. Native solver p50 82.785/281.469ms, adapter/consumer 107.279/122.405ms; core23449448B same, ECS20811700/22012496B, RSS133416–133464 /149476–149480KiB. Earlier same geometry 100k control 216.269/334.696ms, all CCD 432.207/526.642ms; all outcomes also passed. Seven measured samples/100k process, tails noisy; includes actual per-tick pose sync/wake, external reset/verification excluded. Active 100k CCD far from 60Hz, don't attach to all RTS units. [Полная методика](docs/physics-jolt.md#actively-casting-bodies-measurements-v195).
- Standalone Jolt Werror9/9 (.29s), aggregate Werror93/93 (17.60s), official SDK ASan/UBSan93/93 (24.18s), scoped LSan exit1 Cloud ptrace (not leak-free claim), actual physical demos29/29 (3.23s); 7 invalid CLI combinations exit2.
- Actual SDL/Mesa GL (physics OFF, Cloud, не GPU владельца) 3/3 (1.91s), 11 skin RGBA идентичны V194; actual menu/game frames проверены, 1/614400 и 49/1024000 differing RGB pixels, art unchanged. 9 timber /27.70s, actual extraction9 contacts/99 particles, 121 draw starts min557.765ms cap60 PASS, dedicated60 ticks2405 dropped0 transport disabled; Cloud client/server SHA равны V194. No owner GPU/binary replacement, .NET rerun, Windows/macOS/WAN.
- Далее genuine native contact manifold/impulse only if SDK exposes real solver values, no EstimatedCollisionResponse; otherwise keep capability unsupported and proceed to bounded LuaJIT ECSDB read-only runtime query, all core modules. Editor deferred.

### 27 декабря — V194: native Jolt compound colliders

- Native StaticCompoundShape (immutable topology, в том числе dynamic root), actual box/sphere/Y capsule/zero-margin convex hull children. Existing ECS marker/Parent/Collider3D/local Transform and AssetServer typed key/revision — единая authoritative композиция, без дублирования gameplay/serialization. Один native body на root; реальные локальные rotation/translation, SDK single-child shortcut, COM offset/inertia в authored root. Никаких AABB proxy, fake children, nested/triangle children, positive outward hull margin.
- ABI14: optional prepare/add-prepared/discard native compound callbacks (bounded group token independent of body slot). Stage only changed roots after mesh preflight, before retiring any live body/joint. Refusal preserves old solver/ECS and one-shot loads. Existing Bullet add_compound unchanged; old ABI13 table and incomplete callback set rejected. C ABI языков/Schema/ECSDB formats unchanged.
- Jolt native mesh slot live/prepared refs share the actual asset hull among direct bodies and compound children. Pin existing key across last-live-root removal; old/new revision independent at full budget; release actual child refs after native body destruction, clear unused staging on any outcome. Optional bounded native compound cache: zero side-table allocations when disabled; pointer per configured body slot only when enabled, bounded group staging, actual per-root metadata and mesh slot indices. Identical immutable compound trees across distinct roots not deduplicated yet. Native half-float BVH span limit enforced conservatively before creation and actual decoded bounds verified afterwards. Existing sphere/triangle seam reducer stays limited to standalone solid sphere/mesh pairs.
- Regression: true gap, rotated capsule top y=.25000, actual support edit wakes sleeper, generation-safe orphan/reparent, actual joint survives shared mesh reload, direct/three child native pointer identical, pin last-existing native shape through replacement, stale/capacity/positive margin refusal, raw partial native mesh acquisition/cleanup, second staged refusal and native fault teardown. Actual compound sensor root only, no response, true sweep gap, multi-child volume returns root once. Native finite but half-float-unrepresentable child span rejects before old roots retire; queued impulse remains then repaired retry consumes once. Asymmetric analytic angular velocity 0.245580 rad/s equals native to six decimals, actual distal child rotates about authored root.
- Pinned serial Cloud actual Release comparison, 2 counterbalanced processes/mode 10k roots/20k children, 20 warmup ticks, actual all-body settling. Two boxes 180 ticks Bullet p50/p95 75.644/105.853ms versus Jolt 4.304/31.600ms, RSS70972–71076 vs37764–37824KiB. Two zero-margin shared hull children, 600 ticks p50/p95 Bullet 10.242/112.869 vs Jolt 4.964/24.584ms, RSS77080–77088 vs42968–42996KiB, exactly one native hull for 20k references; all actual child supports verified. Native sleep/manifold policies differ; box centre .40000/.38000m both within original .05m support tolerance.
- 100k Jolt roots/200k real box children, 180 fixed ticks: both runs pass original settling/speed checks, p50/p95 median 47.881/304.535ms, cold 343.760–717.966ms, 100000 native prepares 80.027–254.692ms, core56746808B, ECS63212952B, RSS320260–320332KiB. Native solver p50 ~10µs resting, adapter/consumer p50 44.981–46.677ms dominates. Not 60Hz, not full-game FPS; no claim that 100k units need rigid bodies. [Полная методика и ограничения](docs/physics-jolt.md#native-compound-measurements-v194).
- Standalone Jolt Release Werror 8/8 (0.42s); aggregate Werror 92/92 (17.90s), ASan/UBSan 92/92 (25.07s), official Jolt SDK instrumented; scoped LSan exit1 (Cloud ptrace), not leak-free claim; actual physical demos 25/25 (3.50s).
- Actual SDL/Mesa GL (physics OFF, Cloud, не GPU владельца) 3/3 (1.80s), 11 skin RGBA идентичны V193. Реальные menu/game frames проверены: 6/614400 и 24/1024000 differing RGB pixels, art unchanged. 9 timber / 27.70s, actual cargo/skin/fog, 9 contacts/99 particles, 121 draw starts min541.944ms cap60 PASS, dedicated60 ticks/2405 entities/dropped0 transport disabled; Cloud client/server SHA равны V193. No owner GPU/binary replacement, .NET rerun, Windows/macOS/WAN.
- Далее реальный Jolt CCD: не подменять Bullet swept-sphere авторскую семантику линейным cast без явного policy; genuine native contacts only, then bounded Lua ECSDB and advanced modules. Adapter 100k требует профилирования stable topology, не скрывать активную нагрузку. Editor отложен.

### 27 декабря 01:17 — V193: устранение ghost contact сферы на стыках mesh

- Реальный источник дефекта: отдельная нативная Jolt 5.7.0 симуляция (без ECS/asset pipeline/других тел) с тем же full grid 638m/131072 triangles, sphere r=.4m в (-92.25,4,-69.75), 180 ticks: дрейф 0.166494772m, совпадает с worst-case 100k V192. Native listener на tick51 увидел face axis (0,-1,0) depth -0.0078392m и near-face edge axis (0.00985756,-0.999903,0.00985756) depth -0.00787887m. Native manifold усреднил нормаль в (-0.0049289,0.999976,-0.0049289) floor→sphere; из чисто вертикального падения появилась скорость X/Z -0.05515876 m/s. Default active-edge без enhanced (0.772473m) и zero movement hint (1.096595m: вертикальная нормаль, но лишние off-axis points) отвергнуты. Не изменять depth/normal или искусственно гасить скорость.
- `modules/physics/src/jolt_sphere_mesh.cpp`: только simulation solid sphere vs static Mesh при explicit front-face triangle world, штатный SDK enhanced collector остаётся. Native candidate является face witness лишь если проекция центра реально внутри decoded triangle, native axis и point согласованы в пределах FP roundoff (16 float eps). Избыточный контакт отбрасывается только на *точной* той же ориентированной плоскости (double проверки), с тем же native material и не более глубоким native penetration за пределами roundoff. Выбранный contact остаётся реальным, points/normal/depth/subshape IDs/faces не подменяются. Bounded stack 8 native candidates; overflow/внешний context passthrough всех native hits в исходном порядке. Без per-body storage, новых heap alloc, скрытых настроек, ABI и ECSDB изменений. Другие shapes/sensors/queries и worlds без mesh используют SDK как раньше.
- Реальные тесты: один mesh содержит floor и wall, оба actual solver contacts в одном tick, sphere x=.60000/y=.40000; открытый edge без witness оставляет наклонный контакт и движение x=.16992/y=.33983; две близкие, но различающиеся плоскости (`Distinct shallow planes`) сохраняют обе native contact rows; 32 native candidates в dense geometry проходят overflow побитово по geometry/IDs/order, без обрезания. U-gap, slope, reload/sleep, ray/sweep/volume, sensor, joint/mesh lifetime не изменились. Native contact listener только в тестах, public solver manifold/impulse capability ещё нет.
- Example: `--grid-reference-bodies 100000 --grid-first-body 35601 --bodies 1 --triangle-grid 256` воспроизводит исходную геометрию/координаты без остальных тел. Исходный backend (только новый callback выключен при том же build) fail с drift .001543m, исправленный 0.000000m. Пять невалидных CLI комбинаций отвергнуты exit2.
- A/B Release pinned Cloud CPU, 2 counterbalanced processes/mode 10k dynamic bodies, 180 ticks/20 warmup, одна сетка 131072 triangles/66049 vertices, core 2452121B, source3951257B. Старый p50/p95 1.613/11.171ms, новый 1.576/9.925ms; исходный drift .945mm, новый 0.000000m. 100k baseline повторно fail .166495m; 2 полных candidate runs с original settling/speed/1mm criteria проходят с drift 0.000000m: median p50/p95 20.537/167.814ms, cold353.393ms, one native prepare139.799ms, core24249625B, RSS175516–175576KiB. Не выдавать за ready 100k RTS или 60Hz, active-frame p95 остаётся высоким; dense overflow/non-sphere/недоказанная копланарность сохраняют native policy, универсальной гарантии ghost-free всех mesh нет.
- Проверки: standalone Jolt Release Werror 7/7, aggregate Werror 91/91, ASan/UBSan 91/91 официальный SDK instrumented; LSan отдельно недоступен в Cloud ptrace. 19/19 физических демо, 3/3 реальный SDL/Mesa GL (physics OFF, Cloud, не GPU владельца); 11 skin RGBA идентичны V192, menu20/614400 и full8/1024000 differing RGB pixels, фактические кадры проверены. Cloud client/server SHA равны V192; 9 timber / 27.70s, 9 contacts/99 particles, 121 draw starts min554.185ms cap60 PASS, dedicated60 ticks/2405 entities/dropped0 transport disabled. Бинарник владельца/GPU не затрагивались. Windows/macOS/WAN/.NET runtime не перепроверялись.
- Далее native Jolt compound collider (реальные primitive/convex children, shared asset geometry + authored root COM, transactional lifecycle), CCD, genuine native contacts, ECSDB Lua runtime query. Editor после стабилизации ядра.

### 27 декабря 00:51 — V192: Jolt static CCW triangle assets

- Проблема: V191 умел лишь native convex hull; Jolt mesh simulation односторонняя и не эквивалентна legacy Bullet two-sided triangle. ABI13 добавляет явно авторский `TriangleSurface3D::front_faces` и capability `physics_triangle_front_faces` (только static, zero outward margin); default two_sided сохраняет существующую Bullet семантику. Неподдерживаемые face policy/margin/edge-weld параметры отклоняются до native mutation. C ABI языков/сохраняемых ECSDB полей не меняется.
- Общий AssetServer typed MeshData/schema, exact revision/key, shared shape slots, prepare/discard lifecycle V191. `jolt_triangle.cpp`: exact position remap по одинаковым координатам без tolerance-weld, no reverse/fake triangles, SDK-owned compressed BVH (21 bits per axis). Shared triangle geometry validator проверяет authored и native decoded minimum altitude/float normal, консервативная граница ошибки гарантирует ориентацию winding; нативная компрессия с неустойчивой шириной отклоняется вместо silent Sanitize. Действительное число треугольников проверяется после декодирования; scratch released before native bodies, один ресурс на distinct key. Jolt raw front-ray, primitive box/sphere/capsule sweep/volume и sensor intersections согласованы по CCW.
- `jolt_wake.cpp`: на изменение геометрии/удаление установленных тел проверяются old/new AABB с native speculative band; пробуждение только sleeping dynamic solid, bilateral mask + linked-pair. Нет full-world scans, initial population/per-tick wake либо фальшивого импульса. Velocity-only writes не обновляют broadphase; sleeping dynamic без начальной скорости после teleport действительно активируется. Реальный native sleeper проверен до reload, сфера падает на новую опору; mixed convex/triangle на одном ассете используют разные native slots, joint lifecycle/revision/generation сохранены.
- Реальные тесты выявили ghost contacts даже на 512 coplanar triangles: 180 ticks остаточная скорость 0.20415 m/s, 600/1000 ticks боковой дрейф 0.754536m. Штатный SDK enhanced internal edge removal включён только для solid triangle mesh, не для обычных primitive/hull/sensor pairs. Исходный тест 180 ticks проходит с 0.000060m drift, без ослабления допусков. Отключение native manifold reduction на mesh в отдельной пробе ухудшило 100k drift (0.181604m); вариант отброшен.
- Тест 10k dynamic spheres + actual 131072-triangle grid (66049 source positions, 3951257 resident asset bytes, core 2452121B). Два контрбалансированных процесса, Release pinned Cloud CPU, 180 fixed ticks, 20 warmup. Jolt 1.735/13.715ms p50/p95 vs Bullet 48.324/61.733ms, cold 162.025 vs 443.629ms; Jolt one prepare 147.286ms, peak RSS 40872–40952 vs 49848–49864KiB, все тела прошли original support/speed/drift, drift 0.945mm vs 0. Это изолированное settled-heavy измерение, не игровой FPS. **100k тест не пройден:** 0.166495m drift вместо <=1mm, body 35602 origin(-92.25,-69.75), final(-92.367424,-69.868034). Не заявлять стабилизацию 100k нативных rigid bodies. Следующий шаг: минимальный repro шва/вершины и native/terrain chunk policy, затем compound/CCD и остальное ядро.
- Проверки: standalone Jolt Release Werror 6/6, aggregate Werror 90/90 и ASan/UBSan 90/90 (официальный SDK instrumented; LSan отдельно не гарантирован из-за Cloud ptrace), сравнение native examples 18/18. Реальные SDL/Mesa GL (physics OFF, Cloud, не GPU владельца) 3/3; 11 skin RGBA идентичны V191, 5/614400 и 17/1024000 RGB pixels differ in real menu/game smoke, reviewed frames. Клиент/сервер Cloud SHA неизменны V191, 9 timber / 27.70s, 9 extraction contacts/99 particles, 121 draw starts cap60 PASS, dedicated 60 ticks/2405 entities/dropped0, transport disabled. Без owner build/GPU/бинарника; Windows/macOS/WAN/.NET runtime не перепроверялись.

### 26 декабря 21:11 — V185: native work budget для LuaJIT

- Проблема: instruction hook считает Lua bytecode, но не реальную работу зарегистрированного C/C++ callback. Добавлено явное `ScriptLimits::native_work_per_call` (uint64_t, ноль запрещает положительный charge), `script_native_work_limit` и `script_charge_native_work`. Native API обязан учитывать работу **до** её выполнения и немедленно прекращать операцию при отказе. Одно состояние ошибки бюджета для instruction/native, один счётчик остатка на VM; checked subtraction вместо суммирования, без динамических аллокаций на charge и без памяти на сущность. Общая проверка active owner VM/allocator/lifetime переиспользуется capture_ref; произвольный native code не становится sandbox или таймером CPU.
- Сброс ровно на внешнем protected host call; вложенный lua_pcall не сбрасывает latch. После превышения запрещён даже последующий charge(0); внешняя функция возвращает SCRIPT_BUDGET с причиной, не вызывает ScriptResults при уже исчерпанном бюджете. Старые незарегистрированные в метеринге операции не изменены; C++ host с новым ScriptLimits пересобирается, C ABI v1/v2 plugin table и сетевой формат неизменны. Native work бюджет пока инфраструктура для runtime Lua ECSDB reader, **не** готовый query, не защита от любых существующих C/стандартных Lua операций.
- Regression: 0/UINT64_MAX exact and one-over, cumulative charges, null/foreign allocator, caught nested errors in both policies, trusted Lua pcall cannot publish success, rejected callback asset load cannot retain a reference, batch stops at first failure and next invocation resets, actual ScriptSystem/AssetServer fixed schedule + runtime reload rejects 5+4 against limit 8 before mutation; next valid reload executes, same pinned asset handle. Existing allocation stability and instruction hook tests pass. Debug Werror CPU 84/84 (17.05s) + ASan/UBSan 84/84 (22.47s); standalone script Release Werror 3/3 (0.02s); procedural_style and module_boundaries pass. Exact old V183 C11 V2 DSO loaded on current engine; C++ guard/V1 negotiation pass. LSan not claimed due Cloud ptrace; actual .NET SDK not available after reset, prior managed validation V183 unchanged but not rerun here.
- Pinned Release A/B old exact V184 script sources (V183 baseline files SHA identical) vs final candidate, 8 processes per version counterbalanced, 100000 callbacks/10000 warmup each, checksum exact. Median / nearest-rank p95 of per-run average ns/callback: restricted 367.05/419.3 -> 369.35/387.0; trusted JIT 147.35/171.9 -> 185.75/262.1 (observed microbenchmark regression, ~38ns median; noisy run distribution, no claimed optimization). Tracked Lua peak range 27078–27102 bytes restricted, 38854 trusted in both; no growth in tracked Lua payload. Earlier trial avoided redundant owner/allocator lookup in ScriptResults path and consolidated budget flags; further native query performance measured only with actual bounded adapter, not simulated FPS.
- Actual SDL/Mesa software GL 3/3 (0.34s); 11 skin RGBA images byte-identical to V184. Real game menu 0/614400 and full frame 25/1024000 differing RGB vs V184; screenshot inspected, graphical quality still not final. 9 units timber delivered in 27.70s, 9 contacts/99 particles, actual skin/fog/LOD/audio timing pass, 121 starts min565.901ms on software GL, cap60 preserved. Dedicated60 ticks 2405 entities/dropped0, transport disabled. No owner GPU, .NET rerun, WAN or Win/macOS validation; owner binary unchanged. Continue actual restricted LuaJIT reader over V184 query kernel with V185 per-call work cap, protected nested visitor and error propagation after unlocking, schema canonical types, bounded scratch and revocation.


### 26 декабря 21:25 — обновление документации

По запросу владельца: краткая активная документация вместо накопленного
исторического журнала, единый индекс всех 25 модулей, актуальные команды
сборки и границы поддержки. История сохранена в Git, исходные архитектурные
правила и отчёты аудита не изменены. Следом — отдельный opt-in Jolt backend.

- Корневой и игровой roadmap/progress: 2843 → 194 строки суммарно до этой записи;
  полный прежний текст доступен через `git show 9280afa:<path>`, без потери истории.
- Новый индекс всех 25 модулей, отдельные build/architecture/history guides,
  актуальные LuaJIT budget/ECS read phase, protocol14 и навигация по длинным
  техническим руководствам. Старые API-примеры и подробные измерения сохранены.
- Найдено 8 реальных CPU-тестов, пропущенных устаревшим фильтром CMakePresets
  (atlas/rig sources, ECSDB asset/query, level asset, physics asset, Lua budget).
  Включены именно эти тесты; графические/device тесты не добавлены. Проверено
  чтение всех CMake presets и статическое соответствие имён CTest по CMake.
- Проверены 80 Markdown-файлов, 324 относительные ссылки и якоря, 0 ошибок;
  `git diff --check` чист. Это документационная итерация: runtime не менялся,
  повторная компиляция/CTest на ПК владельца не выполнялись, бинарники прежние.

### 26 декабря 21:55 — V186: optional Jolt Physics 3D

- Подключён реальный Jolt 5.7.0 (MIT, официальный immutable release commit
  cf16769bb0ede9c45d57d06068ff0689e9702f5c). Новый независимый opt-in
  `VEINGINE_PHYSICS_JOLT`, внешний `Jolt::Jolt` package, без автоскачивания
  или нового default dependency. Bullet и Box2D не заменены. Public Jolt
  headers не протекают в API, одна native callback bridge для layer mask;
  процедурное ECS ядро и authoritative slot mapping общие.
- Backend3D ABI 11 расширяет конфигурацию явными solver resource budgets
  (pair/contact capacity, reusable scratch; SDK malloc fallback при исчерпании,
  не жёсткий RSS cap). Старые ABI10 таблицы отклоняются; Bullet feature mask
  прежний, C ABI скриптов не менялся. Native SDK требует OBJECT_LAYER_BITS64.
  Сохранены все 32-bit group/mask включая Jolt invalid-sentinel combination.
  Реальные box/sphere/capsule, gravity, static/dynamic/kinematic, mass/damping,
  closest ray, силы/torque/impulse/angular impulse, replacement, ECS generation
  reuse и независимые native worlds/lifetime; один поток на этом этапе.
- Native Jolt contact pair/constraint capacity overflow (SDK error flags 0x7)
  проверен на 32 overlapping dynamic spheres: мир faulted, ECS без частичной
  публикации, последующий шаг отклонён, cleanup работает. Jolt 5.7.0 debug
  assert на документированном Update error-status обработан только в
  синхронном вызове Update; прочие asserts сохраняют breakpoint. Trace/Assert
  handlers восстанавливаются при уничтожении последнего мира. Незаявленные
  capabilities (events/manifolds, sensors, sweeps/volumes, CCD, constraints,
  mesh/compound) отклоняются общим core; не заменять геометрию фиктивными прокси.
- Werror aggregate Bullet + Box2D + Jolt 85/85 (17.20s); ASan/UBSan 85/85
  (21.23s), отдельный SDK Jolt также собран и инструментирован ASan/UBSan
  (проверены sanitizer symbols); LSan Cloud отключён по известному ограничению.
  Standalone Jolt-only 1/1, сравнительный реальный ECS schedule/loop demo 2/2.
  Jolt native SDK GCC14 soft-body array-bounds warning оставлен видимым,
  только external SDK `-Wno-error=array-bounds`; собственный код Werror,
  procedural/style/module boundary checks прошли. Soft-body не вызывается.
- Контроль одинаковой ECS сцены, serial pinned Cloud, 180 fixed ticks,
  первые 20 исключены, все фактические тела завершили движение в допуске.
  1k/10k: 4 counterbalanced процесса каждого варианта, медианы p50/p95
  Bullet → Jolt: 1k 1.787/2.214 → 0.162/0.933ms; 10k
  21.406/31.259 → 1.775/11.408ms. 100k actual dynamic + floor, один
  процесс каждого: 252.650/312.744 → 23.762/210.367ms; peak RSS
  314848 → 163460 KiB; core storage 23449384B одинаково. Jolt budgets
  400000 candidate pairs, 200000 contacts, scratch 65536 KiB, native
  step p50 10.50us vs Bullet237859.97us, adapter/consumer p50 Jolt20.95ms.
  Большая часть p50 — settled/sleeping фаза, разные contact/sleep policies;
  это не fully active 100k и не FPS Veinbash. 100k p50/p95 не укладываются
  в 60Hz. Оптимизировать core adapter и проверить mixed active/parallel.
- Реальный SDL/Mesa GL 3/3 (0.47s), 11 skin RGBA exact V185; фактический
  client/dedicated без physics зависимостей (Cloud binary SHA прежние).
  Menu 0/614400 и full58/1024000 differing RGB по V185, кадр просмотрен:
  графика не изменялась. 9 timber/27.70s, реальные 9 contacts/99 particles,
  121 starts min622.793ms software GL cap60. Dedicated60 ticks2405
  entities/dropped0, transport disabled. No owner GPU, .NET rerun,
  Win/macOS/WAN. Бинарник владельца прежний.
- Документы обновлены после предыдущего большого docs-коммита 218449e:
  [Jolt guide](docs/physics-jolt.md), ABI11, build/presets, статус/ограничения,
  фактические измерения. Следом продолжить настоящие Jolt native queries /
  sensors и оптимизацию; затем остальные capabilities и bounded Lua reader.


### 26 декабря 22:10 — V187: Jolt primitive sweeps и volumes

- Native `CastShape` реальной сферы, Y capsule, ориентированного бокса;
  fixed orientation, ближайшая fraction, точка на цели, наружная нормаль,
  initial overlap при движении наружу. Общий core проверяет quaternion,
  bounds, finite, generation, точное исключение body и bilateral masks.
  Native query shape на стеке (embedded SDK refcount), одна геометрия
  создания body/query; разделены jolt.cpp, jolt_internal.hpp, jolt_queries.cpp.
- Fixed-pose volume: native broadphase перечисляет roots, native narrowphase
  решает неоднозначные/граничные случаи. Строгое внутреннее свидетельство
  (центр настоящего примитива внутри другого, с консервативным округлением)
  исключает вычисление penetration depth, когда нужен Boolean. Вынесена
  общая математика с Bullet в interior_witness.hpp; никаких AABB-proxy hits.
  Bounded core scratch, отсутствие пер-query heap для shape/collector,
  ранний stop при capacity, sorted generational roots, atomic stale/error.
  ABI11 без изменения, unsupported sensors/CCD/contacts/mesh/joints сохраняются.
- Actual query regression: sphere TOI .45000, curved edge .46233, oriented
  box .41667/.46667, capsule .45000/.38333; exact boundary, masks, ignore,
  capacity retry, stale ID and same-index reuse; repeated reads unchanged
  native trajectory across independent worlds, committed moving targets.
  Native differential 5000 mixed + 5000 boundary queries across 64 actual
  bodies, 1563 nonempty/3437 empty, 2792 mixed + 1510 boundary roots, 0
  mismatches. Early abort and unique roots verified. Bullet differential
  unchanged.
- Identical Release demo 10k dynamic spheres + floor, 180 ticks then 10k
  sweeps, 10k local and 8 broad volumes; 2 processes per variant, pinned
  Cloud CPU. Baseline native full narrowphase → strict witness:
  local p50/p95 31.31/52.90 → .39/.58µs, broad 21.12/57.39 → 1.15/1.71ms,
  sweep 1.61/1.97 → 1.59/1.87µs. Broad run timing noisy; no general speed
  claim outside this actual workload. All roots and impact geometry checked,
  core storage unchanged. Broad result sorting is shared, no duplicate
  per-body query table.
- 100k actual dynamic + floor, one process, 180 ticks, 100000 sweep and
  local probes each + 8 broad volumes of 100000 roots each: all verified.
  p50/p95 sweep1.90/2.34µs, local .51/.79µs, broad28.24/35.62ms; core
  24649384B (+1200000B explicit query result scratch). Fixed step
  25.47/201.52ms, solver9.97µs median vs adapter/consumer21.48ms median.
  Settled-heavy case, not full active 100k / 60Hz / Veinbash FPS.
- Final Werror CPU 86/86 (17.39s), ASan/UBSan 86/86 (23.91s), SDK Jolt
  также инструментирован, LSan not verified. Standalone Jolt 2/2 (0.21s),
  comparative actual demo 3/3 (0.16s). Procedural/style/module-boundaries
  passed. Actual SDL/Mesa GL 3/3 (0.45s), 11 skin RGBA exact V186,
  client/dedicated hashes exact V186 (physics OFF). Menu 0/614400 and
  full49/1024000 differing RGB pixels; screenshot viewed, no art change.
  Actual 9 timber/27.70s, 9 contacts/99 particles, 121 starts min539.980ms
  software GL cap60. Dedicated60 ticks2405 entities/dropped0, transport
  disabled. No owner GPU, .NET rerun, Win/macOS/WAN; stable owner binary
  unchanged. Next native sensor/overlap lifecycle, real contacts only
  once impulse semantics established; later other Jolt capabilities and Lua.


### 26 декабря 22:42 — V188: Jolt native sensors / overlap lifecycle

- Native `BodyCreationSettings::mIsSensor` для реальных box/sphere/capsule:
  нет физической response constraint, динамические тела сохраняют скорость.
  После интеграции native broadphase + реальная Boolean narrowphase из V187;
  не использовать callback до solver как финальный contact. Общая политика
  3D: хотя бы одно dynamic; sleeping dynamic учитывается, static/kinematic-only
  не создают пары, mutual full 32-bit masks, sensor/sensor ровно одна пара.
  Дискретный проход целиком между шагами не создаёт выдуманных events.
- Dense native sensor slots растут с реальным числом sensors (4B/slot
  capacity), one-based index в старшем слове native Body user data,
  root slot в младшем. Swap removal O(1), exact native ID + ECS generation.
  Нет выделяемого sensor массива в мирах без sensors; high-water capacity
  переиспользуется. Shared `SensorRayMode` для ray/sweep/volume, ignore
  сохраняется. Raw query без истории, optional max_overlap_pairs,
  canonical Begin/Persist/End и атомарная публикация в существующем core.
  ABI11 без изменения, unsupported physical manifold/impulse, CCD,
  constraints, mesh/compound не объявлены.
- Regression: первое реальное x=-.55, два Persist, End при x=.95,
  30m/s без response. Два moving bodies сохраняют ±36m/s. Граница,
  separated sphere AABB, mask edit, native query modes, sensor/sensor
  dedup, native slot swap, generation reuse, stale, kinematic sensor into
  sleeping body, toggling solid, discrete skip, history capacity сохраняет
  ECS pose/velocity/load. Dense oracle обнаружил некорректный прямой fixture
  c nonzero kinematic velocity (core уже запрещает); исправлен fixture и
  Jolt native initialization только для dynamic, как Bullet.
- Independent native exhaustive narrowphase: 10k solid + 10k mixed
  sensor-selector volume queries, 2820/1636 solid and 1690/7263 mixed/
  boundary roots, zero mismatches; 15 actual sensor pairs verified
  independently, no duplicate. Standalone Jolt 3/3 (0.17s);
  aggregate Werror 87/87 (19.84s), ASan/UBSan 87/87 (24.33s) with instrumented
  official SDK, LSan not verified; actual demo 5/5 (0.37s).
- Serial pinned Release Cloud, 10k real dynamic spheres + floor, 180 ticks:
  same new Jolt binary, two runs with 0 vs 10k real trigger spheres.
  Fixed-step median of run p50/p95: 1.881/13.543ms vs 9.766/29.692ms.
  Native solver median 3.55 vs 6.45µs (settled-heavy), adapter/consumer
  median 1.631 vs 8.844ms. Core 2371880 vs 5234080B, peak RSS range
  22988–23012 vs 35492–35496 KiB. Dense native index 65536B capacity
  for 10000 sensors (outside core stats). Both sensor runs exact 10000 Begin,
  1330006 Persist, 0 End, 10000 final verified overlaps. More work, not
  a baseline speedup, cannot claim 60Hz p95 or whole-game FPS.
- 100k dynamic spheres + floor + 1000 real sensors, 180 ticks, same Release
  serial pinned Cloud fixture, one process/backend. Both exactly 1000 Begin,
  133006 Persist, 0 End, 1000 verified final overlap IDs. Jolt p50/p95
  27.124/225.022ms vs Bullet287.519/351.209ms; core23717632B equal,
  peak RSS166304 vs318148KiB. Native Jolt sensor index 4096B capacity,
  solver10.12µs vs266.68ms median, adapter/consumer23.20 vs20.67ms median.
  Settled-heavy; no active 100k or 60Hz claim, adapter remains bottleneck.
- Cloud окружение восстановлено из проверенных source/deps архивов, обе
  Jolt 5.7.0 SDK сборки пересобраны; sanitizer symbols проверены. Actual
  SDL/Mesa GL 3/3 (0.33s), 11 skin RGBA exact V187, menu 0/614400 и full
  49/1024000 differing RGB pixels; screenshot viewed, no art change.
  9 timber/27.70s, 9 contacts/99 particles, 121 starts min588.279ms software
  GL cap60. Dedicated60 ticks2405 entities/dropped0, transport disabled.
  Fresh Release physics-OFF build; binary hashes differ from previous
  Cloud build (no claim of bit reproducibility); owner binary unchanged.
  No owner GPU, .NET rerun, Win/macOS/WAN. Public Jolt solver contact
  impulses remain unsupported: pre-solver callback cannot expose actual
  post-solver impulse; don't fabricate. Next real constraints/CCD policy
  or a proven native post-solver API, adapter scale profiling, Lua query.

### 26 декабря 23:25 — V189: native Jolt point/fixed constraints

- Реальные Jolt PointConstraint/FixedConstraint с локальными anchor/frame;
  ECS joint lifecycle, native generation, orphan/rebind, замена тела,
  коммутативная linked-collision policy, отдельная от 32-bit layer masks.
  Sparse exact hash исключённых пар, refcount для нескольких joints одной
  пары, выделение только при первом исключении. При изменении политики
  native contact cache очищается, dynamic endpoints просыпаются. Sensors
  соблюдают тот же linked policy. ABI11 неизменён. Public solver manifold
  and impulse, CCD, asset mesh/compound пока unsupported.
- Native joint manager получает batch; pending add/cancel до шага,
  проверка всех rows до native mutation, освобождение refs до bodies.
  Вне core stats: 24B slot и 8B pending pointer на capacity, таблица
  исключений по documented max_constraints только при необходимости.
- Общие Bullet/Jolt fixtures без копии логики, real anchor corrections
  point 0.27mm/fixed 0.006mm; native collision-enabled и disabled contacts,
  refcounts, 16 independent pairs, swap deletion, sensor policy, cancellation
  до установки, rollback, quaternion frames, orphan/reuse. Standalone
  Jolt 4/4 (0.16s), aggregate Werror 88/88 (17.48s), ASan/UBSan 88/88
  (23.16s), actual Jolt/Bullet demos 9/9 (0.43s). Official Jolt SDK itself
  instrumented; LSan not verified.
- Actual SDL/Mesa GL (physics OFF) 3/3; 11 skin RGBA identical V188,
  menu 25/614400 and full frame 51/1024000 differing RGB. Screenshot
  inspected; no art change. 9 timber/27.70s, 9 contacts/99 particles,
  121 starts min568.995ms software GL, cap60. Dedicated60 ticks2405
  entities/dropped0, transport disabled. No owner GPU, .NET rerun,
  Win/macOS/WAN; no owner binary replacement.
- Изолированный Release Cloud benchmark, 10k dynamic bodies + 10k joints,
  180 ticks: batched Jolt point p50/p95 2.104/7.857ms, fixed
  2.040/8.602ms; Bullet single-batch 10.156/11.584ms и 21.958/28.734ms.
  При 100k joints (по одному прогону на тип) point 32.032/115.944ms,
  fixed 30.334/124.160ms, all anchors exact, core 36249432B,
  RSS185328/207216KiB. Batch removes repeated native exact-size reserves,
  но холодный первый tick остался ~62.6/57.1s (до batch 62.2/61.0s).
  Это не подтверждённое ускорение загрузки; next profile actual native
  body insertion, sync and first solver update separately. Нет 60Hz на
  100k rigid bodies, нет вывода о FPS игры.
  [Полная методика](docs/physics-jolt.md#native-constraint-measurements-v189).

### 26 декабря 23:53 — V190: Jolt cold startup, batched broadphase

- Phase instrumentation, 100k point: native first Update 60.887s;
  core preflight 39.6ms, body sync 98.1ms, joint sync 65.5ms, native
  joint flush 3.2ms. SDK diagnostic full broadphase rebuild confirmed
  cause. Native body creation itself was not the bottleneck.
- Actual staged Jolt BodyIDs, one AddBodiesPrepare/Finalize for new geometry,
  explicit original dynamic activation order (SDK mutates the insertion array).
  Two lazily grown 4B/ID scratch arrays, 800008B at 100001 capacity each;
  no array in empty world, no activation list for static-only worlds.
  No ABI change, no extra ECS state. Read/write before native insertion,
  all query modes/load/joints/step flush before observing geometry;
  pending removal, generation reuse and fault destruction preserve identity.
- Rejected separate-batch activation variant: 100k p95 154.310/179.423ms.
  Final order-preserving implementation: repeated same Release/SDK/fixture
  100k point/fixed cold 58.551/61.703s → 0.339/0.334s (172.8×/184.5×),
  steady p50 32.752/31.715 →31.035/29.180ms, p95 122.908/119.889 →
  112.643/115.994ms. 10k cold 610.734/610.028 →25.615/25.646ms,
  p95 7.470/8.929→8.391/9.805ms (small regression, not hidden).
  All anchors exact, core unchanged, peak RSS measured separately.
  Settled-heavy isolated native solver, not 100k gameplay or 60Hz claim.
- Separate 100k diagnostic physics-world destruction point
  31.023→32.401ms;
  dynamic +1000 sensor case cold 61011.834→156.305ms,
  destruction 38.530→32.286ms,
  exact 1000 Begin/133006 Persist/0 End and final root IDs both.
  [Методика и ограничения](docs/physics-jolt.md#native-cold-insertion-measurements-v190).
- Native regression: static-only allocation, actual mixed batch/activation list, pending moving-body
  state, all four queries before step, load, staged and installed removal,
  generation reuse, early destruction, injected second native-add refusal
  leaves ECS pose/velocity/load unchanged; recreated world applies load once.
  Standalone Jolt 4/4 (0.14s), aggregate Werror 88/88 (17.85s),
  ASan/UBSan 88/88 (23.68s) instrumented official SDK; final extra static
  allocation assertion Werror/style 3/3 and ASan/UBSan 1/1 repeated.
  Scoped LSan attempted twice but refused by Cloud ptrace; no leak-free
  claim. Actual physics demos 9/9 (0.46s).
- Actual SDL/Mesa GL (physics OFF) 3/3 (0.30s), 11 skin RGBA matches V189,
  menu 0/614400, full frame 65/1024000 differing RGB pixels;
  screenshot inspected, art unchanged. 9 timber/27.70s, actual cargo/skin/fog
  and frame cap60 (121 starts, minimum 573.102ms software GL); dedicated60 ticks 2405 entities/dropped0, transport disabled.
  No owner GPU, .NET rerun, Win/macOS/WAN, owner binary not replaced.
  Next native AssetServer geometry Jolt (convex hull + COM) and steady
  adapter profiling; no fabricated contact impulse or CCD.

### 27 декабря 00:21 — V191: Jolt AssetServer convex hull

- Общий Backend3D ABI12: optional paired native mesh prepare/discard,
  новый флаг `physics_convex_mesh_zero_margin`. Native форма готовится
  один раз для нового exact typed AssetServer key/revision/shape slot
  до удаления старых тел/constraints; отказ не мутирует ECS/solver/loads.
  Staged refs отдельно от live refs при переиспользовании полного кэша,
  очистка на любом исходе step; последний body освобождает native shape.
  ABI11 таблицы отклоняются, language C ABI unchanged. Bullet positive
  outward margin сохраняется, Jolt не подменяет его inward convex radius:
  положительное значение unsupported до native mutation.
- Actual Jolt ConvexHullShape radius zero, SDK-owned vertex array,
  точная проверка исходных точек по native planes с FP tolerance
  8*FLT_EPSILON*max(1m, local coordinate scale). 257 исходных точек
  с дублями приняты как точный hull из четырёх вершин; 257 разных
  экстремальных точек (SDK hull cap256) отклонены без усечения геометрии.
  Native OffsetCenterOfMassShape сдвигает COM в authored root и
  транслирует inertia; реальные геометрия, transforms, joints, impulses,
  ray/sweep/volume/sensor корректны. No native mesh arrays при max_shapes=0;
  when enabled 4B/body slot map + shape references.
- Shared Bullet/Jolt fixture tests: real native shape pointer identity,
  ray slope .60000/reload .40000, rotated ray y4.60000, actual sphere cast,
  native volume and sensor exit, COM impulse vx1; hot reload with fixed
  joint, positive margin/stale/source/path/type/geometry/vertex limit/
  full shape budget rejection; native failure on second newly prepared
  key discards first, old world/queued load untouched, repaired retry
  consumes once. Standalone Jolt 5/5 (0.23s), aggregate Werror 89/89
  (19.02s), ASan/UBSan 89/89 (24.88s), instrumented official SDK;
  Scoped hull LSan attempted and blocked by Cloud ptrace (not leak-free claim);
  final example style/module checks 2/2. Actual physics
  comparison demos 13/13 (0.65s).
- Actual SDL/Mesa GL (physics OFF) 3/3 (1.68s), 11 skin RGBA matches V190,
  menu 0/614400, full frame 65/1024000 differing RGB pixels;
  screenshot inspected, art unchanged. 9 timber/27.70s, actual cargo/skin/fog,
  cap60, 121 starts min 572.629ms software GL. Dedicated60 ticks2405
  entities/dropped0 transport disabled; no owner GPU, .NET rerun,
  Win/macOS/WAN, no owner binary replacement.
- Actual isolated zero-margin diamond-prism benchmark: at 10k dynamic
  bodies one common shape vs 10k distinct keys, exactly 1 vs 10000 native
  prepares, median cold 19.640 vs 104.295ms; peak RSS 27708–27800 vs
  45248–45312KiB, native prep median .096 vs 80.744ms. 100k shared
  one native prepare .0476ms, first tick 392.910ms, fixed p50/p95
  28.534/233.346ms, RSS219064KiB. Same authored geometry/timestep; no simulated bodies skipped. Bullet zero margin did not settle by 180 ticks, same 600-tick
  criterion then both passed: 10k shared Jolt p50/p95 1.967/12.107ms,
  Bullet 4.796/56.775ms. Different native sleep/contact behavior.
  [measurement table](docs/physics-jolt.md#native-assetserver-convex-hull-measurements-v191).
  Every actual dynamic body support/settling checked; not full-game FPS.
  Next native static concave mesh/compound, exact margin/CCD policy and
  true solver contact impulse only if supported, then bounded Lua ECSDB.
