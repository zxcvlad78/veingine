#pragma once
#include "veingine/ecs/types.hpp"
#include "veingine/ui/box.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/ui/text_edit.hpp"
#include "veingine/ui/layout.hpp"
namespace veingine::ui {
struct Parent {
    ecs::EcsEntity entity{};
    int32_t order{};
}; // generation zero = root; order then entity index
struct BackgroundColor {
    ui::UiColor color;
};
struct BorderColor {
    ui::UiColor color;
};
struct BorderRadius {
    ui::UiCorners corners;
};
struct Text {
    const char *bytes;
    size_t length;
}; // borrowed immutable UTF-8
struct TextFont {
    const ui::UiFont *font;
    float size{};
}; // 0 uses atlas native size
// Passive hover hint; borrowed immutable text/font, no separate entity or hit target.
// The tooltip uses context theme colors, padding, border_width and spacing.
struct Tooltip {Text text{};TextFont font{};uint64_t delay_ns{};bool show_disabled{};float max_width{};}; // outer logical width; zero uses viewport
struct TextColor {
    ui::UiColor color;
};
enum class TextAlign : uint8_t { Left, Center, Right };
struct TextLayout {
    TextAlign align = TextAlign::Left;
    bool vertical_center = false;
    bool ellipsize = false; // opt-in single-line width fit; default remains unchanged
    bool wrap_words = false; // opt-in word wrap in resolved content box; mutually exclusive with ellipsize
};
struct ImageNode {
    ui::UiTexture texture;
    ui::UiRect uv{0, 0, 1, 1};
    ui::UiPoint intrinsic;
    ui::UiColor tint{1, 1, 1, 1};
};
// Opaque semantic identity, not a pointer or a transient physical row index.
// The caller advances revision whenever the bound payload/target changes.
// Source revision and optional independent gesture-context revision.
struct DragToken {uint64_t type{},key[2]{},revision{},scope{};};
inline bool operator==(const DragToken &a,const DragToken &b){
    return a.type==b.type&&a.key[0]==b.key[0]&&a.key[1]==b.key[1]&&a.revision==b.revision&&a.scope==b.scope;
}
struct DragSource {DragToken token{};float threshold{};ImageNode preview{};UiPoint preview_offset{};bool enabled{};bool retain_when_scrolled{};};
struct DropTarget {uint64_t accepted_type{};DragToken token{};bool enabled{};};
struct Visibility {
    bool visible = true;
}; // false hides drawing and descendants, still occupies layout
struct ScrollPosition {
    float x, y;
}; // typed scroll offset, clamped to content range
// Independently positioned control bound to one axis of another scrollable
// Node. ScrollPosition on the target is the sole offset. No implied child,
// size, padding or overlay. The bar must not be in the target's scrolled
// subtree and both nodes must belong to the same popup layer.
// min_thumb and keyboard_step are authored logical pixels; zero respectively
// allows the exact proportional thumb or disables arrow steps (Home/End remain).
struct Scrollbar {
    ecs::EcsEntity target{};
    UiAxis axis=UI_VERTICAL;
    float min_thumb{},keyboard_step{};
};
// Optional authored skin. Missing skin uses the context palette.
struct ScrollbarStyle {
    UiColor track,thumb,hover,held,disabled_track,disabled_thumb,border,focus_border;
    float border_width{};
};
// Fixed-height vertical list or uniform multi-column grid: direct VirtualRow children form a bounded
// reusable pool, in Parent.order. No entity is required per logical item.
// Revision must change when item identity/order changes, even at equal count.
// Node must use overflow_y Scroll, authored height or flex allocation.
struct VirtualList {uint32_t item_count{};float row_height{},row_gap{};uint64_t revision=1;uint32_t columns=1;float column_gap{};};
// Layout-owned binding output. UINT32_MAX means an unused pool row.
// Consume changed and rebind row content after successful layout, before draw
// or further input. No structural changes while the tree borrows components.
struct VirtualRow {uint32_t item=UINT32_MAX;uint64_t revision{};ecs::EcsEntity owner{};bool changed{};};
// Optional: attach to make a node pickable. System writes state, client sets colors or executes actions.
struct Interaction {
    bool hovered, held, pressed, released, clicked;
};
// Optional keyboard focus capability. Raw keys are routed to the focused
// node unless a typed control handles them or activate_on_keys is authored.
// The latter requires Interaction and makes Enter/Space produce one clicked
// event without synthesizing pointer press/release. Default is raw routing.
// reveal_on_tab optionally brings an entirely clipped ordinary scroll target
// into view. The caller must handle UiTreeRoute.layout_required, relayout and
// rebind before more input. No implicit scroll in programmatic focus.
struct FocusTarget {bool enabled = true;bool activate_on_keys{};bool reveal_on_tab{};};
// Optional authored state of one control (not an inherited subtree flag).
// A disabled pickable control still blocks pointer input behind it; no
// Interaction events or keyboard focus. Changes take effect on next layout.
struct Disabled {bool disabled = true;};
// Single authoritative scalar; a Slider requires Node, Interaction and
// FocusTarget. Values/range must be finite and in bounds. Equal bounds
// define a fixed, implicitly disabled slider. Positive step snaps
// input to minimum + n*step (maximum is also always reachable). Zero step
// permits continuous drag and uses keyboard_step for Left/Right. A positive
// keyboard_step is needed only for continuous mode. Home/End reach endpoints.
// changed is a per-interact typed output, not a notification of ECS writes.
struct Slider {
    float minimum{},maximum=1,value{},step=0,keyboard_step=.1f;
    bool changed{};
};
// Checkbox is its own authoritative boolean, changed only by activation.
// RadioGroup resides on a parent Node; its direct RadioButton children are
// mutually exclusive. selected is a world-local child entity, or zero.
// RadioButton.changed identifies the newly selected option; group.changed
// exposes the single group transition. Both reset on each interaction.
struct Checkbox {bool checked{},changed{};};
struct RadioGroup {ecs::EcsEntity selected{};bool changed{};};
struct RadioButton {bool changed{};};
// Trigger for a direct child Popup + RadioGroup. The group is the sole
// selection state; option Text supplies the displayed value. changed means a
// new option was committed, not merely highlighted. A trigger requires
// Node, Interaction, FocusTarget, TextFont and authored dimensions.
struct ComboBox {ecs::EcsEntity popup{};bool changed{};};
// One authored skin for binary and exclusive choices. Indicator size is
// logical pixels (zero fills the smaller content dimension).
struct ChoiceStyle {
    UiColor normal,hover,held,disabled,mark,disabled_mark,border,focus_border;
    float indicator_size{},border_width{};
};
// Optional per-node skin; omitted uses the UI context palette and a full
// width filled bar. Sizes are logical pixels; zero track_height means full
// height, zero thumb_width means bar-only, no border when width is zero.
struct SliderStyle {
    UiColor track,fill,thumb,hover,active,disabled_track,disabled_fill,disabled_thumb,border,focus_border;
    float track_height{},thumb_width{},border_width{};
};
// Authored preserves ordinary absolute placement and layout extent. Anchored
// overlays use their direct parent's visible rectangle inside inherited clip;
// they do not extend the parent's scrollable content.
enum class PopupPlacement : uint8_t { Authored, Below, Above };
enum class PopupAlign : uint8_t { Start, Center, End };
// Open is the single popup state; tree visibility also respects ancestor Visibility.
// return_focus is maintained by ui_tree_popup_open/close (runtime-only).
// Anchored: Node sizes the popup, offsets must be Auto, margins zero; gap is logical pixels.
// Prefer the authored side, flip if needed, otherwise use the larger free side
// and clip without resizing. No valid side or invisible anchor closes the popup.
// No implicit escape from ancestor clipping; authored geometry is not mutated.
struct Popup {
    bool open{},modal{},dismiss_outside{},dismiss_escape{};
    ecs::EcsEntity return_focus{};
    PopupPlacement placement{};
    PopupAlign align{};
    float gap{};
};
// Single-line retained field; UTF-8 mutable buffer is caller-owned and must
// remain alive, NUL-terminated within capacity, one editor per buffer, and
// disjoint from UiInput.text.
// Requires Node, Interaction, FocusTarget and TextFont; set Node width (natural
// width independent of text length). The tree owns focus and pointer capture.
// State offsets survive focus changes; changed/submitted are per-interact outputs.
// Optional router-owned IME preedit; committed text remains caller-owned.
// No full grapheme/RTL layout or native candidate-list renderer.
struct TextField {
    char *bytes{};size_t capacity{};UiTextEditState edit{};
    bool changed{},submitted{};
    UiTextHistory *history{}; // optional borrow, one live editor per history
};
// Optional per-node colors and positive caret width in logical pixels.
// BackgroundColor/BorderColor/TextColor and Node padding/borders remain shared.
struct TextFieldStyle {UiColor selection,caret,disabled_text;float caret_width=1;};
struct ComputedNode {
    ui::UiRect rect, content, clip;
    ui::UiPoint scroll, max_scroll;
    bool visible, laid_out;
};
} // namespace veingine::ui
