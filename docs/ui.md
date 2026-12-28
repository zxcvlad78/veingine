# Veingine UI

For retained, Bevy-inspired component-driven layouts, see [ECS UI](ui_tree.md). Use this lower-level immediate API for custom drawing and widgets.

The UI module owns ECS UI and low-level drawing. Two independent CMake projects: `veingine::ui` (renderer-agnostic ECS tree and drawing primitives, FreeType font builder) and `veingine::ui_gl` (OpenGL 3.3 backend using `veingine::graphics`). No SDL dependency inside UI core, no game/editor data, no mandatory OpenGL dependency for headless core. Public APIs have module namespaces and small responsibility-specific headers.

## Lifetime, data and extension

- `context.hpp`: explicit bounded `UiConfig{max_vertices,max_commands,max_depth,white_texture,style,white_uv}`; `ui_create` allocates all frame buffers once, `ui_destroy` frees them. Color and layout values are explicit caller-supplied `UiStyle`; no engine-defined palette. Never copy the context; owner thread only. Input is a snapshot supplied by client, no SDL polling in core. `left_pressed`/`left_released` edges can both be true in one frame; maintain `left_down`. `UI_SHIFT` is a held modifier; other key bits are frame events. `UiInput.text` borrowed through end, must not alias editable text buffer. Escape clears focus.
- `draw.hpp`: filled rectangles/borders, images (client texture token and UV rect), UTF-8 glyph quads, nested intersected clip rectangles in logical top-left coordinates. Consecutive commands sharing texture and clip merge; triangles in one contiguous vertex array; clip/command/vertex capacity explicit. If any frame exceeds capacity or has invalid data/unbalanced layout/clip, `ui_end` reports error and does not publish partial draw data. On failure reset next frame; UI state changes are not transactional. Caller renders `UiDrawData` after successful end; data valid until next successful begin.
- `layout.hpp`: nested horizontal/vertical layouts allocate remaining-space-clamped rectangles with caller spacing, custom placement also possible; scroll region owns no model/state (caller-owned offset and content height); first hovered region takes wheel input. Use scroll clip and local content rect for widgets, custom content. No hidden persistent scene/editor hierarchy.
- `interaction.hpp`: stable unique nonzero `UiId` from caller (`ui_id` convenience hash seeded by a scope). `ui_control` exposes hovered/pressed/held/released/clicked; custom widgets combine this with draw functions and app state. First eligible overlapping control owns pointer input, held goes outside bounds until release; do not invoke multiple controls with same ID in a frame. `ui_text_selection` returns focused field's byte range (caller owns the clipboard adapter).
- Clipboard editing is shared by immediate and retained fields. Supply an optional caller-owned `UiClipboard` on `UiInput` and one `UI_COPY`, `UI_CUT`, or `UI_PASTE` event (Ctrl/Cmd+C/X/V). No callback runs without an admitted focused text field and an explicit action. Copy/cut writes exactly the selected UTF-8 bytes; cut changes the buffer only after a successful write. Paste borrows disjoint bytes bounded by field capacity minus terminator, releases once after a successful read (including invalid/empty results), and uses the existing UTF-8/control filtering and whole-scalar insertion. Failed read/write, unavailable provider or empty input preserves the selection and text. A false or throwing read owns its own cleanup; release must be noexcept. Copy/cut of an empty selection and paste into a full unselected field do not access the provider. Multiple clipboard action bits are rejected. Clipboard events cannot also submit the text or insert unrelated raw input. `UiEditResult.clipboard` and `UiTreeRoute.clipboard` expose the outcome; ordinary text edits remain unchanged. The core has no SDL/OS dependency or clipboard state. The SDL example bridge owns the explicit on-demand allocation and release; no clipboard accesses from drawing, networking or scripts.
- Optional text edit history: explicitly create `UiTextHistory` with a
  maximum record count and byte budget; attach to the immediate
  `ui_text_input[_update]` overload or borrow it from one retained
  `TextField.history`. Destroy after its editor/field is gone, never copy or
  share an object between live fields. One bounded allocation at create,
  no allocation during input/undo/redo; records hold only removed/inserted
  UTF-8 bytes and before/after edit geometry, not a second current text.
  Oldest records are evicted in a circular byte/record arena; a real edit
  too large to record still succeeds and clears both stacks (Budget).
  New mutation discards redo; identical replacement, empty/failed edit
  and copy do not. Undo restores the previous caret/selection and redo
  the new one; cursors are revealed by the existing metric-aware scroll.
  Multiple actual mutations in one input are separate records. The
  caller must reset history before externally replacing/reusing the
  mutable buffer. Pointer/capacity changes or a mismatched text
  fingerprint also invalidate accidental stale history; exact changed
  bytes and capacity are checked before replay. Fingerprints guard
  accidental external edits, not cryptographic identity. No callback,
  raw text insertion or submit is replayed; ambiguous undo/redo/clipboard
  combinations are refused. UI history outcomes are in
  `UiEditResult.history` and `UiTreeRoute.history`; `ui_text_history_stats`
  reports undo/redo counts, delta bytes and explicitly reserved bytes.
  Objects are owner-thread only, never persisted/network-serialized. Do
  not attach history to sensitive/password fields; reset is logical,
  not secure memory erasure. Existing callers without a history keep
  their current storage and semantics, with no history allocation/hash.
  Shared SDL adapter maps Ctrl/Cmd+Z, Ctrl/Cmd+Shift+Z and Ctrl/Cmd+Y to
  one focused history action (no repeat/Alt); caller's allowed mask
  governs availability. Actual demo and Veinbash console opt in; the
  latter uses independent authored `console.edit_history={records,bytes}`
  and clears the local edit history on submission, external completion
  or command-history navigation, never dispatching a command on replay.
- `widgets.hpp`: panel, label, release-to-activate button, checkbox, clamped drag slider, single-line UTF-8 text field: mouse caret/drag selection, left/right/home/end, shift, select-all, backspace/delete, overflow-safe insertion of complete UTF-8 scalars, enter/escape, horizontal caret scrolling, focus cleared on outside click/omitted widget. Input and editable storage explicitly owned by app. Supply `UI_WORD` with left/right/backspace/delete for token navigation/deletion (SDL adapter: Ctrl, including Ctrl+Shift to extend selection). Left skips preceding whitespace then the preceding token run; right consumes the current run then subsequent whitespace. Unicode White_Space separates tokens, ASCII letters/digits/underscore and other non-ASCII non-whitespace scalars are identifier runs, ASCII punctuation forms a separate run. Existing selection collapses on unshifted movement, and deletion removes an existing selection first. No language-sensitive word or extended grapheme segmentation. One shared SDL keyboard mapping for the UI examples/viewer and Veinbash menu, console and inventory quantity field preserves caller-specific action routing; repeat navigation/deletion is accepted, repeated Enter/Space activation or clipboard shortcuts are not. No SDL dependency in the core.
- `font.hpp`: accepts caller-defined sorted immutable glyph metadata and texture; optional atlas builder uses FreeType from selected font path and sorted disjoint Unicode ranges, explicit dimensions/glyph budget/fallback. One byte of coverage per texel (mask8), sampled as white RGB + coverage alpha with reserved opaque texel (0,0). Upload via graphics TextureFormat::mask8; no redundant RGB storage, identical compositing. Set texture after upload and `white_texture` to same atlas, `white_uv` to `{.5f/width,.5f/height}` to merge solids and text. `ui_font_release_pixels` after upload retains glyph and pair metrics, `ui_font_destroy` releases remaining data. UTF-8 decoder rejects overlong/surrogate/invalid sequences; scalar navigation, not full grapheme segmentation. Current layout is simple left-to-right glyph advances with optional native horizontal kerning; no full shaping/bidi. Optional single-line preedit is described below. Clients can supply their own glyph and pair metadata. Glyphs missing from configured ranges fall back explicitly. No runtime font rasterization per frame.

### Glyph lookup

Sorted immutable glyph metadata remains caller-owned. For a font whose
first adjacent codepoints form a contiguous run, lookup probes actual
array-derived unit-stride indices from the beginning, midpoint or tail.
A probe must match the requested codepoint and be its first occurrence;
otherwise the sorted lower-bound search resolves it. Fonts with a
noncontiguous leading pair skip the dense probes entirely; an absent
codepoint still uses the configured fallback. No language ranges, lookup-table allocations, cache
state, metadata layout changes or text geometry changes are introduced.
This improves common dense Latin/Cyrillic atlas runs; performance remains
dependent on the actual distribution of glyphs.

### Optional horizontal kerning

`UiFontConfig::max_kerning_queries` and `max_kerning_pairs` are opt-in
budgets: both zero disables kerning; otherwise both must be positive.
For a face supporting native kerning, the actual loaded glyph count squared
must fit the query budget. FreeType's `FT_Get_Kerning(FT_KERNING_DEFAULT)`
runs only during atlas construction, using the glyph indices collected
during rasterization. Only nonzero x adjustments are retained, in a sorted
12-byte `UiKerningPair` array with exact codepoint keys. If a budget or
allocation fails, no atlas is published; no partial kerning table is accepted.
A face without native kerning uses an empty table.

A custom font can borrow its own immutable table, sorted uniquely by
(left,right). Pairs describe actual resolved glyphs, including explicit
fallback; a missing glyph without fallback draws nothing. An adjustment
must be finite with a finite, nonnegative adjusted advance. Layout,
fitting, wrapping, drawing and caret selection use the same signed pair
advance. Line breaks reset the previous glyph; independently drawn fitted
suffixes start a separate run. Kerning is native horizontal positioning,
not OpenType shaping, ligatures, bidi or grapheme segmentation. Neither
FreeType calls nor allocation occur during frame text placement. The
appended C++ fields preserve old aggregate source initialization; rebuild
C++ consumers against the new native struct layout. The demo supports
`--kerning`; existing app configurations remain opt-out by default.

### Optional text composition

Set `UiConfig::max_preedit_bytes` or `UiTreeConfig::max_preedit_bytes`
to a positive explicit budget. Zero disables composition storage; there
is one transient reserved buffer per router, never per field, node or
history. Pass `UiInput::preedit` with `updated=true`, borrowed UTF-8
bytes, scalar start/selection length (−1 unspecified); empty update
clears. Invalid UTF-8, range or over-budget data clears rather than
truncates the preview. A text editing update never commits bytes, even
if the caller combines it with key/text data. `cancel_preedit` cancels on
platform focus loss. Composition replaces the selected range only in
the visual field and renders selection, underline and caret; committed
buffer/history remain unchanged until normal `UiInput.text` commit.
Keyboard edit/activation keys are consumed while composing and Escape
first cancels; pointer press, explicit cancel, field/focus loss clear
preview. A retained outside press while composing consumes the gesture
(including release); repeat the click to activate another control. No shaping, bidi, grapheme segmentation or candidate-list
renderer. Each preview run uses normal scalar font advances/kerning.
Rebuild native C++ clients after the appended config/input fields.

`ui_text_input_area` and `ui_tree_text_input_area` expose the current
logical clipped area and horizontal caret relative to its x; immediate
query is opt-in. The shared SDL example adapter maps TEXT_EDITING scalar
offsets and uses SDL_SetTextInputArea on its window owner thread. The UI
demo opts into SDL_HINT_IME_IMPLEMENTED_UI="composition" before SDL
initialization; actual candidate list remains native. Only opt in after
all application input routes handle editing/commit, focus changes and
native cancellation correctly. In particular, raw Escape, Tab, Enter or
gameplay shortcuts must not bypass the composing editor's authority.
V297 uses the same bridge in Viewer path/search, Veinbash retained console,
menu address/port/seed and quantity dialog. Native start/stop follows actual
editable/window focus; host shortcuts must check preedit state before changing
focus or executing an action. A preview is not a command, transfer or a valid
committed numeric value. Native OS IME itself and full shaping are not tested.
See [SDL_TextEditingEvent](https://wiki.libsdl.org/SDL3/SDL_TextEditingEvent),
[SDL_SetTextInputArea](https://wiki.libsdl.org/SDL3/SDL_SetTextInputArea)
and [SDL_ClearComposition](https://wiki.libsdl.org/SDL3/SDL_ClearComposition).

## Backend

`veingine/ui_gl/renderer.hpp`: create/destroy with owning GL context current; client binds framebuffer. Logical frame origin `(0,0)` and pixel viewport passed separately, clip rectangles converted to GL scissor including pixel scaling and Y inversion. One contiguous VBO upload per nonempty frame, one draw per coalesced command; GL texture IDs passed as texture tokens. Backend checks range/ordering/count/clip validity before draw and explicitly sets alpha blend (separate alpha factors), disables depth/cull, sets scissor, program, active texture and VAO; exits with blend/scissor disabled. It is a pass-owning backend, not a GL state restoring wrapper. For transparent offscreen targets resulting RGB is composited; when subsequently blending the texture, use the appropriate premultiplied convention rather than treating it as uncomposited straight RGB. The renderer2d path likewise has explicit alpha/cull pass state.

```cpp
#include <veingine/ui/context.hpp>
#include <veingine/ui/layout.hpp>
#include <veingine/ui/widgets.hpp>
#include <veingine/ui/draw.hpp>
using namespace veingine::ui;
// App already owns a white texture and a font/atlas and supplies app_style.
UiContext *ui = ui_create({65536, 1024, 16, white_texture, app_style});
// Every frame, fill UiInput from platform events; logical screen dimensions from client.
if (ui_begin(ui, {0, 0, width, height}, input) == UI_OK) {
    if (ui_layout_begin(ui, {20, 20, 240, 200}, UI_VERTICAL, 8)) {
        if (ui_button(ui, ui_id("apply"), ui_layout_next(ui, 36), font, "Apply")) apply = true;
        ui_checkbox(ui, ui_id("enabled"), ui_layout_next(ui, 36), font, "Enabled", &enabled);
        ui_layout_end(ui);
    }
    UiDrawData data{};
    if (ui_end(ui) == UI_OK && ui_draw_data(ui, &data) == UI_OK) {
        // Forward to chosen backend with its own texture mapping and viewport.
    }
}
```

## Verification

```sh
cmake -S modules/ui -B /tmp/vein-ui -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/vein-ui -j2
ctest --test-dir /tmp/vein-ui --output-on-failure
# With a system font selected by Fontconfig (test path supplied by caller):
/tmp/vein-ui/veingine_ui_test --font-test "$(fc-match -f '%{file}' sans-serif)"
taskset -c 1 /tmp/vein-ui/veingine_ui_test --benchmark

cmake -S examples/ui -B /tmp/vein-ui-demo -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build /tmp/vein-ui-demo -j2
ctest --test-dir /tmp/vein-ui-demo --output-on-failure
/tmp/vein-ui-demo/veingine_ui_demo
/tmp/vein-ui-demo/veingine_ui_demo --smoke --capture /tmp/ui.bmp
```

Demo Fontconfig discovers system sans; `--font path.ttf` overrides it. Actual GPU smoke checks button counter, checkbox state and Russian UTF-8 text, draws and verifies bright glyph pixels, no tracked UI growth. Screenshot visually inspected 1120×700, actual glyphs including Cyrillic, scroll list, controls and preview. No hardcoded font paths in module. On CPU1, Release 10k rectangles × 101 samples after 10 warmups: p50 .329 ms, p95 .349 ms; 60k vertices, 1 command, 1,922,280 B tracked (does not include font or driver), constant across frames. Actual workbench 3,162 vertices/42 commands, 3,258,360 B reserved with 100k vertex capacity (client config). Timings CPU command generation, not GPU/FPS. Actual GPU pixel test checks HiDPI upper-left clip, outside pixels blue, correct alpha=255 even after GL cull state, rejects malformed draw stream. UI core ASan/UBSan/LSan including real font success and tiny-atlas rollback, independent UI GL/demo Release and aggregate 27/27. No claim of complete editor, docking/tree, accessibility or full input method support; these can be built on the public data and pointer APIs.

### Asset-backed font atlas

`ui_font_build_memory(UiFontAtlas *, const uint8_t *bytes, size_t size, const UiFontConfig &)` runs the same FreeType atlas builder as the standalone file-path API, using `FT_New_Memory_Face`. The `path` field is ignored for this call and may be null. Byte size must fit `FT_Long`; null/empty input is rejected. Source data is required only during the call, and the atlas owns separate pixel/glyph allocations. Use `assets::raw_bytes_asset_loader` for rooted reads and lifetime/budget management; the UI module remains independent of AssetServer. Invalid input does not publish a partial atlas; regression tests compare memory/file glyphs and coverage and verify the atlas remains usable after freeing source bytes. Veinbash uses this path; the existing standalone file-path API remains available for clients such as the deferred editor.

Optional explicit fixture for independent CMake tests: configure `-DVEINGINE_TEST_FONT=/absolute/path/to/licensed-font.ttf`; CTest registers `veingine_ui_font_source_test`. The module needs no application font asset dependency. Veinbash's own shipped font can be passed explicitly for local integration tests.
