# Box2D 3.1.1 native feasibility probe

Standalone POSIX/Linux C17 diagnostic comparing the geometry of the
Veingine Box2D 2.4 lane workload against a different, native solver.
It is **not** a Veingine backend or a replacement for existing 2D
semantics. No dependency is downloaded by the example or default engine
build. Install the official pinned Box2D 3.1.1 SDK in an isolated prefix:

- [Official 3.1.1 release, signed commit 8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3](https://github.com/erincatto/box2d/releases/tag/v3.1.1).
- Exact source archive used: `https://codeload.github.com/erincatto/box2d/tar.gz/8c661469c9507d3ad6fbd2fea3f1aa71669c2fe3`, SHA256
  `dee7bcf0f50b3dcccf67678ce14ffe3ce02583b51b8b03e447ab30a84c3436ef`.
- SDK Release static build: samples/benchmarks/docs/unit tests/profile/heavy validation OFF, AVX2 OFF, SSE2 SIMD enabled, -Werror.

From Veingine:

```sh
cmake -S examples/physics2d_box2d3_probe -B out/box2d3-probe \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/absolute/box2d3-prefix \
  -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build out/box2d3-probe --parallel 2
ctest --test-dir out/box2d3-probe --no-tests=error --output-on-failure
out/box2d3-probe/veingine_box2d3_probe 100000 180 4
```

Arguments: dynamic body count, tick count, native v3 substeps (explicit).
With no task callbacks the official v3 world uses one worker; native
continuous collision stays enabled. Exact author geometry, masses, damping,
gravity, per-lane isolated floors, and final position/velocity/floor
contact checks match the 2.4 demo within its documented tolerance.
The solver settings and event APIs are not identical between major
versions. Reports fixed-step sum, first/median/p95/worst tick (percentiles
exclude first 20 ticks), native bullet phase, setup, verify and destruction.
No 60Hz, game FPS, cross-version exact-state or integration claim.
