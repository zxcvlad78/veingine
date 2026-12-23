#pragma once
#include "theme.hpp"
#include "veingine/level/document.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/tree.hpp"

namespace veingine::editor {
enum class Field : uint32_t { none = 0, file = 1 };
enum class ActionKind : uint8_t {
    none,
    create_document,
    open,
    save,
    save_as,
    undo,
    redo,
    theme,
    theme_choose,
    add,
    add_child,
    remove,
    select,
    field,
    viewport,
    focus,
    component_add,
    component_remove,
    duplicate,
    assets,
    asset_choose,
    refresh_assets,
    reload_meshes,
    gizmo_translate,
    gizmo_rotate,
    gizmo_scale
};
struct Action {
    ActionKind kind{};
    uint32_t value{};
};
struct EditorUi;
struct UiBuild {
    uint32_t max_objects;
    const ui::UiFont *font;
    const Theme *theme;
    uint32_t white_texture;
    ui::UiPoint white_uv;
    const char *const *theme_names;
    uint32_t theme_count, active_theme;
    const veingine::level::Document
        *document; // Registry is unchanged across subsequent document replacements.
    const char *const *asset_paths;
    uint32_t asset_count;
};
// UI ECS is editor-owned and never serialized with editable scene entities.
EditorUi *editor_ui_create(const UiBuild &);
void editor_ui_destroy(EditorUi *);
bool editor_ui_sync(EditorUi *, const veingine::level::Document *, veingine::level::ObjectId selected,
                    Field focus, const char *entry, size_t cursor, bool all_selected, const char *document_path,const char *draft_path,
                    const char *status, bool dirty);
bool editor_ui_layout(EditorUi *, int width, int height);
struct EditorUiStats {
    uint64_t layouts, interactions, draw_streams;
};
EditorUiStats editor_ui_stats(const EditorUi *);
bool editor_ui_theme_menu(EditorUi *, bool visible);
bool editor_ui_asset_menu(EditorUi *, bool visible);
void editor_ui_tool(EditorUi *, ActionKind);
bool editor_ui_input(EditorUi *, const ui::UiInput &, Action *clicked);
ui::UiRect editor_ui_viewport(const EditorUi *);
ui::UiRect editor_ui_action_rect(const EditorUi *, Action);
// Adjust nearest scroll ancestor to reveal the action; call layout afterward.
bool editor_ui_reveal_action(EditorUi *, Action);
veingine::level::ObjectId editor_ui_row_id(const EditorUi *, uint32_t index);
bool editor_ui_draw(EditorUi *, uint32_t viewport_texture, const ui::UiInput &, ui::UiDrawData *);
// veingine::schema::Property IDs >=2 are assigned in schema/property index order and stable for the registry.
bool editor_ui_property_at(const EditorUi *, Field, uint32_t *schema, uint32_t *property);
Field editor_ui_find_field(const EditorUi *, uint32_t schema, uint32_t property);
bool editor_ui_field_value(const EditorUi *, Field, char *out, size_t capacity);
} // namespace veingine::editor
