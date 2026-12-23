# Veingine Editor

Самостоятельный CMake application для создания уровней на ECS, только UI/ввод/инструменты поверх публичного API ядра, а не отдельный runtime или копия игрового мира. Схемы — `veingine::schema`; документ, операции и формат — `veingine::level`; каталог, CPU mesh format/OBJ import и local bounds данных — `veingine::assets`; GPU upload и world bounds/culling — `veingine::renderer3d`. Все эти модули независимы от editor. Авторские сущности и компоненты находятся непосредственно в ECS world документа. Камера/свет редактора и GPU handles — временные данные; UI Node/Interaction хранятся в отдельном инструментальном ECS world и не сериализуются.

## Запуск

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build build -j2
./build/editor/veingine_editor --demo
```

Без `--demo` открывается пустой уровень. `--demo` загружает диагностические данные из `assets/sample.vein` и пример проектной схемы `assets/project.schema`; записать demo можно только в явно указанный файл. Для собственного проекта:

```sh
./build/editor/veingine_editor --schema /path/to/project.schema \
    --asset-root /path/to/assets --project /path/to/level.vein
```

Отдельная сборка:

```sh
cmake -S editor -B /tmp/vein-editor -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build /tmp/vein-editor -j2
ctest --test-dir /tmp/vein-editor --output-on-failure
/tmp/vein-editor/veingine_editor --demo
```

`VEINGINE_EDITOR=OFF` отключает инструмент; `VEINGINE_RENDER=OFF` исключает его. Зависимости: SDL3/OpenGL 3.3, FreeType, Fontconfig. Контент поставляется рядом с executable. `--font FILE`, `--theme NAME|FILE`, `--themes DIR`, `--size W H`, `--max-objects N` (1..4096, default 128), `--history N` (0..4096, default 128), `--max-assets N` (1..4096, default 1024), `--asset-depth N` (1..128, default 32) настраивают рабочие ресурсы.

## Создание уровня

1. `+` добавляет корневую сущность, `Child` добавляет ребёнка выбранной сущности; Delete/`−` удаляет лист. Родителя с детьми нельзя случайно удалить. `Duplicate entity` или Ctrl+D копирует выбранную сущность со всеми присутствующими авторскими компонентами, под тем же родителем, с новым ID. Перемена Parent ID проверяет существование и цикл.
2. Inspector перечисляет **весь реестр схем**: у отсутствующего optional component кнопка Add, у присутствующего — Remove и редактируемые свойства. Name, Parent и Transform — структурные нативные схемы пространственного документа, Mesh — отдельный optional компонент. Все проектные типы и теги приходят из `--schema FILE`. Ни перечисление полей Transform, ни переключатель по известным компонентам в UI больше не существуют. Измените [файл схемы](../docs/schema.md), чтобы добавить новый тип/поле без перекомпиляции; загрузите редактор с этой схемой. Пример Health/Light settings — только произвольные authored demo data, без встроенной игровой логики или управления реальным светом.
3. Добавьте Mesh, выберите поле пути, откройте Assets и кликните ресурс. Каталог перечисляет обычные относительные пути внутри выбранного корня; файлы и папки symlink не отслеживаются, FIFO исключаются. Путь применяется только к типизированной ссылке после успешной проверки соответствующим зарегистрированным загрузчиком; обычный текст не меняется. Refresh assets обновляет каталог. `.mesh` — существующий нативный формат; `.obj` — импорт геометрии в CPU worker AssetServer, без записи конвертированных файлов. Поддерживаются треугольники, positions, UV, нормали, абсолютные/относительные индексы; при отсутствии нормали рассчитывается flat face normal. N-gons, вырожденная/невалидная геометрия, mixed UV и превышение бюджета отклоняются. MTL/textures/smoothing не импортируются; это статическая геометрия, а не полный DCC pipeline.
4. Выберите сущность в viewport или hierarchy. `Move (G)`, `Rotate (R)`, `Scale (S)` — манипуляторы осей/колец. Перетаскивание отображает реальное движение геометрии и поддерева; на время owner render pass изменяются только производные GlobalTransform, которые восстанавливаются до возврата. Авторские Transform, history и revision не изменяются до release. Одна операция Undo на жест; Esc, потеря фокуса или смена контекста отменяют. Move учитывает basis родителя, Rotate/Scale — локальные оси; rotation использует screen tangent, не точное ray-plane кольцо. Для непредставимых/сингулярных матриц остаётся явный wire preview; нулевой scale восстановите через inspector. Вид сверху/сбоку отдельной ортографической панели пока нет.
5. Поле Open / Save As path содержит вводимый путь, заголовок — текущий открытый документ. Open/Ctrl+O меняет рабочий путь только после успешной загрузки и привязки. Save/Ctrl+S сохраняет текущий документ, Save As/Ctrl+Shift+S сохраняет по введённому пути. Новый файл публикуется без перезаписи; существующий требует повторного подтверждения, которое сбрасывается при изменении пути, документа или целевого файла. Для несохранённого документа Save использует тот же защищённый сценарий.  New/Ctrl+N очищает документ после подтверждения unsaved changes. Ctrl+Z и Ctrl+Shift+Z/Ctrl+Y — Undo/Redo. Ввод значения: Enter — применить, Esc — отменить; Ctrl+A, Ctrl+V, Home/End, arrows и Backspace/Delete. Rotation представлена точными quaternion X/Y/Z/W из нативной схемы; вращать визуально удобнее через gizmo.

Навигация: RMB — orbit, MMB — pan, wheel — zoom, F — focus. Picking использует origin marker и world AABB, не triangle-exact. Невалидный/незагруженный asset сохраняет маркер и явный status; фиктивная геометрия не подставляется.

## Схемы и уровень

[`schema.hpp`](../modules/schema/include/veingine/schema/schema.hpp) — неизменяемые `Schema`/`Property` с ключами, label, POD layout, ECS storage, defaults, required. Поля `f32/f64/i32/u32/i64/u64/boolean/text:N` и теги. Native clients могут передавать массив schema descriptors; `document_component_id` возвращает реальный ID текущего ECS world, который нужно reacquire после load. Parent в inspector представлен stable ObjectId, а фактический `scene::Parent` — ECS entity handle, поэтому адаптер сериализует именно stable ID. Документ владеет авторскими данными; caller не изменяет их через borrowed ECS. SchemaFile lifetime должен охватывать документы/undo/load. Форма UI ограничена явным техническим пределом 16 384 узлов и 512 bytes single-line text property; большие неподдерживаемые схемы отклоняются, не обрезаются молча.

`VEINDOC\0`, version 3 — stable IDs, component keys, shared portable binary schema payload/signature; V1/V2 читаются для миграции. Никаких raw structs, addresses или runtime type IDs. Все авторские схемы используют один generic codec, зарегистрированные компоненты могут загружаться в другом порядке. Unknown schema, missing required component, field/type mismatch, invalid value/cycle/truncated input отвергаются без замены текущего документа. V1 старых сцен читается (не записывается); load в staging ECS world. Save temp+fsync файла+rename и проверка existing regular target; создание нового файла использует атомарный RENAME_NOREPLACE. Подтверждённая замена не является файловым compare-and-swap: directory fsync и враждебная concurrent path replacement после проверки не гарантируются. Ключи схем, размеры wire и смещения snapshot кэшируются один раз на операцию, не на каждый компонент объекта. Runtime-only data исключены. History — bounded per-edit records; для удаления/duplicate сохраняются только фактически присутствующие payloads, не весь мир. `document_history_payload_bytes` измеряет динамический объём undo/redo.

## Темы

Adwaita Dark, Adwaita Light и High Contrast — внешние `.theme` файлы, 20 семантических цветов и 7 метрик. `--themes DIR`, `--theme FILE` или имя темы. Строгий `key = value`, invalid/unknown/duplicate/missing отклоняются. Theme переключает инструментальный UI, не меняет уровень. Визуальная основа: [GNOME HIG UI Styling](https://developer.gnome.org/hig/guidelines/ui-styling.html), [Header Bars](https://developer.gnome.org/hig/patterns/containers/header-bars.html), [Typography](https://developer.gnome.org/hig/guidelines/typography.html). Это собственный ECS UI, не GTK/libadwaita widgets.

## Проверка и границы

Standalone тесты модулей ядра `schema`, `assets`, `renderer3d`, `level` проверяют схемы, scalar roundtrip, обычные файлы каталога, асинхронный OBJ decoder, ECS CRUD/duplicate/history/compact payload/transactional V1/V2 persistence. Отдельные тесты редактора проверяют тему и реальные GPU-модели. Viewport test проверяет все три gizmo, rotation/nonuniform parent, фактическое движение rasterized поддерева и побайтовое восстановление local/global после preview, несколько authored archetypes одновременно с MeshRenderer, save/load и rebind. Три SDL smoke теста проводят настоящий UI workflow с редактированием arbitrary schema: Name, Transform, child, custom add/remove/edit, duplicate, asset refresh/OBJ assignment, undo/redo, save/open и theme switch.

```sh
./build/editor/veingine_editor --smoke --capture /tmp/editor.bmp
```

Это редактор пространственных ECS-уровней, а не законченный аналог Unity/Godot. Отдельно остаются multi-select, drag-and-drop reparent, subtree duplicate/delete transactions, numeric vector widgets/checkbox, native file dialogs, docking, keyboard accessibility, GUI schema authoring, camera/light/material editing и полноценный common-format pipeline (glTF, PBR/texture import), project-specific runtime systems and scripted behavior in play mode (сам level codec уже является API ядра). Схемы описывают данные; не создают игровые системы автоматически. Большая сцена требует измерений, а не обещаний FPS.

### Typed asset selection

Asset catalog assignment uses only a property with `asset_kind` / `asset:KIND:N`. Ordinary text values (including entity names) never change from catalog selection. The registered mesh loader validates actual confined bytes asynchronously, and the property changes only on success while the original document generation, revision, entity, field and input are unchanged. Escape/selection/edit cancels the lease. Unsupported kinds remain portable text references; the chooser copies the path instead of claiming compatibility. Refresh catalog only rescans the directory snapshot. Reload scene meshes explicitly re-reads currently bound paths, deduplicating shared handles, retrying failed loads and preserving last valid geometry if new bytes are invalid. The bounded AssetServer queue is pumped by normal viewport drawing; this does not change document history.
