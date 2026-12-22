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
