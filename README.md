# Veingine

Procedural C++20 game engine for data-driven applications. Each subsystem is a
separate CMake library with a small public API. ECS owns entity composition;
AssetServer owns resources; applications own simulation and game-specific rules.

**Current scope:** actively developed on Linux. Native 2D and 3D rendering,
audio, scripting, networking, UI, level data, tools and optional physics are
implemented. Windows/macOS release validation, full game-scale performance
and public multiplayer are still work in progress.

## Quick start

Requirements: CMake 3.25+, Ninja, C++20 compiler, pkg-config, LuaJIT, FreeType,
OpenSSL for TLS, SDL3/OpenGL/GLEW for the client. Optional Bullet, [Jolt](docs/physics-jolt.md) and [Box2D 2.4.x or optional 3.1.1](docs/physics2d.md) development libraries for physics.

Run from the repository root:

```sh
cmake --preset core
cmake --build --preset core
ctest --preset core -N
ctest --preset core
```

To use the engine in an independent CMake project, install the development
SDK and use `find_package(Veingine CONFIG REQUIRED)`. See the
[installed SDK guide](docs/build.md#installed-cmake-sdk).

For Veinbash (separate build output; no change to the existing `build/` binary):

```sh
cmake --preset dev
cmake --build --preset veinbash
./out/presets/dev/examples/veinbash/veinbash_client
```

Use [Build and test](docs/build.md) for standalone modules, dedicated server,
sanitizers and optional physics. Do not run unattended GPU tests on the
owner's machine; maintain the 60 FPS limit and the documented thermal policy.

## Documentation

| Guide | Purpose |
|---|---|
| [Documentation index](docs/README.md) | Find a module, public API, example or tool |
| [Architecture](docs/architecture.md) | ECS ownership, scheduling, asset and serialization boundaries |
| [Build and test](docs/build.md) | Dependencies, CMake profiles, independent builds |
| [Physics 3D](docs/physics.md) / [Physics 2D](docs/physics2d.md) | Native solver integration and contracts |
| [ECSDB](docs/ecsdb.md) / [LuaJIT](docs/script.md) | Shared schema, native and managed scripting |
| [Examples](examples/README.md) | Independent runnable demonstrations |
| [Veinbash](examples/veinbash/README.md) | Dark-fantasy RTS example, controls, game docs |
| [Roadmap](ROADMAP.md) / [Progress](PROGRESS.md) | Current priorities and verified changes |
| [Validation](docs/validation.md) | Reproduction policy and actual evidence |
| [Coding rules](CODING_RULES.md) | Mandatory architectural and code conventions |

## Layout

- `modules/<name>/`: public headers in `include/veingine/<name>/`, implementation,
  tests and independently configurable CMake project. Link `veingine::<name>`
  and use the owning namespace; the aggregate `veingine::veingine` only composes modules.
- `examples/`: independent applications, including Veinbash and benchmarks.
- `tools/`: packer, asset viewer and path picker; `editor/`: separate scene editor,
  feature development deferred until the core stabilizes.
- `tests/`: cross-module integration and architectural checks.

## Contributors and license

[zxcvlad78](https://github.com/zxcvlad78) (owner/developer), dot (OpenAI AI assistant,
development/testing/documentation). See [CONTRIBUTORS.md](CONTRIBUTORS.md).

Original Veingine source: **GPL-3.0-only**, [LICENSE](LICENSE).
Third-party libraries, fonts, recordings and assets retain their own licenses.
Unresolved provenance is not redistribution permission.
