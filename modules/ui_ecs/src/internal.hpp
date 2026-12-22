#pragma once
#include "veingine/ui_ecs/tree.hpp"
namespace veingine::ui_ecs {
constexpr uint32_t none = UINT32_MAX;
struct Record {
    ecs::EcsEntity entity;
    const Node *node;
    ComputedNode *published;
    const GridTemplate *grid;
    const GridPlacement *placement;
    const ScrollPosition *scroll;
    uint32_t parent, first, last, next;
    int32_t order;
    bool visible, placed;
    ui::UiPoint intrinsic;
    ui::UiRect assigned;
    ComputedNode computed;
    float base, main, cross, min_main, max_main, margin_start, margin_end, cross_start, cross_end;
    double weight;
    bool frozen;
    uint32_t grid_row, grid_col, row_span, col_span;
};
struct UiTree {
    UiTreeConfig config;
    Record *records;
    uint32_t *hash, *sorted, *preorder;
    float *columns, *rows, *column_offsets, *row_offsets;
    uint8_t *occupied;
    uint32_t hash_capacity, count, root_first, root_last;
    size_t bytes;
    ecs::EcsWorld *world;
    UiComponents ids;
    uint64_t version;
    ui::UiRect viewport;
    ecs::EcsEntity active;
    bool valid;
};
namespace detail {
bool same(ecs::EcsEntity, ecs::EcsEntity);
bool current(const UiTree *);
TreeStatus layout(UiTree *);
bool valid_rect(ui::UiRect);
ui::UiRect intersection(ui::UiRect, ui::UiRect);
bool contains(ui::UiRect, ui::UiPoint);
} // namespace detail
} // namespace veingine::ui_ecs
