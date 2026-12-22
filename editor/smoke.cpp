#include "app.hpp"
#include <stdio.h>
#include <string.h>
namespace veingine::editor {
bool smoke_input_events(App &a) {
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
bool smoke_step(App &a, int frame, ui::UiInput *in, graphics::RenderError &err, uint32_t initial_count,
                ObjectId first) {
    Action click{};
    if (frame == 0 && (document_count(a.doc) != initial_count || dirty(a))) {
        fprintf(stderr, "Unexpected click on drag/focus loss\n");
        return false;
    }
    if (frame == 1)
        click = {ActionKind::select, 0};
    else if (frame == 2)
        click = {ActionKind::field, uint32_t(Field::name)};
    else if (frame == 3) {
        insert_text(a, "Edited Preview");
        if (!apply_field(a))
            return false;
    } else if (frame == 4)
        click = {ActionKind::undo, 0};
    else if (frame == 5)
        click = {ActionKind::redo, 0};
    else if (frame == 6)
        click = {ActionKind::add, 0};
    else if (frame == 7)
        click = {ActionKind::remove, 0};
    else if (frame == 8)
        click = {ActionKind::select, 0};
    else if (frame == 9)
        click = {ActionKind::field, uint32_t(Field::tx)};
    else if (frame == 10) {
        insert_text(a, "0.75");
        if (!apply_field(a))
            return false;
    } else if (frame == 11)
        click = {ActionKind::undo, 0};
    else if (frame == 12)
        click = {ActionKind::redo, 0};
    else if (frame == 13)
        click = {ActionKind::theme, 0};
    else if (frame == 14)
        click = {ActionKind::theme_choose, (a.theme_index + 1) % a.theme_count};
    else if (frame == 15)
        click = {ActionKind::save, 0};
    else if (frame == 16)
        click = {ActionKind::open, 0};
    else if (frame == 17)
        click = {ActionKind::select, 0};
    else if (frame == 18)
        click = {ActionKind::focus, 0};
    if (click.kind != ActionKind::none) {
        auto r = editor_ui_action_rect(a.ui, click);
        if (r.width <= 0 || r.height <= 0)
            return false;
        *in = {{r.x + r.width * .5f, r.y + r.height * .5f}, 0, false, true, true, 0, nullptr, 0};
    }
    if (frame == 19) {
        Object o{};
        if (!document_get(a.doc, first, &o) || strcmp(o.name, "Edited Preview") ||
            o.transform.translation.x != .75f || document_count(a.doc) != initial_count || dirty(a) ||
            a.selected != first ||
            viewport_pick(a.viewport, a.last_pixel_w * .5f, a.last_pixel_h * .5f) != first) {
            fprintf(stderr, "Smoke document mismatch: %s\n", a.status);
            return false;
        }
    }
    if (frame == 19) {
        const auto revision = document_revision(a.doc);
        begin_field(a, Field::tx);
        if (a.focus != Field::tx || !apply_field(a) || document_revision(a.doc) != revision) {
            fprintf(stderr, "Unchanged property edit altered document\n");
            return false;
        }
    }
    (void)err;
    return true;
}

} // namespace veingine::editor
