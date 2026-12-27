# Veingine example applications

Every directory here is a separate CMake project. Examples depend on public
engine APIs; engine modules never depend on examples.

| Project | Demonstration |
|---|---|
| loop_jobs | calibrated serial/parallel ECS systems on fixed simulation ticks |
| ecs | hybrid archetype/sparse storage, migration, batch query and benchmark |
| ecsdb | actual live/draft ECSDB snapshot encoding, decode and composition benchmarks |
| level | authored Level V3 atomic save, transactional load and exact roundtrip benchmarks |
| audio | offline mixing, spatial audio and dummy device playback |
| renderer2d | atlas sprites, expanded/instanced batches, actual ECS submission and memory benchmark |
| renderer3d | indexed textured meshes, perspective camera, GPU instances |
| session | two loopback TCP clients and server |
| rpc | bidirectional asynchronous remote procedure calls |
| native_script | explicitly loaded trusted C11 shared library and C++ ECSDB host |
| assets | typed AssetServer lifecycle |
| physics | actual Bullet/Jolt ECS solver comparison (Jolt opt-in; primitive subset) |
| physics2d | actual optional Box2D planar solver |
| runtime | shared ECS render/audio/script/replication |
| ui / ui_primitives | ECS UI and low-level drawing |
| veinbash | separate dark-fantasy RTS client, simulation and server |

Build one example from the repository root:

```sh
cmake -S examples/rpc -B /tmp/vein-rpc-example -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-rpc-example -j2
ctest --test-dir /tmp/vein-rpc-example --output-on-failure
```

GPU tests are opt-in; use Cloud software GL for automated frames, or supervised owner hardware only under [validation policy](../docs/validation.md).

When adding a new example, create a directory with its own `CMakeLists.txt`
and application source. Link only the needed engine modules. If a target is
not already defined, use `add_subdirectory("../../modules/<module>" ...)`
with a separate binary directory. Optionally add the application to the
aggregate examples CMake file and register its deterministic smoke test.
Keep application assets inside the example, not in engine modules.

### Loop + jobs + ECS

```sh
cmake -S examples/loop_jobs -B /tmp/vein-loop-jobs -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-loop-jobs -j1
/tmp/vein-loop-jobs/veingine_loop_jobs_demo --entities 10000 --frames 60 --workers 3
```

The example calibrates serial and parallel paths on identical scratch inputs,
then runs ECS systems at fixed ticks. --realtime uses real monotonic pacing;
the default synthetic clock is suitable for deterministic tests.

### ECS 3D instance appearance benchmark

`examples/renderer3d` also builds `veingine_ecs_scene3d`. It loads a real mesh
through AssetServer, creates ECS render entities, and measures colored
instanced submission/complete times, draw calls and optional appearance
upload bytes. Use `--instances 4096 --frames 45 --size 512`; add `--uniform`
for the uniform fast path and `--rgba path` for actual readback. See
[scene documentation](../docs/scene.md#ecs-3d-per-instance-appearance).

The same `veingine_ecs_scene3d` example accepts `--legacy-texture` and
`--materials N` for actual textured/PBR asset working sets. PBR materials
are interleaved by instance and share real albedo, ORM and normal textures.
Use `--cache-entries N` to exercise a deliberately undersized working set;
output includes actual lookup/resolution counts and the image is unchanged.
The full workload is documented in [scene resource working set](../docs/scene.md#bounded-3d-resource-working-set).

### Native shared script

`examples/native_script` builds an independent host and a shared C11 plugin.
On Linux run `veingine_native_script_demo --plugin /absolute/path/to/libveingine_native_counter.so --ticks 10000`; the actual ECS counter must equal the tick count. The loader requires an explicit trusted local library, not network-provided executable code. See [the ECSDB plugin contract](../docs/ecsdb.md#explicit-trusted-shared-library-loading).
