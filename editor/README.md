# Veingine Editor

Самостоятельное приложение редактора, не модуль runtime. Использует публичные API ECS, scene, assets, renderer3d, ui, ui_gl и platform. Авторские сущности находятся непосредственно в ECS world документа. Камера/свет viewport и GPU handles — временные данные; UI Node/Interaction хранятся в отдельном инструментальном ECS world и не сериализуются.

## Запуск

Из корневого проекта:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build build -j2
./build/editor/veingine_editor --demo
```

Без `--demo` открывается пустой документ. Sample data `assets/sample.vein` и `cube.mesh` — диагностический контент, не часть ядра; Save требует явно заданный путь к файлу. Для существующего проекта:

```sh
./build/editor/veingine_editor --project /path/to/scene.vein --asset-root /path/to/assets
```

Самостоятельная сборка:

```sh
cmake -S editor -B /tmp/vein-editor -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build /tmp/vein-editor -j2
ctest --test-dir /tmp/vein-editor --output-on-failure
/tmp/vein-editor/veingine_editor --demo
```

`VEINGINE_EDITOR=OFF` отключает инструмент в aggregate build; `VEINGINE_RENDER=OFF` также исключает его. Зависимости: существующий SDL3/OpenGL 3.3, FreeType, Fontconfig; системный Adwaita Sans выбирается Fontconfig, `--font FILE` задаёт собственный шрифт. `--size W H`, `--max-objects N` (1..4096, default 128) и `--history N` (0..4096, default 128) настраивают ограниченные ресурсы приложения.

## Работа

- **New / Open / Save:** в нижнем поле Scene file ввести путь к .vein (Enter применяет значение); Open загружает, Save сохраняет. Новая сцена, открытие и закрытие требуют повторного действия, если есть несохранённые изменения. Ctrl+N, Ctrl+O, Ctrl+S.
- **Scene:** + добавляет пустую сущность, − удаляет выбранную листовую сущность. Родитель с детьми защищён от случайного удаления. Вложенность дерева соответствует Parent; ID устойчивы при undo/redo/load.
- **Inspector:** имя, Parent ID (0 — корень), путь к модели относительно asset root, Translation, Rotation XYZ в градусах, Scale. Клик по полю, ввод/вставка, Enter — применить, Esc — отменить. Стрелки/Home/End/Delete/Backspace/Ctrl+A/Ctrl+V работают в активном поле. Rotation хранится как quaternion. Ctrl+Z и Ctrl+Shift+Z/Ctrl+Y — undo/redo.
- **3D Viewport:** правой кнопкой орбита, средней панорамирование, колесом zoom, F — фокус на выбранной сущности. Левый клик выбирает origin markers или ближайшее пересечение луча с реальным world AABB загруженной модели. Выбранная модель получает контур AABB. Это coarse selection, не per-triangle GPU ID picking. Временно незагруженная, неверная либо сингулярная модель не подменяется фиктивной геометрией; сохраняется маркер сущности.
- **AssetServer:** поле Mesh asset принимает путь к native Veingine mesh относительно `--asset-root`. Без параметра корень — assets рядом с executable. File path нормализован, абсолютные/parent traversal/symlink отклоняются. Load asynchronous, GPU finalize на главном потоке, смена path/удаление/reload документа освобождает lease. Дополнительная bounds metadata извлекается из валидированных вершин; один GL mesh owner.
- **Темы:** кнопка Theme открывает popover со всеми загруженными темами. Готовы Adwaita Dark, Adwaita Light и High Contrast. `--themes DIR` указывает папку внешних .theme, `--theme "Adwaita Light"` либо `--theme FILE` выбирает стартовую тему. Скопируйте один из файлов `themes/*.theme`, задайте имя, 20 семантических цветов и 7 метрик. Полный строгий `key = value` формат; unknown/missing/duplicate/malformed отклоняются; текущая тема сохраняется при неудачном переключении. Цвета viewport/grid/axes/selection тоже из темы. Каталог читается на старте, не на каждом кадре. Только обычные файлы тем; FIFO и другие специальные файлы не блокируют редактор. Сборка обновляет комплектные данные рядом с executable без ручной реконфигурации.

Визуальная основа: официальный [GNOME HIG UI Styling](https://developer.gnome.org/hig/guidelines/ui-styling.html), [Header Bars](https://developer.gnome.org/hig/patterns/containers/header-bars.html), [Typography](https://developer.gnome.org/hig/guidelines/typography.html). Это оригинальный Adwaita-подобный стиль поверх собственного ECS UI, а не GTK/libadwaita widgets или точная копия темы.

## Формат документа и границы

`VEINDOC\0` version 1, little-endian lengths/IDs/float32, без raw struct dump. Stable-ID index, Name, asset path, Parent, Transform — редактируемые данные. GlobalTransform рассчитывается через scene hierarchy; undo/redo bounded per-edit records, не копия всего мира. Invalid parent/cycle/invalid UTF-8/invalid path/truncated file/overflow отклоняются; load строит staging ECS world и публикует только целиком валидный документ. При Open/New старый документ и история остаются до успешной привязки нового viewport. Save отклоняет уже существующие symlink/FIFO/устройства, пишет temp в той же директории, flush/fsync файла и rename; не заявляется гарантия пережить любое отключение питания (directory fsync не реализован). Runtime-only camera/light и render handles не сохраняются.

Текущая версия — рабочий scene editor, не готовый универсальный аналог Godot/Unity: нет generic reflection/custom-component codecs, inspector произвольных компонент, asset browser/import pipeline/glTF, transform gizmo drag, multi-select, docking, полноценных native file dialogs и keyboard accessibility. Эти функции остаются в ROADMAP. Перетаскивание объектов и изменения parent сейчас через inspector, не drag-and-drop. Не поддерживается загрузка произвольного native кода.

## Проверка

`veingine_editor_document_test` проверяет CRUD, историю, parent/cycle, некорректные данные и транзакционный load. `veingine_editor_theme_test` — parser/контраст/ошибочные файлы. `veingine_editor_viewport_test` — реальные mesh pixels, CPU AABB pick, outline/resize/theme/focus/orbit/pan/zoom, empty/singular transform, изменение mesh path, undo/reload ECS без изменения authored данных при навигации. Три GPU smoke проходят ECS UI: выбор, ввод имени и translation, create/remove, undo/redo, смена темы из popover, save/load и выбор модели в viewport.
```sh
./build/editor/veingine_editor --smoke --capture /tmp/editor.bmp
```
