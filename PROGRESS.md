# Veingine — прогресс

Текущий проверенный срез: V185, `9280afa` (26.12.2026). Ранее записанные
проверки, этапы, полные измерения и незавершённые детали сохранены в
[истории документации](docs/history.md). Этот файл ведётся по проверенным
изменениям; активные цели находятся в [ROADMAP.md](ROADMAP.md).

## Состояние ядра

- 25 независимых CMake-модулей, гибридная ECS (archetype/SoA и sparse set),
  required components, fixed loop и scheduler/jobs.
- AssetServer, typed assets, Schema/ECSDB — единая композиция и кодек;
  нативный C ABI v1/v2, C/C++ shared libraries, опциональный .NET и LuaJIT.
- 2D/3D renderer, atlas/skeleton animation, batching/instancing, culling,
  CSM, UI и пространственный звук. Editor существует, развитие отложено.
- Опциональные реальные Bullet 3D и Box2D 2.4 2D с query/contacts/sensors,
  constraints/CCD/compound/asset geometry. Jolt пока не подключён.
- Networking/session/RPC, отдельный Veinbash dedicated server, сохранения,
  vngpck и Viewer. WAN, Windows/macOS и полноценные 100k юнитов не доказаны.
- Последний verified build: 84/84 CPU, 84/84 ASan/UBSan, 3/3 реальный
  SDL/Mesa GL. Видеокарта владельца и текущий бинарник не затронуты.

### 26 декабря 21:11 — V185: native work budget для LuaJIT

- Проблема: instruction hook считает Lua bytecode, но не реальную работу зарегистрированного C/C++ callback. Добавлено явное `ScriptLimits::native_work_per_call` (uint64_t, ноль запрещает положительный charge), `script_native_work_limit` и `script_charge_native_work`. Native API обязан учитывать работу **до** её выполнения и немедленно прекращать операцию при отказе. Одно состояние ошибки бюджета для instruction/native, один счётчик остатка на VM; checked subtraction вместо суммирования, без динамических аллокаций на charge и без памяти на сущность. Общая проверка active owner VM/allocator/lifetime переиспользуется capture_ref; произвольный native code не становится sandbox или таймером CPU.
- Сброс ровно на внешнем protected host call; вложенный lua_pcall не сбрасывает latch. После превышения запрещён даже последующий charge(0); внешняя функция возвращает SCRIPT_BUDGET с причиной, не вызывает ScriptResults при уже исчерпанном бюджете. Старые незарегистрированные в метеринге операции не изменены; C++ host с новым ScriptLimits пересобирается, C ABI v1/v2 plugin table и сетевой формат неизменны. Native work бюджет пока инфраструктура для runtime Lua ECSDB reader, **не** готовый query, не защита от любых существующих C/стандартных Lua операций.
- Regression: 0/UINT64_MAX exact and one-over, cumulative charges, null/foreign allocator, caught nested errors in both policies, trusted Lua pcall cannot publish success, rejected callback asset load cannot retain a reference, batch stops at first failure and next invocation resets, actual ScriptSystem/AssetServer fixed schedule + runtime reload rejects 5+4 against limit 8 before mutation; next valid reload executes, same pinned asset handle. Existing allocation stability and instruction hook tests pass. Debug Werror CPU 84/84 (17.05s) + ASan/UBSan 84/84 (22.47s); standalone script Release Werror 3/3 (0.02s); procedural_style and module_boundaries pass. Exact old V183 C11 V2 DSO loaded on current engine; C++ guard/V1 negotiation pass. LSan not claimed due Cloud ptrace; actual .NET SDK not available after reset, prior managed validation V183 unchanged but not rerun here.
- Pinned Release A/B old exact V184 script sources (V183 baseline files SHA identical) vs final candidate, 8 processes per version counterbalanced, 100000 callbacks/10000 warmup each, checksum exact. Median / nearest-rank p95 of per-run average ns/callback: restricted 367.05/419.3 -> 369.35/387.0; trusted JIT 147.35/171.9 -> 185.75/262.1 (observed microbenchmark regression, ~38ns median; noisy run distribution, no claimed optimization). Tracked Lua peak range 27078–27102 bytes restricted, 38854 trusted in both; no growth in tracked Lua payload. Earlier trial avoided redundant owner/allocator lookup in ScriptResults path and consolidated budget flags; further native query performance measured only with actual bounded adapter, not simulated FPS.
- Actual SDL/Mesa software GL 3/3 (0.34s); 11 skin RGBA images byte-identical to V184. Real game menu 0/614400 and full frame 25/1024000 differing RGB vs V184; screenshot inspected, graphical quality still not final. 9 units timber delivered in 27.70s, 9 contacts/99 particles, actual skin/fog/LOD/audio timing pass, 121 starts min565.901ms on software GL, cap60 preserved. Dedicated60 ticks 2405 entities/dropped0, transport disabled. No owner GPU, .NET rerun, WAN or Win/macOS validation; owner binary unchanged. Continue actual restricted LuaJIT reader over V184 query kernel with V185 per-call work cap, protected nested visitor and error propagation after unlocking, schema canonical types, bounded scratch and revocation.


### 26 декабря 21:25 — обновление документации

По запросу владельца: краткая активная документация вместо накопленного
исторического журнала, единый индекс всех 25 модулей, актуальные команды
сборки и границы поддержки. История сохранена в Git, исходные архитектурные
правила и отчёты аудита не изменены. Следом — отдельный opt-in Jolt backend.

- Корневой и игровой roadmap/progress: 2843 → 194 строки суммарно до этой записи;
  полный прежний текст доступен через `git show 9280afa:<path>`, без потери истории.
- Новый индекс всех 25 модулей, отдельные build/architecture/history guides,
  актуальные LuaJIT budget/ECS read phase, protocol14 и навигация по длинным
  техническим руководствам. Старые API-примеры и подробные измерения сохранены.
- Найдено 8 реальных CPU-тестов, пропущенных устаревшим фильтром CMakePresets
  (atlas/rig sources, ECSDB asset/query, level asset, physics asset, Lua budget).
  Включены именно эти тесты; графические/device тесты не добавлены. Проверено
  чтение всех CMake presets и статическое соответствие имён CTest по CMake.
- Проверены 80 Markdown-файлов, 324 относительные ссылки и якоря, 0 ошибок;
  `git diff --check` чист. Это документационная итерация: runtime не менялся,
  повторная компиляция/CTest на ПК владельца не выполнялись, бинарники прежние.
