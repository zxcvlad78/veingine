#pragma once
#include "veingine/ui/components.hpp"
#include "veingine/ui/context.hpp"
#include "veingine/ui/node.hpp"
namespace veingine::ui {
// IDs allocated by the caller's ECS; never use IDs from another world. Register once at initialization.
struct UiComponents {
    ecs::EcsComponent node, computed, parent, background, border, radius, text, text_font, text_color,
        text_layout, image, visibility, scroll, interaction, grid, placement, focus, popup, disabled, slider, slider_style, text_field, text_field_style, frame, checkbox, radio_group, radio_button, choice_style, combo_box, virtual_list, virtual_row, tooltip, drag_source, drop_target, scrollbar, scrollbar_style;
};
// Exact registry capacity required by ui_register_components.
uint32_t ui_component_count();
ecs::EcsStatus ui_register_components(ecs::EcsWorld *, UiComponents *);
// Convenience for a node + computed + parent. Components remain ordinary caller-owned ECS data.
ecs::EcsStatus ui_node_spawn(ecs::EcsWorld *, const UiComponents &, const Node &, Parent, ecs::EcsEntity *);
struct UiTree;
struct UiTreeConfig {
    uint32_t max_nodes, max_grid_tracks;
    float scroll_step; // logical pixels per wheel unit; zero disables wheel handling
    size_t max_preedit_bytes{}; // one transient composition for the focused field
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
// One authoritative retained input result. Applications must not forward a
// consumed pointer/wheel/keyboard to other controls or gameplay. keyboard_target
// is the sole consumer of raw text/keys (zero when handled by popup/Tab/Slider/Scrollbar/TextField/Checkbox/RadioButton
// or an opted-in FocusTarget activation).
struct UiDragEndpoint {ecs::EcsEntity entity{};DragToken token{};};
struct UiDragView {UiDragEndpoint source{},target{};UiPoint pointer{};bool dragging{};};
struct UiDragDrop {UiDragEndpoint source{},target{};};
struct UiTreeRoute {
    ecs::EcsEntity focused{},keyboard_target{},closed_popup{},opened_popup{};
    bool pointer_consumed{},wheel_consumed{},keyboard_consumed{},layout_required{};
    UiDragEndpoint drag_started{};
    UiDragDrop drop{}; // single completed release; caller revalidates authoritative action
    UiClipboardResult clipboard{}; // focused TextField action only
    UiHistoryResult history{}; // focused TextField history outcome

};
// Frontmost visible pickable node wins; popup layers use the same paint order.
// The top visible modal traps input in its subtree. Outside dismissal consumes
// the whole pointer gesture, including the later release. Stale layouts reject.
// Opened popups, scrollbar changes (including wheel on bound panes),
// virtual-list scrolling and opted-in offscreen Tab reveal set
// layout_required. Relayout and rebind VirtualRow content before further
// interaction/draw. reveal_on_tab is used only when a route is supplied; its
// focus handle is pending until layout publishes the newly visible geometry.
TreeStatus ui_tree_interact(UiTree *, const ui::UiInput &,UiTreeRoute *route=nullptr);
// Open requires a current layout and a preexisting Popup on an absolute Node.
// Re-layout before interaction/draw after a successful open. Close immediately
// hides the subtree; authored geometry still occupies layout like Visibility.
// Opt-in anchored overlays do not extend scroll extent and close if unplaceable.
// Close also closes nested popups and restores still-valid focus; no allocation.
TreeStatus ui_tree_popup_open(UiTree *,ecs::EcsEntity);
TreeStatus ui_tree_popup_close(UiTree *,ecs::EcsEntity);
TreeStatus ui_tree_focus(UiTree *,ecs::EcsEntity); // zero clears focus
ecs::EcsEntity ui_tree_focused(const UiTree *);
bool ui_tree_preedit_active(const UiTree *);
bool ui_tree_text_input_area(const UiTree *,UiTextInputArea *);
// The currently visible passive tooltip source, or zero.
ecs::EcsEntity ui_tree_tooltip(const UiTree *);
// A value-only sample; zero source means no active gesture. Preview is passive.
UiDragView ui_tree_drag_view(const UiTree *);
// Emit into already-open renderer-agnostic UI frame. Keep the world and component
// IDs alive; no structural changes or mutations of layout inputs between layout,
// interact and draw. Interaction/scroll outputs apply to next layout. Drawing
// errors invalidate the frame; no partial draw stream is published.
TreeStatus ui_tree_draw(UiTree *, ui::UiContext *);
} // namespace veingine::ui
