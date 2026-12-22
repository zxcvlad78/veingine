#pragma once
#include "document.hpp"
#include "theme.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/tree.hpp"

namespace veingine::editor {
enum class Field : uint8_t { none, file, name, parent, mesh, tx, ty, tz, rx, ry, rz, sx, sy, sz, count };
enum class ActionKind : uint8_t {
    none,
    create_document,
    open,
    save,
    undo,
    redo,
    theme,
    theme_choose,
    add,
    remove,
    select,
    field,
    viewport,
    focus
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
};
// UI ECS is editor-owned and never serialized with editable scene entities.
EditorUi *editor_ui_create(const UiBuild &);
void editor_ui_destroy(EditorUi *);
bool editor_ui_sync(EditorUi *, const Document *, ObjectId selected, Field focus, const char *entry,
                    size_t cursor, bool all_selected, const char *path, const char *status, bool dirty);
bool editor_ui_layout(EditorUi *, int width, int height);
bool editor_ui_theme_menu(EditorUi *, bool visible);
bool editor_ui_input(EditorUi *, const ui::UiInput &, Action *clicked);
ui::UiRect editor_ui_viewport(const EditorUi *);
ui::UiRect editor_ui_action_rect(const EditorUi *, Action);
ObjectId editor_ui_row_id(const EditorUi *, uint32_t index);
bool editor_ui_draw(EditorUi *, uint32_t viewport_texture, const ui::UiInput &, ui::UiDrawData *);
bool editor_ui_field_value(const EditorUi *, Field, char *out, size_t capacity);
} // namespace veingine::editor
