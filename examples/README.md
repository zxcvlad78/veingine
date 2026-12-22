# Veingine example applications

Every directory here is a separate CMake project. Examples depend on public
engine APIs; engine modules never depend on examples.

| Project | Demonstration |
|---|---|
| ecs | hybrid archetype/sparse storage, migration, batch query and benchmark |
| audio | offline mixing, spatial audio and dummy device playback |
| renderer2d | atlas sprites, expanded and instanced batches |
| renderer3d | indexed textured meshes, perspective camera, GPU instances |
| session | two loopback TCP clients and server |
| rpc | bidirectional asynchronous remote procedure calls |

Build one example from the repository root:

```sh
cmake -S examples/rpc -B /tmp/vein-rpc-example -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-rpc-example -j2
ctest --test-dir /tmp/vein-rpc-example --output-on-failure
```

For GPU examples add `-DVEINGINE_GPU_TESTS=ON` to register the real display test.

When adding a new example, create a directory with its own `CMakeLists.txt`
and application source. Link only the needed engine modules. If a target is
not already defined, use `add_subdirectory("../../modules/<module>" ...)`
with a separate binary directory. Optionally add the application to the
aggregate examples CMake file and register its deterministic smoke test.
Keep application assets inside the example, not in engine modules.
