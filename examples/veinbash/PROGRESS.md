# Veinbash — прогресс

Сводка на 26.12.2026. Все предыдущие подробные записи с замерами, датами,
отзывами владельца и ограничениями сохранены в Git:
[история](../../docs/history.md). Текущий журнал изменений ядра:
[корневой PROGRESS.md](../../PROGRESS.md).

## Проверенные части

- Shared CPU MatchRuntime и authored Lua/ECSDB prefabs/компоненты; отдельный
  graphical client, headless dedicated server и remote client.
- Размещение HQ, реальные приказы, ограниченная добыча/логистика/строительство,
  склады, производство, обучение/экипировка; navigation и congestion
  уже работают на тестовых сценариях, дальнейшее улучшение необходимо.
- Сохранения и mod profiles; отдельные opt-in физические системы inventory,
  body/trauma/prosthetics, armor, mobility, ground items/custody и blood/stains.
  Точная матрица возможностей зависит от профиля — см. [docs](docs/README.md).
- UI: контекстные действия, адаптивный HUD, настоящая minimap, portrait,
  inventory popup, drag/drop, консоль/debug; визуальный уровень не принят.
- Мир: детерминированная procedural map на отдельных версиях генератора,
  туман войны, циклы суток/погоды, вода/трава/растительность, recorded
  spatial audio, реальные PBR/skin/shadows/LOD. Новые художественные
  ассеты и полноценная визуальная приёмка остаются в работе.
- Local authenticated TLS, проверенные remote snapshot/commands, protocol14
  и отдельный сервер; WAN публичный хостинг и полный N-player масштаб не подтверждены.

## Последняя регрессия V185

Cloud SDL/Mesa software GL: реальный клиент прошёл старт/добычу, 9 timber
за 27.70 simulated seconds, harvesting/skin/fog/audio contact timing,
9 contacts/99 particles, 60 FPS cap. Headless dedicated 60 ticks,
2405 entities, dropped time 0, transport disabled. Это не FPS на GTX,
не полная game simulation 100k, не WAN. Текущий бинарник владельца
не обновлён. Core stability имеет приоритет; актуальный план
[ROADMAP.md](ROADMAP.md).
