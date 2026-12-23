# Chronicle UI atlas
Original Veinbash fantasy RTS interface, inspired by reference frames 2–4 (Warcraft III): carved stone/aged brass frame silhouettes, dark field, gold engraved detail, recognizable hand-authored subject art. Nothing copied from third-party game assets. Portraits 29–30 are actual head-and-shoulders renders from our own `../models/people.blend`, lit with warm key, cold fill and silver rim lights, AgX Filmic contrast, 16 samples, 2 CPU threads. Transparent 256px source renders are included. The 2D painterly illustration masks, compositing and editable shape contours are in `paint_chronicle.py`; `chronicle.png` is the exported sRGB preview; `chronicle.tex` is RGBA8 row-major top-down with exact little-endian uint32 width/height header. Relief masks define uneven two-course battlement masonry, chiseled asymmetrical stone planes and broad offset mortar seams, sculpted cast-iron corner braces with original horned Iron Crown/garnet motifs, bronze rivets, and beveled metal/wood/enamel icon materials. Text backgrounds use a darker near-black slate recess. Their baked height-field directional lighting and broad, coarse texture noise keep outlines legible when scaled to 30–40 px. Action and resource subjects use individually colored atmospheric backlight, broad painterly material variation, and selectively lit engraved edges. Recruit and population tiles use the original rigged character render rather than symbolic heads. No generated lighting or material work is performed at runtime.

Rebuild: `python3 paint_chronicle.py` (Pillow + numpy). To re-render both portrait sources in Blender 4.5, run from this directory `blender -b ../models/people.blend -t 2 -P render_portraits.py` (Cycles CPU only); then rebuild the atlas. Supersampling 2x, deterministic random seeds. Native output dimensions 1024×1024, 8×8 cells of 128×128; sample each cell with 2px inset to avoid neighboring tile bleeding. For tile ID i, rect in normalized texture coordinates `{(i%8*128+2)/1024,(i/8*128+2)/1024,124/1024,124/1024}`, using integer division for row.

| ID | Name |
|---:|---|
|0|dark recessed panel|
|1|horizontal carved stone–brass rail|
|2|vertical rail|
|3|top left corner|
|4|top right corner|
|5|bottom left corner|
|6|bottom right corner|
|7|empty beveled command socket|
|8|move|
|9|stop|
|10|build|
|11|recipe|
|12|start / execute|
|13|train|
|14|cancel|
|15|tool|
|16|equip|
|17|haul|
|18|retry|
|19|found headquarters|
|20|timber|
|21|stone|
|22|iron ore|
|23|plank|
|24|ingot|
|25|population|
|26|axe|
|27|pickaxe|
|28|hearth portrait|
|29|roadwarden portrait|
|30|salvager portrait|
|31|generic selection|
|32|sawmill portrait|
|33|smelter portrait|
|34|center suggested site|
|35|harvested fiber / bound bast bundle|
|36|attack / crossed blades|

## Cursor art

Original transparent 48×48 forged gauntlet and fantasy order badges in
`cursors/`; all use the same zero-based hotspot **(5, 4)** in top-down pixels.
Render stars/action pointers with SDL color cursors; use RGBA8 bytes after the
same 8-byte little-endian width/height header. The full cursor image is
9224 bytes. `python3 paint_cursors.py` reproduces both the editable painted
assets' PNG previews and native files with Pillow only (CPU, 4× supersampling).
No proprietary game art is used. `preview.png` is a contact sheet, not a cursor.

| File stem | Cursor meaning |
|---|---|
| `default` | extended metal gauntlet index pointer |
| `move` | destination compass reticle |
| `gather` | crossed gathering tools |
| `gather_wood` | axe |
| `gather_ore` | pickaxe |
| `construct` | smith hammer |
| `haul` | leather satchel |
| `inspect` | magnifying lens / contextual inspection |
| `invalid` | red blocked-order pointer and strike-through |
| `attack` | red assault pointer with crossed fullered steel blades |
