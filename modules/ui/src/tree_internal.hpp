#pragma once
#include "internal.hpp"
#include "veingine/ui/tree.hpp"
namespace veingine::ui {
constexpr uint32_t none = UINT32_MAX;
struct FlexScratch {
    float base, main, min_main, max_main, margin_start, margin_end, cross_start, cross_end;
    double weight;
    bool frozen;
};
struct GridScratch {
    uint32_t row, col, row_span, col_span;
    bool placed;
};
struct Record {
    ecs::EcsEntity entity, parent_entity;
    const Node *node;
    ComputedNode *published;
    const GridTemplate *grid;
    const GridPlacement *placement;
    ScrollPosition *scroll;
    Interaction *interaction;
    Popup *popup;
    const FocusTarget *focus;
    uint32_t pre,subtree_end,scope,paint_first,paint_last,paint_next;
    uint32_t parent, first, last, next;
    int32_t order;
    bool visible;
    ui::UiPoint intrinsic;
    ui::UiRect assigned;
    ComputedNode computed;
    // A node is placed by exactly one parent in either flex or grid flow.
    // The top-down pass never reads the inactive alternative.
    union {
        FlexScratch flex;
        GridScratch cell;
    };
};
struct UiTree {
    UiTreeConfig config;
    Record *records;
    uint32_t *hash, *preorder,*paint;
    float *columns, *rows, *column_offsets, *row_offsets;
    uint64_t *occupied;
    uint32_t hash_capacity, count, root_first, root_last,modal,popup_count;
    size_t bytes;
    ecs::EcsWorld *world;
    UiComponents ids;
    uint64_t version;
    ui::UiRect viewport;
    ecs::EcsEntity active,focused;
    bool valid,pointer_down,suppress_pointer;
};
namespace tree_detail {
bool same(ecs::EcsEntity, ecs::EcsEntity);
bool current(const UiTree *);
uint32_t record_index(const UiTree *,ecs::EcsEntity);
bool within(const UiTree *,uint32_t node,uint32_t root);
void refresh_paint(UiTree *);
void validate_focus(UiTree *);
TreeStatus layout(UiTree *);
float length(const UiTree *, Val, float available, float automatic);
bool text_scale(const TextFont *, float *);
} // namespace tree_detail
} // namespace veingine::ui
