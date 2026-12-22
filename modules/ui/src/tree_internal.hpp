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
    const ScrollPosition *scroll;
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
    uint32_t *hash, *preorder;
    float *columns, *rows, *column_offsets, *row_offsets;
    uint64_t *occupied;
    uint32_t hash_capacity, count, root_first, root_last;
    size_t bytes;
    ecs::EcsWorld *world;
    UiComponents ids;
    uint64_t version;
    ui::UiRect viewport;
    ecs::EcsEntity active;
    bool valid;
};
namespace tree_detail {
bool same(ecs::EcsEntity, ecs::EcsEntity);
bool current(const UiTree *);
TreeStatus layout(UiTree *);
float length(const UiTree *, Val, float available, float automatic);
bool text_scale(const TextFont *, float *);
} // namespace tree_detail
} // namespace veingine::ui
