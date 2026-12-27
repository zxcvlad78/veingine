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
| physics2d-san | physics2d-san | physics2d-san | instrumented Box2D 2.4 |
| physics2d-v3 | physics2d-v3 | physics2d-v3 | exact Box2D 3.1.1 primitive backend |
| physics2d-v3-san | physics2d-v3-san | physics2d-v3-san | instrumented Box2D 3.1.1 adapter (use instrumented package) |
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

cmake --preset physics2d-v3 -Dbox2d_DIR=/path/to/box2d/lib/cmake/box2d
cmake --build --preset physics2d-v3
ctest --preset physics2d-v3 -N
ctest --preset physics2d-v3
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
`VEINGINE_GPU_TESTS`, `VEINGINE_EXAMPLES`, `VEINGINE_TOOLS`, `VEINGINE_EDITOR`, `VEINGINE_INSTALL_SDK`.
Native physics backend switches are declared in
[modules/physics/CMakeLists.txt](../modules/physics/CMakeLists.txt).
Do not build with GPU tests enabled on unattended owner hardware.

## Installed CMake SDK

Source consumers can continue to use an independent module's
`add_subdirectory` and link `veingine::<module>`. For separate projects,
install the enabled engine modules from a root build:

```sh
cmake --preset core
cmake --build --preset core --parallel 1
cmake --install out/presets/core --component VeingineSDK --prefix "$HOME/.local/veingine-sdk"
```

The root package is enabled by default for a top-level build; set
`VEINGINE_INSTALL_SDK=OFF` to omit the install rules. The SDK component installs
only public headers, engine libraries, CMake package metadata and the engine
license. It does not install Veinbash, editor, tools, tests, managed assemblies or third-party assets.

In a separate CMake project:

```cmake
cmake_minimum_required(VERSION 3.25)
project(MyGame LANGUAGES CXX)
find_package(Veingine 0.1.0 EXACT CONFIG REQUIRED COMPONENTS ecs assets script)
add_executable(my_game main.cpp)
target_link_libraries(my_game PRIVATE veingine::ecs veingine::assets veingine::script)
```

```sh
cmake -S . -B build -DCMAKE_PREFIX_PATH="$HOME/.local/veingine-sdk"
cmake --build build --parallel 1
```

Use `veingine::veingine` to link the whole configured engine, or the existing
individual module targets to declare what the application actually uses.
`Veingine_AVAILABLE_COMPONENTS` lists the enabled modules; requesting a
disabled required component fails at configure time. A core-only install
does not include graphics/audio/physics; enable the corresponding root
options and physics backend switches to include those libraries.

The package is relocatable: `CMAKE_INSTALL_INCLUDEDIR`, `CMAKE_INSTALL_LIBDIR`
and `CMAKE_INSTALL_DOCDIR` must be relative to the prefix. For a nonstandard
library directory, set `Veingine_DIR` to that prefix's
`<libdir>/cmake/Veingine`. No producer include or library paths are exported in CMake target metadata.
SDL3 discovery for both platform and audio uses one `SDL3::VeingineDependency`
link interface. It prefers the official CMake package (`SDL3::SDL3`) and
falls back to the distribution's `sdl3.pc`. Standalone modules and the
installed SDK use exactly the same discovery helper; headless builds neither
install it nor link its target. Set `SDL3_DIR`/ `CMAKE_PREFIX_PATH` for a
specific compatible SDL3 config installation, or
`-DCMAKE_DISABLE_FIND_PACKAGE_SDL3=TRUE` to explicitly use pkg-config.
LuaJIT likewise uses one `LuaJIT::VeingineDependency` target for the script
module and SDK. By default it uses the native `luajit.pc` metadata when
available; otherwise CMake searches for `luajit.h` and a compatible native
LuaJIT library. An explicit `LuaJIT_ROOT` or
`LuaJIT_INCLUDE_DIR`/`LuaJIT_LIBRARY` pair takes precedence. The configure
probe compiles and links the Lua 5.1/LuaJIT API used by Veingine; it never
executes a target binary at configure time. An unusable explicit pair is
rejected rather than silently switching to another library. Prefer
compatible headers and library from the same installation. Clear cached
`LuaJIT_INCLUDE_DIR` and `LuaJIT_LIBRARY` when switching installations.

Fontconfig for the two UI demos and editor uses CMake's native
`Fontconfig::Fontconfig` target. With compatible dependencies installed,
`-DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=TRUE` is a supported native discovery
configuration. This does not establish Windows/macOS native build or
runtime compatibility.

Compiler warnings are target-local via `cmake/VeingineWarnings.cmake`.
GNU/Clang/AppleClang retain `-Wall -Wextra -Wpedantic`; MSVC-compatible
frontends use `/W4`; unknown compilers retain native defaults. The
CMake `CMAKE_COMPILE_WARNING_AS_ERROR` setting remains independent.
Warnings do not propagate through the installed SDK. Configure-only
policy tests cover branch selection; native MSVC/macOS builds are not
established by these tests.

The installed static-target graph rediscovers the dependencies of **all**
enabled modules, even when the consuming program only links a subset.
Install compatible LuaJIT, FreeType, and optional SDL3/OpenGL/GLEW, OpenSSL3,
Bullet, Box2D2.4 and Jolt dependencies first, and point CMake/pkg-config to
their locations if needed. No dependency is downloaded or bundled implicitly.
Use the same compatible compiler/architecture and backend ABI/build options
as the producer. Jolt 5.7.0's official CMake package has no version metadata;
its exact compatible dependency installation remains the consumer's responsibility.

`0.1.0` is the current development SDK's exact-version selection metadata,
not a stable public ABI or a published release. Static libraries built with
sanitizers require compatible consumer link flags. Windows/macOS actual
build/runtime and cross-platform CI remain open.

For the dependency-free fixed-loop module on Linux, Windows or macOS:

```sh
cmake -S modules/loop -B build-loop -DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
cmake --build build-loop --config Release --parallel 2
ctest --test-dir build-loop -C Release --output-on-failure
```

Windows selects QPC and relative waitable timers; POSIX selects absolute
`clock_nanosleep` when available and otherwise its rechecked relative
sleep. The Linux tests and actual Windows x64 MinGW cross-build passed.
Cross-compilation does not verify execution. The native three-platform
CI workflow now also covers standalone `threading` and `jobs` (V237).
The workflow is prepared but not run on GitHub; full Windows/macOS
engine and game build/runtime remain open.

```sh
ctest --test-dir out/presets/core -R '^veingine_sdk_consumer_test$' --output-on-failure
```

The regression installs into a test-owned prefix, relocates it to a new path,
checks installed public header bytes and producer-path absence, independently
configures, builds and runs consumers, and checks missing dependency/component
and incompatible version behavior. The optional GPU runtime is included only
when explicitly configured with `VEINGINE_GPU_TESTS=ON`.
