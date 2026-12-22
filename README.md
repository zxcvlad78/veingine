# RTS Engine

Собственный C++20 движок для оригинальной 3D RTS, вдохновлённой Warcraft III.
Не используются Godot, Unity и чужие игровые ресурсы. SDL3 отвечает за окно и ввод, OpenGL за графический API, GLM за математику.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
ctest --test-dir build --output-on-failure
./build/rts
```

Диагностическая сцена: ЛКМ / рамка — выделение, Shift — добавление, ПКМ — перемещение,
WASD / стрелки — камера, колесо — масштаб, Esc — выход.
Симуляция отделена от графики, дискретные команды и порядок обработки детерминированы.
Диагностические кубы не являются игровыми художественными ресурсами.

GPU/input smoke test: `./build/rts --smoke`.

## Диагностические способности

Выделить один синий юнит. Shift+1…8 изучает способность за очки, 1…8 применяет её к клетке под курсором; текущее здоровье, мана, очки и изученные навыки отображаются в названии окна (звёздочка означает изученный навык).

1. Cinder — урон и горение.
2. Detonate — урон по области и дополнительный урон по горящим (требуется Cinder).
3. Frost — урон и замедление по области.
4. Mend — лечение союзника.
5. Ward — щит союзника.
6. Purification — очищение от горения и замедления (требуется Mend).
7. Blast — урон по широкой области, стоит 2 очка.
8. Sanctuary — щит и лечение союзной группы (требуется Ward, стоит 2 очка).

Ресурс assets/rules/combat.rts описывает все эти навыки, стоимость, дальность, цели,
перезарядку, область, условия и эффекты. Автоматические базовые атаки, опыт, полноценная панель навыков и финальная графика ещё не реализованы.

Графическое направление: [Dark fantasy](GRAPHICS_STYLE.md). Источники моделей: [ASSET_CREDITS.md](ASSET_CREDITS.md).
Встроенные RTM1 меши можно воспроизвести из исходников через `python3 tools/bake_gltf.py` (NumPy, Pillow). Для обычной игры конвертер не нужен.

Архитектура: `rts_sim` не зависит от окна и GPU; `rts_view` содержит математику камеры; platform управляет SDL; renderer управляет OpenGL; main связывает ввод, тики симуляции и рендер.

Headless: `cmake -S . -B /tmp/rts-headless -G Ninja -DRTS_BUILD_CLIENT=OFF && cmake --build /tmp/rts-headless -j4 && ctest --test-dir /tmp/rts-headless`.
GPU-замер: `./build/rts --benchmark 120` (время отправки рендера и завершения GPU, не FPS).

LuaJIT modding: [MODDING.md](MODDING.md). Пример: `./build/rts --mod mods/ember_order.lua`. Для сборки необходим LuaJIT 2.1.

Собственный C++ — процедурный стиль: структуры, свободные функции, явное освобождение памяти, ограниченные типизированные шаблоны без STL и объектных иерархий. Проверка `procedural_style` входит в CTest. Внешние библиотеки: LuaJIT, SDL3, OpenGL/GLEW, GLM.

Client/scenario visual and input profile: `assets/client.cfg`. Override using `--profile path/to/client.cfg`; authored skill and status definitions in `assets/rules/combat.rts` or Lua API v2.
