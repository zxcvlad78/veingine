# Veingine ECS UI

`veingine::ui` is the single UI module, depending on ECS and FreeType. Retained Node and drawing primitives share the module; no separate ECS adapter target. Its retained tree is ordinary ECS data, inspired by [Bevy Node](https://docs.rs/bevy/latest/bevy/ui/struct.Node.html) and its [flex layout example](https://bevy.org/examples/ui-user-interface/flex-layout/). There is no CSS parser, selector engine, virtual DOM or dedicated widget object hierarchy. The lower-level UI drawing API and OpenGL adapter remain independently usable.

## Components and example

Register once in the application-owned ECS world (allow 16 component registrations); IDs belong to that world. Node declares ComputedNode and Parent through ecs_require. Spawning or adding Node automatically inserts both if absent. The convenience function sets authored Node/Parent values; all optional components can be added with the normal ECS API.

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
- `tree.hpp`: create tree with explicit maximum node and grid-track counts; all scratch memory is allocated once (packed grid occupancy, reused sort/preorder array, mutually exclusive flex/grid placement scratch). Registration failure may partially consume component IDs: discard the incomplete setup and register in a fresh world. One owner thread; keep the world alive until tree no longer uses it.

## Frame sequence

1. Update ECS layout/content components, spawn/despawn as required.
2. Call ui_tree_layout with viewport in logical pixels; invalid hierarchy, cycles, overflowing limits and invalid inputs return status without partially publishing computed geometry.
3. Call ui_tree_interact with input snapshot. Frontmost visible pickable node wins; captured pointer follows entity generation. Interaction and ScrollPosition are updated, application decides what the input means.
4. Update visual components; repeat layout if geometry/content/scroll changed. Rebuild if ECS structurally changed (stale snapshot rejected). Caller may reuse an unchanged layout.
5. ui_begin, ui_tree_draw, ui_end; consume draw data via the chosen backend. An invalid/stale tree invalidates the open draw frame; no partial stream is published.

Layout traverses data in bounded reusable records, sorts only when sibling/root ordering requires it, runs intrinsic size bottom-up and positions top-down; no allocations in layout/interact/draw after setup. Commands merge through the original UI draw stream.

## Scope

This is a native subset, not a complete port of Bevy/Taffy: single-line flex, explicitly declared grid tracks with spans and automatic cell placement. No flex-wrap, implicit grid tracks, CSS minmax, baseline alignment, transforms/independent z-index, automatic dirty tracking, focus navigation or text shaping. Hit testing and clipping are rectangular, even with rounded visuals. Sibling order determines paint and hit order. Text uses existing UTF-8 glyph metrics. Unchanged layout can be reused by caller; automatic invalidation is not implemented.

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
