# Veinbash — прогресс

Сводка на 26.12.2026. Все предыдущие подробные записи с замерами, датами,
отзывами владельца и ограничениями сохранены в Git:
[история](../../docs/history.md). Текущий журнал изменений ядра:
[корневой PROGRESS.md](../../PROGRESS.md).

## 28 декабря — V312

- Независимая загрузка текстур PBR, курсоров и записанных PCM-ассетов
  через один bounded startup group, native queue capacity, откат новых
  refs при любой ошибке; зависимый материал только после готовых текстур.
  PCM ограничен фактическим числом worker-потоков, без роста пика для
  production one worker; при двух worker остаётся измеряемый tradeoff.
- 1000 реальных client.lua variants, one worker/cap8 median59.015→
  31.645ms, exact resident bytes and digest. Actual authored audio,
  one worker/cap8 37.197→40.405ms, peak4323540B unchanged.
  Two workers/cap8 49.951→37.155ms, staging peak4323540→8643438B.
- Actual first rendered frame ECS menu Start, same seed0/generation2,
  nine paired Cloud runs1110.255→1173.598ms (+5.7%, 4/9).
  Не заявляется ускорение всего запуска; 9 кадров совпадают с двумя
  существующими RGB-вариантами baseline. GPU пользователя не проверялся.
- Werror CPU289/289 (60.84s), GL56/56 (271.92s), ASan/UBSan4/4
  (2.56s), actual native AssetServer group TSan1/1 +5 repeated passes. Бинарник не заменён; общий UI/UX открыт.

## 28 декабря — V311

- Убрано принудительное SDL_Delay(1) в ожидании каждого готового
  ресурса при старте. Используется native AssetServer completion wait
  с тем же общим timeout, ошибками, отменой, сохранением retained leases.
- Реальные 1000 последовательных загрузок client.lua: median1232.841→
  38.286ms (32.2×); реальный ECS menu Start до первого отрисованного
  кадра/capture той же карты seed0 generation2, seven paired Cloud
  SDL/Mesa runs:1266.934→1180.776ms (-6.8%, 5/7). Все 7 кадров
  совпали с существующим baseline RGB вариантом; GPU пользователя и
  FPS не перепроверялись.
- Werror CPU288/288 (287 in 73.19s + font fixture 0.04s), GL56/56 (363.89s),
  AssetServer ASan/UBSan21/21 (1.54s), focused native TSan4/4 (0.77s), five repeated native wait tests (0.50s).
  Бинарник не заменён. Независимые загрузки пока остаются последовательными;
  реальная группировка и общий UI/UX ещё открыты.

## 28 декабря — V305

- Retained ECS VirtualList/Scrollbar истории консоли вместо ручного
  индекса, единый ScrollPosition; лог-кольцо сохраняет sequence ключи,
  новый вывод следует за хвостом только при чтении хвоста/submit.
  Перезапись кольца сохраняет доступный якорь, если читается старый вывод.
  Данные текста не копируются; idle не перестраивает строки/геометрию.
- Actual SDL/Mesa1280×800/960×540: drag/track/wheel/Home/End, отмена
  capture при старой ревизии, фокус rail отделён от TextField.
  Clear сбрасывает диапазон, реальные команды/сохранение/IME/debug работают;
  исправлена stale-layout ошибка из первого регресса. Диагностика вынесена
  из production overlay (441→333 строки).
- Werror CPU281/281, actual GL56/56; ASan/UBSan4/4 (37.11s) including
  model/save/console/debug; no LSan. Бинарник не заменён. UI/UX и native
  OS IME остаются открытыми.

## 28 декабря — V304

- Настоящий retained ECS Scrollbar на физической сетке инвентаря;
  старый пассивный thumb и duplicated range removed. Grid retains sole
  ScrollPosition, rail не перекрывает item hitboxes; один UI node и handle удалены.
- Изолированная записанная Lua fixture (3 физических контейнера;
  4-й уникальный предмет в контейнере), actual 1280×800/960×540 SDL/Mesa.
  Scroll range288/428, drag/Home/End/wheel, хвост доступен, ни одна ревизия
  ledger/identity/durability/placement не изменилась от прокрутки; реальный
  drag затем перемещает тот же предмет в ячейку (2,0).
  При выборе пустого actor rail скрыт. Проверены реальные кадры, не финальный
  визуал: fixture uses diagnostic existing authored meshes and isolated data.
- Werror CPU281/281, GL56/56; focused ASan/UBSan4/4 (22.28s), no LSan.
  Бинарник пользователя не заменялся. UI/UX ещё требует большой доработки.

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
