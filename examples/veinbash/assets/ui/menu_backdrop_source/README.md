# Veinbash menu artwork: Cinder Hearth at the edge of the Ashwood

This original offline composition uses the Veinbash `hearth_v2`, `forest`, `landscape_detail`, and `landscape_props` authored collections and their original packed material atlases (source checksums in source-models.sha256). No game-extracted or third-party assets. The refined scene adds irregular distant hills, clustered grass and debris, cool atmospheric mist and depth layers, additional procedural object-space weathering and micro-relief over original atlas materials, and rounded chipped edges on backdrop copies of authored rocks. These edits are exclusive to the offline scene, not gameplay assets. The foreground is intentionally readable around the darker central menu field. All branding/text/buttons are actual runtime ECS UI, not part of this texture.

Rendered Blender 4.3.2 Cycles CPU / AgX, two threads, 64 samples (no OpenImageDenoise in the Cloud build). Full 1536x1024 render in 5m10s; editable .blend reopened with 433 collection instances and 13 images, file images packed. PNG and native little-endian width/height + opaque RGBA8 rows are identical.

## Reproduction
`blender --background --threads 2 --python-exit-code 1 --python author_menu_backdrop.py -- ORIGINAL_MODELS_DIR SEPARATE_OUTPUT_DIR` (optional extra `--preview` for 50% 16-sample preview).

`OPENBLAS_NUM_THREADS=1 python3 grade_menu_backdrop.py SEPARATE_OUTPUT_DIR`

The full PNG is intended for visual proof and the native `.tex` for UI AssetServer. The source blend renders to `//menu_backdrop_raw.png` by default, after reopening/export. Current actual scene uses current Veinbash geometry; it is not a claim that final game art has reached Warcraft III quality.

## Repository placement
This directory holds only non-runtime authoring assets. `../menu_backdrop.tex` is the separately tracked runtime texture. No raw image, temporary Blender backups, or duplicate runtime texture are included here. Run the scripts from this directory, supplying `../../models` and a separate output directory outside the asset tree.

Original full render texture SHA256: `ef63155399fba22a52694001da776286d4f211cb7e01f72a5d6115f54bfa8de3`.
