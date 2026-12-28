# Veinbash — прогресс

Сводка на 26.12.2026. Все предыдущие подробные записи с замерами, датами,
отзывами владельца и ограничениями сохранены в Git:
[история](../../docs/history.md). Текущий журнал изменений ядра:
[корневой PROGRESS.md](../../PROGRESS.md).

## 28 декабря — V297

- Консоль использует единственный retained ECS TextField, без второго
  редактора. Предввод SDL в консоли, адресе/порте, seed карты и количестве
  инвентаря не меняет подтверждённое значение, не выполняет приказов,
  команд и переносов. Первый клик по Confirm отменяет предввод; следующий
  действует обычно. Проверены реальные SDL/Mesa кадры консоли 1280×800
  и legacy quantity dialog 960×540, локальное подключение и отказ.
- Весь root CPU274/274 и GL52/52, UI ASan/UBSan13/13 и реальный клиент SDL/Mesa ASan/UBSan3/3; это не визуальный
  редизайн, не native OS IME и не полная проверка физического переноса UI.
  Река pixel-equivalent V296. Пользовательский бинарник не заменён.

## 28 декабря — V293

- Клиент и dedicated server при отменённой загрузке сначала завершают
  worker-потоки AssetServer, затем штатно освобождают Content и pinned
  schema bundle. Живые immutable leases теперь блокируют уничтожение
  сервера. Проверен реальный задержанный декодер при отмене загрузки,
  V3 save, локальный TLS admission под ASan/UBSan и реальные SDL/Mesa
  кадры. Подробнее — корневой PROGRESS.md; пользовательский бинарник
  и графика не изменены.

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
