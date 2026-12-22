# Veingine

Standalone procedural C++20 game-engine library. No game-specific IDs, assets, STL containers or object hierarchy.

## Build and tests

```sh
cmake -S engine -B /tmp/veingine-build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build /tmp/veingine-build -j4
ctest --test-dir /tmp/veingine-build --output-on-failure
```

The GPU test needs a working display/GL context. A headless network/script/audio-test build can disable rendering with `-DVEINGINE_RENDER=OFF`; the audio module can be disabled with `-DVEINGINE_AUDIO=OFF`.

Embed via `add_subdirectory(engine)` and link `veingine::veingine` (or veingine_render, veingine_audio, veingine_net, veingine_script separately). Public API is in include/veingine/. Current tested platform: Arch Linux x86_64, SDL3, OpenGL 3.3, GLEW, LuaJIT.

- render.hpp: GPU mesh/frame interpolation inputs, textures, shaders, 2D dynamic batch, color/depth targets, readback; platform.hpp: SDL window/context.
- [Audio](docs/audio.md): bounded stereo PCM/WAV mixer, voice handles, SDL3 stream.
- [Network](docs/net.md): nonblocking TCP/UDP and bounded reliable TCP frame transport.
- [Script](docs/script.md): independent restricted LuaJIT state and protected registration/calls.

The RTS client uses the engine platform, 2D HUD batch, 3D mesh, shadow targets, program linking and generic Lua VM. Audio and network modules have independent verified examples/tests; full interactive client integration and additional rendering/network features are tracked in VEINGINE_ROADMAP.md. This is the first functional foundation, not a fully stabilized release.
