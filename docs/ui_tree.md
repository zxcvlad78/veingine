# Veingine ECS UI

`veingine::ui` is the single UI module, depending on ECS and FreeType. Retained Node and drawing primitives share the module; no separate ECS adapter target. Its retained tree is ordinary ECS data, inspired by [Bevy Node](https://docs.rs/bevy/latest/bevy/ui/struct.Node.html) and its [flex layout example](https://bevy.org/examples/ui-user-interface/flex-layout/). There is no CSS parser, selector engine, virtual DOM or dedicated widget object hierarchy. The lower-level UI drawing API and OpenGL adapter remain independently usable.

## Contents

- [Components and example](#components-and-example)
  - [Atlas frame chrome](#atlas-frame-chrome)
- [Frame sequence](#frame-sequence)
- [Scope](#scope)
- [Build and verification](#build-and-verification)
- [Retained binary and exclusive choices](#retained-binary-and-exclusive-choices)
- [ComboBox (dropdown)](#combobox-dropdown)
- [Scrollbar (explicit retained scroll control)](#scrollbar-explicit-retained-scroll-control)
- [VirtualList (fixed-height vertical row virtualization)](#virtuallist-fixed-height-vertical-row-virtualization)
  - [Tooltip](#tooltip)

## Components and example

Register once in the application-owned ECS world (reserve ui_component_count() component registrations); IDs belong to that world. Node declares ComputedNode and Parent through ecs_require. Spawning or adding Node automatically inserts both if absent. The convenience function sets authored Node/Parent values; all optional components can be added with the normal ECS API.

```cpp
#include <veingine/ui/tree.hpp>
#include <veingine/ecs/component.hpp>

namespace u = veingine::ui;
namespace e = veingine::ecs;

// world already created by caller; check each status.
u::UiComponents ids{};
if (u::ui_register_components(world, &ids) != e::ECS_OK) return false;
u::Node panel{};
panel.width = u::percent(100);
panel.height = u::vh(100);
panel.padding = u::all(u::px(12));
panel.flex_direction = u::FlexDirection::Column;
panel.row_gap = u::px(8);
e::EcsEntity root{};
if (u::ui_node_spawn(world, ids, panel, {}, &root) != e::ECS_OK) return false;
u::BackgroundColor bg{{0.1f, 0.12f, 0.16f, 1}};
if (e::ecs_add(world, root, ids.background, &bg) != e::ECS_OK) return false;
```

- `node.hpp`: layout-only Node, typed Auto/Px/Percent/Vw/Vh, edge sizes, min/max, aspect ratio, flex direction/grow/shrink/basis/justify/align, absolute and relative offsets, overflow and display. GridTemplate holds borrowed immutable row/column arrays with Auto/Px/Percent/Fr; GridPlacement specifies zero-based positions/spans or automatic placement.
- `components.hpp`: Parent (generational handle, explicit sibling order; generation zero is root), BackgroundColor, BorderColor, BorderRadius, Text, TextFont, TextColor, TextLayout, ImageNode, Visibility, ScrollPosition, Interaction and ComputedNode. Text and font data are borrowed; keep them alive through layout and draw. Application theme values are typed data, not built-in content strings/palettes. Missing TextColor uses the caller-supplied UiStyle.text. Border widths affect layout; corner radii affect drawing. Display::None removes layout; Visibility=false hides a subtree without removing its layout.
- `tree.hpp`: create tree with explicit maximum node and grid-track counts; all scratch memory is allocated once (packed grid occupancy, reused sort/preorder array, mutually exclusive flex/grid placement scratch). Registration is atomic: failed bundle registration leaves both the world and output IDs unchanged. One owner thread; keep the world alive until tree no longer uses it.

### Atlas frame chrome

Attach optional `Frame` via `ids.frame` to draw a textured center, repeated horizontal/vertical rails and four independent corners around a node's computed border box. It uses the same low-level `ui_frame` helper as immediate rendering. Supply atlas UVs, texture lease, tint, border thickness (logical pixels), corner/rail size ratios. Zero border draws just the center; small rectangles scale the rails and corners proportionally. Visible rail segments are bounded by the current draw clip/capacity, and the final segment crops its UV instead of stretching it. It adds no layout, intrinsic size, pointer interaction or extra entities: choose padding/overflow using the ordinary Node. Malformed appearance data is rejected before publishing the layout or draw stream. The caller retains the texture for the lifetime of the drawn frame.

## Frame sequence

1. Update ECS layout/content components, spawn/despawn as required.
2. Call ui_tree_layout with viewport in logical pixels; invalid hierarchy, cycles, overflowing limits and invalid inputs return status without partially publishing computed geometry.
3. Call ui_tree_interact with input snapshot. Frontmost visible pickable node wins; captured pointer follows entity generation. Interaction and ScrollPosition are updated, application decides what the input means.
4. Update visual components; repeat layout if geometry/content/scroll changed. Rebuild if ECS structurally changed (stale snapshot rejected). Caller may reuse an unchanged layout.
5. ui_begin, ui_tree_draw, ui_end; consume draw data via the chosen backend. An invalid/stale tree invalidates the open draw frame; no partial stream is published.

Layout traverses data in bounded reusable records, sorts only when sibling/root ordering requires it, runs intrinsic size bottom-up and positions top-down; no allocations in layout/interact/draw after setup. Commands merge through the original UI draw stream. Optional layout/control components are collected from their ECS dense sparse-set pools after indexing the Node rows. Empty pools need no per-node probes; each present member is mapped by the full generational handle. If a pool is larger than the tree, scan only its Node rows. Non-node members are ignored, and all borrowed pointers are reacquired on each layout. Validation still precedes geometry publication. No extra per-node storage or allocation is required.

When input grants a focused enabled `TextField`, the shared clipboard
reducer handles `UI_COPY`, `UI_CUT`, or `UI_PASTE` through the caller's
optional `UiClipboard` adapter. `UiTreeRoute.clipboard` reports that single
action. Stale layouts, disabled fields, modal exclusion, and Tab routing
cannot access the clipboard. Clipboard paste does not submit a field.
See [UI lifetime and editing contract](ui.md#lifetime-data-and-extension).

## Scope

This is a native subset, not a complete port of Bevy/Taffy: single-line flex, explicitly declared grid tracks with spans and automatic cell placement. No flex-wrap, implicit grid tracks, CSS minmax, baseline alignment, transforms/independent z-index, automatic dirty tracking or full text shaping. Hit testing and clipping are rectangular, even with rounded visuals. Sibling order determines paint and hit order. Text uses existing UTF-8 glyph metrics. Unchanged layout can be reused by caller; automatic invalidation is not implemented.

## Build and verification

```sh
cmake -S modules/ui -B /tmp/vein-ui-ecs -G Ninja
cmake --build /tmp/vein-ui-ecs -j2
ctest --test-dir /tmp/vein-ui-ecs --output-on-failure
cmake -S examples/ui -B /tmp/vein-ui-example -G Ninja -DCMAKE_BUILD_TYPE=Release -DVEINGINE_GPU_TESTS=ON
cmake --build /tmp/vein-ui-example -j2
/tmp/vein-ui-example/veingine_ui_demo
```

Demo: real ECS hierarchy, flex/grid, scroll, click, toggle, drag changing Node.width; optional `--light` and `--font PATH` select example palette/font. `--smoke` validates interactions and rendered glyph pixels. `--capture PATH.bmp` saves frame. `veingine_ui_tree_test --benchmark` reports full-layout and draw-emission p50/p95 on 10k children; not GPU FPS.

## Retained binary and exclusive choices

`Checkbox` requires Node, Interaction and FocusTarget; its checked value lives
in the component. Click release inside the captured control, Space or Enter
changes it exactly once. `changed` clears on the next interaction. Programmatic
writes do not emit user-input events.

`RadioGroup` is a parent Node; each direct option child carries `RadioButton`.
The group owns the selected child entity (zero means no selection), not a copy
of per-button booleans. Layout rejects wrong/stale selected entity references,
radio children without a group parent and competing input reducers. On user
selection, group.changed and the newly selected button.changed are set; selecting
the current option emits no change. Arrow keys move and select among enabled
visible sibling options with wraparound. Tab focuses enabled visible options;
Space and Enter select the focused option. Disabled controls block underlying
pointer hit-testing and cannot activate. Groups may intentionally retain a
selected disabled option; the user can choose another enabled one.

`ChoiceStyle` authors logical indicator size, borders, hover/held/disabled/focus
colors and mark colors for both choices; zero indicator size fits the content
box. The shared UI drawing primitive renders checkbox and radio state. A
checkbox in Veinbash's settings edits the draft fullscreen value; Apply/Cancel
retain the same existing settings transaction and cap. The ECS UI example
shows a checkbox and two radio options using actual ECS selection.

## ComboBox (dropdown)

Attach ComboBox to a trigger Node with authored dimensions, TextFont, optional
TextColor and ChoiceStyle. Its referenced popup must be a direct child with
Popup (modal, dismiss_escape, dismiss_outside) and RadioGroup. The list rows
are direct RadioButton children with Text and TextFont; the selected entity in
RadioGroup is the sole committed value. The trigger displays the selected
row's actual Text and draws a chevron. No duplicated option strings or values.

A click, Enter, Space or Up/Down opens the popup. UiTreeRoute.opened_popup
reports the existing popup entity and invalidates layout; re-layout before
drawing or further input. The popup initially focuses the selected enabled
visible option when available. Up/Down/Left/Right navigate without changing
the committed value. A click or Enter/Space commits, closes and restores trigger
focus, and ComboBox.changed reports only a changed committed selection.
Escape/outside cancels with the same popup input trapping and no change.
The disabled trigger or all-disabled option set cannot activate. Resize
re-layout closes if the trigger or every enabled option is clipped. Radio
groups outside ComboBox retain their normal immediate arrow-selection behavior.

### Parent-anchored popup placement

The default `PopupPlacement::Authored` keeps the existing absolute Node
layout, including its position in a scrolling parent's extent whether open
or closed. For a dropdown or an anchored floating panel, opt in explicitly:

```cpp
u::Node list{};
list.position_type = u::PositionType::Absolute;
list.width = u::percent(100);
// Auto height follows actual option children.
list.flex_direction = u::FlexDirection::Column;
e::EcsEntity popup{};
if (u::ui_node_spawn(world, ids, list, {trigger, 0}, &popup) != e::ECS_OK)
    return false;
u::Popup placement{false, true, true, true};
placement.placement = u::PopupPlacement::Below;
placement.align = u::PopupAlign::Center;
placement.gap = 4;
if (e::ecs_add(world, popup, ids.popup, &placement) != e::ECS_OK)
    return false;
// Use the normal Popup or ComboBox APIs to open; re-layout before draw.
```

All values are authored ECS data. The direct parent is the anchor; no
duplicate position/component or runtime allocation is needed. The sparse
Popup value grows from 12 to 20 bytes on measured Linux x86-64; existing
aggregate initializers retain the authored default, but C++ consumers must
rebuild against the new component layout. No change to every Node record.
A validated tree-level flag selects the anchored positioning path once;
trees without anchored popups retain the ordinary pass without per-node anchor checks. Node width,
height, min/max and intrinsic sizing remain in the layout engine. Anchored
nodes must have Auto positional offsets and zero margins; use the explicit
nonnegative finite `gap` for space between the anchor and overlay.
`PopupAlign` chooses Start, Center or End relative to the visible anchor.
Position is clamped horizontally to its inherited clip; an oversized
overlay stays its authored width and is clipped, not scaled.

Below/Above chooses the preferred side, then flips if only the other side
fits. If neither fits, select the larger free vertical side (tie keeps
preference) and clip the overflow. There is no implicit portal through an
ancestor Overflow::Clip/Scroll, and no movement of surrounding content or
extra scroll extent due to an anchored popup. A fully clipped/hidden
anchor or no visible space on either side keeps the popup unplaced;
the runtime closes an already open overlay and nested popups, restoring
still-valid focus. A clipped/unplaceable closed ComboBox cannot activate.
A relocated menu uses one ComputedNode for drawing, hit-testing and focus.
The ordinary author positioning is never overwritten. Tab reveal may
scroll the popup's own scrollable content, not ancestors across an anchor
boundary where geometry could flip instead of merely translate.

The example dropdown uses this policy without special-case coordinates.
`--popup-below-smoke` checks actual SDL input and GL at 1120×700;
`--popup-placement-smoke` authors a bottom-edge trigger in a 720×560
window, checks the flip, actual click selection and keyboard dismiss.
Both accept `--capture PATH.bmp` to capture the open menu. This does not
claim a general responsive layout redesign or portal implementation.

## Scrollbar (explicit retained scroll control)

Attach `Scrollbar{target, UI_VERTICAL or UI_HORIZONTAL, min_thumb,
keyboard_step}` to an independently positioned Node (usually a sibling
of the scrollable pane in one flex row or column). It automatically
requires Node, Interaction, FocusTarget. The target must have
`ScrollPosition` with the matching Node overflow set to `Scroll`.
The target handle belongs to the same world and popup layer; the bar must
not be a scrolled descendant of the target. No implied overlay, layout
reservation, extra target children or automatic UI creation. The author
chooses width, height, position and spacing, e.g.:

```cpp
u::Node rail{};
rail.width = u::px(14);
rail.flex_shrink = 0;
e::EcsEntity scrollbar{};
if (u::ui_node_spawn(world, ids, rail, {row, 1}, &scrollbar) != e::ECS_OK)
    return false;
const u::Scrollbar control{list, u::UI_VERTICAL, 18, 30};
if (e::ecs_add(world, scrollbar, ids.scrollbar, &control) != e::ECS_OK)
    return false;
```

The target's `ScrollPosition` remains the only offset. The bar uses the
last computed viewport and maximum scroll range to derive thumb fraction
`viewport / (viewport + range)` and clamps the authored minimum thumb to
its track. `min_thumb=0` permits the exact proportional length;
`keyboard_step=0` disables arrow steps but not Home/End. No second Slider
or per-bar runtime offset; optional `ScrollbarStyle` supplies track/thumb,
hover/held/disabled/border/focus colors and border width. Otherwise use the
context palette. Invalid axis, target, competing control or style reject
before layout publication. Hidden/clipped/disabled target, no range or
no thumb travel disables input and focus; disabled bars still block pointer
click-through like other controls.

Clicking the actual thumb keeps the current value and preserves the grab
position. Track click centers the thumb under the pointer; drag clamps
outside the track. Vertical Up/Down, horizontal Left/Right and Home/End
operate on the same target. Wheel over a bar uses its bound axis. No fake
Interaction.clicked or external command. A changed offset invalidates the
current tree and sets `UiTreeRoute.layout_required`, also for wheel on a
pane bound to a scrollbar (including nonvirtual panes). Relayout and
rebind `VirtualRow` content before further input/draw; ordinary unbound
wheel behavior remains unchanged. A stale input/draw cancels a held
scrollbar gesture; Escape, pointer loss, changed target/range/viewport or
recycled target row also cancel. No extra per-node pointer, layout-state
mirror or per-frame allocation. Recompile clients against the expanded
UiComponents (two new sparse registrations).

Actual demo `veingine_ui_demo --scrollbar-smoke --capture PATH` validates
SDL pointer/keyboard input on a 100,000-entry virtual list with existing
bounded reusable rows; use `--light --kerning` for the alternate narrow
frame. The ordinary interactive demo enables the bar; the original smoke
fixture remains unchanged. See [validation](validation.md#v302-retained-ecs-scrollbars-28-december-2026).

## VirtualList (fixed-height vertical row virtualization)

Attach VirtualList to a scrolling vertical Node with authored height or flex
allocation. It requires the existing ScrollPosition; no second scroll or
first-row state is stored. Its item_count, row_height, row_gap and nonzero
revision are authored data. Increment revision whenever item identity or
ordering changes (including same-length filter/results changes).

Create a bounded pool of direct child VirtualRow nodes, ordered by Parent.order.
Their computed width is the list content width and height is row_height. The
list derives its logical scroll extent from item_count (not from the pool).
Layout computes the visible item interval without traversing the dataset,
clamps and publishes ScrollPosition, and publishes each row's item, owner,
revision and changed flag only after successful layout. UINT32_MAX means
unused; unused rows and descendants are not laid out, drawn or pickable.
If the viewport exceeds pool capacity, layout returns TREE_LIMIT without
publishing partial row bindings or scroll changes. Grow/recreate the pool
outside layout if a larger viewport is needed.

After each successful layout, bind changed rows from the logical dataset
using VirtualRow.item, then draw/interact. Update non-structural Text,
ImageNode and app metadata in place. Do not retain a separate first-row copy;
clicks and selection use the actual row binding. ScrollPosition has one
owner, not a separate list offset. Wheel or offscreen keyboard seek sets
UiTreeRoute.layout_required and invalidates the old geometry/bindings.

Keyboard Up/Down/Home/End navigates focused direct rows without another
input reducer. A visible enabled target is focused directly; an offscreen
target is brought into view through ScrollPosition and receives focus after
layout. Visible disabled rows are skipped; offscreen per-item disabled
policy belongs to the caller's dataset binding. Text fields/sliders/choices
retain their own keyboard reducers. When a pool row changes item/revision/
owner, incompatible pointer capture is canceled and stale activation cannot
fall through. Direct row focus follows a still-visible logical item across
pool reuse, otherwise clears; arbitrary descendant focus is cleared rather
than guessing correspondence. Rebound-row popups close. The application owns
item selection, presentation and per-item data; rebinding an application
widget also requires resetting any item-specific edit state it owns.

The ECS demo shows 100,000 logical items with 128 reusable row nodes; actual
SDL wheel and keyboard End select item 100,000. The tree allocates only for
the row pool, and its layout/input cost is independent of item_count.

### Bounded multiline text

For ordinary retained `Text` labels, `TextLayout.wrap_words` opts into word
wrapping constrained by the Node's **resolved content box**:

```cpp
// Node already has Text, TextFont and a resolved width/height.
u::TextLayout layout{u::TextAlign::Left, true, false, true};
if (e::ecs_add(world, label, ids.text_layout, &layout) != e::ECS_OK)
    return false;
```

All lines use the existing scalar-safe UTF-8 wrapping and resolved font
kerning; spaces/tabs are break opportunities, CR/LF/CRLF explicit line
breaks, and an explicit trailing newline reserves an empty final line.
Each line aligns left, center or right independently. Vertical centering
uses the visible complete lines. Long words can split between scalars; an
overwide single glyph is clipped and still consumes its scalar. The
content-box scissor applies to both axes. If there is no representable
width or room for one complete line, no glyphs are drawn; scaled line
overflow/underflow is invalid. The height budget deliberately omits
incomplete trailing lines (no last-line ellipsis in this mode).

`wrap_words` and the existing single-line `ellipsize` policy are mutually
exclusive; an invalid combination fails layout before geometry publication.
The default TextLayout behavior is unchanged. Buttons/ComboBox items and
TextField own their separate control drawing behavior. Choose the Node's
height explicitly or through existing flex/grid allocation; intrinsic
measurement of authored Text remains native unwrapped metrics, not
automatic height reflow based on a later resolved width. This is not
multiline editing, Unicode language-aware segmentation, shaping, bidi or
IME. The native sparse TextLayout size on Linux x86-64 is 3→4 bytes;
rebuild C++ consumers, no extra per-Node value.

### Tooltip

A source Node may own sparse Tooltip with borrowed immutable UTF-8 Text,
TextFont, monotonic delay_ns, explicit show_disabled and optional
`max_width` (nonnegative finite outer logical pixels, 0 uses the viewport).
A tooltip never spawns a popup/row, changes focus or captures input.
Source may be passive, or share an existing pointer Interaction. The same
frontmost clip/paint route blocks hints behind controls; disabled source
hints are opt-in. Set UiInput.time_ns to monotonic nanoseconds on each
event and idle frame snapshot, and pointer_available=false on
focus/pointer loss. No time-based advancement occurs merely from drawing;
the caller must deliver snapshots.

The hint is painted last using the context theme, constrained by its
authored width and viewport, anchored below the visible source (above
when space is limited). It automatically wraps text into the available
content width; the viewport height and padding give a complete-line
budget. Measurement and draw use the same wrap width; a one-line hint
reuses its measured prefix. The invisible text tail is not measured or
drawn once the line budget is exhausted. No readable line suppresses the
passive hint. No per-line memory allocation and no second font store;
Tooltip native sparse size remains 48 bytes on measured Linux x86-64
but callers must rebuild against the new field. Popup open/close, wheel,
capture, keys (except held Shift), pointer unavailability, resize,
source clipping/occlusion and virtual-row identity changes reset
pending/visible hints. Ordinary identical relayout preserves the delay.
Active tooltip state is owned only by the retained tree.

The example `--wrapped-text-smoke` uses actual 720×560 SDL/OpenGL retained
text and a long passive tooltip with an authored 360px outer width;
`--light --kerning` exercises the alternate palette and native glyph
pairs. Optional `--capture PATH.bmp` records the rendered result.

## Optional keyboard activation of ordinary ECS controls

`FocusTarget{true,true}` opts a node with `Interaction` into semantic button
activation. `FocusTarget{}` keeps the previous raw keyboard-target routing.
When the visible enabled node has focus, Enter or Space emits its existing
`Interaction.clicked` once for that interaction call. It does not create
`pressed`, `held`, `released`, a mouse click or a second dispatch channel.
The application consumes the same action it already uses for pointer
activation; raw `keyboard_target` remains empty for an admitted activation.
Tab/Shift+Tab retains focus navigation; an event that also navigates cannot
activate. A simultaneous pointer gesture owns its event. Disabled controls,
modal layers and stale layouts retain the existing checks. Typed reducers
(slider, text field, checkbox, radio, combo) and radio-group containers
cannot author this second activation policy. Missing Interaction rejects
layout. Clients must supply edge events and choose their own key-repeat
policy. The new bool is part of the sparse C++ component, requiring a
source rebuild of clients; no new registered component type or retained
record field is needed. No automatic scroll-to-focus or full accessibility
claim.

The Veinbash menu opts its ordinary authored buttons into this policy.
Its focused button uses the existing theme accent and brightness (the
asset-backed palette is borrowed from the pinned client config). Actual SDL
keyboard navigation and activation are exercised in menu-exit smoke, with
optional `--menu-keyboard-capture path.ppm` for the focused rendered frame.

## Optional Tab reveal in ordinary scroll containers

`FocusTarget.reveal_on_tab` opts a control into finding an entirely clipped
ordinary scroll target during Tab or Shift+Tab navigation. The default
remains visible-only; programmatic `ui_tree_focus` remains visible-only too.
The application must supply a `UiTreeRoute` and handle `layout_required`:
when true, the returned focus handle is pending, the current tree is stale,
and the application must relayout/rebind before drawing or accepting another
event. The revealing Tab does not also submit/activate the target or route
raw keys. Existing visible focus and typed reducers are unchanged.

The traversal considers nodes in paint order, skips disabled, hidden,
zero-sized, modal-excluded and unreachable entries. The reveal simulates
nearest scroll adjustments in computed global coordinates from the innermost
ordinary container to the viewport, fitting a smaller element completely
inside each scroll interval where possible, and exposing the nearest edge
for oversized content. It applies the whole validated scroll path, with no
allocation or additional retained record storage. Non-scroll clipping may
make a node impossible to reveal; in this case no scroll is committed. A
distinct pending scroll offset, current pointer gesture, wheel event,
missing route or virtual-list/row ancestor disallows generic reveal. Modal
focus never scrolls an ancestor outside its scope. The existing virtual
list seek and binding revision mechanism remains authoritative for recycled
rows. `reveal_on_tab` adds one sparse C++ component bool, not a new registered
component. Rebuild consumers of the public struct.

The UI demo has an ordinary scrollable controls panel and opts its standard
controls into focus reveal. `veingine_ui_demo --focus-scroll-smoke --capture
path.bmp` deliberately constrains the panel and drives real SDL Tab events
to reveal the text field; the normal demo layout is not constrained.


## Sibling ordering and temporary layout scratch (V289)

Sibling order is authored Parent.order, then entity index, including roots.
The Node rows are gathered from actual ECS archetypes, not guaranteed to
arrive in parent/sibling order. Already ordered rows skip sorting entirely.
Otherwise group by actual mapped parent using the reserved paint-index
array and pre-publication paint-group fields, then order each sibling or
root range with the shared allocation-free heap sort. Establish the
hierarchy preorder before the paint pass reuses this scratch. No new
per-node storage, recursion or allocation. Visibility, hierarchy validity,
cycle detection, clipping, popup ordering and pointer/focus semantics
are unchanged.

The independent tree_order_test checks authored order, ties, actual
computed position, emitted vertex colors and order, and pointer ownership.
Run the native executable with --benchmark for full ECS layout timing.
Four final alternating pairs of process-CPU samples: 128 parents with
10240 children 6.222/8.117→5.139/6.219ms p50/p95; 2048 parents
6.809/9.618→5.174/6.321ms. Ordered/flat layouts were roughly neutral,
and scratch, ECS bytes and draw digests were exactly unchanged. These
are CPU UI fixtures, not a full game or GPU FPS measurement.


### Opt-in single-line preedit (V296)

The retained router can reserve a shared composition buffer via
`UiTreeConfig::max_preedit_bytes`. It belongs to the currently focused
enabled TextField; programmatic focus changes, disabled/removed fields,
pointer interaction and explicit cancellation clear the preview.
`ui_tree_preedit_active` and `ui_tree_text_input_area` let the app
route native IME events and locate its OS candidate UI, with geometry
taken from the same clipped field as rendering. No TextField component
layout change, separate edit authority or per-node allocation. Existing
`TextField.changed/submitted` remain false for preview; real commit
runs normal shared editing. See [composition contract](ui.md#optional-text-composition).

V297: clicking outside a composing retained TextField cancels the shared
preview and suppresses that entire press/release, including a Confirm button.
A second ordinary click transfers focus or activates the control. Combined
key/text on a cancellation gesture is suppressed. Viewer and Veinbash now
use the retained editor rather than duplicate edit authorities.
