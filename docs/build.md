# Build and test

The checked-in presets target Linux with CMake 3.25+, Ninja and C++20.
They use separate directories under `out/presets/`, warnings-as-errors,
compile commands, TLS enabled, one build job by default, GPU tests disabled.
No CMake path implicitly installs system packages. For independent modules,
dependencies are declared by their own CMake files.

## Dependencies

| Scope | Dependencies |
|---|---|
| Core | C++20 compiler, CMake, Ninja, pthreads, pkg-config, LuaJIT, FreeType, OpenSSL for TLS |
| Renderer / editor / viewer | SDL3, OpenGL, GLEW |
| Audio device | SDL3 |
| Optional 3D physics | Bullet or [Jolt 5.7.0](physics-jolt.md) development libraries |
| Optional 2D physics | Box2D **2.4.x** development headers/libraries (not 3.x) |
| Optional managed scripting | Official .NET SDK/hostfxr, explicitly configured; see [ECSDB](ecsdb.md#managed-c-scripts) |

Install dependencies through the operating system or provide a compatible
CMake/pkg-config prefix. Linux disk assets use the secure Linux filesystem
implementation; Windows/macOS support is not yet a verified release.

## Profiles

| Configure | Build | Tests | Purpose |
|---|---|---|---|
| core | core | core | CPU engine and packer |
| core-san | core-san | core-san | ASan/UBSan CPU engine |
| physics | physics | physics | CPU + Bullet (Box2D if enabled) |
| physics-san | physics-san | physics-san | instrumented physics |
| physics2d | physics2d | physics2d | independent Box2D, no Bullet |
| physics2d-san | physics2d-san | physics2d-san | instrumented Box2D |
| physics-jolt | physics-jolt | physics-jolt | independent Jolt, no Bullet/Box2D |
| physics-jolt-san | physics-jolt-san | physics-jolt-san | instrumented Jolt adapter (use instrumented package) |
| dev | dev / veinbash | explicit CTest selection | client, tools, examples, editor |
| server | server | none registered | headless dedicated server |

```sh
cmake --preset core
cmake --build --preset core
ctest --preset core -N
ctest --preset core

cmake --preset physics -DVEINGINE_PHYSICS_BOX2D=ON
cmake --build --preset physics
ctest --preset physics -N
ctest --preset physics
```

Before running on the owner PC, inspect the exact selected test names,
use only the approved CPU allowlist and enforce the CPU thermal policy.
Do not use an exclusion regex as a safety barrier. See [validation](validation.md).

## Game and standalone server

```sh
cmake --preset dev
cmake --build --preset veinbash
./out/presets/dev/examples/veinbash/veinbash_client

cmake --preset server
cmake --build --preset server
./out/presets/server/examples/veinbash/server/veinbash_dedicated --assets examples/veinbash/assets --catalog session_catalog.lua --map reach_of_the_fallen --loopback-port 7777 --seat covenant
```

The `veinbash` build preset checks/rebuilds the client and the selected runtime
asset copy, plus the server. Use the same build's assets and executable.
See [server options](../examples/veinbash/server/README.md) for deployment
constraints and connection modes. Loopback is not a WAN hosting guarantee.

## Independent CMake

```sh
cmake -S modules/ecs -B out/standalone-ecs -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build out/standalone-ecs -j1
ctest --test-dir out/standalone-ecs -N
ctest --test-dir out/standalone-ecs --output-on-failure

cmake -S examples/rpc -B out/standalone-rpc -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build out/standalone-rpc -j1
ctest --test-dir out/standalone-rpc -N
ctest --test-dir out/standalone-rpc --output-on-failure
```

Aggregate options are defined in the root [CMakeLists.txt](../CMakeLists.txt):
`VEINGINE_RENDER`, `VEINGINE_AUDIO`, `VEINGINE_PHYSICS`, `VEINGINE_TESTS`,
`VEINGINE_GPU_TESTS`, `VEINGINE_EXAMPLES`, `VEINGINE_TOOLS`, `VEINGINE_EDITOR`.
Native physics backend switches are declared in
[modules/physics/CMakeLists.txt](../modules/physics/CMakeLists.txt).
Do not build with GPU tests enabled on unattended owner hardware.

For source consumers: use each independent module's `add_subdirectory` and
link `veingine::<module>`. Installed/exported CMake package distribution and
cross-platform CI are open roadmap items.
