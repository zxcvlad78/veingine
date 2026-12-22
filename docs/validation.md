# Veingine v0.1 core acceptance (Arch Linux, GTX 1650 SUPER)

This is the tested scope of the initial core: platform, graphics resources,
2D/3D renderers, audio, LuaJIT, socket/frame transport and network session
management. It is not a claim of production readiness for arbitrary games,
operating systems, untrusted native modules or public Internet services.

## Reproduce

From repository root, use separate build directories. Run builds sequentially,
at most four cores on the target machine; stop compilation if CPU reaches 84°C.

```sh
cmake -S . -B /tmp/vein-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build /tmp/vein-release -j2
ctest --test-dir /tmp/vein-release --output-on-failure

# Local engine build
cmake -S . -B build -DVEINGINE_GPU_TESTS=ON
cmake --build build -j2
ctest --test-dir build --output-on-failure

# Headless with instrumentation (no renderer or SDL audio device)
cmake -S . -B /tmp/vein-headless -G Ninja -DVEINGINE_RENDER=OFF -DVEINGINE_AUDIO=OFF \
  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS='-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined'
cmake --build /tmp/vein-headless -j2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir /tmp/vein-headless --output-on-failure

# Full engine ASan/UBSan, real GPU
cmake -S . -B /tmp/vein-san -G Ninja -DVEINGINE_GPU_TESTS=ON \
  -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS='-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined'
cmake --build /tmp/vein-san -j2
gpu='^(veingine_render_test|veingine_ecs_render_test|veingine_platform_test|veingine_graphics_test|veingine_ui_gl_test|veingine_scene2d|veingine_scene2d_instanced|veingine_scene3d|veingine_ui_primitives_demo|veingine_ui_demo|veingine_runtime_demo|veingine_editor_viewport_test|veingine_editor_smoke|veingine_editor_smoke_light|veingine_editor_smoke_contrast)$'
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir /tmp/vein-san --output-on-failure -E "$gpu"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir /tmp/vein-san --output-on-failure -R "$gpu"
```

On this machine the real GPU+SDL GL context reports a reproducible 1,953-byte
LeakSanitizer finding in libdbus / dynamically unloaded external modules.
A standalone program linking only SDL3, GLEW and GL (SDL_Init, hidden window,
GL context, glewInit, glClear/glFinish, destroy context/window, SDL_Quit)
produced exactly the same 1,953-byte finding without any Veingine source.
Therefore **only tests creating a real SDL GL context disable leak checking** in the split run; ASan/UBSan remain active. All other tests run with leak detection. Do not describe the GPU stack as leak-free.
System SDL, GL drivers and LuaJIT itself are not sanitizer-instrumented.
No blanket suppression is installed.

## Acceptance measurements (synthetic samples unless noted)

- Historical archived RTS client: 21/21 release CTests, actual smoke selection/movement/HUD Lua/audio;
  game image matched previous reference pixel-for-pixel before final audits.
- Fresh independent engine: 15/15 release CTests; headless 9/9 with sanitizers;
  full engine nine non-GPU + six GPU with caveat above.
- 10,000 visible atlas sprites, 512x512, 120 frames: expanded 1,920,000 bytes,
  instance 560,000 bytes; CPU emit p50/p95 0.437/0.473 -> 0.302/0.319 ms;
  GPU submit+finish p50/p95 0.367/0.409 -> 0.137/0.148 ms (same sample).
- 1,024 indexed textured cubes in sample, 512x512: 64 KiB instance matrix buffer,
  p50/p95 0.036/0.038 ms in final run, no claim of real game FPS.
- Historical archived RTS 1100x760 render submit+finish, 120 frames: 7 units p50/p95
  0.625/0.692 ms; 128 units p50/p95 3.553/3.641 ms using temporary asset copy.
- Audio 128 voices at 48 kHz, 256-frame block p50/p95 114.0/116.7 us;
  offline benchmark, not device latency. SDL dummy device tests exercise real callbacks.
- Restricted LuaJIT 100k protected calls p50 20.867 ms, trusted 8.690 ms;
  tracked peak 26,970 and 38,718 bytes, not RSS.
- Same-process real loopback TCP RTT p50/p95 4.341/4.470 us;
  session 5.348/5.509 us (last isolated measurements; not Internet RTT).

## Explicit scope limits

- OpenGL 3.3/SDL3 Linux x86_64 is verified; Vulkan, Windows/macOS/mobile and
  packaging/install ABI are not yet certified.
- Mesh animation is frame interpolation, not a skeletal asset importer;
  standard directional material is not a full PBR/deferred/animation graph stack.
  Custom GLSL and caller-owned data are supported.
- Audio offers mono/stereo PCM/WAV, resampling, mixer/bus/device/spatial panning,
  not HRTF or a full acoustic simulator. The game has basic input sounds.
- Lua restricted mode is capability limitation, not OS isolation. Trusted mode
  permits native execution and must only be used with trusted scripts.
- Network is TCP/UDP plus versioned session/frame routing, not authenticated
  encrypted public service, gameplay replication, NAT traversal or reliable UDP.
- Full RTS game content, multiplayer state sync, art and release are separate from
  this engine core milestone. Avoid assuming it is a finished Warcraft-like game.

## RPC extension (post-v0.1)

The independent ninth module `veingine::rpc` adds bidirectional asynchronous
remote calls over session transport. See [RPC](rpc.md) for wire/API/limits.

```sh
cmake -S modules/rpc -B /tmp/vein-rpc -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-rpc -j1
ctest --test-dir /tmp/vein-rpc --output-on-failure
cmake -S modules/rpc -B /tmp/vein-rpc-san -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS='-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -Werror'
cmake --build /tmp/vein-rpc-san -j1
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  ctest --test-dir /tmp/vein-rpc-san --output-on-failure
```

Standalone RPC tests/demo 2/2 release, 2/2 ASan/UBSan/LSan; historical pre-extraction aggregate
23/23 release CTests and both RTS smoke paths passed. Same-process loopback
RPC echo p50/p95 5.798/6.197 us (256 samples). This does not certify Internet
latency, security or gameplay multiplayer.

## Engine-only extraction

The old RTS was archived in Git; the working checkout has been renamed to
`veingine`. Historical game measurements above refer to the archived version.
Current root release build: 19/19 CTests (with GPU tests and examples enabled).
All nine modules configure/build/test independently: 10/10 tests. Five
independent example projects: 6/6 tests. Headless with rendering, audio and
examples disabled: 6/6. New example projects belong under `examples/`.

Production libraries only (no tests or example applications):

```sh
cmake -S . -B /tmp/vein-libs -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DVEINGINE_TESTS=OFF -DVEINGINE_EXAMPLES=OFF
cmake --build /tmp/vein-libs -j2
```

## ECS extension

Independent `veingine::ecs` and `examples/ecs` projects, plus aggregate tests:
21/21 release, module and example respectively 1/1 standalone ASan/UBSan/LSan.
The example can be measured with:

```sh
cmake -S examples/ecs -B /tmp/vein-ecs-demo -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-ecs-demo -j1
ctest --test-dir /tmp/vein-ecs-demo --output-on-failure
taskset -c 1 /tmp/vein-ecs-demo/veingine_ecs_demo --entities 1000000 --frames 120
```

Measured on one logical CPU: one million entities (three archetypes, 250,000
structural migrations beforehand, 62,500 sparse values). Dense SoA update
p50/p95 1.574/1.910 ms, mixed sparse filter 2.568/2.794 ms, direct contiguous
sparse update 0.028/0.031 ms. ECS requested memory 61,756,368 bytes,
process peak RSS 72,180 KiB, unchanged ECS allocation through measured queries.
This is a small component workload, not game frame time. More tests and
original API baseline (superseded by arbitrary-length sorted signatures and lazy sparse pages): [ecs.md](ecs.md).

## Main loop and jobs extension

veingine::loop independent core plus POSIX clock backend: exact fixed tick,
bounded catch-up and frame clamps, interpolation, stop, pause/single-step,
clock injection and absolute pacing. veingine::jobs: fixed persistent pool,
explicit independent ranges, caller participates, measured mode helper selects
parallel only when both p50/p95 justify it. The library cannot infer arbitrary
data dependencies or guarantee a speedup for every workload.

Independent module tests, ASan/UBSan/LSan for both, and TSan for jobs all passed.
Root release 24/24; combined standalone example passed Release, ASan/UBSan/LSan
and TSan. The same combined example's real clock path passed 10 frames with
zero workers. Commands:

```sh
cmake -S examples/loop_jobs -B /tmp/vein-loop-jobs -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-loop-jobs -j1
ctest --test-dir /tmp/vein-loop-jobs --output-on-failure
/tmp/vein-loop-jobs/veingine_loop_jobs_demo --entities 10000 --frames 60 --workers 3
/tmp/vein-loop-jobs/veingine_loop_jobs_demo --entities 1000 --frames 10 --workers 0 --realtime
```

Measured 3 workers + caller, calibration on equivalent scratch input:
10k entities light serial/parallel p50 0.005/0.010 ms, chosen serial; nonlinear
1.733/0.496 ms, chosen parallel. 100k entities nonlinear 17.078/4.531 ms.
No universal speedup or FPS claim; run calibration on representative data.

See [loop.md](loop.md) and [jobs.md](jobs.md) for precise lifetime, pacing,
ownership and thread-safety contracts.

## ECS signature and cache/memory refinement

- `max_components` is a configured type limit rather than 64-bit mask width. Verified 4096 types, 129-column table, 40k deterministic operations with low/high IDs, live registry growth, sparse page boundaries/reservation, overflow and generation reuse.
- Full aggregate 24/24 (GPU tests enabled), standalone ECS strict `-Werror` + ASan/UBSan/LSan 1/1; standalone ECS and loop/jobs examples Release 1/1 each.
- Reproduce the 1M workload with `taskset -c 1 perf stat -e cache-misses,cache-references,L1-dcache-load-misses,LLC-load-misses -- build/examples/ecs/veingine_ecs_demo --entities 1000000 --frames 120`. Five alternating before/after comparisons and rare-type memory results are in [ecs.md](ecs.md).

## Module namespaces and split public API

All 12 modules now have their own C++ namespace and `veingine/<module>/` include directory. The old flat namespace/headers are intentionally incompatible; recompile client code with the new includes. No algorithm changes. A test-enabled root build compiles 42 headers individually, each with the owning CMake target's include graph. `module_boundaries` checks header placement and namespace conventions. Release aggregate 24/24 (GPU on), 12 standalones 13/13 tests (GPU on), 7 independent examples 8/8 tests (GPU on). Headless ASan/UBSan/LSan including audio/examples: 15/15; GPU sanitizer not rerun for this header migration.

## Latest audit after editor integration

See [third full review](code-review-2026-12-22-round3.md): 50/50 aggregate Release, 25/25 standalone module tests across 17 projects, 6/6 standalone editor, 25/25 headless, 35 CPU ASan/UBSan/LSan + 15 real GPU ASan/UBSan, and 6 TSan tests. The GPU driver leak limitation above still applies.

## Schema, level and CPU geometry ownership

Root Release 55/55; headless Release `-Werror` 31/31. Independent Release `-Werror`: schema 1/1, level 2/2, assets 5/5, renderer3d 2/2. Clang ASan/UBSan: CPU 40/40 (LSan enabled), GPU 15/15 (LSan disabled only for the existing external driver/SDL issue). Direct OBJ and portable mesh decode are headless tests; GPU tests exercise the asset adapter.

## Fourth audit after asset boundaries

Release aggregate 58/58; headless Release -Werror 34/34; all 19 standalone modules Release -Werror 33/33. ASan/UBSan 43 CPU incl LSan, 15 GPU excl LSan (existing external driver finding). TSan 11/11 in assets/jobs/schedule/script. Clang Static Analyzer 25 production TUs, one init-failure diagnostic resolved and rerun clean. See `docs/code-review-2026-12-22-round4.md` for exact defects and measured schedule compile results.
