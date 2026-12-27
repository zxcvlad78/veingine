# Veinbash: первая предметная PBR-проработка

**Статус:** исходники и игровые экспортированные ресурсы готовы; это ещё не художественная приёмка релиза. Ручная стилизация здесь означает авторски заданные формы, цветовые массы и мазки/повреждения, а не утверждение, что вся текстура нарисована вручную с планшета. Материалы исходно построены из собственных художественно заданных масок, затем отредактированы и экспортированы через GIMP. Новая геометрия Cinder Hearth смоделирована средствами Blender; персонажи пока являются UV-миграцией старой геометрии, а не новыми анатомическими моделями.

## Конкретные просмотренные референсы

- [Warcraft III: Reforged — Tales from the Smithy: Reforging the Humans](https://news.blizzard.com/en-us/article/23150108/tales-from-the-smithy-reforging-the-humans), [официальный визуальный кадр Mortar Team](https://bnetcmsus-a.akamaihd.net/cms/page_media/QKPHDGE6A5QG1579635425943.jpg): крупные элементы экипировки, латунная отделка, металлические плоскости, цветовые зоны ткани, ясные силуэты. Заимствован только принцип читаемости, не формы персонажей, символы или текстуры.
- [Warcraft III: Reforged — The Cult of the Damned, игровой кадр с Town Hall](https://warcraft.blizzplanet.com/blog/comments/the-cult-of-the-damned-warcraft-iii-reforged) ([просмотренный кадр](https://push-2739.5centscdn.com/http/warcraft/uploads/2020/02/warcraft-iii-reforged-campaign-00368.jpg)): игровая RTS-камера, контраст крыши, стен и вертикальных акцентов, читаемая крупная геометрия. Это пользовательский игровой кадр, не официальный пресс-рендер.
- [Официальная галерея Kenshi — Lo-Fi Games](https://lofigames.com/gallery/), [Gameplay Capture5](https://lofigames.com/wp-content/uploads/photo-gallery/Gameplay/Capture5.png): пыльная земля, грубые металлические/каменные ограждения, практичная экипировка. [Gameplay capture6](https://lofigames.com/wp-content/uploads/photo-gallery/Gameplay/capture6.jpg): резкие силуэты, приглушённый каменистый ландшафт, тёплые пятна почвы. Переносится характер старения и сдержанная палитра, не конкретный мир или ассеты.

Изображения просмотрены отдельно и **не включены в проект**. Все меши, текстуры, эмблема тлеющего угля и материалы ниже — собственные проектные ресурсы; чужих моделей, текстур, логотипов и пикселей нет.

## Источники и экспорт

- `assets/models/sources/veinbash.blend` — редактируемый Blender 4.5.11 LTS, коллекции `hearth`, `roadwarden`, `salvager`, `ruin`. Изображения упакованы внутрь файла. Для первой коллекции построены фасад с реальным дверным проёмом, отдельно фасетированные и bevel-обработанные блоки арки, каменные контрфорсы, многослойная крыша, фонарная башня, тканевые изогнутые знамёна. Blender UV map, material nodes (base colour, ORM roughness/metal, tangent normal, preview team mask), и независимый native mesh export.
- `assets/texture_sources/vein_surface.xcf` и `vein_ground.xcf` — редактируемые источники GIMP 3.2.8, отдельные именованные слои карты base colour, ORM, normal, team; у атласа установлены направляющие регионов. Финальная корректировка контраста/яркости base colour выполнена GIMP; линейные карты при GIMP-экспорте сохранились побайтово.
- `assets/models/blender_author.py` — воспроизводимая сборка источника Blender, `blender_export.py` — экспорт сохранённого Blender-файла без пересоздания геометрии. `generate.py` — только исторический исходный fixture старой неразмеченной геометрии; не запускается в каталог игровых мешей.
- `assets/models/paint_surfaces.py` — начальные PNG с собственными масками и мазками (Python/Pillow/NumPy); `gimp_material_source.py` строит XCF из них; `gimp_export_xcf.py` предназначен для экспорта уже отредактированных XCF без перезаписи художественных правок.
- Native assets: `models/{hearth,roadwarden,salvager,ruin}.mesh` (LE layout 1, position/color/normal/UV, 1 frame). `textures/vein_surface_{albedo,orm,normal,team}.tex` — 512² RGBA8; `textures/vein_ground_{albedo,orm,normal}.tex` — 256² RGBA8. `assets/visuals.lua` связывает стабильные пути мешей с материалом; игровой код не знает имена материалов.
- В PBR albedo sRGB, ORM linear (R AO, G roughness, B metallic), normal linear tangent RGB, team linear alpha. Факторы ORM в материале =1, actual values authored per map. В атласе 16 регионов по 128², каждый с четырьмя пикселями размноженной границы и внутренним UV inset; GIMP image row 0 соответствует native GL V=0. Для Blender preview упакованы вертикально перевёрнутые PNG, поэтому UV те же. Ground — периодический низкочастотный материал, целый tile per terrain cell; требуется визуальная проверка стыков и повторяемости.

## Проверенные свойства

| Mesh | triangles | AABB в движке, метры |
|---|---:|---|
| Hearth | 19 436 | X/Z −2.95…+2.95, Y 0…8.005 |
| Roadwarden | 616 | X −0.525…0.490, Z −0.200…0.319, Y 0…1.950 |
| Salvager | 564 | X −0.434…0.520, Z −0.330…0.262, Y 0…1.880 |
| Ruin | 172 | X −0.460…0.464, Z −0.450…0.450, Y 0…1.215 |

Старый Hearth: 826 треугольников, X/Z также ±2.95, Y 0…8.09. Новый фасад и крыша не выходят за 6×6 м игровой footprint. Остальные три меша: позиции вершин совпадают численно с исходником; преобразование меняет материал/UV, не размеры, форму, анимацию или логику. У всех экспортов корректный header/layout, count, конечные атрибуты, нормализованные нормали и UV внутри атласа (0.008789…0.991211). Суммарные native текстуры 4 980 792 B включая заголовки; память GPU с mipmaps/драйвером отдельно. Hearth mesh пока non-indexed (58 308 vertices, 38 622 unique exact tuples) — индексный export/LOD следующий шаг при масштабировании множества строений, не выдаётся за оптимальную массовую геометрию.

Blender portable 4.5.11 LTS скачан из [официального релиза](https://download.blender.org/release/Blender4.5/), SHA256 архива `05ed7bd41bf3e61ae4f4a7cdc364c43088bf8b3fed702c2269c018fdf63a2188` проверен; системные пакеты не установлены. Авторинг + native export в background успешно завершены на двух CPU, sampled peak 59°C; распаковка 63°C. Это не FPS замер.

## Рабочий процесс

Для обычной редакторской правки открыть `.blend` в Blender, `.xcf` в GIMP, сохранить источники, затем экспортировать (из корня Veingine):

```sh
export VEIN_ART_ASSETS="$PWD/examples/veinbash/assets"
blender --background --threads 2 --python-exit-code 1 \
  --python "$VEIN_ART_ASSETS/models/blender_export.py"
gimp --new-instance --no-interface --batch-interpreter=python-fu-eval \
  -b "exec(open('$VEIN_ART_ASSETS/models/gimp_export_xcf.py').read())" --quit
```

Пересоздание начальной версии (не запускается поверх ручных правок без намеренного выбора):

1. `python3 "$VEIN_ART_ASSETS/models/paint_surfaces.py" /tmp/vein-material-input`.
2. `export VEIN_ART_INPUT=/tmp/vein-material-input`; запустить GIMP batch аналогично предыдущей команде, но с `gimp_material_source.py`. Создаёт XCF и native карты.
3. Подготовить перевёрнутые PNG из native карт для Blender: разобрать LE u32 width/height, оставшиеся RGBA bytes, сделать `PIL.Image.transpose(Image.Transpose.FLIP_TOP_BOTTOM)` и сохранить в отдельный временный каталог. Указать его `VEIN_ART_BLENDER_IMAGES`.
4. `python3 "$VEIN_ART_ASSETS/models/generate.py" /tmp/vein-art-legacy`; указать `VEIN_ART_LEGACY=/tmp/vein-art-legacy`.
5. Запустить `blender_author.py` внутри Blender, затем `blender_export.py`. Сохранённые `.blend` и `.xcf` — рабочие оригиналы для дальнейшей ручной редакторской работы.

## Что ещё не доказано

- Требуется реальный кадр клиента после интеграции PBR, проверка маски двух фракций, материалов на 30/50/70м, теней, читаемости terrain и кадра в разных условиях света.
- Roadwarden/Salvager всё ещё legacy low-poly geometry: полноценное авторское тело, снаряжение, деформации, анимации, LOD и индикаторы реального груза не завершены.
- Атлас — первая когерентная поверхность для новой архитектуры, не финальный art set всех рас; material variants/ручная локальная проработка и освещение требуют дальнейшего улучшения.


## Адаптивная детализация (23 декабря; более поздний этап)

Оригинальные `forest.blend` и `people.blend` остаются редактируемыми исходниками. Для пересоздания только восьми дополнительных LOD-сеток запустить из каталога `assets/models`:

```sh
blender --background --threads 2 --python-exit-code 1 --python lod_author.py
```

Сетки хвойных пород сохраняют каждую игольчатую плоскость, её UV и общую форму кроны, уменьшая число сегментов и скрытых веток; отдельно моделированные части людей упрощены с сохранением материала и весов на существующих костях. Все 33 позы обеих пониженных skmesh проверены по существующим rig palette: выходов за заданные общие bounds нет, ошибка суммы весов ≤5.96e-8, суставы/инструменты/физические footprints не подменены. Треугольники high/mid/far: spruce 6432/2094/1236, pine 5096/1688/986, Roadwarden 6228/2152/946, Salvager 4924/1698/734. У статических сеток крайние локальные AABB совпадают с исходными. Дополнительно точные кортежи vertex attributes дедуплицированы в индексированные сетки: 34 602 исходных записей → 20 205 уникальных, 2 053 368 → 1 269 732 байт vertex+index buffer (−38.16%). Повторное развёртывание индексов побайтово совпадает с исходными LOD, порядок треугольников не изменён. Фактический RGB кадр на 30 м до/после индексирования оказался побайтово идентичен.

Для каждого mesh binding в visuals.lua список уровней упорядочен по убывающему порогу максимальной экранной ширины/высоты (пиксели). Авторские 340/170/0 для хвойных, 100/42/0 для тел, выбираются по размеру в кадре, не по имени/типу объекта.

Дополнительное необязательное поле binding `lod_hysteresis = 0.2`
задаёт relative deadband в диапазоне [0,1). Например, при пороге 100 px
переход к более простому уровню происходит ниже примерно 80 px, обратно —
выше примерно 120 px. Nil/0 сохраняют stateless selection. Поле допустимо
только рядом с настоящим `lods` списком; данные проверяются после float
narrowing. Неизменившаяся экипировка/анатомическая часть сохраняет
текущий valid native level выбранного set, а при смене authored geometry
возвращается к корректной base. Никакая авторитетная сущность/инвентарь не
меняются. Production базовая конфигурация пока оставляет policy нулевым;
раздельные части с различными authoring thresholds не гарантируют синхронное
group LOD. Реальный native AssetServer opt-in тест задан отдельно от контента.

 Приближённое сохранение alpha-coverage mip линейной alpha карты (тот же cutoff что в PBR) не меняет цветовые mip texels и не требует runtime CPU работы. Дискретность и очень маленькие mip-уровни глобального атласа не позволяют идеально удержать отдельные регионы. QA: [30 м](screenshots/lod-comparison-30m.png), [50 м](screenshots/lod-50m.png), [70 м](screenshots/lod-comparison-70m.png); не финальная художественная приёмка.

## Речная переправа (23 декабря; CPU-приёмка)

Оригинальные `bridge.blend`, `bridge_author.py`, `bridge.mesh` — деревянный настил, каменные опоры/парапеты, железный крепёж на исходном PBR-атласе. Рабочая поверхность X ±6 м, Z ±2 м на Y=0, внешние части Z ±2.65 м, Y [-3,1.16]. 163 отдельные редактируемые части, 9556 треугольников, 17 860 уникальных вершин; индексированный buffer 900 512 B. CPU-проверка: конечные нормали/UV пяти материалов, индексные границы, 192 треугольника настила на Y=0, проходная зона не перекрыта над поверхностью. Из референса WC3 #4 использованы отношения холодной каменной кладки к тёплой древесине, видимая ширина прохода, синяя вода; не исходные пиксели/модели.

```sh
export VEIN_ART_ASSETS="$PWD/examples/veinbash/assets"
blender --background --threads 2 --python-exit-code 1 --python "$VEIN_ART_ASSETS/models/bridge_author.py"
# Первоначальный материал воды: не запускать build поверх ручных правок XCF.
export VEIN_WATER_INPUT=/tmp/vein-water-material VEIN_WATER_MODE=build GEGL_USE_OPENCL=no
python3 "$VEIN_ART_ASSETS/models/paint_water.py" "$VEIN_WATER_INPUT"
gimp --new-instance --no-interface --batch-interpreter=python-fu-eval \
  -b "exec(open('$VEIN_ART_ASSETS/models/gimp_water_material.py').read())" --quit
# Для повторного экспорта существующего XCF установить VEIN_WATER_MODE=export.
```

Водный материал `vein_water.xcf` содержит отдельно оригинальный blue pigment, изменяемый ORM и волновую normal-карту, 512²; линейные normal/ORM byte-identical к исходным PNG, albedo скорректирован в GIMP. Реальная mesh-геометрия реки строится на authored water_level, точно обрезаясь по треугольникам рельефа; глубина меняет vertex tint (мелкая кромка светлее синей глубины). Не требуются новые неподтверждённые shader paths. Пока статическая непрозрачная PBR-поверхность без настоящего преломления/отражения/анимации. Клиент скомпилирован, GPU-приёмка намеренно отложена из-за hotspot владельца; карта [CPU layout diagnostic](screenshots/river-layout-cpu.png) — не скриншот игры.
