#pragma once
#include "editor_ui.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ui/font.hpp"
#include "veingine/ui/context.hpp"

namespace veingine::editor {
namespace ui_detail {
constexpr uint32_t first_property_field = 2;
constexpr uint32_t fixed_node_budget = 65, max_ui_nodes = 16384;
constexpr size_t entry_capacity = 512;
enum class Tone : uint8_t { flat, control, suggested, field, row, theme_row, viewport };
struct Clickable {
    Action action;
    Tone tone;
};
struct Row {
    ecs::EcsEntity entity;
    veingine::level::ObjectId id;
    char text[96];
};
struct HierarchyItem {
    veingine::level::ObjectId id, parent;
    uint32_t parent_index, first, last, next;
};
constexpr uint32_t none = UINT32_MAX;
struct FieldView {
    ecs::EcsEntity entity;
    uint32_t schema, property;
    char value[entry_capacity];
    char text[entry_capacity + 1]; // Editing display includes a caret.
};
struct SchemaView {
    ecs::EcsEntity card, properties, add_button, remove_button;
    uint32_t first_field, property_count;
    bool present;
};
void set(EditorUi &,ecs::EcsEntity,ecs::EcsComponent,const void *);
void set_text(EditorUi &,ecs::EcsEntity,const char *);
void display(EditorUi &,ecs::EcsEntity,bool);
void construct(EditorUi &,const level::Document *);
} // namespace ui_detail

struct EditorUi {
    ecs::EcsWorld *world{};
    ui::UiTree *tree{};
    ui::UiContext *context{};
    const Theme *theme{};
    const ui::UiFont *font{};
    ui_detail::Row *rows{};
    ui_detail::HierarchyItem *hierarchy{};
    const char *const *theme_names{}, *const *asset_paths{};
    ui_detail::FieldView *fields{};
    ui_detail::SchemaView *schemas{};
    veingine::level::ObjectId selected{};
    size_t cursor{};
    uint64_t revision{};
    const veingine::level::Document *previous_doc{};
    ecs::EcsComponent clickable{};
    uint32_t theme_count{}, active_theme{}, asset_count{}, field_count{}, schema_count{}, capacity{},
        row_count{};
    Field focus{};
    int width{}, height{};
    ecs::EcsEntity viewport{}, title{}, status{}, count_label{}, selection_label{};
    ecs::EcsEntity list{}, theme_button{}, theme_menu{}, asset_menu{}, duplicate{};
    ui::UiComponents ids{};
    ActionKind active_tool{ActionKind::gizmo_translate};
    bool all_selected{}, initialized{}, ok{true};
    bool layout_dirty{true}, input_dirty{true}, draw_dirty{true};
    ui::UiPoint last_mouse{};
    bool last_down{};
    uint32_t last_texture{};
    EditorUiStats stats{};
    char count_text[64]{}, title_text[96]{}, theme_text[96]{}, selection_text[128]{}, status_text[256]{};
};

} // namespace veingine::editor
