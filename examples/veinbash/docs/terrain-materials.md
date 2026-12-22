# Terrain material pass — Veinbash

Four original material layers, authored for subdued, semi-stylized RTS terrain. The current material sources are editable GIMP 3.2.8 XCF documents. The initial artistic masks and strokes are reproducible; final base-colour grading was applied in GIMP, not to the packed linear maps. This is a material/texture QA pass, not an accepted in-game screenshot.

## Visual direction / reference comparison

- [Official Kenshi gallery — Gameplay Capture5](https://lofigames.com/wp-content/uploads/photo-gallery/Gameplay/Capture5.png): dusty warm earth behind equipment silhouettes. Dry soil uses warm ochre-brown muted clay rather than saturated orange.
- [Official Kenshi gallery — Gameplay capture6](https://lofigames.com/wp-content/uploads/photo-gallery/Gameplay/capture6.jpg): weathered grey rock and broad dry patches. Ash and stone use subdued grey/charcoal material bands, interrupted crevices and embedded angular fragments rather than a glossy tiled floor.
- [Warcraft III: Reforged — actual Town Hall gameplay screenshot](https://warcraft.blizzplanet.com/blog/comments/the-cult-of-the-damned-warcraft-iii-reforged) ([frame](https://push-2739.5centscdn.com/http/warcraft/uploads/2020/02/warcraft-iii-reforged-campaign-00368.jpg)): large green terrain masses and readable settlement silhouette. Moss uses deliberately muted olive patches and broad small leaf-fan strokes so faction/actor colours remain the foreground focus. This is a third-party gameplay frame; it is not an official Blizzard promotional image.
- These references were viewed in the preceding authored-material pass and used to assess the terrain contact sheet. No reference pixels/textures are included in the exported materials.

[Material QA contact sheet](screenshots/terrain-materials-sheet.png) shows final GIMP base colour, a single-scale 3×3 repetition preview, perceptual roughness, normalized height and tangent normal. The first iteration's dry soil and exposed stone looked too much like mosaic tiles. The final sheets soften cellular soil pigment boundaries, interrupt cracks, bury some rock outcrops in darker sediment and add irregular angular gravel; moss fans are less saturated and no longer symmetric flower-like stars. All four layers have coarse colour masses and lower-contrast mid-scale features, not per-pixel white noise or baked directional light.

**Known limitation:** a regularly repeated single tile still has recognizable repeated motifs, especially stone. Dual-scale world-space layer sampling and nonidentical UV offsets/scale, together with terrain blend weights, are necessary to reduce this effect. Actual game camera paths and terrain geometry need visual inspection before claiming final readability or no repetition.

## Runtime array format

Files in `assets/textures/`:

- `vein_terrain_albedo.texarray`, sRGB base colour / opaque alpha.
- `vein_terrain_orm.texarray`, linear R occlusion, G perceptual roughness, B metalness, **A normalized relief height**.
- `vein_terrain_normal.texarray`, linear tangent-space normal encoded as RGB.

All arrays use identical 512 × 512 texel dimensions and exactly four layers in order **ash, soil, moss, stone**. Native binary layout: LE u32 width, height, layers (512,512,4), followed by four contiguous RGBA8 images in the stated order. Each file is 4,194,316 bytes including the 12-byte header; three arrays total 12,582,948 bytes (GPU texture/mip storage not measured).

The ORM alpha is common physical relative height normalized to 0–10 cm; normals come from the same height field using a reference 4m material tile period. The renderer may choose different repeat scales, but the normal intensity should be calibrated when that scale changes. These are all nonmetallic materials (B = 0), not a constant material roughness. Checked final exported byte ranges:

| Layer | AO R | Roughness G | Height A |
|---|---:|---:|---:|
| Ash | 231–244 | 191–237 | 71–189 |
| Soil | 189–240 | 206–238 | 56–147 |
| Moss | 223–240 | 196–243 | 84–209 |
| Stone | 153–240 | 180–235 | 43–216 |

All opposing border rows and columns are **byte-identical**, including alpha. Final GIMP-exported ORM and normal arrays match the generated linear source PNG maps byte-for-byte, checked independently. Decoded tangent normals have length 0.993–1.006 (RGBA8 quantization). Separate 12 per-layer runtime files are intentionally not duplicated.

## Editable source & export

- `assets/texture_sources/vein_terrain_{ash,soil,moss,stone}.xcf` — layers for final base colour (GIMP-graded), ORM/height, tangent normal, plus hidden source height, broad palette mask and surface motif masks. Guides are for painting assistance, not embedded pixels. Height-source mask is a reference; when altering relief, update ORM alpha and tangent-normal maps together.
- `assets/models/paint_terrain.py` — initial original periodic painting sources, using Python/Pillow/NumPy; produces temporary PNGs only.
- `assets/models/gimp_terrain_materials.py` — GIMP batch material project authoring and array exporter. Default mode reads the editable XCF masters; rebuild mode intentionally replaces them.

Export after editing XCF in GIMP, from repository root:

```sh
export VEIN_ART_ASSETS="$PWD/examples/veinbash/assets"
export VEIN_TERRAIN_MODE=export
gimp --new-instance --no-interface --batch-interpreter=python-fu-eval \
  -b "exec(open('$VEIN_ART_ASSETS/models/gimp_terrain_materials.py').read())" --quit
```

Recreate initial studies only if intentionally replacing manual edits:

```sh
export VEIN_TERRAIN_INPUT=/tmp/vein-terrain-material-input
python3 "$VEIN_ART_ASSETS/models/paint_terrain.py" "$VEIN_TERRAIN_INPUT"
export VEIN_TERRAIN_MODE=build
gimp --new-instance --no-interface --batch-interpreter=python-fu-eval \
  -b "exec(open('$VEIN_ART_ASSETS/models/gimp_terrain_materials.py').read())" --quit
```

Final build mode verified (Python authoring ~2.8 s, GIMP source/array export ~5.6 s, sampled CPU peak 60°C with 1–2 core affinity). The material sheet is not a GPU benchmark. All terrain assets and source artwork are original project materials without imported proprietary artwork.
