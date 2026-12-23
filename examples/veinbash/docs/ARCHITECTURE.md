# Veinbash: структура и владение данными

В игре нет отдельного «сервера логики» для графического клиента. `veinbash_sim` является общей авторитетной симуляцией для headless и SDL/OpenGL. Файлы располагаются по ответственности, без compatibility include, общих headers-зонтиков или отдельных игровых движков.

```
examples/veinbash/
  src/
    content/                     # исходные схемы Lua, валидаторы, загрузчики
    simulation/                  # правила, ECS components, fixed-tick systems
      world/                     # карта, геометрия, fog, размещение
      actors/                    # shared flow fields, маршруты, движение
      economy/                   # склад, перевозки, строительство, найм
      combat.cpp, orders.cpp, environment.cpp
    presentation/                # CPU-only представление: не владеет gameplay
      surface/                   # picking, вода, control map из terrain data
      selection.cpp              # generational selection и control groups
    client/
      app/                       # main, композиция, lifecycle, fixed/update
      assets/                    # загрузка ресурсов и GPU upload
      audio/                     # parse cold definitions, runtime mixer/events
      input/                     # команды, selection, SDL input
      render/                    # view, ECS visuals, palette, shadows, portrait
      ui/                        # HUD, minimap, overlays
      diagnostics/               # smoke, capture, profile
  assets/                        # оригинальные авторские данные (не перемещены)
  tests/                         # реальные регрессии, fixtures отдельно
  cmake/check_layers.cmake       # обязательная проверка слоя include-зависимостей
```

## Направление зависимостей

- `veinbash_sim`: simulation + domain content loaders. ECS owns player/actor/building/movement, inventory ledger owns stock/equipped tools, construction owns remaining placement budget and work, logistics owns tasks/commits, environment owns clock/weather, fog owns visibility. Invariant: simulation doesn't include/link view, SDL, graphics, UI or audio.
- `veinbash_view`: CPU-only client/visual config, selection, terrain/surface geometry; uses the same content and map, cannot mutate authoritative gameplay through a second model. Surface creation is no longer compiled into simulation. CPU tests for view link this target explicitly.
- `veinbash_client`: composition, actual SDL input, renderer and audio depend on the above two. Client stores only presentation-specific state (camera, selection, command UI, GPU resources) plus references/handles to authoritative services. Build/run entry point unchanged.
- Native headers include precise project-relative paths; no flat compatibility aliases. `check_layers.cmake` traverses transitive project includes of the actual CMake target sources and rejects simulation→view/client/render or view→client/render; rejects flat source files and relative/absolute includes bypassing ownership. `veinbash_architecture_test` runs the same check in CTest.

## Удалённое дублирование

- Generational handle equality now lives once in ECS `operator==` (both index and generation); same for `RouteHandle`. No bespoke `same` in world, economy, combat, movement, renderer, selection, tests.
- `Player::headquarters` from ECS is the only source of headquarters/founded state. `PlayerView` keeps an immutable authored start location and generational player handle; no cached HQ or placing boolean. `Construction` owns the configured lifetime site quota instead of client counter, decrements only on accepted atomic placement. Headless authored scenario uses exactly the same configuration. UI and placement preview query this budget. HUD resolves active worker construction via actual `construction_worker_site`, not its visual site's cached list.
- `lua_read.hpp` contains only protected Lua primitive reading: finite/bounded numeric values, exact integers, strict dense arrays, named fields and stable keys. Scenario, economy, environment, client and audio schema-specific budgets remain checked separately, including original error-status distinctions. Client and visual config loaders now separate translation units; audio has separate definition loader and runtime. All loader schemas and published asset formats preserved; no duplicated parse grammar or generic framework.
- Visual and audio startup use one bounded AssetServer wait/request. Decoded audio definition is released after runtime owns resolved definitions and paths; test verifies exactly one non-PCM asset was reclaimed. Runtime clip records no longer retain the 256-byte path for every variant: 65 logical slots in current authored config, 16,640 bytes no longer retained after startup, plus reclaimed parsed definition. Zone mesh bindings have one owned pointer. Runtime clip references/gains remain distinct when authoring differs, decoded PCM still deduplicated by AssetServer.
- Shared typed transform query for actor/building view, no runtime allocation. Minimap needs previous uploaded bytes for exact change detection but swaps buffers instead of copying the entire texture after successful upload. The two buffers are an intentional GPU cache, not duplicate gameplay authority; selection control groups, authored player tint lookup, resource handles and visual pending-site list are likewise view projections, not alternate simulation state.

## Проверки

База a6ac2bf. 95 production source/header files moved from flat directory; final 100 files under src (5 new responsibilities/helpers), zero top-level C++ files; production lines 15,415 → 15,362 (functional decomposition, not line-count gaming). Original art, audio, scripts, existing untracked user files and game options preserved. Native build and 79/79 CPU tests passed including new architecture guard, authoritative construction quota and audio definition reclamation. Negative configure fixture `simulation/probe.cpp` importing `client/app/state.hpp` rejected. Initial full owner build (engine header change triggered 260 rebuild steps) peak83°C, below limit84; final serial build/test peak73°C. No owner GPU or speaker. Targeted native Clang `-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Werror` plus ASan/UBSan/LeakSanitizer: 10/10 parser, simulation, inventory, scenario, audio and selection tests passed, serial peak70°C. Independent fresh GCC14 Release `-Werror` aggregate: 102/102 CTest (101 non-basic + actual basic 36.32s under measured 60s test deadline); all five actual GL scenarios PASS. Matched full frame 15/1,024,000 pixels differ from a6ac2bf. Standalone `VEINBASH_CLIENT=OFF -Werror` build 100/100 steps, 25/25 CTest, `ldd` gameplay test confirms no SDL/OpenGL/GLEW/renderer/audio dependencies. No new gameplay features or claimed final art.
