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
    const Tooltip *tooltip;
    ComputedNode *published;
    const GridTemplate *grid;
    const GridPlacement *placement;
    ScrollPosition *scroll;
    Interaction *interaction;
    Popup *popup;
    const FocusTarget *focus;
    Slider *slider;
    TextField *text_field;
    Checkbox *checkbox;
    RadioGroup *radio_group;
    RadioButton *radio;
    ComboBox *combo;
    const DragSource *drag_source;
    const DropTarget *drop_target;
    const VirtualList *virtual_list;
    VirtualRow *virtual_row;
    uint32_t virtual_item;uint64_t virtual_revision;
    uint32_t pre,subtree_end,scope,paint_first,paint_last,paint_next;
    uint32_t parent, first, last, next;
    int32_t order;
    bool visible,disabled,scrollbar,scroll_bound;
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
struct ScrollbarGesture {
    ecs::EcsEntity target{};
    uint64_t revision{};
    float pointer{},grab{},origin{},travel{},maximum{};
    UiAxis axis=UI_VERTICAL;
};
struct DragGesture {UiDragView view;UiPoint anchor;float threshold;};
struct UiTree {
    UiTreeConfig config;
    Record *records;
    uint32_t *hash, *preorder,*paint;
    float *columns, *rows, *column_offsets, *row_offsets;
    uint64_t *occupied;
    uint32_t hash_capacity, count, root_first, root_last,modal,popup_count,scrollbar_count;
    size_t bytes;
    ecs::EcsWorld *world;
    UiComponents ids;
    uint64_t version;
    ui::UiRect viewport;
    ecs::EcsEntity active,focused;
    detail::Preedit preedit;
    DragGesture drag;
    ScrollbarGesture scrollbar_drag;
    ecs::EcsEntity tooltip_source;
    uint64_t tooltip_since,tooltip_last;
    UiPoint tooltip_pointer;
    bool tooltip_visible;
    ecs::EcsEntity pending_virtual_list;uint32_t pending_virtual_item;uint64_t pending_virtual_revision;
    bool valid,pointer_down,suppress_pointer,has_anchored_popup;
};
namespace tree_detail {
inline bool anchored_popup(const Record &r){return r.popup&&r.popup->placement!=PopupPlacement::Authored;}
bool same(ecs::EcsEntity, ecs::EcsEntity);
void set_focus(UiTree *,ecs::EcsEntity);
bool current(const UiTree *);
bool shown(const Record &);
bool hit(const Record &,UiPoint);
void cancel_capture(UiTree *);
bool drag_source_valid(const DragSource &);
bool drop_target_valid(const DropTarget &);
void drag_begin(UiTree *,uint32_t,UiPoint);
bool drag_step(UiTree *,ecs::EcsEntity,const UiInput &,UiTreeRoute &);
void drag_layout(UiTree *);
bool drag_preview(const UiTree *,UiContext *);
uint32_t record_index(const UiTree *,ecs::EcsEntity);
bool within(const UiTree *,uint32_t node,uint32_t root);
void refresh_paint(UiTree *);
bool focusable(const UiTree *,uint32_t);
uint32_t focused_index(const UiTree *);
// Returns true only if an opted-in reveal invalidated the layout.
bool choose_focus(UiTree *,bool backwards,bool reveal=false);
void validate_focus(UiTree *);
void tooltip_reset(UiTree *);
void tooltip_layout(UiTree *);
void tooltip_update(UiTree *,uint32_t,const UiInput &);
bool tooltip_draw(const UiTree *,UiContext *);
void cancel_invalid_combos(UiTree *);
void cancel_invalid_popups(UiTree *);
void publish_virtual_bindings(UiTree *);
bool virtual_list_valid(const VirtualList &);
TreeStatus virtual_list_layout(UiTree *,Record &);
bool virtual_list_seek(UiTree *,Record &,uint32_t item);
bool collect_optional(UiTree *);
TreeStatus layout(UiTree *);
float length(const UiTree *, Val, float available, float automatic);
bool text_scale(const TextFont *, float *);
bool choice_style_valid(const ChoiceStyle &);
bool choice_draw(const UiTree *,const Record &,UiContext *);
bool combo_draw(const UiTree *,const Record &,UiContext *);
uint32_t combo_trigger(const UiTree *,uint32_t group);
bool scrollbar_structure(const UiTree *,const Record &);
void scrollbar_layout(UiTree *);
bool scrollbar_input(UiTree *,Record &,const UiInput &,bool pointer,bool press,bool *changed);
bool scrollbar_draw(const UiTree *,const Record &,UiContext *);
uint32_t scrollbar_target(const UiTree *,const Record &,UiAxis *axis=nullptr);
bool slider_valid(const Slider &);
bool slider_style_valid(const SliderStyle &);
bool slider_input(UiTree *,Record &,const UiInput &,bool pointer);
bool slider_draw(const UiTree *,const Record &,UiContext *);
bool text_field_valid(const UiTree *,const Record &,float *scale=nullptr,size_t *length=nullptr);
bool text_field_input(UiTree *,Record &,const UiInput &,bool already_focused,bool pointer,bool keyboard,UiClipboardResult *,UiHistoryResult *);
bool text_field_draw(const UiTree *,const Record &,UiContext *);
} // namespace tree_detail
} // namespace veingine::ui
