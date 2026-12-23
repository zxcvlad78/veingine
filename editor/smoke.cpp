#include "app.hpp"
#include <stdio.h>
#include <string.h>
namespace veingine::editor {
bool smoke_input_events(App &a) {
    // Clipboard/text editing must reject malformed UTF-8 and Unicode line
    // separators transactionally while preserving a selected original value.
    App text{};text.focus=Field::file;
    if(!copy(text.entry,sizeof(text.entry),"scene"))return false;
    text.cursor=strlen(text.entry);text.all_selected=true;
    insert_text(text,"\xF0\x80\x80\x80");
    if(strcmp(text.entry,"scene")||!text.all_selected)return false;
    insert_text(text,"bad\xE2\x80\xA8" "line");
    if(strcmp(text.entry,"scene")||!text.all_selected)return false;
    insert_text(text,"Мир\xEF\xBF\xBD");
    if(strcmp(text.entry,"Мир\xEF\xBF\xBD")||text.all_selected||text.cursor!=strlen(text.entry))return false;
    const auto add = editor_ui_action_rect(a.ui, {ActionKind::add, 0});
    const auto remove = editor_ui_action_rect(a.ui, {ActionKind::remove, 0});
    if (add.width <= 0 || remove.width <= 0)
        return false;
    auto edge = [&](uint32_t type, ui::UiRect r) {
        SDL_Event event{};
        event.type = type;
        event.button.windowID = SDL_GetWindowID(a.window.handle);
        event.button.button = SDL_BUTTON_LEFT;
        event.button.x = r.x + r.width * .5f;
        event.button.y = r.y + r.height * .5f;
        return SDL_PushEvent(&event);
    };
    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    lost.window.windowID = SDL_GetWindowID(a.window.handle);
    // Drag from Delete to Add (must not click Add), then lose the window
    // focus while holding Add (must cancel rather than click).
    return edge(SDL_EVENT_MOUSE_BUTTON_DOWN, remove) && edge(SDL_EVENT_MOUSE_BUTTON_UP, add) &&
           edge(SDL_EVENT_MOUSE_BUTTON_DOWN, add) && SDL_PushEvent(&lost) &&
           edge(SDL_EVENT_MOUSE_BUTTON_UP, add);
}
// The smoke fixture names are test data only. Production inspector never
// branches on these keys and uses schema/property indices for every control.
static uint32_t schema_index(const veingine::level::Document *doc, const char *key) {
    for (uint32_t i = 0; i < veingine::level::document_schema_count(doc); ++i) {
        const auto *schema = veingine::level::document_schema(doc, i);
        if (schema && !strcmp(schema->key, key))
            return i;
    }
    return UINT32_MAX;
}
static Field field_for(App &a, uint32_t index, const char *key) {
    const auto *schema = veingine::level::document_schema(a.doc, index);
    if (schema)
        for (uint32_t i = 0; i < schema->property_count; ++i)
            if (!strcmp(schema->properties[i].key, key))
                return editor_ui_find_field(a.ui, index, i);
    return Field::none;
}
static bool property_equals(App &a, veingine::level::ObjectId id, uint32_t index, const char *key, const char *expected) {
    const auto *schema = veingine::level::document_schema(a.doc, index);
    if (schema)
        for (uint32_t i = 0; i < schema->property_count; ++i) {
            char value[entry_capacity]{};
            if (!strcmp(schema->properties[i].key, key))
                return veingine::level::document_property_text(a.doc, id, index, i, value, sizeof(value)) &&
                       !strcmp(value, expected);
        }
    return false;
}
bool smoke_step(App &a, int frame, ui::UiInput *in, graphics::RenderError &err, uint32_t initial_count,
                veingine::level::ObjectId first) {
    const auto name = field_for(a, schema_index(a.doc, "name"), "name");
    const auto tx = field_for(a, schema_index(a.doc, "transform"), "position.x");
    const auto health = schema_index(a.doc, "health"), light = schema_index(a.doc, "light_settings");
    const auto current = field_for(a, health, "current"), enabled = field_for(a, light, "enabled");
    const auto mesh = field_for(a, schema_index(a.doc, "mesh"), "path");
    if (name == Field::none || tx == Field::none || current == Field::none || enabled == Field::none ||
        mesh == Field::none) {
        fprintf(stderr, "Smoke registry does not contain expected fixture properties\n");
        return false;
    }
    Action click{};
    auto edit_field = [&](Field f) { click = {ActionKind::field, uint32_t(f)}; };
    auto enter = [&](Field f, const char *text) {
        if (a.focus != f)
            return false;
        insert_text(a, text);
        return apply_field(a);
    };
    if (frame == 0 && (veingine::level::document_count(a.doc) != initial_count || dirty(a))) {
        fprintf(stderr, "Unexpected click on drag/focus loss\n");
        return false;
    }
    switch (frame) {
    case 1: click = {ActionKind::select, 0}; break;
    case 2: edit_field(name); break;
    case 3: if (!enter(name, "Edited Preview")) return false; break;
    case 4: click = {ActionKind::undo, 0}; break;
    case 5: click = {ActionKind::redo, 0}; break;
    case 6: click = {ActionKind::add_child, 0}; break;
    case 7: {
        veingine::level::Object child{};
        if (!veingine::level::document_get(a.doc, a.selected, &child) || child.parent != first ||
            veingine::level::document_count(a.doc) != initial_count + 1) return false;
        click = {ActionKind::remove, 0}; break;
    }
    case 8: click = {ActionKind::select, 0}; break;
    case 9: edit_field(tx); break;
    case 10: if (!enter(tx, "0.75")) return false; break;
    case 11: click = {ActionKind::undo, 0}; break;
    case 12: click = {ActionKind::redo, 0}; break;
    case 13: click = {ActionKind::theme, 0}; break;
    case 14: click = {ActionKind::theme_choose, (a.theme_index + 1) % a.theme_count}; break;
    case 15: click = {ActionKind::save, 0}; break;
    case 16: click = {ActionKind::open, 0}; break;
    case 17: click = {ActionKind::select, 0}; break;
    case 18: click = {ActionKind::focus, 0}; break;
    case 19: {
        veingine::level::Object o{};
        if (!veingine::level::document_get(a.doc, first, &o) || strcmp(o.name, "Edited Preview") ||
            o.transform.translation.x != .75f || veingine::level::document_count(a.doc) != initial_count || dirty(a) ||
            a.selected != first || viewport_pick(a.viewport, a.last_pixel_w * .5f, a.last_pixel_h * .5f) != first) {
            fprintf(stderr, "Smoke document mismatch: %s\n", a.status);
            return false;
        }
        const auto rev = veingine::level::document_revision(a.doc);
        begin_field(a, tx);
        if (a.focus != tx || !apply_field(a) || veingine::level::document_revision(a.doc) != rev)
            return false;
        break;
    }
    case 20: click = {ActionKind::component_add, health}; break;
    case 21: edit_field(current); break;
    case 22: if (!enter(current, "32.5")) return false; break;
    case 23:
        if (!property_equals(a, first, health, "current", "32.5")) return false;
        click = {ActionKind::duplicate, 0}; break;
    case 24:
        if (a.selected == first || veingine::level::document_count(a.doc) != initial_count + 1 ||
            !property_equals(a, a.selected, health, "current", "32.5")) return false;
        click = {ActionKind::component_remove, health}; break;
    case 25:
        if (veingine::level::document_component_present(a.doc, a.selected, health)) return false;
        click = {ActionKind::undo, 0}; break;
    case 26:
        if (!property_equals(a, a.selected, health, "current", "32.5")) return false;
        click = {ActionKind::remove, 0}; break;
    case 27: click = {ActionKind::select, 0}; break;
    case 28: click = {ActionKind::component_add, light}; break;
    case 29: edit_field(enabled); break;
    case 30: if (!enter(enabled, "false")) return false; break;
    case 31: edit_field(mesh); break;
    case 32: click = {ActionKind::assets, 0}; break;
    case 33: {
        const auto *const *paths = veingine::assets::asset_catalog_paths(a.assets);
        uint32_t index = 0, count = veingine::assets::asset_catalog_count(a.assets);
        while (index < count && strcmp(paths[index], "example.obj")) ++index;
        if (index == count) return false;
        click = {ActionKind::asset_choose, index}; break;
    }
    case 34:
        if (!property_equals(a, first, schema_index(a.doc, "mesh"), "path", "example.obj") ||
            !property_equals(a, first, light, "enabled", "false")) return false;
        click = {ActionKind::assets, 0}; break;
    case 35: click = {ActionKind::refresh_assets, 0}; break;
    case 36: click = {ActionKind::assets, 0}; break;
    case 37: click = {ActionKind::save, 0}; break;
    case 38: click = {ActionKind::open, 0}; break;
    case 39: click = {ActionKind::select, 0}; break;
    case 40:
        if (a.selected != first || dirty(a) || veingine::level::document_count(a.doc) != initial_count ||
            !property_equals(a, first, health, "current", "32.5") ||
            !property_equals(a, first, light, "enabled", "false") ||
            !property_equals(a, first, schema_index(a.doc, "mesh"), "path", "example.obj")) {
            fprintf(stderr, "Custom component or asset did not survive load\n");
            return false;
        }
        click = {ActionKind::gizmo_rotate, 0}; break;
    case 41: click = {ActionKind::gizmo_scale, 0}; break;
    case 42: click = {ActionKind::gizmo_translate, 0}; break;
    case 43: {
        int w{}, h{}, pw{}, ph{};
        if (!platform::window_sizes(a.window, &w, &h, &pw, &ph))
            return false;
        ui::UiInput idle{};
        idle.mouse = {-1, -1};
        Action action{};
        ui::UiDrawData first_draw{}, cached{};
        const auto texture = viewport_texture(a.viewport);
        if (!editor_ui_input(a.ui, idle, &action) || action.kind != ActionKind::none ||
            !editor_ui_draw(a.ui, texture, idle, &first_draw))
            return false;
        const auto before = editor_ui_stats(a.ui);
        for (unsigned i = 0; i < 8; ++i)
            if (!editor_ui_sync(a.ui, a.doc, a.selected, a.focus, a.entry, a.cursor, a.all_selected, a.path,
                                a.status, dirty(a)) ||
                !editor_ui_layout(a.ui, w, h) || !editor_ui_input(a.ui, idle, &action) ||
                action.kind != ActionKind::none || !editor_ui_draw(a.ui, texture, idle, &cached))
                return false;
        const auto after = editor_ui_stats(a.ui);
        if (before.layouts != after.layouts || before.interactions != after.interactions ||
            before.draw_streams != after.draw_streams || first_draw.vertices != cached.vertices ||
            first_draw.vertex_count != cached.vertex_count) {
            fprintf(stderr, "Unchanged editor frames rebuilt UI layout, input or draw stream\n");
            return false;
        }
        // A different layout size invalidates the cache exactly once.
        if (!editor_ui_layout(a.ui, w + 1, h) || editor_ui_stats(a.ui).layouts != after.layouts + 1 ||
            !editor_ui_layout(a.ui, w, h))
            return false;
        break;
    }
    default: break;
    }
    if (click.kind != ActionKind::none) {
        int w{}, h{}, pw{}, ph{};
        if (!editor_ui_reveal_action(a.ui, click) ||
            !platform::window_sizes(a.window, &w, &h, &pw, &ph) || !editor_ui_layout(a.ui, w, h)) {
            fprintf(stderr, "Could not reveal smoke action %u:%u frame %d\n", unsigned(click.kind), click.value, frame);
            return false;
        }
        auto r = editor_ui_action_rect(a.ui, click);
        if (r.width <= 0 || r.height <= 0) {
            fprintf(stderr, "Smoke action not visible: %u:%u frame %d\n", unsigned(click.kind), click.value, frame);
            return false;
        }
        *in = {{r.x + r.width * .5f, r.y + r.height * .5f}, 0, false, true, true, 0, nullptr, 0};
    }
    (void)err;
    return true;
}

} // namespace veingine::editor
