# Veingine — цель и критерии завершения

Это самостоятельное игровое ядро, не часть RTS. Тестовые приложения размещаются в examples/ как независимые проекты. Имя библиотеки Veingine, имя CMake target veingine; сохраняется один Git-репозиторий в текущем рабочем каталоге. В коде движка отсутствуют конкретные игровые сущности, ассеты, правила и карты. C-style C++20, без ООП и STL, шаблоны допустимы.

## Очередь работ и приёмка

- [x] **Независимая сборка и публичный API.** Выделить modules/<module>/include/veingine и src каждого модуля, CMake target и независимые тесты. Подключать независимые примеры без копирования реализации. Явное владение ресурсами, простые функции и POD.
- [x] **2D renderer:** текстуры R8/RGBA, атласы, спрайты и пачки с альфа-смешиванием, камеры/координаты, resize, offscreen render target, проверка фактических пикселей и большого батча; независимая сцена 2D для регрессий.
- [x] **3D renderer:** индексные и неиндексные меши, GPU-буферы/текстуры/материалы, камера/преобразования, свет и тени, анимация, правильная загрузка и освобождение, кэширование и массовая отрисовка/видимость. Реальный клиент и независимая 3D сцена, профилирование.
- [x] **Звук:** нативный PCM/WAV, пул голосов, микшер, loop/gain/pan, resampling, управление устройством и ограничения горячего пути; независимые тесты PCM, ошибок, многоголосия и SDL устройства, интеграция в клиент.
- [x] **LuaJIT:** независимый runtime, загрузка, вызовы, привязка C API, контроль ошибок/ресурсов, ограниченные и доверенные режимы (явные границы). Реальный игровой мод должен использовать общий runtime; тесты sandbox и hot path, документация SDK. Синхронный детерминизм проверяется отдельно.
- [x] **Low-level networking:** TCP/UDP, endpoints, неблокирующий ввод/вывод, управление ресурсами, ошибки/partial I/O, локальные тесты и профилирование.
- [x] **High-level networking:** сообщения с рамками/каналами, управление соединениями/сессиями, backpressure, корректное отключение/таймаут; сериализация игровых данных вне движка. Пример двух независимых клиентов/сервер, обработка недопустимых пакетов и тесты задержки/потери. Без ложных обещаний безопасности публичного сервера; транспорта криптографии не изобретать самостоятельно.
- [x] **Стабилизация всего:** чистая standalone/headless сборка, tests + sanitizer (ASan/UBSan), API smoke и реальные 2D/3D/audio/Lua/network примеры, сборка независимых примеров, нагрузочные тесты и измерения p50/p95 на целевом ПК. Документация сборки, минимальные примеры, все ограничения явно перечислены; ни один пункт не засчитывается только за объявление API.

Каждый модуль обязан быть самостоятельным CMake project с SRP; cache-friendly и memory-efficient код обязателен (AGENTS.md).

Работа идёт автономным циклом. После каждой подтверждённой итерации вести PROGRESS.md, обновлять конкретные критерии, локальный коммит и краткий итог в чат. При достижении всех критериев завершить цикл. Не смешивать чужие изменения и свои, не закрывать работающие приложения. Сборка до 4 ядер, остановка нагрузки при ≥84°C.

## Состояние согласованного ядра v0.1

Все критерии этого плана проверены в текущем scope Linux/OpenGL. Итоговые команды, точные измерения, зависимость GPU LeakSanitizer от системного SDL/GL/DBus и границы поддержки описаны в [docs/validation.md](docs/validation.md). Это рабочее ядро, не обещание универсального редактора, полного игрового контента, кроссплатформенного релиза или безопасного публичного multiplayer backend.

## Дополнение: RPC

- [x] Независимый модуль RPC над session/net: явные ID метода и вызова, двусторонние асинхронные запросы и ответы, обработка ошибок/таймаутов/отключения, bounded memory/backpressure, проверки wire format и реальный loopback.
- [x] Самостоятельная сборка, интеграция в aggregate target, примеры вызовов, измерения и sanitizer. Документация регистрации процедур, времени жизни и ограничений безопасности.


## Выделение чистого движка
- [x] Удалить бывший RTS-клиент, его контент и специфичные инструменты из активного дерева, сохранив Git-историю.
- [x] Корень репозитория Veingine: modules/, examples/, tests/, docs/. Все тестовые программы — самостоятельные CMake projects в examples/. Проверить полную сборку, headless и отдельные проекты после миграции.

## Дополнение: гибридная ECS
- [x] Независимый ECS CMake project: generational Entity handles, sparse entity location, archetype SoA, отдельные sparse-set pools, перемещение между архетипами без потери данных, swap-and-pop, query фильтры, явное управление памятью и границами.
- [x] Независимый пример в examples/ecs, агрегатная интеграция, тесты структурных изменений/лимитов/align/стабильности ссылок, sanitizer и измерение p50/p95 на плотном и sparse query.

## Дополнение: main loop и job system
- [x] Независимый main loop: монотонное время, fixed tick, interpolation, bounded catch-up/delta, управление stop/pacing и тестируемые callbacks; тесты синтетического и реального времени.
- [x] Независимый job system: постоянный bounded worker pool, parallel ranges, serial для мелкой/невыгодной работы, конфигурируемый grain/порог, безопасный shutdown, вложенные вызовы без deadlock. Измерения serial vs parallel, проверка потокобезопасности и ограничений.
- [x] Интеграционный пример examples/loop_jobs с ECS и выбором serial/parallel на основании замеров одинаковой нагрузки. Standalone/aggregate тесты и sanitizer.

## Дополнение: масштабируемая ECS и оптимизация памяти
- [x] Снять ограничение 64 типов: конфигурируемый реестр, списки component IDs произвольной длины, компактные сигнатуры, проверка 4096 типов и 129-column archetype.
- [x] Уменьшить reserved memory и горячие обращения: ленивые sparse pages, 12-byte location, реестр по числу зарегистрированных типов, компактные column arrays, streaming bulk initialization, query cache и однократный lookup. Явное резервирование sparse страниц.
- [x] Сравнить на одном железе старую и новую версию, аппаратные perf counters, память rare/dense workloads; regression, sanitizer и standalone/integration tests.

## Дополнение: пространства имён и структура публичного API
- [x] Собственный `veingine::<module>` namespace у всех 12 модулей; внешние типы явно квалифицированы, прежние плоские заголовки и API удалены без alias.
- [x] Тематические самодостаточные заголовки в `include/veingine/<module>/`, миграция исходников, tests/examples/docs; platform/window.hpp оставлен одним компактным API.
- [x] Автоматическая проверка layout/namespace и компиляция каждого заголовка отдельно с зависимостями его модуля; aggregate, standalone и headless sanitizer проходят.

## Очередь после полного аудита 7fbc268

См. [полный отчёт с воспроизведением и file:line](docs/code-review-2026-12-22.md). Исправления ниже отмечены по итогам повторного аудита после AssetServer; см. [подробный отчёт](docs/code-review-2026-12-22-round2.md).

- [x] R01: accept starvation при EMFILE.
- [x] R04/R05: truthful Lua budget status после native catch и audio owner identity; регрессионные тесты.
- [x] R02/R03: правильное RGBA alpha blending, 3D→2D cull state.
- [x] R06/R08/R09: READ/DRAW FBO restoration, version/swap interval failures, GL diagnostic boundary.
- [x] R07/R10/R11/R12/R13: conservative frustum, extreme projection, WAV channel layout, embedded NUL shader, корректный CLI parser и benchmark timing/counters.
- [x] P3/coverage: unique RPC poll owner, safe generations/foreign peers, OOM/pthread fault injection, network backpressure/malformed/IPv6 tests, GPU mask/viewport/readiness, actual acyclic CMake graph, standalone module/consumer checks.
- [ ] Packaging: install/export and versioned CMake consumer config, поддерживаемые минимальные зависимости и CI. Дополнительное профилирование реальных рабочих наборов / GPU streaming; долгосрочный malformed-wire fuzz/TSan. Не объявлять отсутствие всех багов только по CTest.

## UI для игр и будущего editor
- [x] Независимый `ui` core: configurable bounded frame buffers, stable pointer IDs/capture, clip/layout/scroll, style, panel/image/text/button/checkbox/slider/UTF-8 single-line edit, выделение, custom control и draw stream. FreeType atlas с caller-defined диапазонами и fallback.
- [x] Независимый `ui_gl` adapter: один contiguous upload, scaled scissor и правильное alpha blending/cull control; standalone UI workbench с SDL вводом и реальным GPU pixel test. ASan/UBSan/LSan core, actual font, examples, aggregate.
- [x] Bevy-inspired retained UI: Node и визуальные компоненты в ECS, typed dimensions, flex/grid, hierarchy/visibility/scroll/capture, draw без аллокаций в кадре; реальный GUI demo и GPU/sanitizer regression. CSS parser исключён.
- [ ] Дополнить ECS UI при необходимости: flex wrap, implicit grid, dirty layout, keyboard focus/accessibility, shaping. Не приписывать текущей реализации полный Taffy.
- [x] Первый рабочий standalone editor: ECS scene document, stable IDs/parent, имя/Transform/mesh asset, bounded history undo/redo, transactional save/load, hierarchy/inspector/viewport, real mesh AssetServer, AABB picking + selection outline, navigation, external Adwaita Light/Dark/High Contrast themes + custom theme popover. Проверка через реальные GPU и unit tests.
- [x] Schema-driven editor (native descriptors, external project schema, arbitrary POD ECS archetype/sparse components/tags), create child/duplicate/remove/edit + generic V2 codec, compact history, actual typed ECS access; asset browser refresh + triangulated OBJ import; Move/Rotate/Scale gizmos с live subtree preview и одной undo transaction. Реальные SDL/GPU регрессии. По уточнению владельца все операции уровня, schema/codec/preview, catalog/CPU mesh format/import перенесены в assets; GPU finalization и world bounds math — renderer3d; все операции в независимых модулях ядра; редактор только их клиент.
- [ ] Editor next: native camera/light/material component schemas, model/material/texture import glTF/PBR, multi-select, subtree transactions, drag/drop reparent, schema authoring, numeric vector widgets/checkbox, docking/native dialogs/focus/accessibility/play mode. Project runtime systems and generic script integration with authored ECS schemas (level loader already kernel API). Не добавлять app/game semantics в ядро.


## ECS-first runtime (уточнение владельца)

- [x] Required components: транзитивный граф, archetype/sparse, default bytes, существующее/явное значение важнее, цикл/дубликат/поздняя регистрация отклоняются. Атомарная вставка, bulk, reserve; Node UI использует зависимости.
- [x] Система расписаний ECS: fixed/update/render, зависимости, безопасные группы независимых систем, job pool только при выгоде; структурные изменения owner thread, тесты порядка и конфликтов.
- [x] ECS scene/transform, 2D и 3D render components и extraction/systems поверх существующих backend API; камеры, visibility, материалы, batching без дублирующего списка игровых объектов.
- [x] ECS audio sources/listeners, script components и network snapshot replication на известных entity IDs; жизненный цикл локальных систем по entity handles. Сетевой транспорт, RPC и Lua VM — низкоуровневые ресурсы, не отдельные scene worlds.
- [ ] Net replication: авторизованное создание/удаление remote entities, delta/interest, prediction/reconciliation и защищённый transport; текущая snapshot схема осознанно обновляет только заранее известные сущности.
- [x] Интеграционный пример ECS runtime (Lua/движение → render/audio → TCP snapshot → UI), тесты удаления/смены компонентов, bounded scratch и один world на симуляцию.
- [ ] Профилировать runtime под крупной реальной нагрузкой (dirty transforms/layout, audio batching, replication delta), масштабная нагрузка editor.


## Единые ECS модули (уточнение владельца)

- [x] Убрать пять параллельных *_ecs модулей: UI Node внутри ui, sound sources внутри audio, ScriptInstance внутри script, NetworkIdentity/codec snapshots внутри net, ECS render system отдельно внутри renderer2d/renderer3d. Общая scene::Visibility. Session transport helper в session, без цикла. Без alias и старых targets.
- [x] AssetServer: кастомные типы и загрузчики, bounded асинхронный I/O/decode, owner-thread finalize, refcount cache, typed handles, reload, budget, тесты и ECS integration (mesh/texture/PCM/Lua).
- [ ] Дополнить asset pipeline: explicit dependency graph, watcher/priorities, GPU byte/time-budget streaming, UI font/image assets, общепринятые codecs/importers.

## Повторный полный аудит 77be775
- [x] Исправить stale AssetHandle/canceled revive, confined Linux file read и native payload types, ECS descriptor validation, bounded worker failure cleanup, RPC peer lifetime, UI invalid-frame и лишнюю память, прежние R01–R13. См. docs/code-review-2026-12-22-round2.md.


## Третий полный аудит dd24010 (после editor)
- [x] Закрыть подтверждённые дефекты owner-thread Lua, callback resource context, clock reentry, sparse filter, RPC live-prefix, graphics finite/file/handle guards, UI input/scroll/UTF-8/GL state, transactional editor New/Open, точность inspector, theme/save file guards, обновление build resources и event handling примеров. Добавлены регрессии, сравнительные измерения и проверка 17 самостоятельных CMake-модулей. См. [отчёт](docs/code-review-2026-12-22-round3.md).
- [ ] Следующий отдельный этап: реальное масштабное профилирование editor/runtime и dirty-layout/transform propagation; готовить измеряемый benchmark реальных сцен, не менять алгоритмы без baseline. Дальнейшие задачи editor, asset pipeline, network lifecycle и packaging выше остаются открыты.

## Приоритет владельца (22:13)

- Editor: отложить дальнейшие функции до стабилизации ядра, текущие модули и проверенный клиент сохранить.
- [ ] **Приостановлено до выбора игры владельцем.** Реальный 3D dark fantasy RTS в `examples/dark_fantasy_rts` на публичном ECS/AssetServer/renderer/UI/LuaJIT/schedule API. Игровые данные принадлежат example; не засорять ядро правилами RTS. Использовать как интеграционный тест и источник измерений для дальнейшей оптимизации ядра.
- [ ] **Приостановлено.** Игровой loop, пользовательские приказы, бой, экономика, строительство, развитие героя/вариативные способности, противник, цель матча, визуальная проверка. Не маркировать полный RTS завершённым по одному smoke.
- [x] Четвёртый полный аудит 19 модулей и существующих клиентов после переноса schema/level/assets; закрыть подтверждённые ошибки, повторить сборки и санитайзеры.

- Следующая приоритетная работа ядра по результатам аудита: packaging/install/export, asset dependency graph и streaming GPU byte/time budgets, авторизованный lifecycle сетевой репликации, замеры runtime на будущей игре. Не выдавать прохождение тестов за готовый релиз движка.

## Veinbash — игровое приложение, отдельное от ядра

Концепция владельца от 22.12.2026: 3D dark fantasy RTS (Warcraft III + Factorio), SP/MP, 100 000+ одновременно активных юнитов. Игровые требования и этапы находятся в [examples/veinbash/DESIGN.md](examples/veinbash/DESIGN.md) и [examples/veinbash/ROADMAP.md](examples/veinbash/ROADMAP.md). Развивать необходимые общие возможности ядра параллельно, по результатам игрового нагрузочного теста или выявленной общей потребности. Игровые правила/контент не попадают в modules; editor остаётся отложенным. Не считать предыдущий черновик RTS готовой реализацией Veinbash.

## Пространственный индекс (общее требование Veinbash)

- [x] `modules/spatial`: независимый bounded XZ grid, stable exact radius/count/visitor queries и конкурентный immutable snapshot; O(cells+N) rebuild с повторным использованием памяти, атомарный отказ, standalone и sanitizer, локальный benchmark 100k. Игровые маршруты, выбор целей и разрешение конфликтов остаются в игровом клиенте, не в движке. [Контракт](docs/spatial.md).
- [x] Ускорение `scene::hierarchy_update` для массовых root transforms без ослабления validation/transactionality; повторный benchmark 100k и regression. [Замеры](docs/scene.md).

### Следующий проход Veinbash: точный контакт и движение (2026-12-23)
- [ ] Разделить точную позицию рабочей зоны и грубую route cell. Авторские доступы/сокеты на мешах деревьев, руды и зданий; конечный swept path и визуальный IK должны достать фактическую точку работы. Проверка кадрами с ударом/контактом, не только поднятым инструментом.
- [x] Сетка 1м: авторские зоны доступа, мост, production/recruitment и 3/3 самостоятельных рабочих подтверждены реальной GL-сценой. Следующий шаг — subcell доступ/иерархический путь для больших карт.
- [ ] Графика по пользовательским референсам: улучшить оригинальные ассеты, контактные эффекты рубки/добычи, естественные силуэты и PBR-слои/подачу, дальнейший UI WoW/WC3. Сравнение реального framebuffer и ручного сценария с референсом, 60 FPS cap и безопасная температура.

### Veinbash update 23 декабря 13:25
- [x] Сетка 1м native/actual production+crowd, естественные террасы/проходы, actual resource selection, grid/free placement и continuous unit ring исправлены.
- [x] Реальное melee: авторитетная атака, combat cursor, clip7, timing, simultaneous impacts, физический обход 20-step, поздний блокированный подход. Native 26/26 CPU, actual GL attack HP120→108/Stop PASS.
- [x] Общая ECS FIFO очередь приказов Shift+RMB: Move/Gather/Haul/Attack/Construction/Stop, сохранение принятого маршрута при отклонении нового, waiting/retry, generational targets, владение и отмена. Native 27/27, actual GL FIFO из 3 точек и Stop PASS.
- [ ] Attack-move с реальным обнаружением/выбором врага и продолжением маршрута, damage types, death lifecycle, precise work contact.
- [ ] Новые оригинальные HQ/terrain/HUD assets и actual references сравнить в полной сцене после интеграции; растительность/тени/читаемость юнитов продолжают требовать итераций.

### Следующая итерация после очереди: физический контакт инструмента
- [ ] Авторские геометрические точки/кромки инструмента и поверхности реального ресурса в метрах (дерево и руда, произвольные размеры/поворот). Парсинг/roundtrip через текущий native asset pipeline; generic данных, без веток по ID.
- [ ] Фиксированный simulation tick: swept contact кромки по живой поверхности, один work effect на валидный контакт, замах/промах ничего не меняют, Stop/ретаргет отменяют старый удар. При исчерпании правильный footprint освобождён, ресурсный баланс сохранён, different render cadence/headless дают тот же результат. Не выдавать ресурс из GPU/рендера или декоративной анимации.
- [ ] Actual QA: непрерывная последовательность подход→замах→контакт→восстановление для дерева и руды, реальные кадры 12/30/50/70м с тем же camera/exposure и точными сохранёнными Warcraft/Kenshi refs; проверить силуэт и кромку в grayscale, оставить восстановленную воду визуальным контролем. 60/20cap, no unattended owner GPU, сравнение не объявляет художественную приёмку.

### Приоритет владельца 14:24 (до физического контакта)
- [x] Живой портрет: выбранная реальная 3D модель, pose/equipment/material/team, отдельная bounded render target, без второй симуляции, реальные кадры.
- [x] Контекстный набор действий по возможностям сущности/смешанного выбора, глобальные команды отдельно, компактные кликабельные слоты; сохранить очередь и все игровые сценарии.
- [x] Живой мир: ветер гнёт траву/кусты/ветви, корни/стволы стабильны, тени совпадают с движением; река анимирована без изменения понравившегося вида. Temporal QA.
- [x] Реальные звуки из assets/audio и только разрешённых audio Downloads, WAV/AssetServer/ECS, вариации и actual motion/work/cargo events, bounded voice pool, dummy tests.
- [x] Утоптанная земля, умеренно увеличенное покрытие травы, GIMP исходники/native maps и matched actual references.

- [x] 14:29 Dynamic ECS time/weather, deterministic smooth lighting/fog/wind/rain and actual sight; native + actual GL temporal capture PASS. Recorded-only spatial audio tracked separately per owner 14:44.
- [x] 14:36 Aperiodic terrain texture patch sampling with deterministic UV transforms, overlap blending, PBR normal orientation and mip gradients; low-cost path, true actual A/B 12/30/50m. Sources: [Factorio FFF214](https://www.factorio.com/blog/post/fff-214), [JCGT randomized tiling](https://jcgt.org/published/0008/04/02/). Not exact Factorio algorithm.

- [x] 14:44 recorded-only spatial sound: no synth, real forest/rustle/rain/running-water sources, camera-height attenuation, owner recordings and explicit reviewed edits; exact CPU/GL integration PASS.
- [ ] Auditory acceptance on real speakers/headphones (not currently available); distinct surface-specific footsteps and more event-appropriate sounds after actual gameplay materials/actions. Preserve provided sources; do not generate or auto-trim recordings.
- [ ] Further visual refinement: WC3 material/silhouette clarity, more authored detail, contact shadows, nighttime local light and smaller readable UI. Approved grass geometry stays unchanged; compare saved frames.

- [x] 15:01 Sound audit: exact authored path/ground/bridge surface routing; sample-only layered material sounds; successful transaction stamps and rig contact markers (work/footfalls), no replay, large-tick tests; shared path geometry and actual GL integration. Context-specific combat/construction/special equipment sound stays unassigned until credible source+actual action timing.

- [ ] Future recorded sounds: verified physical sound for actual combat, construction, specialized equipment and terrain states only when suitable owner-provided samples and true contact semantics exist; no synthetic generator or unrelated glass/sand.

- [x] 15:19 coherent audio mix: authored per-variant gain, independent dynamic peak budgets and bounded density, before/after actual PCM and clipping stress, new CC0 source records where needed; full native/sanitizer/real client smoke. User feedback on audition to tune taste; no synth.

### 23 декабря 15:35 — приоритет ревью владельца
- [x] SRP клиента: 3574→53 строки entrypoint; отдельные runtime/diagnostic TU, один AssetServer, конфиги окна/погоды/аудио, общий ray-box.
- [x] Исправить подтверждённые дефекты безопасности и дублирования во всех проверенных подсистемах; regression tests, native aggregate + ASan/UBSan/LSan.
- [x] Независимая final actual GL (не owner GPU): 101/101 CTest, все 5 расширенных сценариев production/recruit/queue/combat/crowd/environment и альтернативные конфиги PASS, результат записан. Затем вернуться к текущим gameplay задачам (физический контакт инструмента), не возобновлять editor feature work.

### 23 декабря 15:59 — архитектура Veinbash
- [x] Убрать плоскую директорию: functional src, include paths, отдельные authoritative sim/CPU view/SDL client, guard и документация.
- [x] Устранить дублирование handle comparison, Lua validators, bootstrap waits, copied HQ/founding state, site budget, audio config/paths и runtime copy/query; native 79/79.
- [x] Независимая точная Cloud Werror 102/102 + пять реальных игровых сценариев, standalone CPU25/25 без SDL/GL, native 10/10 ASan/UBSan/LSan; итоговый commit.

- [ ] 23 декабря 16:21: finish integrated Veinbash playability slice and independent validation, see `examples/veinbash/ROADMAP.md`. Keep engine generic, ECS, asset-driven, 60 FPS cap.

### 23 декабря 16:43 — ECSDB и единая data-driven архитектура (приоритет владельца)
- [ ] Общий ECSDB на существующей schema reflection: произвольный набор компонентов, стабильное имя, привязка ECS ID, defaults, component-based Lua spawn и общий portable codec; тесты tags, разные layouts/IDs, strict malformed/rollback.
- [ ] Сетевой replicator должен применять тот же schema codec, без отдельных ручных codec для обычных компонентов; negotiated schema compatibility и ownership остаются обязательными.
- [ ] Level/Editor: общий ECSDB registry/codec вместо локальных schema tables и двойной сериализации, legacy level migration tests.
- [ ] Veinbash: единый каталог entity prefabs, компоненты Identity/Render/Health/Motion/Collision/Vision/Combat/Appearance/Inventory/Harvest/Construction etc; удалить фиксированные ActorDef/BuildingDef/ResourceDef и раздельные parser schemas; мигрировать gameplay, Lua, assets, UI и actual smoke. Убедиться что неподвижные/летающие/четвероногие/гибридные сущности отличаются составом компонентов, не типом объекта.
- [ ] Аудит всех остальных модулей на duplicated schema/state, hardcode и SRP, проверить native/sanitizers/actual GL, измерить hot path и сериализацию.
- [x] ECSDB initial generic native reflection binding/draft/Lua/portable codec + network common binding and field codec, native tests and independent earlier Cloud 105/105; latest integration and final validation pending.
- [x] Level V3 shared schema codec, native validator, V1/V2 migration, TRS descriptor in scene; targeted tests pass. Further generic ECSDB integration in editor requires removing context-specific component policy and preserving stable parent IDs.
- [ ] Runtime composition next: shared owner, health, motion, vision, attack, footprint, appearance-state, item inventory/authority, schema-bound and native-only ECS components instantiated once in same archetype. Remove Actor/Building aggregated runtime fields; no strings copied per individual, direct typed column queries, optional components not inferred from category. Maintain actual nav/logistics/combat/fog and 100k tests; validate ownership and physical overlay on removal/change.

### 23 декабря 17:11 — полное архитектурное ревью (не только prefab)
- [ ] Аудит всех production modules, editor, examples и Veinbash. Составить список подтверждённых проблем по file:line с ownership/authoring/runtime границами; не ограничиваться названиями структур. Удалять semantic hardcode и дублирование, а не переименовывать или оборачивать их.
- [ ] Привести ECS-first архитектуру к единственному авторитетному состоянию: компоненты описывают свойства и возможности, systems — запросы на нужные компоненты; `require` добавляет общие зависимости. Native-only handles/services допустимы только для runtime backend ownership, не сериализовать raw память/ID.
- [ ] Единый ECSDB/Schema для всех переносимых компонентов, Lua/сеть/сохранение/editor; custom schemas/assets extend registry and validators, no special-case component names in generic engine. Стабильные IDs и совместимость/проверка wire, typed dense queries в hot path.
- [ ] Аудит отдельных lanes: ECS/schedule/loop/jobs/spatial/assets/audio/platform; graphics/render/animation; UI/editor/level; schema/ECSDB/net/session/RPC/Lua; Veinbash content/economy/visual/client/physics/runtime. Исправлять реальными проверенными срезами без повторной реализации уже одной логики. Все critical safety/duplicate authority исправить прежде визуальной работы.
- [ ] Проверить поведение после каждого изменения: Werror aggregate и standalone, ASan/UBSan/LSan/TSan где уместно, реальные GL/dummy audio + user reference parity, synthetic 100k actual components with p50/p95/allocations, no owner GPU unless supervised. Никаких обещаний «вся архитектура исправлена» до конкретных регрессий по каждому найденному дефекту.

### 23 декабря 18:08 — независимое ревью Astra, HEAD 6c42fe5
Источник: новая часть [codex-code-review-2026-12-23.md](docs/codex-code-review-2026-12-23.md), 33 пункта. Текущая очередь объединена с архитектурным аудитом 17:11; исходный отчёт не редактируется.
- [x] #3 aligned required/default (bundle и single), #5 атомарная публикация репликации без частичного отказа записи, #33 checked const-контракты Scene/Audio/Renderer; native checked13/13 + scoped sanitizer5/5.
- [x] #1 сохранить правильный файл при неудачном Open / Save As; #26 prepared codec lookup/offset; typed asset binding; actual Cloud UI 3 themes/save-path/chooser, native+sanitizer.
- [x] #2 storage group reservation/progress/explicit terminal; #6 authoritative gather visibility; #7 exact shared physical/path geometry; native31/31+Cloud108/108 and extended scenarios.
- [x] #18 exact route clearance cache measured native10/10; Cloud basic/full/crowd/queue actual PASS; matched 8→1 fields (-87.5% bytes), p50 3.103→.563ms.
- [x] #19 copied snapshot batch, native10/10+paired 32-trial build count96→3, no per-actor added buffers; Cloud109/109 and actual full/crowd/combat/queue. Common allocation-free game sort and editor SRP real editor tests pass.
- [x] #4 recruit rollback; #20 pool creation with shared auto policy; #28 valid fixed-tick catch-up pacing; #8 optional Health, #29 after-death sight; native/Cloud regressions.
- [x] #21 resolved visual bindings; #30 clear/rebind stale LOD and actual world-facing visual child; native/Cloud.
- [x] #16 strict VRIG/VSKM V2 ordered identity/topology/bind and actual per-rig export, 51 skmesh/3 rig, all authored original clips preserved, 34/34 native plus Cloud110/110 including actual GL skin/shadow/LOD; real salvager cargo frame inspected, full/recruit/crowd/combat PASS.
- [x] #22/#32 shared inventory listing and presented row identity/paging; #27 minimized audio update; #24 actual nearest anchor work/counters, cached stationary selection. Native/Cloud.
- [x] #23 exact dirty marker stream from existing fog traversal, no duplicate ECS scans or idle raster/compare/upload, native8/8 and measured means128/100k; Cloud110/110 plus actual full/crowd all minimap pixels exactly identical.
- [x] #15 one authoritative map placement/harvest/Transform/native footprint and exact occupancy stamp, same entity on depletion; no old coordinate/UI authority, native31/31+Cloud108/108 full/crowd/combat.
- [x] #9 mixed prefab may instantiate as mobile when its actual circular Motion encloses Footprint; no static stamp or ConstructionState for mobile, invalid mobile HQ rejected at load. All 2,388 shipped map placements use 7 named ECS prefabs, schema-native Footprint instance override and exact placement stamp; native33/33 + sanitizer3/3, Cloud111/111 real full/crowd parity. Precise dynamic rectangle solver and runtime relocation are future gameplay capabilities, not claimed.
- [x] #14 actual independent presentation ECS for render/actor children/LOD/picking/portrait/camera/audio; authoritative digest across proxy churn, native31/31+Cloud109/109 real all scenarios. Separate authored view budgets/large-world dirty extraction remain optimization follow-up.
- [x] #10 actual InventoryCapacity/InteractionAccess components and per-prefab one capability record, v2 equipment_layouts/construction_plans, no dummy animal row; native31/31+Cloud109/109 real scenarios.
- [x] #11 one slot equipment model: actual working tool is a real occupied slot, same reserve/unreserve and visual binding, native32/32 + Cloud110/110 real GL and full/recruit.
- [x] #12/#13 registered local order/typed immediate authority, authored HUD labels/help/icons/keys/order, common capability/choice/target/cursor/dispatch and read-only preflight, stable portable single-actor schema via ECSDB; native/Cloud actual full/queue/combat. Arbitrary Lua-defined ability callbacks and real authenticated group/immediate network transport belong to next roadmap.
- [x] Actual unique ItemInstance core and physical corpse loot transfer: real native ECS identity/location/individual durability, commodities remain stack ledger, actual authority and conservation regression; native33/33 plus Cloud111/111 and full/recruit/combat. Shipped unique opt-in disabled until full production/repair/UI/persistence/remote path; no fake item creation.
- [x] #25 measured both batching variants, rejected (+68.4% peak payload or no reliable speedup); simpler serial startup with safe lease publication/release and progress-sensitive bounded polling, native4/4 + Cloud110/110 real GL.
- [x] #17 placement overlay actor occupancy scoped snapshot, exact direct parity, 128×441 5.683→.203ms and bounded bitset; native10/10+1/1 and Cloud110/110 real grid/free placement. Remaining logistics source-index/full UI profiling follow-up.
- [x] #31 explicit corpse inventory and separate live/retained quota; exact one-tick committed lethal hit journal even on completed task, native33/33 plus ECS sanitizer2/2, corrected Cloud110/110 and actual lethal visual/same-tick strike PASS.
- [x] Current audit closure: SRP movement/logistics/editor/ECS; shared heap sort; final HUD stale action/popup/optional stock/material pagination, retained-body skin packet cap. Exact cumulative 768 source/runtime hashes, 28 overlay stages, final Cloud111/111 actual GL and full/recruit/crowd/queue/combat/environment/lethal diagnostic. Future implementation/scale limits explicitly listed in new owner plan and docs/architecture-audit-2026-12-23.md; no claim project feature-complete.

### 23 декабря 19:34 — план владельца после завершения текущего ревью

Следующий этап разработки Veingine/Veinbash. Не отвлекаться от закрытия текущих подтверждённых дефектов и не считать проект готовым по результатам одного headless-теста. Сохранять CODING_RULES.md, ECS-first, общий ECSDB/Schema, LuaJIT, CMake-модули и отдельные namespaces, без STL/ООП/хардкода контента/дублирования, реальные измерения памяти и времени, 60 FPS cap и безопасное тестирование.

- [x] **Чистота проекта (первый безопасный этап):** tracked/active target inventory, пять подтверждённых устаревших generated V1 mesh copies убраны из build, generated /out/.cache/compile_commands игнорируются, безопасные build instructions GPU_TESTS=OFF, `veinbash_check_runtime_assets` строит клиент и сверяет 191 текущий ассет по SHA256; standalone Werror34/34, Cloud повторная проверка queued. Все исходные/untracked пользовательские файлы сохранены; 3 других старых build копии только предупреждение, без удаления неоднозначных файлов. Продолжаем очистку при появлении подтверждённого мусора.
- [ ] **Главное меню и UX Veinbash:** ECS UI (не отдельная логика поверх ядра), настройки (графика, звук, ввод, 60 FPS default), выбор карты из каталога, просмотр/включение/конфигурация модов с зависимостями и сообщениями об ошибках, подключение к серверу; оригинальный dark-fantasy/WC3/WoW-inspired UI, доступная навигация мышью/клавиатурой, масштабирование, реальные экранные smoke-тесты и скриншоты.
- [ ] **Консоль на ` (backtick):** общий расширяемый registry команд и типизированных параметров, история, фильтр/подсказки/autocomplete, LuaJIT scripts и регистрация пользовательских команд. Разделить локальные клиентские команды и разрешённые серверные команды; restricted Lua/лимиты памяти и выполнения, никаких произвольных remote eval/нативных FFI от клиента, никаких команд изменения серверного состояния без авторизации и валидации. Проверить malformed payload/права/лимиты/открытие и управление фокусом.
- [ ] **Popup-система** поверх ECS UI: универсальные модальные/немодальные окна, данные/стили/фокус/слои/закрытие/Escape, очереди уведомлений и подтверждения; без hardcoded конкретных окон в движке. **Debug popup** по зарегистрированной консольной команде: actual FPS/frame time (CPU, где доступно GPU), draw calls, triangles, simulation tick, память/ассеты, jobs/network counters по доступным данным; измерения без дорогого постоянного профилирования, отсутствующие метрики не выдумывать.
- [ ] **Сохранения:** версия/совместимость, ECSDB shared portable schema, stable-ID remap entity/prefab/item/owner relations; inventory/queue/production/fog/weather/RNG/clock и необходимые sim states, не сохранять raw pointers/handles или восстановимые spatial/route/render/audio caches. Transactional atomic writes, validation before load, старые версии/ошибки/повреждения/backup policy, roundtrip/replay deterministic digest on actual match. SP/load and authoritative server persistence share format, not client-side authority.
- [ ] **`vngpck` asset pack:** собственный versioned binary container with TOC/path/typed asset metadata offsets/sizes, deterministic packaging, integrity validation and bounded reads, optional measured compression/memory mapping or streaming via AssetServer; one loader/registry supports loose and packed resources without duplicate decoders. Explicit endianness/alignment/overflow/path normalization and load limits. Corruption/truncated/duplicate/path collision tests, actual performance/memory comparison against loose files and reproducible packages; no promise of acceleration without measurement.
- [ ] **Veingine Viewer** in `veingine/tools/` (inspiration Source 2 Viewer): standalone flexible utility for inspect/browse/search/preview/import/export/package/unpack vngpck and supported mesh/material/texture/animation/audio metadata; tool uses shared engine AssetServer/format codec, plugin/registered viewers for custom resources, no parallel parser or scene authority. Safe unpack confined to selected destination with no path escapes/implicit overwrite, UI usable and documented; actual package→viewer→unpack content and preview smoke tests.
- [ ] **Modding pipeline:** authored manifests/version/depends/conflicts/priority, data-driven component/prefab/actions/assets registration and mod configuration, shared schemas, LuaJIT bounded scripts, client/server compatibility and server allowlist of authoritative mods, hash/content version negotiation, helpful diagnostics and examples; test multiple mods and unknown/custom resources. Do not equate cosmetic and trusted server scripts.
- [ ] **Dedicated server:** separate CMake project/target in Veinbash with clean headless authoritative simulation and networking only; link dependencies verify NO renderer/GL/window/audio/UI or client-only presentation; single authoritative world. N-player sessions, stable identity, input commands/ownership/rate/bounds validation, authenticated sessions, server-managed economy/combat/creation/deletion, no taking arbitrary client state as truth. Disallow unauthenticated direct state writes and arbitrary remote scripts; interest/fog filtering and protocol negotiation. Test two and N clients, invalid/foreign/stale/over-budget input, disconnect/reconnect, consistent authority and resource/health conservation.
- [ ] **Client networking:** client-side prediction only for eligible local actions/motion, input sequence/ack, reconciliation/replay of unacked commands, interpolation of remote entities, authoritative corrections, bounded tick/debt/jitter handling; no predicted currency/HP/equipment becomes authority. Tests simulated loss/delay/reordering, client forged ECS locally changes no server result, server correction convergence, actual multi-process local matches, measured bandwidth and tick latency; no WAN/auth claims before genuine evidence.
- [ ] **Windows/macOS/Linux:** platform boundaries for clock/files/network/threads/window/GL and packaging, explicit toolchain presets/CI and artifacts for all platforms. Cross-compile is not execution proof; verify clean real OS builds/tests when available (Linux current primary, Windows and macOS native or CI runners). Document GPU/API requirements, dependency licensing and packaging, preserve performance and cap.
- [ ] **Content and usability iterative delivery:** maps/units/races/skills/resources/production/inventory/trauma/prosthetics/neutral camps/markets/squads, migration through actual mod/data pipeline and original art/audio. Frequent in-game real captures compared to supplied references, accessible UX and input, balanced audio. Keep engine generic; all gameplay in examples/veinbash, actual tested dedicated-client flow.

### 23 декабря 20:50 — процедурный мир (дополнение владельца)
- [ ] **Генерация карт по seed:** data-driven параметры карты/биомов (размер, высотность, гидрология, климат, почвы, растительность, залежи, нейтральные поселения/крипы), независимые детерминированные потоки случайности. Генерировать реальные terrain/placements/prefab ECS entities через существующие общие схемы, а не отдельную фейковую карту. Связные проходы, корректные мосты/броды, проверяемые стартовые позиции и доступ к базовым ресурсам для N игроков; ограничения и понятная диагностика для невозможных сочетаний. Seed + версия генератора + параметры в каталоге/настройках матча; authored карты остаются доступны. Тесты: повторяемый хэш одинакового seed, различия разных seed, проходимость/ресурсная достижимость, воспроизводимость сохранений/сервер-клиент, масштаб и реальные скриншоты.
- [ ] **Динамическая погода и климат:** переходы погодных состояний по авторским вероятностям/сезонам/биомам и симуляционному времени, детерминированные случайные длительности/интенсивности/ветер, день/ночь и сезоны; влияние на видимость, поверхность, звук и освещение, игровые механики через общие ECS компоненты. Не поллировать random каждый кадр и не привязывать к FPS: authoritative сервер генерирует погоду, сохраняет состояние RNG/расписание и реплицирует состояние клиентам, плавное клиентское представление. Тесты bounds, повторяемости, переходов, восстановления состояния и N клиентов; реальный тест графики/пространственного аудио с исходными лицензированными миксами.

### 23 декабря 21:06 — полноценный UI-модуль Veingine (дополнение владельца)
- [ ] **ECS-first UI toolkit общего назначения:** полноценные переиспользуемые компоненты/системы для Button, Label, Image, Checkbox/Toggle, Radio, Slider (целое/float, range/step, drag и клавиатура), TextInput/TextArea (UTF-8, IME, курсор/выделение, clipboard, placeholder, валидация), NumericInput, ComboBox/Dropdown, ScrollView/ScrollBar, TabView, List/Tree/Table, ProgressBar, Tooltip, Popup/Dialog, меню/контекстное меню, drag-and-drop. Перепроверить текущие immediate/retained реализации: общие примитивы layout/render/input/state, не создавать второй механизм для ECS; только одна модель focus/capture/hit-test/keyboard routing, правильная работа модальных окон, disabled/hover/pressed/active состояния и события изменения/submit/cancel. Bevy-like композиция и require, произвольные темы/стили, scalable DPI/anchors/layout; скин и конкретная политика приложения задаются данными, без хардкода игровых виджетов внутри движка. LuaJIT/Schema интеграция для модов (ограниченная, без прямой сетевой authority). Reusable examples: реальные настройки Veinbash с ползунками/полями, консоль, Viewer, editor позднее; не дублировать UI код в каждом приложении. Native regression for interaction/focus/UTF-8/invalid ranges/overflow, explicit memory budgets, large virtual lists/batching performance, actual graphical captures, full milestone suite.

### 24 декабря — уточнение прогресса нового плана (Cloud, ПК владельца offline)
- [ ] **Процедурная карта и погода (запрос 23.12 20:50):** seed/v1-v4, реальные harvestable объектов и bridge paths, старые геометрические fingerprints сохранены. V4 authored climate из seed/версии карты, v0-v3 старые последовательности; actual GL/local+remote, deterministic save проверены. Остались local weather cells/biomes beyond current v4 regime, сезоны/снег и art pass.
- [ ] **ECS UI toolkit (запрос 23.12 21:06):** реальные Popup, Frame, Slider, TextField, Checkbox, RadioGroup, ComboBox, VirtualList с одной ScrollPosition, file picker. Проверены клавиатура/фокус/disabled/resize/stale capture/actual SDL GL, 100000 логических элементов из128 pooled rows. Tooltip и прочие реальные потребители/UX дальше.
- [ ] **Cloud состояние, не релиз:** exact944 full153/153 Werror, реальный локальный Connect и protocol6 fog/deposits/Gather; client authority не используется. Файловые сохранения полного матча проходят byte exact +5 тиков, startup Save/Load UI дорабатывается. Viewer waveform/native mesh/pack/picker/reuse VirtualList проверены; настоящий skinned preview в отдельной проверенной ветке, интеграция следующая. Windows/macOS ещё не собраны; secure filesystem fallback не ослаблять.

### 24 декабря — актуальный проверенный статус 13:38 MSK (Cloud)
- [x] Optional TLS 1.3 transport in net/session, existing typed RPC framing, default OFF, ON/OFF/strict sanitizers and full exact1002 166/166 actual GL; certificate identity, timeout, downgrade and pressure tested. Game TLS integration and authenticated seat principal are still explicit remaining work.
- [x] Custom ECS mod schema runtime: typed fields/defaults/require from pinned assets, exact server/client/map compatibility, local and operator save roundtrip; actual SDL+TCP tests. Full remote arbitrary component replication/mod negotiation remains outstanding.
- [x] Standalone dedicated local sessions: authoritative persisted match with finite resources, four simultaneous seats, sequence/ownership/fog, authoritative environment and real Move/Gather/Attack/Haul/Stop. Production/recruit/cancel, actual auth, full graphical multiplayer and latency reconciliation remain in progress.
- [x] Exact route parent compression: 19.05% fewer route bytes in dense 100k actual fixture. No full-game 100k/60Hz claim; continue measured logistics/weighted route spikes and actual simulation budget.
- [ ] Portability first independent slice: monotonic Windows clock backend with common integer arithmetic tests and native Linux regression, Windows compiler/runner pending. Then matching aligned allocation/free, native socket and threading boundary, secure file handle operations preserving no-clobber and containment, platform dependencies and native CI; do not weaken safety or claim untested OS support.

### 24 декабря 14:16 — update
- [x] Actual local dedicated+client TLS transport, verified server identity, clean standalone graphical ON/OFF. Player seat authentication and non-loopback deployment remain separate.
- [x] Bounded eligible Move/Stop preview, latest authority correction and visible foreign interpolation (not full client simulation), actual delayed TCP, both SDL seats and exact Stop convergence. Actual remote contextual HUD in development.
- [x] Current Cloud root exact1038 171/171 strict Release Werror including actual GL, optional schema/mod authoring, finite production and persisted injury/support mechanics; owner desktop offline, native publication pending. Main software-GL smoke test-only timeout90 matches same packed scenario, real pass52.14s; runtime cap unchanged. Windows/macOS native not yet available.

### 24 декабря 15:06 — owner native grouped release
- [x] Exact1077 native Arch OpenSSL4.1 TLS compatibility, strict Release full build and explicit CPU-only 114/114. Published single verified 196-asset client and new dedicated/Viewer/vngpck tools; old runnable pair preserved. Owner real GPU startup, Windows/macOS native verification and public WAN remain pending.

### 24 декабря 15:53 — расширенная анатомия и защита (приоритет владельца)
- [ ] Data-driven дерево частей тела/сочленений для любой анатомии: независимые кисть, предплечье, плечо, стопа, голень, бедро, голова и дополнительные авторские части; авторская граница отсечения, потеря родительской части делает функционально недоступными её потомков без дублирования здоровья, жизненно важная потеря головы смертельна для соответствующего профиля. У каждого узла свои физические/игровые параметры и требуемые крепления. Не привязывать логику к именам человеческих частей.
- [ ] Типы урона/сопротивления из данных, локальное попадание и покрытие бронёй; различать травму, разрушение, отсечение и смерть, учитывать инструмент/эффект/материал. Не всякий урон способен отсечь часть, не вся броня покрывает всю конечность.
- [ ] Состояние каждой единицы экипировки отдельно от тела: потеря части до экипировки не обрезает и не повреждает новую вещь. Реальное покрытие/крепления/возможность носить на оставшейся части, физически отсутствующей опоры нет; цельный свободный рукав не исчезает по флагу тела. Урон по надетой вещи и потеря удерживающей части должны отражаться в её собственном состоянии/владении, не удалять или повреждать предмет без события; разъединение/падение/повреждение по авторской конструкции. Сохранение и сеть через ECSDB; не создавать отдельную копию инвентаря.
- [ ] Проверить последовательности: надеть до/после потери, снять/переэкипировать, перенести конкретный повреждённый предмет другому юниту, сохранить/загрузить; частичные и целые утраты, каскадные утраты, несовместимые протезы, смертельная часть, разный тип урона и покрытие, реальные визуалы/анимации. Измерить память/масштабирование; без хардкода расы и без фиктивной геометрии.
- [ ] 15:57 владелец: реальные ранения порождают логичные брызги/следы крови у существ с авторским кровеносным/жидкостным профилем. Событие после разрешения локального урона/отсечения, объём и вид из данных существа/типа ранения/материала защиты, не каждый удар автоматически даёт кровь. Персистентные пятна на реальной поверхности, переход свежая→высохшая по времени симуляции, погодное смывание/останавливаемые условия. Ограниченная память/частицы/пятна (пространственное объединение и бюджет), без бесконечных сущностей, серверная авторитетность/туман войны, сохранения и сеть через общий формат, оригинальные текстуры и фактические кадры. Не путать визуальный след с лечением/реальным HP; игровой эффект кровопотери, если есть, отдельное авторское правило.

### 24 декабря 16:41 — verified network/anatomy milestone
- [x] Protocol13 atomic chunked snapshots, low-FPS service, real remote work/cargo/portrait and Scarred1.4 local region visuals: Cloud181+6 actual, Arch118/118 CPU.
- [ ] Hierarchical anatomy, typed damage, unique equipment independent integrity and persistent fluid marks integrated gameplay/render/save/net. Isolated native/pure slices pass; further implementation required.

### 24 декабря 16:43 — запрос реального удалённого подключения
- [ ] Удалённый endpoint: клиент принимает авторский/введённый адрес назначения и проверенный порт, dedicated принимает явный bind address (по умолчанию loopback). Не подменять внешний адрес localhost, не открывать слушатель в публичной сети без обязательной TLS-проверки сертификата и аутентифицированного seat admission; безопасное управление приватными tickets, ограниченный pending pool, прежнее поведение loopback отдельно. Проверить строгие parser/API, реальный TCP/TLS loopback и отказ небезопасного non-loopback. Поддержка публичного WAN не подтверждается без реального внешнего соединения.
- [ ] Облачный сервер для владельца: текущий Cloud не предоставляет доступный публичный TCP endpoint; понадобятся авторизованный доступный host/network и проверенное внешнее соединение. Не запустить неподтверждённый или неаутентифицированный listener и не выдавать недостижимый адрес за готовый сервер.

### 24 декабря 17:01 — мир, действия, физическая экипировка и UX (приоритет владельца)
- [ ] Улучшить детерминированную процедурную генерацию карт: авторские биомы, распределение по высоте/влажности/температуре и переходы; разнообразные текстуры грунта, камня, травы, пепла, грязи/мха и других поверхностей, неповторяющиеся слои. Разные виды деревьев, кустов и травы с authored habitat/range/density, реальными ресурсными/коллизионными компонентами, LOD/инстансингом. Не засорять мир фиктивными неинтерактивными ресурсами; генерация по seed, корректные пути/места строительства, сохранения и синхронизация, визуальные сравнения с референсами и производительность на большой карте.
- [ ] Расширить набор оригинальных скелетных анимаций для различных способов добычи, переноски, обработки, атаки/защиты, движения и прочих действий. Выбор из данных по фактическому действию, инструменту, телосложению/скелету и состоянию экипировки/травм; фазы контакта, скорость и повтор синхронизированы с авторитетным действием, без визуального удара при отсутствии результата. Не одинаковая анимация для всех действий.
- [ ] Единая data-driven оценка физических возможностей: реальная масса переносимого/надетого, грузоподъёмность, распределение перегруза, подвижность и удобство снаряжения, состояние сустава/ткани, способность захвата/опоры. Из этих компонентов выводятся скорость и доступность передвижения, добычи, атаки и иных действий; авторские зависимости по анатомии/предмету/типу действия, без скрытых глобальных множителей и дублирования массы/здоровья. Проверять разгрузку/переэкипировку, накопление травм, тяжёлую броню, нехватку конечностей, сохранение/сетевую авторитетность и 100k производительность.
- [ ] Полноценный ECS popup инвентаря для юнитов, хранилищ, построек, трупов и других носителей: реальные объёмы/масса/ёмкость, точные отдельные экземпляры и их состояние, вкладки/сортировка/фильтр, слоты и экипировка, перенос/снять/надеть по фактическим полномочиям и доступу. Никаких фиктивных кнопок, дублирующих stock или произвольного выбора unique экземпляра. Удобный UI в заданном визуальном стиле, в том числе с клавиатуры/мыши.
- [ ] Уникальное пространственное аудио снаряжения по материалу, конструкции и фактическому действию (шаг, переноска, удар, получение урона, разрушение, отсоединение). Авторские наборы реальных записей; только проверенные, обрезанные, смешанные и сбалансированные семплы из разрешённой библиотеки/записей, без синтетической генерации. Синхронизация реального контакта/анимации, вес/дистанция/камера, ограниченный пул/приоритеты и баланс при больших отрядах; никаких лишних звуков при отсутствии события.
- [ ] Физически честное повреждение брони и её деталей: независимые экземпляры и секции, материал/покрытие/толщина/крепления и авторские пределы повреждения. Разные типы урона и направления влияют на реальный слой защиты, пробитие/деформацию/износ/отрыв только при соответствующем результате; не вся защита отлетает от любого удара. Отслоившаяся/потерявшая опору деталь сохраняется как реальный существующий предмет или авторский фрагмент с идентичностью и состоянием, если реализовано фактическое размещение в мире; не уничтожать/спавнить копии по флагу тела. Связать с анимацией, звуком, видимостью, сохранением/ECSDB и сетевой авторитетностью.
- [ ] При необходимости искать отсутствующие записи материалов/экипировки через Firecrawl (разрешено владельцем 17:02); использовать только лицензированные записи, не генерировать звук, ручная проверка/нарезка/микс, сохранять происхождение/лицензию. Уже доступные assets/audio и Downloads предпочтительнее, не заменять одобренные звуки без причины.


### 24 декабря 17:26 — Drag & Drop (приоритет владельца)
- [ ] Универсальный ECS-first drag & drop в UI-модуле: авторские источники/цели и типы payload, начало по порогу движения, pointer capture, визуальная обратная связь о допустимой цели, preview, drop/cancel/Escape, корректная работа с вложенными/модальными/прокручиваемыми интерфейсами. Не связывать UI-модуль с предметами Veinbash.
- [ ] Инвентарь использует общий механизм: перетаскивание конкретного ItemInstance либо явно выбранного количества стека между доступными контейнерами, на экипировочные слоты, снятие/замена, разделение стека и отмена. Не создавать/дублировать предмет или менять состояние в UI; только реальные транзакции авторитетной симуляции.
- [ ] Сервер проверяет владельца, актуальность item/slot, доступ/дальность, совместимость, массу/вместимость и количество, атомарное выполнение или отказ; клиентская подсветка не разрешение. При stale state, закрытии popup, смене сессии, отмене или отклонении сервером восстанавливать представление по authoritative state, без дублирования/потери.
- [ ] Тесты UI pointer/cancel/capture/scroll, точный перенос/экипировка/сплит, неподходящие/занятые слоты, нехватка вместимости, foreign/stale и повтор команды; реальный видимый SDL/OpenGL тест и отдельный серверный сценарий с задержкой, mod-defined payload/targets. Без хардкода и фиктивных действий.

## 24 декабря, 19:42 — очередность следующего milestone

- [x] Стабилизировать независимый сетевой поток (реальные TCP/TLS и остановка UI 4 с), общий ECS drag/drop, кольца выделения и компактный UI; Cloud 200/200 и native CPU/dummy 138/138 после правильного audio hint. Бинарник обновляется только после проверки и резервной копии.
- [ ] Подключить drag/drop к реальному инвентарю через MatchRuntime: точные уникальные экземпляры/прочность, совместимый пустой слот, снятие вещи; runtime-only ревизия против stale/ABA. Затем настоящий перенос/разделение между носителями и server authority. Улучшить UI/UX без текстового хаоса.
- [ ] Дожать травмы/протезы, независимые секции и отсоединение брони, кровь/высыхание/смывание, реальные анимации и записанные звуки материалов по физическому контакту; визуальные GL и сетевые проверки.
- [ ] Разнообразные биомы/растительность/грунт и процедурные карты; сверять реальные кадры с Warcraft III/Kenshi, не выпускать слабые пластмассовые ассеты.
- [ ] Полная синхронизация механик, WAN multiplayer, client prediction, переносимость Windows/macOS, реальные профили 100k; затем editor. Не считать CPU benchmark полноценной симуляцией+рендером 100k при 60 FPS.


- [x] Partial local stain visual acceptance: authoritative committed mark, actual terrain/deck depth, visible fog cells only, load wet/dry/rain wash, bounded dirty cache and explicit no-wire admission refusal. Real software GL 36/36/0 changed RGB pixels; both restored corpses correct on first frame.
- [ ] Remaining blood work: original readable airborne/impact effect, authored creature fluid quantities/appearance at RTS distance, multiple surfaces/profile variety and visible-only network replication with authoritative persistence, real GPU/profile QA. Do not mark the overall blood feature complete from the fixture.
- [ ] Next: rebase protocol14 effective speed onto existing independent worker (no replay or deadline regression); then exact worn armor/garment network state and validated inter-container DnD (no UI-only transaction).

## Физический инвентарь (референс DayZ, 24.12 20:26)

- [ ] Убрать абстрактную вместимость живого юнита: без соответствующей анатомии/захвата нельзя держать предмет; без реальной сумки, одежды с карманами или другого носителя недоступно хранение. ECS `inventory_capacity` принадлежит конкретному физическому контейнеру/уникальному экземпляру, не произвольному типу юнита. Экипировка/руки — отдельные авторские сокеты, не хранилище; здания/ящики используют ту же систему. Волк/другая раса получает возможности из компонентов и анатомии, не hardcoded class.
- [ ] Уникальное снаряжение и контейнеры: физические размеры предметов, сетка карманов/мешка, допустимая ориентация, отдельные слоты крепления; commodity stacks занимают реально авторскую площадь/объём, масса по всему дереву вложенности учитывается один раз. Один authoritative ledger на ECS-сущностях; предмет, надетый или в руках, остаётся точным экземпляром. Опциональная вложенность с запретом циклов, bounded depth/размер, атомарные транзакции, dirty revisions и пересчёт только цепи изменившихся контейнеров. Не добавлять общий фиктивный «backpack slots» на актёра.
- [ ] Потеря/снятие/разрушение одежды, мешка, ремня, части тела: содержимое не исчезает и не телепортируется; остаётся в реальном предмете либо явно переносится/падает с точным состоянием в мире согласно авторскому способу крепления. Тяжесть/ранения/комфорт влияют на действия из единого фактического load. Не создавать «новые карманы» при респавне.
- [ ] UI: вместо единого списка показать фактическое снаряжение/руки и раскрываемые карманы конкретных предметов с клетками, размером, состоянием, количеством и массой; рядом — доступные предметы на земле/реальные контейнеры, в центре настоящая модель персонажа. Визуальный язык Veinbash/WoW, архитектура доступа по DayZ, не копирование графики. Generic ECS DnD, точный перенос/поворот/разделение, мелкие быстрые действия, однозначные причины отказа.
- [ ] Серверная власть: на каждый перенос/экипировку проверять фактическое владение и достижимость, текущий слот/контейнер, идентификатор и ревизии обоих концов, отсутствие циклов, размеры, массу и свободную область; отказ атомарен, replay/stale безопасны. Клиенту только разрешённый обзор (не чужие карманы через fog), prediction лишь для интерфейса без авторитетного изменения. ECSDB единая схема для modding, save и wire.
- [ ] Миграция существующих save: не выкидывать вещи/сохранения, не добавлять невидимую сумку автоматически. Версионированный отказ или явно проверенная миграция с сохранением всех идентичностей и количества; предусмотреть реальное первоначальное снаряжение/доступный физический груз для authored starts, реальные работники и цепочки добычи.
- [ ] Приёмка: голый человек без одежды/сумки не принимает груз вне реальных рук; карманы дают только конкретную ёмкость; надевание/снятие заполненного контейнера сохраняет идентичности/массу/занятые клетки; путь контейнера после падения/передачи, запрет самовложения/переполнения/чужой кражи, save/reload точные, actual UI/GL на минимальном и широком разрешениях, настоящий локальный и сетевой transfer. Прежний DnD единичных предметов — основа, не финальная реализация.

- [x] Partial v14 effective-speed wire gate: immutable worker frame/real TCP and TLS, authority load/zero/recovery, actual graphical zero/held cargo/drop/unloaded. Opt-in armor/stains still rejected. Full grouped release and presentation residual interpolation remain pending.

## 25 декабря — следующий этап

- [x] Same-container actual local DnD and runtime semantic revision; exact unique/commodity reservation, cancel/stale/ABA and input focus tested.
- [x] v14 effective-speed projection and independent worker with actual local TCP/TLS/GL. Full Cloud202/202 + native139/139. 
- [ ] Физический inventory DayZ: отдельный проверенный native authority prototype (slot-only body, actual unique bag contents) пока не входит в игру; ECSDB authored integration, руки/грузчики, вложенность/сетка, физические падения, versioned saves and network/UI required.

