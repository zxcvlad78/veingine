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

## Latest measured engine snapshot (V187, 26 December 2026)

| Check | Result |
|---|---|
| CPU aggregate, warnings as errors, Bullet + Box2D + Jolt | 86/86 |
| Same selection ASan/UBSan | 86/86, Jolt SDK instrumented; LSan not verified |
| Standalone Jolt-only physics / comparison demo | 2/2 and 3/3 |
| Previous standalone LuaJIT module (V185) | 3/3 |
| Actual SDL/Mesa GL | 3/3; 11 skin RGBA images identical to V186 |
| Actual Veinbash smoke | 9 timber / 27.70 simulated seconds; harvest, cargo, skin, fog, audio timing; cap60 retained |
| Dedicated server | 60 ticks, 2,405 entities, zero dropped time; transport disabled |

V183 actual .NET tests passed before the Cloud SDK disappeared; V184–V187
managed runtime was not rerun. Windows/macOS and owner-GPU performance are
not validated by this snapshot. No owner binary replaced.

Jolt primitive comparison: 100,000 dynamic spheres + floor, 180 fixed ticks,
p50 23.762ms versus Bullet 252.650ms; p95 210.367ms versus 312.744ms, process
peak RSS 163,460 versus 314,848 KiB. See [the complete workload and limitations](physics-jolt.md#measured-isolated-ecs-workload-26-december-2026).
Different sleep/contact policies, isolated physics, serial Cloud; not full-game FPS.

V187 native query differential: 10,000 mixed/near-boundary Jolt volumes,
zero native-oracle mismatches. Actual 100,000 sweep and local volume queries:
p50/p95 1.90/2.34 µs and 0.51/0.79 µs; eight broad 100k-root volumes
28.24/35.62 ms. See [query workload and limitations](physics-jolt.md#native-query-measurements-v187).


## Performance requirements

Use identical inputs, compiler flags, budgets and timing method before/after;
report repeated p50/p95, memory and work counters with hardware and scenario.
Keep synthetic 100k ECS queries, solver bodies, render submission, complete
frames and multiplayer simulation separate. A performance goal of 100k units
does not mean all units should be rigid bodies at 60 Hz. Do not invent FPS
from software GL or isolated CPU work. Document regressions as well as wins.
