# Veingine Viewer — package browser and tools

Build from the engine root with tools and rendering enabled, then open a package:

```sh
cmake --build build --target veingine_viewer vngpck -j2
build/tools/viewer/veingine_viewer --pack my_assets.vngpck --font-key fonts/interface.ttf
```

The font key is a real TTF in the mounted archive. To begin without any archive, use `veingine_viewer --font-file /path/to/interface.ttf` (explicit local TTF). Add `--pack file.vngpck` if desired. The viewer mounts it exactly once in AssetServer and borrows its sorted immutable TOC. Search uses ASCII-case-insensitive byte substring matching; other UTF-8 bytes match exactly. It allocates one 32-bit index per entry and filters only on a changed TextField. The retained UI uses engine `VirtualList`/`VirtualRow`, a single `ScrollPosition` and at most 64 reusable row entities. Rows bind only changed logical indices. Drag the proportional scrollbar thumb, click the track, use Home/End or Up/Down while the rail has focus, or scroll with the wheel/page controls. Core keyboard seek and logical capture cancellation apply; no separate first/visible/scroll mirror. Selecting an entry shows its key, size and CRC32C. Registered native RGBA8 `.tex` assets are loaded asynchronously through the same texture loader as the engine and aspect-fit at real native dimensions; the handle remains retained until selection changes. Registered native rigid `.mesh` resources use the renderer3d AssetServer loader and one ECS scene subject. The viewer reports native vertex/triangle counts; its isolated 640×640 HDR/depth and display targets are allocated lazily on the first mesh selection and reused. The model uses actual native bounds for camera framing, neutral geometry-only lighting and the engine tone-mapping pass. Drag inside the preview to orbit; wheel to zoom. The preview only redraws on selection or orbit/zoom changes, and does not infer a material or fabricate textures. Unknown formats show metadata only without pretending to parse them.

Use the existing shared `vngpck` CLI for pack/unpack/verify (run `vngpck` for syntax). The GUI calls the same shared operations without a second archive parser. Future milestones: graphical asset import/export, additional registered native previews (material channels and other authored formats), explicit audio playback controls, image zoom and channel selection, improved text selection/IME. Package limits and viewport dimensions are explicit tool budgets, not game-content assumptions. This is not a full Source2 Viewer equivalent yet.

Tests: `ctest --test-dir build -R veingine_viewer_model_test`; when GPU tests are enabled, the shipped real TTF/texture/mesh integration fixture also registers `veingine_viewer_gl_smoke`. The smoke sends actual SDL input through the same event adapter and retained ECS UI, selects entries, checks typed loader readiness and reads actual framebuffer variation. Mouse drag and wheel are delivered through the same SDL event adapter, and the mesh image must change in both cases; switching mesh → texture → mesh is also checked. To test a real package manually, append `--smoke-key ui/menu_backdrop.tex --capture frame.bmp` to the launch command. Set a software GL driver for unattended testing; do not infer user-GPU results from such tests.

To test mesh inspection directly: `--smoke-key models/hearth.mesh --switch-key ui/menu_backdrop.tex --capture frame.bmp`.

## Contents

- [Package tools](#package-tools)
  - [File picker](#file-picker)
  - [Recorded audio waveform inspection](#recorded-audio-waveform-inspection)
  - [Skinned meshes and explicit rigs](#skinned-meshes-and-explicit-rigs)
  - [Static geometry conversion](#static-geometry-conversion)
- [Native 2D atlas animation inspector](#native-2d-atlas-animation-inspector)

## Package tools

Open the **Package tools** tab. Enter an explicit source root, manifest path (one canonical relative key per line) and new archive path, then click **Pack new archive**. Click **Open archive** to replace the currently mounted package after the candidate succeeds. The existing font atlas survives remount; the opened archive need not contain that font. **Unpack mounted** extracts the currently mounted archive to an explicitly entered new directory. **Verify mounted** checks every entry via shared CLI operations. Pack/unpack never overwrite an existing destination, including symlinks. No directory scan is performed.

One background worker runs pack/unpack/verify from a snapshotted request; the mounted archive cannot be replaced until the operation is joined. The UI shows indeterminate running/completion/error status, not fabricated percent progress. In-flight atomic write/extraction is not cancelable; closing the window waits for the job to complete. Opening parses only the selected archive with the core AssetServer and publishes the candidate transactionally. GUI package support is Linux-specific wherever the current shared pack operations are Linux-specific.

### File picker

Each of the four package path fields has **Browse…**. The modal picker lists only the explicitly opened directory in one background scanner. It neither recurses, follows symlinks nor opens selected files. Directory navigation: Up / Go, select directory and Enter (or click the selected directory again), choose current directory for source root. Arrow Up/Down move the active row, Enter opens a directory or chooses an existing file; wheel, previous/next and the proportional ECS scrollbar scroll the bounded row pool without selecting a file. New archive/extract names are typed in the bottom field; Choose only copies the resulting path to the parent field. Pack / Open / Unpack are separate explicit actions. Escape / Cancel never update that field. Existing symlinks and special files are marked blocked. The picker is a bounded snapshot (4,096 direct directory entries per scan); if truncated, unknown names cannot be validated in the picker and the explicit path field remains available. A concurrent filesystem edit can change the path later; the actual package operations still apply their normal validation and no-overwrite rules.

Cancellation discards the pending scan result; it cannot interrupt a blocked kernel filesystem call. No scanning happens on the render thread; app destruction joins any outstanding worker. The reusable `tools/path_picker` target depends on ECS UI only, without Viewer/renderer dependencies.

### Recorded audio waveform inspection

Native `.pcm` and `.wav` preview uses the existing CPU PCM decoding and AssetServer worker. The preview shows exact duration (seconds, rounded to milliseconds), sample rate, channel count and measured linear peak; a 768 × 256 image displays per-channel min/max bins on the absolute −1…+1 scale, without normalization or synthesis. The decoded PCM exists only in bounded AssetServer staging, GPU finalize retains a small raster and metadata; no PCM copy stays resident and no playback device is opened. Stereo channels have separate lanes. Supported WAV encodings are exactly those admitted by the core decoder; compressed/unsupported data fails honestly. No sounds or music are generated, fetched or played.

Tests compare actual supplied WAV with its native PCM encoding by exact min/max bins and independent peak measurement; real packaged WAV and native previews undergo SDL/OpenGL smoke and switch to another texture. The native test fixture uses only the existing recording’s samples.

Browser and file picker share the ECS VirtualList and Scrollbar through one authored tool composition, with fixed-size virtual row pools independent of dataset size. Page controls and the scrollbar update only ScrollPosition, input is skipped on stale binding, and row bindings use item/revision/owner. Viewport height is capped to the bounded pool (one extra row for fractional scrolling); a rail beside the viewport does not overlap item hitboxes. Tests force 4,098 asset entries and 1,031 directory entries with actual SDL hold/wheel, drag to end and Home without selecting a row, idle zero text rebinds; a stable preview uses one layout per draw. The same bounded row pools pass 3840×2160 logical UI layout (not a hardware performance claim).

### Skinned meshes and explicit rigs

Select an actual `.skmesh` VSKM resource; geometry/joint metadata appears with no fabricated image until a compatible rig is attached. Enter an exact existing `.rig` package key in **EXPLICIT RIG KEY (V2)** and click Attach rig. The loader uses VRIG's canonical layout ID (ordered parent, stable joint keys and inverse bind matrix values, as validated by the engine), as well as exact joint count. Legacy unknown layout or mismatches are refused even with equal joint counts; a previously accepted rig remains in place if a replacement fails. No names or suffixes are guessed for pairing. Active rig key is shown separately.

Choose a real clip index with Previous/Next; Play/Pause samples the authored VRIG frame rate using the same animation time sampler and actual GPU SkinPalette. No synthetic animation or inferred clip names. Only one ECS MeshRenderer/SkinRenderer preview subject and a bounded common HDR target. Neutral geometry inspection, not authored material reconstruction. Initial framing uses validated bind-only bounds, never animated culling; orbit/zoom can inspect larger motions. Playing is capped by the Viewer 60 FPS loop and paused when the inspector is hidden. Test includes actual Roadwarden/Salvager equal-count incompatible bind layout, actual Roadwarden clip and Ash Wolf clip with framebuffer changes, switching to texture and back without retained rig.

### Static geometry conversion
The Mesh conversion tab uses explicit source and new destination paths, with
the same file picker and one background operation as package tools.
Import triangulated OBJ to native .mesh; export single-frame triangle .mesh
to OBJ. Existing targets and symbolic-link targets are never overwritten.
The shared CPU AssetServer mesh loader and native encoder handle input;
OBJ export writes C-locale decimal coordinates, triangle winding, normals
and UVs. OBJ import expands indexed corners and normalizes normals; vertex
colors, materials, groups, skeletons and animation are not preserved.
The inspector also previews packaged OBJ geometry through the existing typed mesh loader.
Mesh conversion is geometry-only, not a general scene/material importer.

## Native 2D atlas animation inspector

Open a VNGPCK containing an authored `.vatl` clip asset and a native
`.tex` texture (see [the VATL format and authoring example](../../docs/scene.md#variable-duration-atlas-animation-optional-renderer2d-binding)).
Select the animation entry in Browse. Texture identity is independent
of the animation: enter the exact canonical package key and press
**Attach**, or press **Pick**, filter the left catalog for the texture,
then click its row without losing the selected clip. Escape cancels
picking. An unknown/wrong-kind key or invalid texture payload cannot
replace the active texture. A newer explicit attach cancels the previous
unfinished candidate. No file name convention, inferred atlas, duplicate
decoder, texture copy, generated frame image or extra GL target is used.
The native AssetServer manages both leases; selecting a different asset
or opening another package releases them, and loading failures are shown.

The inspector displays clip/frame indices, elapsed/total seconds,
sampled frame size and the active texture. The colored seek slider
scrubs the actual variable-duration timeline (mouse and Home/End/Left/Right
keyboard controls). Play/Pause, previous/next clip, Forward/Reverse and
Loop/Once control the same native AtlasPlayer. The rate slider selects
0.25–4x magnitude in 0.25 increments; reverse preserves magnitude.
Seeking pauses playback, 100% displays the last frame for either mode,
and Once automatically pauses at the applicable end. Hidden tabs do not
advance the animation. In the idle paused case no timeline re-sampling is
needed unless a resource revision or explicit control changes. Published
reloads resample the native timeline and refresh the borrowed texture
token; a failed replacement otherwise keeps the old visible texture.

The existing ECS ImageNode uses the actual sampled UV rectangle and
fits its aspect ratio. The preview uses the same native texture filter;
adjacent cells can bleed without proper authored atlas padding/gutters.
A subpixel aspect dimension is displayed with a one-logical-pixel
minimum. This is inspection/playback, not an animation editor or a
frame-exporter. The authoring format remains engine-owned, usable in
disk, memory, or packed assets.

Smoke fixture writes a small diagnostic atlas and texture, packs the real
native resources and drives the SDL input adapter. It checks full clip
changes, exact UV and actual framebuffer colors in all four cells,
explicit catalog selection, malformed clip rejection/recovery, failed/superseded candidates, scrub,
pause/play/reverse/rate and once-endpoint, active-lease reload, switch,
remount, minimum window size and idle resident payload/row behavior.
Run `ctest --test-dir build -R '^veingine_viewer_atlas_gl_smoke$' --output-on-failure`
with GPU tests enabled. The fixture is diagnostic data only (not Veinbash
graphics); unattended runs use Mesa software GL and must not be interpreted
as owner-GPU performance.

## Authored PBR material inspector (VMAT)

Select a packaged `.vmat` definition in Browse. The Viewer uses the core
[VMAT typed loader and binding](../../docs/assets.md#portable-authored-pbr-materials-vmat),
not an independent decoder, file-name guesser, or fake material. It waits for
the declared texture/array references to be ready and displays a diagnostic
UV sphere (ordinary material) or horizontal terrain patch (layered PBR)
through the same ECS MeshRenderer, PBR shaders, existing orbit camera and
HDR/post target used by geometry inspection. The tool geometry and lighting
are diagnostic, not game art. Drag/wheel orbit and zoom; roughness/metallic
are from the authored scalar values.

The mount's explicit native kind catalog maps `srgb`, `linear`,
`array_srgb`, `array_linear` to the corresponding color-space/texture
loaders. A project may choose different names for these four known native
formats. Supply the actual authored names when opening the Viewer, e.g.:

```sh
veingine_viewer --pack assets.vngpck --font-key DejaVuSans.ttf \
    --material-kind-srgb project_color --material-kind-linear project_data \
    --material-kind-array-srgb terrain_color --material-kind-array-linear terrain_data
```

These are explicit one-name-per-format mappings, not arbitrary mod-loader
plugins or aliases inferred from extensions. The catalog is reused for
subsequent package mounts. Unknown kinds, missing/invalid textures, or
incompatible payloads show typed diagnostics; there is no dummy texture
fallback. Asynchronous selection retains only the selected definition's
leases, one generated sample mesh and one native runtime material. Cancel
or change selection/remount clears the ECS subject and releases runtime
assets before releasing the binding. No extra renderer or framebuffer is
created, and idle frames do not rebuild material resources. Bounded mount
capacity allows the cancelled dependency batch to drain concurrently with
a new one. The Viewer does not edit VMAT or import external MTL files yet.
