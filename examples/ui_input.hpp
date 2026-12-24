#pragma once
#include "veingine/ui/context.hpp"
#include <SDL3/SDL.h>
#include <string.h>

namespace veingine::examples {
// SDL input is delivered synchronously, one event at a time. Text is borrowed
// from that event until the consuming CPU UI frame has ended.
struct UiEventState {
    ui::UiPoint mouse{};
    bool down{};
    SDL_Keymod modifiers{};
};
enum class UiEventKind { ignored, input, resized, close };
inline ui::UiInput ui_snapshot(const UiEventState &state) {
    ui::UiInput input{};
    input.mouse = state.mouse;
    input.left_down = state.down;
    if (state.modifiers & SDL_KMOD_SHIFT)
        input.keys_pressed = ui::UI_SHIFT;
    return input;
}
inline ui::UiInput ui_cancel(UiEventState &state) {
    state.down = false;
    state.modifiers = SDL_KMOD_NONE;
    auto in = ui_snapshot(state);
    in.keys_pressed = ui::UI_ESCAPE;
    return in; // No release edge: cancel capture without a click.
}
inline uint32_t ui_key(SDL_Keycode key) {
    switch (key) {
    case SDLK_TAB:
        return ui::UI_TAB;
    case SDLK_SPACE:return ui::UI_SPACE;
    case SDLK_UP:return ui::UI_UP;
    case SDLK_DOWN:return ui::UI_DOWN;
    case SDLK_LEFT:
        return ui::UI_LEFT;
    case SDLK_RIGHT:
        return ui::UI_RIGHT;
    case SDLK_HOME:
        return ui::UI_HOME;
    case SDLK_END:
        return ui::UI_END;
    case SDLK_BACKSPACE:
        return ui::UI_BACKSPACE;
    case SDLK_DELETE:
        return ui::UI_DELETE;
    case SDLK_RETURN:
        return ui::UI_ENTER;
    case SDLK_ESCAPE:
        return ui::UI_ESCAPE;
    default:
        return 0;
    }
}
inline UiEventKind ui_event(UiEventState &state, const SDL_Event &event, ui::UiInput *out) {
    switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        return UiEventKind::close;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        *out = ui_cancel(state);
        return UiEventKind::resized;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        *out = ui_cancel(state);
        return UiEventKind::input;
    case SDL_EVENT_MOUSE_MOTION:
        // These demos only need the latest motion for hover/held state. Button
        // and wheel edges carry their own coordinates; avoid a full CPU UI
        // layout/draw stream for every mouse-motion event.
        state.mouse = {event.motion.x, event.motion.y};
        return UiEventKind::ignored;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        state.mouse = {event.button.x, event.button.y};
        if (event.button.button != SDL_BUTTON_LEFT)
            break;
        const bool previous = state.down;
        state.down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        *out = ui_snapshot(state);
        out->left_pressed = !previous && state.down;
        out->left_released = previous && !state.down;
        return UiEventKind::input;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        state.mouse = {event.wheel.mouse_x, event.wheel.mouse_y};
        *out = ui_snapshot(state);
        out->wheel_y = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
        return UiEventKind::input;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        state.modifiers = event.key.mod;
        if (event.type == SDL_EVENT_KEY_UP)
            break;
        *out = ui_snapshot(state);
        if(event.key.repeat&&(event.key.key==SDLK_SPACE||event.key.key==SDLK_RETURN))return UiEventKind::ignored;
        out->keys_pressed |= ui_key(event.key.key);
        if (event.key.key == SDLK_A && (event.key.mod & SDL_KMOD_CTRL))
            out->keys_pressed |= ui::UI_SELECT_ALL;
        return UiEventKind::input;
    case SDL_EVENT_TEXT_INPUT:
        *out = ui_snapshot(state);
        out->text = event.text.text;
        out->text_bytes = event.text.text ? strlen(event.text.text) : 0;
        return UiEventKind::input;
    default:
        break;
    }
    return UiEventKind::ignored;
}
// Small example smoke helper: produce the exact SDL button edge used by ui_event.
inline SDL_Event ui_button_event(ui::UiPoint point, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.x = point.x;
    event.button.y = point.y;
    return event;
}
} // namespace veingine::examples
