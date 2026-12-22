#pragma once
#include "veingine/ui/context.hpp"
#include "veingine/ui_ecs/components.hpp"
#include "veingine/ui_ecs/node.hpp"
namespace veingine::ui_ecs {
// IDs allocated by the caller's ECS; never use IDs from another world. Register once at initialization.
struct UiComponents {
    ecs::EcsComponent node, computed, parent, background, border, radius, text, text_font, text_color,
        text_layout, image, visibility, scroll, interaction, grid, placement;
};
ecs::EcsStatus ui_ecs_register(ecs::EcsWorld *, UiComponents *);
// Convenience for a node + computed + parent. Components remain ordinary caller-owned ECS data.
ecs::EcsStatus ui_node_spawn(ecs::EcsWorld *, const UiComponents &, const Node &, Parent, ecs::EcsEntity *);
struct UiTree;
struct UiTreeConfig {
    uint32_t max_nodes, max_grid_tracks;
    float scroll_step = 32; // logical pixels per wheel unit; zero disables wheel handling
};
struct UiTreeStats {
    uint32_t nodes;
    size_t allocated_bytes;
};
enum TreeStatus { TREE_OK, TREE_INVALID, TREE_LIMIT, TREE_MEMORY, TREE_CYCLE, TREE_STALE, TREE_DRAW_ERROR };
UiTree *ui_tree_create(UiTreeConfig);
void ui_tree_destroy(UiTree *);
UiTreeStats ui_tree_stats(const UiTree *);
// Layout rebuilds from caller ECS, publishes ComputedNode only after whole tree succeeds.
// A Node requires ComputedNode. Invalid parent/cycle is rejected. No allocation after create.
TreeStatus ui_tree_layout(UiTree *, ecs::EcsWorld *, const UiComponents &, ui::UiRect viewport);
// Frontmost visible pickable node wins, pointer capture uses entity generation. Updates existing Interaction.
TreeStatus ui_tree_interact(UiTree *, const ui::UiInput &);
// Emit into already-open renderer-agnostic UI frame. No structural changes between layout/interact/draw.
TreeStatus ui_tree_draw(UiTree *, ui::UiContext *);
} // namespace veingine::ui_ecs
