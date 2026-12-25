# Veinbash — план реализации и проверок

Концепция: [DESIGN.md](DESIGN.md). Самостоятельный клиент Veingine. Не переносить игровые правила в ядро. Код движка и игры: правила [AGENTS.md](../../AGENTS.md), C-style C++20, ECS-first, без ООП/STL/хардкода, шаблоны допустимы; LuaJIT для моддинга. Не ставить отметку за заглушку, объявление API или количество строк.

## Архитектурные требования

- Одна авторитетная игровая модель ECS для SP/MP; фиксированное время симуляции, последовательность событий/команд, seeded RNG и явно определённый порядок конфликтующих действий. Рендер, UI и звук читают состояние; игра не зависит от окна. Headless запускает те же системы, что игровой клиент.
- Контент: валидируемые Lua/ассеты, стабильные идентификаторы определений, ссылки проверяются на загрузке, произвольное число определений в пределах явных ресурсных бюджетов. Отличать неизменяемые общие определения от компактного изменяемого состояния ECS. Завершение загрузки до публикации; атомарные ошибки/диагностика, версия форматов и mod manifest. Никаких скрытых фиксированных списков юнитов, рас, урона, ресурсов или способностей. Нативные системы выполняют общие операции; LuaJIT расширяет поведение через ограниченный понятный API. Не вызывать Lua на каждом юните каждый тик без профиля и необходимости.
- Hot path: SoA/archetype iteration, sparse pools для редких компонентов, компактные ID вместо строк и heap-объектов, reusable bounded buffers; не резервировать inventory/abilities каждого юнита на все существующие определения. Состояние членства, заказов, запасов и сохранения имеет один источник истины, кэши явно инкрементально обновляются/сбрасываются. Измерять allocation count, cache misses, RSS/peak, фазовые timings и фактическую загрузку потоков. Не добавлять общую прослойку лишь ради будущих гипотетических случаев.
- Simulation scale: spatial index, локальное соседство, обработка только затронутых районов/событий, иерархические/групповые маршруты, переиспользование общего пути и локальное разделение бойцов. Никакого global O(N²) обхода всех пар, отдельного полного A* для каждого бойца на каждом тике или перерасчёта всей карты из-за одного дерева. Снижение частоты редких процессов допустимо, только если корректность сохранена. Jobs для реально независимых крупных батчей, фиксированные барьеры и детерминированное слияние результатов; structural ECS mutations в безопасных фазах. Выбор алгоритмов подтверждать сравнением профилей, не утверждать конкретный алгоритм до замеров.
- MP: определить протокол авторитетного сервера, права игрока, проверку команд, совместимость контента, bounded queues, снапшоты/delta/interest в пределах наблюдаемого мира; контроль пропусков, reconnect и ошибок. Для SP использовать локальную авторитетную симуляцию, без дублирующей игровой реализации. Не передавать полный мир 100k каждый кадр. Детерминизм проверять для replay и независимых запусков; lockstep/replication и частоты обновления выбираются по результатам измерений, не обещаны заранее. RPC от Veingine — инструмент, а не разрешение клиенту изменять состояние мира. Безопасность публичного сервера и защиту транспорта проверить отдельно.
- Общие недостающие механизмы (например spatial queries, массовая навигация, инстансинг/LOD, работа с ассетами, profiling и сети) улучшать параллельно в соответствующих engine modules, только после выявления общего требования или измеренного узкого места. Сохранить standalone CMake, SRP, namespace veingine::<module>, отсутствие игровых зависимостей. Editor пока не развивать. Новые engine API сопровождаются независимыми регрессиями.

## Очередь (пока не выполнена)

- [ ] **0. Baseline**: отдельный `examples/veinbash/CMakeLists.txt`, headless и 3D entry point на публичных API. Описать стартовый сценарий и валидируемые definitions. Сначала измерить текущий ECS/jobs/renderer/net на базовых задачах; проверять реальные игровые системы, не только миллион пустых сущностей. Старый незавершённый `examples/dark_fantasy_rts` не считать готовой игрой; переиспользовать только проверенные универсальные ресурсы/код, не переносить хардкод.
- [ ] **1. Пространство и управление**: карта, выбор/размещение главного здания, picking/selection, очередь приказов, маршруты, столкновения/разделение, отряды и командиры. Нагрузочный тест массового одновременного движения, blocked paths, изменившийся ландшафт и восстановление команд. 3D клиент видит тот же world.
- [ ] **2. Экономическое ядро**: data-driven recipes, склад, инвентарь, работники, обучение, экипировка, резервирование, добыча, доставка, производство, строительство. Вертикальный игровой сценарий: дерево и железо, от поиска месторождения и кирки до доставленного продукта и строения. Тесты отсутствующих инструментов/входов, заполненного склада, конкурирующих заказов, гибели/смены задачи работника, conservation товаров и потерь, отсутствие телепортации.
- [ ] **3. Бой**: атаки, типы повреждений/сопротивления, героям/командирам — способности/предметы, развитие, артефакты и создание в кузнице; валидировать произвольные сочетания и многократное применение. Отряды, morale, паника/бегство/давка; визуальные эффекты отдельно. Тесты тысячи определений и реально допустимые комбинации, а не тысячи копий/пустых ID.
- [ ] **4. Экология и мир**: terrain/visibility/FoW, огонь/вырубка, порча/загрязнение, день/ночь, лагеря нейтралов, таверны, рынки, фонтаны, лаборатории. Снабжение/потребности как anti-snowball; проверить последствия обрыва снабжения, повышения цены, изменения проходов и потери лидера. Первая сбалансированная игровая итерация с несколькими действительно отличающимися фракциями и достаточным собственным контентом (точный состав согласовать позже).
- [ ] **5. Multiplayer и моддинг**: ранние headless/command/replay регрессии на каждом шаге, затем полные сессии из независимых процессов, авторизация команд, рассинхронизация, reconnect, версия/manifest, save/load, несовместимый мод, fuzz/negative inputs; сверка итогового авторитетного состояния. Демонстрация добавления юнита, расы, рецепта, типа урона и навыка модом без изменения движка или перекомпиляции игры (при использовании существующих операций).
- [ ] **6. Нагрузка и оптимизация**: наращивать 1k → 10k → 100k+ активных юнитов уже с этапа 1, но итоговый тест смешивает маршруты, логистику, бой, способности, мораль и окружение. Нет пустых entities/инстансов, выключенных ключевых систем или подсчёта уже погибших единиц для достижения 100k. Все юниты участвуют в симуляции с проверяемыми результатами. Реальные измерения frame/tick p50/p95/p99, память/пиковые аллокации, bandwidth/CPU/GPU; отдельный headless, видимый 3D, MP. Предварительный ориентир 20 Hz simulation и 60 FPS presentation при подходящем LOD на целевом ПК; не объявлять достижение до измерений и уточнения бюджета. Публиковать конфигурацию, карту, состав workload, число тиков, железо, температуру, настройки, commit и ограничения. Продолжать оптимизацию по профилям; отдельные микро-бенчмарки не считаются свидетельством 100k готовой игры.
- [ ] **7. UX/контент/релиз**: качественные оригинальные 3D ассеты, понятный интерфейс, горячие клавиши, визуалы, звук, полный цикл матча SP/MP, обучение, настройки, баланс, тесты ошибок/долгих сессий, упаковка. Не маркировать релиз только по прохождению unit tests.

## Дополнение: мир и социальная симуляция (Kenshi как ориентир)

- [ ] **Население и навыки (этапы 1–3):** индивидуальное компактное состояние, обучение и прогресс из реальных событий работы/боя; травмы, восстановление, мораль, сохранение истории значимых событий. Проверить, что новичок может стать ветераном без особого класса героя, а недопустимые или пустые события не дают бесконечный опыт. Определения навыков/потребностей произвольны, rare state sparse, без большой таблицы на каждый юнит.
- [ ] **Социальное состояние и экономика людей (этапы 2–4):** наём, содержание, захват, удержание, труд, освобождение, обмен/выкуп, побеги/сопротивление и отношения. Состояние/принадлежность проверяются авторитетной симуляцией, без дублирования человека или телепортации при переходе между статусами; проверить дефицит снабжения, смертность, побег/освобождение, последствия для производства и дипломатии. Нет специальных веток по ID расы или государства.
- [ ] **Анатомия и травмы (этапы 2–3):** data-driven topology и функции частей тела (произвольное число, общие immutable definitions, компактное индивидуальное состояние, sparse активные травмы); локальное попадание/сопротивления, кровопотеря/боль/переломы/ампутации/лечение, функциональные последствия и согласованные визуальные изменения. Тесты: повреждение ноги ухудшает движение, утрата руки исключает требующее её действие, лечение действительно меняет состояние; другая анатомия без изменения C++ типов. Нейтральная симуляция работает и вне видимости; не обходить все части всех юнитов каждый тик без реальной необходимости.
- [ ] **Протезы и медицина (этапы 2–3, 7):** производственный рецепт/торговля/инвентарь и совместимая установка/замена, функции, масса и состояние из единственного определения предмета, состояние живого тела сохраняется. Проверки: несовместимый протез отвергается без потери предмета, установленный возвращает конкретную функцию, его поломка/снятие/потеря питания (если применимо) действительно её отнимает; учёт уникального экземпляра, save/load и сетевой replay, визуальное соответствие. Убедиться в бюджетах памяти и тиков при 100k.
- [ ] **Честная экипировка (этапы 2–3, 7):** один экземпляр предмета, снаряжение/переноска/износ/ремонт/трофеи, фактические свойства и визуальные mesh/material из одного источника. Проверить, что снятие/утрата предмета меняет и расчёт, и отображение; читаемость скриншотов крупного плана и масштаба RTS, корректный LOD.
- [ ] **Посткатастрофический живой мир (этап 4, 7):** оригинальная история мира, руины/следы прошлого, уникальные общества с политической экономикой и конфликтами, события и последствия в симуляции. Авторский лор/арт отдельно от ядра и конфигурации алгоритмов. Не задавать финальные расы и причину катастрофы без последующего дизайна.

## Художественный pipeline (уточнение владельца 23:18)

Обязательный стандарт: [GRAPHICS_STYLE.md](GRAPHICS_STYLE.md). Не считать ранний статичный low-poly client приемлемым итоговым визуалом.

- [ ] Общий PBR/hand-painted asset pipeline: текстуры albedo/metalness/roughness/normal/emissive, корректное управление цветом и mip/LOD, data-driven team mask, оригинальные качественные ассеты с различимыми материалами и крупными деталями. Сравнение фактических кадров с референсами на 30–70 м.
- [ ] Направленный и локальный свет, тени, дымка и day/night, привязанные к общему времени; огонь, печи, факелы, магические эффекты с видимым источником и состоянием. Проверки реальных кадров и GPU time.
- [ ] Модульные скелеты/сокеты и видимые реальные предметы/грузы, травмы/протезы, анимации, различимые силуэты ролей и батальонов/знамён; четыре художественные направления контента, расширяемые ресурсами. Приёмка игровой смены предмета/травмы/протеза и её визуального эффекта.
- [ ] Массовый renderer workload с реальными движущимися единицами (не static draw demo), visible/LOD counts, frame GPU timings, CPU/p95, память, корректность состояния. Оптимизировать конкретные замеренные bottlenecks, не переносить игровые палитры и ID в ядро.

## Процесс

Параллельные непересекающиеся задачи по игре и общим возможностям ядра, без отдельной копии движка; регулярно объединять через Git. После каждого завершённого этапа обновлять локальный `PROGRESS.md` и корневой `PROGRESS.md`: сделано, точные команды, результаты, измерения, реальные кадры/лог при наличии, ограничения и следующая задача. Build и тесты с ограничением тяжёлой нагрузки до 4 CPU и термозащитой; не запускать несколько тяжёлых сборок одновременно. Коммиты только законченных проверенных изменений. Редактор отложен; не добавлять функции editor исключительно ради игры.

### Проверенные подзадачи этапов 0–1 (не закрывают этапы целиком)

- [x] Отдельный CMake project + aggregate headless regression, source data через LuaJIT/AssetServer, stable keys/dense IDs, requested memory budgets, transactional error behavior; 520 test definitions.
- [x] Воспроизводимый базовый benchmark текущего ECS/Schedule/Jobs на 100k, побитовое совпадение и стабильная память (не игровой workload).
- [x] Авторитетная операция начального размещения на плоской карте для двух игроков: свободные координаты, размеры из данных, проверка полного footprint, перекрытия, владение и derived Transform.
- [ ] Реальный общий runtime и 3D entry point, terrain + пространственный индекс, управление/маршруты и отряды. Дальнейшие пункты очереди не выполнены.

- [x] Lua terrain v2 (raster costs), shared clearance-aware flow fields and dynamic blockage, exact local spatial visitors, bulk actor spawn and authority-checked group commands with swept conflict rejection/replan; functional obstacle/terrain edit and concurrent collision regression, 100k actual movement / exact serial-parallel and stable requested storage. Ограничения: плоская сетка, консервативное избегание конфликтов вместо продвинутого crowd steering, один shared goal в scale test, не полная игровая симуляция. Этап 1 целиком ещё не закрыт.
- [x] Первый отдельный 3D entry point на общем World/Actors, authored Lua N-player deployment, штаб/selection/move/picking, камера и HUD, actual GPU smoke и screenshot. Не закрывает этап 1: отряды/formation, качественный рельеф, визуал/анимации и массовый совмещённый render ещё впереди.

### Уточнение графического минимума 23:32

- [x] Базовый HDR RGBA16F/depth, ACES fitted + sRGB, hemisphere diffuse + rim, directional PCF, аналитический height/distance fog, depth-reconstructed SSAO; GPU readback regressions и интеграция в живой клиент прошли.
- [ ] Художественная приёмка освещения: CSM для большой карты, cubemap/IBL при необходимости, стабильная SSAO фильтрация, замеры GPU по проходам и кадры на 30/50/70м. Текущий рендер не принят.
- [ ] Каждая авторская PBR поверхность: albedo/normal/variable roughness/AO (можно ORM) -> полноценная фактура; Blender bevel, silhouette hierarchy 70/20/10, авторские пропорции, реальные GIMP/Blender source. Не считать миграцию старой low-poly модели финальной геометрией.
- [x] Data-driven реальный heightfield, slope-derived passability, точные высоты позиций/кликов/основания зданий; 4 PBR слоя в texture arrays с height/slope/noise и микрорельефом, 31 низкий пассивный пропс. Проверены реальные кадры 30/50/70 м и GPU timer pass, без утверждения о финальной картинке.
- [x] Первая настоящая лесная поляна: 443 оригинальных conifers, 2235 травяных пучков, реальные непроходимые корневые footprint, 28 связанных авторские сегменты дорог и тот же визуальный control map, alpha cutout в цвете/тенях, профиль GPU. Приёмка общего художественного уровня ещё не пройдена.
- [x] Авторская география: река со смоделированной береговой линией, одна реальная переправа 12×4 м, лодки пока отсутствуют. CPU-проверка реального прохода и блокировки воды, мост/оригинальные PBR источники; графическая приёмка отдельно отложена из-за hotspot владельца.
- [ ] Следующая визуальная работа: более крупная география (каменные склоны, озёра/другие типы переправ, крупные строения), убрать голый край карты на дальнем zoom, streaming/пространственное отсечение и нормальная двухмасштабная детализация без плиточного паттерна, день/ночь и профилирование реального большого боя.
- [x] Первый оригинальный модульный Roadwarden/Salvager: два Blender рига, независимые body/tool skin-ресурсы, авторский grounded walk/idle, shared GPU palette & per-instance pose, correct animated shadows, реальный инвентарь показывает/скрывает экипированный инструмент. Тесты и фактические живые фазы ходьбы.
- [x] Первый адаптивный LOD: две пониженные сетки для каждой хвойной породы и каждого rigged body, общая ECS-селекция по экранному размеру до color/shadow, authored уровни, alpha coverage mipmaps на срезах листвы, реальные сравнения одинаковых кадров и счётчики фактически отправленных GPU треугольников. Не закрывает общий benchmark 100k полноценных юнитов.
- [ ] Персонажи: дополнительные расы/уникальные тела, экипировка/грузы и травмы, полноценные движения/бег/атака/работа/анимации поворотов, runtime foot IK на склоне, высококачественные переходы, дальнейшие GPU/CPU замеры 100k actual units. Не выдавать два первых персонажа за полный набор или полноценный боевой арт.

### Текущая экономика

- [x] ECS inventory с реальными массой, количеством, инструментами и вместимостью; конечные залежи; логистика: маршрут → добыча по времени → перенос → фактическая передача на склад. Проверено 10 timber / 48 kg за 22.58 с simulated time через клиентский RMB. Проверки атомарности и полный склад, защита доступа к складу.
- [x] Базовый реальный производственный цикл в игровой карте: конечные материалы на стройплощадке, физический труд работника, лесопилка/плавильня, рецепты и доставка досок/слитков в штаб через общий инвентарь.
- [x] Первый платный найм/обучение из материалов: произвольные Lua training recipes, время, реальный свободный выход, атомарное потребление и пустой инвентарь нового работника. Крафт двух инструментов из досок/слитков, их физический transfer+equip из своего склада в пределах доступа, смена инструмента, привязанная к ригу геометрия груза из реального stock. Не закрывает моделирование существующего населения/торговли людьми, XP, экипировочные слоты, износ или полный визуал каждого экземпляра груза.
- [ ] Промышленная автоматизация, повторяющиеся заказы, энерго/топливные цепочки и более разнообразные авторские производственные здания; реальные навыки, потребности и расширяемые отряды/боевые взаимодействия.
- [x] Базовый ограниченный повтор: при потере сохранённой цели detour пробуется новая достижимая lower-cost цель, при кратком блокировании валидный route не сбрасывается до authored blocked_retry_ns. Реальные регрессии: новый физический препятствующий юнит, временно/постоянно перекрытая переправа. L повторяет приостановленный приказ, сохранённый груз учитывается.
- [ ] Полноценная crowd navigation: более дальний объезд стоящих формаций, кооперация встречных потоков, выбор и динамическое разделение точек доступа, измерения горячего пути при смешанной толпе 100k. При устойчивом заторе сейчас сохраняется груз и требуется реальное перемещение мешающих единиц, а не телепортация.

### HUD (приоритет владельца от 23 декабря)
- [x] Первый авторский игровой интерфейс: Warcraft III/WoW hybrid, читаемые миникарта/сведения о персонаже/здоровье, отдельный inventory с actual stock и компактная сетка контекстных настоящих команд, чёткое подтверждение первого HQ и status/tooltip. Проверка 960–3840x640–2160, реального framebuffer и кликов полной цепочки; художественная доработка по реальным кадрам.
- [ ] Расширение интерфейса по мере gameplay: группы/командиры, полный предметный экран с экипировочными слотами и состоянием частей тела, динамические страницы тысяч способностей, поддержка нескольких разрешений/масштаба UI, локализация, удобная панель строительства/очередей. Не рисовать фиктивные данные/способности, пока их нет в simulation.

### Туман войны (запрос владельца)
- [x] Авторитетная разведка по игрокам с радиусами зрения из данных, три состояния видимости, затемнение мира и миникарты одним источником; вражеские меши/тени/дочерние предметы и динамические сведения скрыты; проверка реального OpenGL.
- [ ] LOS по рельефу и препятствиям, передача только разрешённых данных в multiplayer, last-known positions для статических объектов, сериализация исследованных клеток, отдельные замеры 100k.

### Следующий художественный рубеж (новые кадры Warcraft III от 11:42)
- [ ] Исправить зеленую «кашу» текущей поверхности: плотные читаемые травинки/кластеры, мягкий неровный переход к сухой дороге, крупная зернистость грунта без повторения шума, приглушенная локальная palette вместо кислотного зеленого. Оригинальные PBR источники; фактическое сравнение 30/50/70 м.
- [ ] Крупные оригинальные скальные массы/валуны около залежей, высотные формы и осмысленные группы пропсов, реальные блокирующие footprints; LOD/индексация/отсечение. Не считать готовой художественную приёмку по CPU тестам.

### Приоритет 12:00 по отзыву владельца
- [x] Базовое удобство RTS: выделение рамкой/типом/Shift; Ctrl-группы, двойной recall/focus, прямые приказы на миникарте, видимые карточки группы и прямой выбор реального контента, зум под курсором, камера учитывает HUD. Отдельная O(1) индексированная membership, ограниченный raster миникарты.
- [x] Первый shared-tree formation movement: непересекающиеся назначенные клетки, доступная цель при клике на препятствие, физический уступ в узком проходе, безопасная смена эксклюзивно удерживаемого route slot. Native 6 units bottleneck и synthetic 100k actual formation. Это не полная кооперативная навигация огромных разнородных армий; остаются параллельные логистические access points, устойчивое долгосрочное различное движение в узких коридорах, очереди приказов.
- [x] Первая итерация визуала по новым референсам: плотные многокластерные травинки, фактура грунта/мха GIMP, крупные рудные/каменные выступы и 4 скальных landmark с блокирующими footprints; рельефное каменно-железное обрамление HUD. Художественная приёмка WC3 уровня остаётся открытой, в частности вода/переходы грунта и детализация леса.

### Многоточечный доступ и вода
- [x] Базовые очереди реального доступа, shared anchor route + distinct reserved cells внутри authored interaction radius, физическая staging позиция вне предыдущего и нового access круга, реальный egress законченного worker, waiting visible in HUD. Три native crowd test и actual 3/3 workers/50 timber without parking.
- [x] Оригинальная вода: muted PBR, seam-correct normal с физическим масштабом повторения, универсальная periodic animation и приблизительный hemispheric specular, реальные 12/30m кадры и GPU pixel readback. Геометрические отражения, береговая география/водопады остаются открытыми.
- [ ] Повысить throughput при нескольких рабочих: finer access geometry/subcell positions и иерархическая навигация для больших карт; 1m grid уже подтверждена реальными производством и групповой добычей.

### Актуализация 23 декабря 13:24
- [x] 1m authoritative grid retains world/bridge; native full actual production/training and real Cloud full+crowd work. Keep finer access, do not switch back by shortcut.
- [x] Selection by actual resource LMB, remaining stock/tool/time HUD, no hidden or depleted picking; preview grid/free G in real client. Continuous actor ring and HP fixed (unsigned cull); actual screenshot verified. Construction invalid replacement keeps previous task. Explored fog neutral source visual last-known only.
- [x] Typed movement/context/haul/attack/stop dispatch and actual actor melee: data-driven HP, timing, visibility, sustained adverse-rank detour, newly occupied slot reassignment. Native 26/26, actual GL HP120→108, clip7 and Stop PASS.
- [x] Unified ECS FIFO order queue/Shift+RMB: move/storage/gather/haul/attack/construction/stop, stable generational target, pending retry, shared ready-subset formation and ownership transfer. Native27/27, actual SDL/GL 3 physical arrivals+Stop PASS.
- [ ] Attack-move automatic target acquisition with movement resume, damage types/defence, equipment-derived attacks, death lifecycle and building combat.
- [ ] Visual quality: original improved HQ, GIMP grass/soil, textured atlas and one-piece console; actual render comparison against exact user Warcraft/WoW references still ongoing. Next larger terrain/forest silhouette with grass blade scale, softer shadows, props and painterly material readability; never claim WC3 parity yet.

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

### 23 декабря 16:21 — playable slice по замечаниям владельца
- [x] Исправить прямой ход, выбор точки взаимодействия, повторные круги; native regression + 100k baseline.
- [x] Камера стрелками/edge-scroll, WASD для приказов; font/layout и minimap настоящей карты.
- [x] Убрать задержку пространственного звука при переносе камеры; PCM + sanitizer.
- [x] Gravel GIMP, bounded particles на физическом событии добычи; визуальная проверка ещё нужна.
- [ ] Интегрировать независимые body/equipment/cosmetics/rig и реальный nonhuman wolf; закончить aggregate, sanitizer и независимые real GL сценарии, сравнить screenshot с референсами.
- [ ] Дальнейший art pass до целевой читаемости Warcraft III/Kenshi; полноценная игровая настройка внешности по расе, больше видов и физические протезы/травмы, специализированные анимации.
- [x] 16:51: previous playability integration, actual wolf/hair+wardrobe/UI/particle/camera/audio/native+Cloud testing passed. Remaining visual art refinements documented; priority now ECSDB migration from fixed entity definition types (root ROADMAP).
- [x] 17:07: убрать фиксированные ActorDef/ResourceDef/BuildingDef из authoring: единый v3 prefab catalog, schema-native payload, capability views, custom component/tag, все v3 fixtures. Native Werror 28/28; Cloud final pending.
- [ ] Runtime: instantiate exact component membership, split current Actor/Building state into typed ECS data, generic owner/prefab/health/motion/vision/attack/appearance/footprint/etc; update commands and systems to capability checks, no category-enforced mesh/HP; keep 100k performance and all gameplay/GL tests. Map objects and construction/economy/visual configuration to component composition after this stage.

### 24 декабря 13:38 — checkpoints (Cloud, owner offline)
- [x] Exact1002 full166/166 GCC14 Release Werror including actual SDL/TCP, optional engine TLS ON and compact route parents; no native user GPU or binary update.
- [x] Actual local save/load, server clean-stop persistence, mod ECS schema/default/require and shared ECSDB exact source compatibility; local TCP four seats, visibility/weather and attack/haul/stop. Not full multiplayer.
- [ ] Production/recruit/cancel via authoritative typed commands and UI, authenticated TLS game sessions, negotiated remote mod components, client prediction/reconciliation under delay, full in-match save lifecycle; real end-to-end verification.
- [ ] Authored lore mod example custom resource/recipe/prefab, reproducible author-time extension (until composable runtime catalog support) with real finite economy and save/reload; native GL mod menu.

### 24 декабря 14:16 — проверенный Cloud checkpoint
- [x] Server-authoritative typed production/recruit/cancel, shared authored keys and save, finite resource chain and actual two-seat TCP; full 171/171 including support and movement prediction. Remote production graphical HUD gestures still under development.
- [x] Optional TLS game transport with actual ECS Connect/verified server certificate, native + graphical two-seat tests, separate root default-off executable; certificate failures return menu. Player-authenticated seats and explicit private tickets protocol11 in verified isolated rebase, combined pending. No WAN binding yet.
- [x] Bounded client-side eligible Move/Stop preview/reconciliation and interpolation visible чужие entities, actual delayed TCP + software OpenGL; authority retains path/collision/inventory/health/visibility. Actual graphical contextual remote HUD and full gameplay controls remaining.
- [x] Modular authored economy example Ashbound + Scarred Roads injury/support. Arbitrary region fields/weights in pinned schema, no race-specific hardcode, human+wolf damage and saved condition, finite equipped physical brace restores partial function without healing. True limb loss, incompatible ordinary equipment prevention, replacement installation, visuals, durability and healing remaining.
- [x] Measured navigation queue and status/rank-only overhead reduction, exact per-tick state on actual expanded100k fixture. Full 100k stable60Hz remains unmet; repeated movement/spatial stage investigation continues.

### 24 декабря 15:17 — Cloud checkpoint
- [x] Actual authenticated remote animated portrait, occupied equipment, resize/reselect and lifecycle, per-tick indexed visibility/gear projection; combined179/179. Native 9df762c remains the earlier stable release.
- [ ] Integrate and verify modular lost-region visuals, fitted stump/replacement, save/restore and exact intact actor appearance. Isolated local Release and sanitizer passed; combined full/standalone tests pending.
- [ ] Bounded atomic multi-frame logical projection, explicit negotiated resource limits, no partial publish and per-seat fairness; retain 256KiB application frame. Test actual 513/1024/4096 rows, malformed/duplicate/reconnect.
- [ ] Project only real visible work/animation phase and authored carried props; no private inventory/target leakage. Combine with next negotiated protocol.
- [x] Exact1131 modular right forearm loss, stump and prosthesis verified root179/179 real software GL and standalone2/2 actual TCP/TLS; keep native release unchanged until grouped milestone.
- [ ] Extend existing authored left-arm loss/replacement and lower-leg/foot loss visuals (both human rigs); no lower-leg replacement invented for absent authored item. Art asset partition must preserve full original triangles; section-only wearable support for boots if necessary. Later remote state replication.
- [x] Isolated protocol13 bounded logical snapshots: actual native17/17, final5/5 and san5/5; 4096 rows two TLS seats. Default graphical512 stays bounded, larger GUI and WAN remain.
- [x] Actual local multi-region visual/finite left replacement/save for both human rigs, section-only boot support, isolated Release+native san. No leg prosthesis or special gait yet.
- [ ] Combined exact patches and full root regression; resolve graphical network unload scenario, then grouped native update only if safe.
- [ ] 15:53 владелец: артикулированное дерево частей (кисть/предплечье/плечо, стопа/голень/бедро, голова и произвольная анатомия), локальные типы урона, жизненно важные части, собственное состояние и покрытие конкретной брони; новая вещь после ампутации не становится автоматически обрезанной. См. свежий root ROADMAP. До реализации проверить схему/инвентарь и native/визуальные регрессии.
- [ ] 15:57 владелец: кровяные брызги при реальных повреждениях, остающиеся и высыхающие пятна на ландшафте, погодное смывание; авторские профили жидкостей существ, туман войны, ограниченный бюджет, сохранение/сеть. См. root ROADMAP.
- [x] Root combined protocol13+Scarred1.4 Cloud181/181 and standalone6/6 actual, Arch118/118 CPU.

- [ ] 17:01: авторские биомы и улучшенная генерация разнообразных ландшафтов/поверхностей/растительности, seed и корректные ресурсы/навигация.
- [ ] Больше оригинальных анимаций действий и контактных фаз; скорость/доступность от реальной массы, перегруза, комфорта/подвижности брони, травм и функциональных частей тела.
- [ ] Полноценный ECS inventory popup юнитов/хранилищ/прочих носителей, точные уникальные экземпляры, реальные команды переноса/экипировки и полномочия.
- [ ] Записанные материально-зависимые пространственные звуки снаряжения по actual событиям, независимые секции/крепления/материал брони, повреждение и реальное отсоединение без магического удаления/дублирования. Подробные ограничения и критерии в root ROADMAP.
- [ ] Если не хватает подходящих записей, Firecrawl для поиска лицензированных звуков; ручная проверка/нарезка/микс и сохранение происхождения. Без генераторов.

- [ ] 17:26 владелец: универсальный drag & drop через общий UI module (источник/цель, capture/preview, cancel, scroll), в инвентаре перенос/экипировка конкретного предмета, перенос/разделение стека через настоящие серверные транзакции и проверку полномочий/совместимости/массы; stale/reject безопасны. См. root ROADMAP, actual UI/authority tests обязательны.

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

