# Veinbash — roadmap

Цель описана в [DESIGN.md](DESIGN.md), обязательный визуальный стандарт —
[GRAPHICS_STYLE.md](GRAPHICS_STYLE.md). Корневой приоритет сейчас — стабилизация
Veingine ([план движка](../../ROADMAP.md)); игра остаётся независимым example.
Детальная предыдущая история и чек-листы: [history](../../docs/history.md).

## Игровой функционал

- [ ] Производительность полного fixed-tick мира ≥100k юнитов, а не только
  ECS/renderer benchmark. Оптимизировать массовый pathfinding, shared flows,
  доступ к целям/строениям, congestion и реальные отрядные приказы.
  V228: 100k actual CPU MatchRuntime (expanded Lua worker fixture),
  group orders, fog, extraction/combat and conservation verified; simple
  first moving tick 641→98ms, dense active median55ms/p95 147ms.
  Stable 20Hz dense and full production content still open; profile
  weighted routes and logistics spikes next. V229 reduces isolated
  weighted field build from 54.4 to 47.2ms warm, group issue 218→190ms
  in 100k fixture; full dense p95/first not improved. V230 exact
  weighted LOS query ~2× faster; dense first active tick281→143ms,
  p95 146→130ms, p50 53→55ms. Collision tail latency and stable
  full 20Hz dense remain open. V231 avoids 1.47M redundant dense sweep
  callbacks, exact blocker decisions; dense p95 138→131ms, p50 53→54ms.
  V232 avoids377k repeated grid sweeps in dense local repairs; p95
  164→150ms, p50 58→60ms; exact edge retry behavior. V233 reuses 514k
  exact narrow/wide edges and 345k static checks; dense first tick183→164ms,
  p95 149→150ms. V234 exact fog bounding on million-cell map; standalone
  dynamic fog9.0→6.6ms, dense full p95 149→140ms, p50 52→51ms.
  V235 removes duplicate live-motion predicates in native simulation:
  standalone100k homogeneous2.964→2.439ms, mixed1.834→1.610ms;
  dense full p95 164→139ms, p50 49.5→52.3ms (regression), exact state.
  V281 skips actual empty sparse exclusion predicates and collects live
  actors without per-row Corpse lookup. V282 cached exact membership in
  existing command scratch and skips already sorted handles, actual
  100k mixed selection sorted/reversed group issue84.989/78.798→62.101/
  64.563ms; actual MatchRuntime simple123.321→117.193, dense205.806→
  181.475ms. Exact memory, destinations, movement/fog/stock. Dense active
  p95 133.975→123.081ms but first active tick135.587→157.022ms.
  Remaining scheduling/collision tail latency and production scale open.
- [ ] Data-driven расы (люди и нечеловеческие существа), навыки/магия,
  командиры, мораль, фракции, множество типов урона/сопротивлений; никаких
  специальных ActorDef/BuildingDef или hardcoded категорий.
- [ ] Полноценная физическая экономика: добываемое окружение, обучение и
  экипировка рабочих, склады, цепочки производства/переноса, рынок,
  содержание, артефакты, нейтральные здания, пленники и прогрессия.
- [ ] Расширить opt-in анатомию/травмы/протезы и броню с физической потерей
  частей, корректные последствия для действия/движения и реалистичные
  предметы/руки/контейнеры. Инвентарь DayZ без магических карманов,
  drag/drop, экипировка и близлежащие предметы; совместимость save/network
  и реальное отображение модульного тела во всех позах.
- [ ] Процедурный мир: биомы, зрелая генерация и баланс карт, погода/день/ночь,
  влияние ландшафта, возобновление/вырубка, крипы, туман войны, крупные
  карты и сетевое воспроизведение. Не выдавать проверку seed за готовую графику.

## Presentation and UX

- [ ] Warcraft/WoW readability + Kenshi dark fantasy: оригинальные модели,
  hand-painted PBR, полноценные анимации, живой ландшафт, вода/трава,
  материал terrain anti-tiling, частицы/кровь, читаемые силуэты и LOD.
  Сопоставлять реальные кадры с референсами; не объявлять текущий визуал финальным.
- [x] V304: actual physical inventory grid uses core ECS scrollbar instead
  of passive manual thumb; 1280×800/960×540 real SDL input and exact item
  drag/conservation, independent grid authority. Overall UI/UX remains open.
- [x] V305: actual retained console log scroller with stable ring
  sequence, anchor preservation, keyboard/pointer focus and resize, real
  SDL commands/IME/save/debug regressions. Visual UX/native OS IME open.
- [ ] Удобные WoW/Warcraft-like панели, контекстные действия и курсоры,
  живые портреты, реальные minimap/selection ring под юнитом,
  понятные popup, drag/drop, меню, настройки, моды, консоль/debug и
  инвентарь без текстового хаоса. V297: консоль на единственном ECS TextField,
  общий предввод menu/quantity и защита raw shortcuts; фактические SDL
  тесты пройдены, визуальный UX и native OS IME остаются открыты.
- [ ] Пространственный записанный звук, тайминг контактов, громкость,
  экипировка/окружение; новые лицензированные записи, ручная проверка
  и микс, никаких генераторов или выдуманных источников.

## Multiplayer and release

- [ ] Authoritative dedicated server + N-player stress, client-side prediction,
  reconciliation, per-peer visible data, permissions, WAN/TLS and abuse tests;
  игра по сети не позволяет произвольное редактирование состояния клиента.
- [ ] Сохранения всех реальных механик, проверка совместимости модов/схем,
  паковка vngpck, Viewer, Windows/macOS builds и реальные release checks.
- [ ] Контент, баланс, UX и финальная художественная приёмка. Не публиковать
  ассеты с неподтверждёнными правами.

Проверенные частичные этапы перечислены в [PROGRESS.md](PROGRESS.md) и
[модульных документах](docs/README.md). Лимиты 60 FPS и тепловая безопасность
обязательны, не заменять бинарник пользователя на каждый внутренний коммит.
