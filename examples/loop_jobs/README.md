# ECS schedule scale fixture

This standalone example compares two identical dense ECS kernels across three execution policies:

- Serial schedule, no job pool.
- Independent contiguous entity ranges dispatched through the job pool, with two separate system batches.
- Two independent systems dispatched as one outer parallel batch. Nested job submissions then execute serially.

Each world has configurable entity count, dense position/velocity/health/cooldown data, and a sparse status component on every Nth entity. Both kernels update all entities each fixed tick. State is compared **byte-for-byte** between execution policies, sparse membership and read-only state are checked, and entity counts plus reported ECS/schedule storage must remain unchanged. Timings are informational p50/p95 of synthetic fixed ticks; this is not gameplay, physics, networking, or FPS.

Build and run:

```sh
cmake -S examples/loop_jobs -B /tmp/vein-loop-jobs -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-loop-jobs -j 2
ctest --test-dir /tmp/vein-loop-jobs -R veingine_ecs_schedule_scale --output-on-failure
taskset -c 1,2,3 /tmp/vein-loop-jobs/veingine_ecs_schedule_scale \
  --entities 100000 --samples 60 --warmup 8 --workers 2 \
  --iterations 16 --rare-stride 10 --ranges 8
```

Choose CPU IDs available on your machine, and observe the thermal guard for long runs. Workers are additional threads; the caller participates. The fixture limits workers to three (four total including caller). `--help` lists the options. It runs both a cheap one-iteration kernel and the configured iteration count; `--iterations 1` runs only the cheap case. Registration, allocation, verification and teardown are excluded from tick timings.
