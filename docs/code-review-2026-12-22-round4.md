# Четвёртый аудит Veingine — 2026-12-22

База `e71d72c`. Владелец приостановил RTS и дальнейшую разработку editor; проверены текущие 19 модулей и существующие клиенты, без включения локального черновика `examples/dark_fantasy_rts`. Не заявляем, что конечный список означает отсутствие всех багов.

## Подтверждённые проблемы и исправления

| Область | Проблема и исправление |
|---|---|
| `net` / `session` / `rpc` | `SO_ERROR=0` у несоединённого TCP сокета или после чтения ошибки не гарантировал соединение. `getpeername` теперь проверяет peer после `SO_ERROR`. Ошибочные poll/encode_view сбрасывают возвращённые borrowed views, не оставляя stale pointers. Реальное воспроизведение Linux: после `ECONNREFUSED` второе чтение SO_ERROR вернуло 0, `getpeername` — ENOTCONN. |
| `schedule` | Повторный последовательный обход всех edges для каждого выбранного vertex и проверки batch. Adjacency list (тот же 8-байтный Edge), latest predecessor position; порядок и конфликт read/write сохраняются, edge processing O(E), выбор vertex по-прежнему O(S²). |
| `ecs` | `initialize_row` сначала зануляла весь payload, потом полностью его перезаписывала. Теперь копирование полезных байтов однократно, padding всё ещё обнуляется. |
| `schema` | Невалидные defaults native custom schema могли создавать данные, непригодные для сериализации/редактирования. Проверка finite, bool, UTF-8/terminator; directed overflow parse rejected. |
| `level` | Preview мог принять stale Document при повторном использовании адреса и не защищал временно изменённые Globals от структурной мутации/замены через API callback. Уникальная identity, document mutation guard, ECS structural lock; оригинальные globals возвращаются даже при false visitor. Raw destruction of borrowed world remains prohibited by contract. Duplicate custom schema keys validated by sorted scratch instead of O(n²); staged document load rechecks file size/mtime/ctime before publication. |
| `assets` | Native mesh encode мог частично перезаписать destination при позднем неверном индексе/nonfinite vertex; проверяет всё до записи и не принимает overlapping buffers. CPU OBJ and native geometry already belong assets. |
| `assets` / `graphics` | Native texture header/CPU decoding migrated from graphics to neutral `TextureData` in assets; checks dimensions, channels, lengths, overflow, detached arena, one owned pixel allocation. Graphics only GPU upload. |
| `assets` / `audio` | Native PCM and strict WAV CPU decode migrated to neutral `PcmData` in assets. Direct file API validates size before one owned allocation, mixer wrapper transfers ownership; asset worker decode is independent of audio device. Mixer finalizes clip and retains explicit memory limit. Native encoder rejects overlapping buffers; malformed/detached input rejected. Direct file decoder rejects FIFO, checks input file mutation and validates decoded budget before allocation (malloc instrumentation). |
| `assets` catalog | Pinned child directory could be renamed outside root during recursion: nested candidates now resolve via shared rooted `openat2`, and inode identity checked before publication/descent. Snapshot, not atomic filesystem read. |
| `renderer3d` | float matrix intermediate overflow from large terms that cancel (e.g. FLT_MAX * ±2) previously yielded NaN. Accumulate in double before narrowing; genuinely unrepresentable result stays explicit nonfinite. |
| `platform` | Attempt to create invalid second GL context could lose current first context. Restore previous current context on failure, maintain SDL video lease. |
| `ui` | Invalid font/glyph metadata, NaN and overflowing extents silently collapsed to zero and published success. Shared validation now rejects them before layout/draw publication. |
| `editor` | Unchanged frame unconditionally recomputed complete layout/interaction/CPU tessellation over reserved UI entities. Dirty flags and unchanged-value skips reuse draw stream. No new editor features; level and asset operations remain engine APIs. |
| `CMake` | Dependency checker previously ignored engine links hidden in generator expressions/local wrappers, and did not verify actual target source ownership. Inspect implementation and interface links, reject foreign compilation units and uninspectable engine links. Fixture tests cover positive direct modules and four negative cases. |

## Измерения Schedule

Synthetic cold compile-only, compare `e71d72c` and updated code on same Arch machine, GCC `-O3 -DNDEBUG`, pinned core 1, same ECS/jobs libs. 4 warmups + 32 fresh schedules, two alternating passes B→N→N→B, allocation and registration outside timed interval. Each vertex has empty access list and explicit edges; for layered graph every vertex in layer depends on every vertex in previous layer, reverse registration order; all expected batch counts checked.

| Workload | baseline p50 / p95 (мкс) | new p50 / p95 (мкс) | allocated bytes |
|---|---:|---:|---:|
| 256 systems, 255 edges (chain) | 64.85–64.95 / 65.71–79.92 | 27.97–27.98 / 28.01–33.11 | 23,992 → 25,024 |
| 256 systems, 3840 edges (16×16 layers) | 547.12–547.76 / 585.88–622.84 | 36.20–36.23 / 38.25–40.60 | 52,672 → 53,704 |

Около 2.32× и 15.1× по медиане, +1032 B (4B × 256 systems + pointer). Не runtime FPS и не доказательство ускорения произвольной сцены.

## Итоговая проверка

- Release aggregate: 58/58 (повторено после финальной cleanup правки).
- Headless Release -Werror: 34/34. Все 19 standalone CMake projects Release -Werror: 33/33.
- ASan/UBSan: CPU 43/43 c LSan, GPU 15/15 без LSan (известный сторонний SDL/GL/DBus finding). Targeted level sanitizer 2/2 после последней cleanup правки.
- TSan: assets 7, jobs 1, schedule 1, script 2 = 11/11.
- Clang Static Analyzer 25 production TUs; diagnostic potential leak in unpublished document init failure clarified/fixed, rerun targeted file zero warnings.
- CPU sampled максимум 70°C, pinned cores 1–4, -j2.
- Сохранённые локальные files `compile_commands.json`, `out/` и неактивный draft RTS не staged.

Открытые области: install/export packaging, asset dependency/streaming, удалённое создание/удаление сущностей и delta replication, GPU/CPU profiling на настоящей будущей игре.
