#pragma once
#include "veingine/ui/context.hpp"
#include "ui_clipboard.hpp"
#include <SDL3/SDL.h>
#include <string.h>
#include <math.h>
#include <limits.h>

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
    in.cancel_preedit=true;
    return in; // No release edge: cancel capture without a click.
}
// Key mapping shared by demo/viewer and game overlays. Each caller chooses
// which actions it routes; console completion/history keep their own policy.
inline bool ui_keyboard(ui::UiInput &in,const SDL_KeyboardEvent &event,uint32_t allowed=UINT32_MAX,
                        bool clipboard=true) {
    if(clipboard&&ui_text_shortcut(in,event,allowed)){
        if(event.mod&SDL_KMOD_SHIFT)in.keys_pressed|=ui::UI_SHIFT;
        return true;
    }
    const auto code=event.scancode==SDL_SCANCODE_UNKNOWN?SDL_GetScancodeFromKey(event.key,nullptr):event.scancode;
    uint32_t key{};
    switch(code){
        case SDL_SCANCODE_TAB:key=ui::UI_TAB;break;
        case SDL_SCANCODE_SPACE:key=ui::UI_SPACE;break;
        case SDL_SCANCODE_UP:key=ui::UI_UP;break;
        case SDL_SCANCODE_DOWN:key=ui::UI_DOWN;break;
        case SDL_SCANCODE_LEFT:key=ui::UI_LEFT;break;
        case SDL_SCANCODE_RIGHT:key=ui::UI_RIGHT;break;
        case SDL_SCANCODE_HOME:key=ui::UI_HOME;break;
        case SDL_SCANCODE_END:key=ui::UI_END;break;
        case SDL_SCANCODE_BACKSPACE:key=ui::UI_BACKSPACE;break;
        case SDL_SCANCODE_DELETE:key=ui::UI_DELETE;break;
        case SDL_SCANCODE_RETURN:case SDL_SCANCODE_KP_ENTER:key=ui::UI_ENTER;break;
        case SDL_SCANCODE_ESCAPE:key=ui::UI_ESCAPE;break;
        default:return false;
    }
    if(!(allowed&key)||(event.repeat&&(key&(ui::UI_ENTER|ui::UI_SPACE))))return false;
    in.keys_pressed|=key;
    if(event.mod&SDL_KMOD_SHIFT)in.keys_pressed|=ui::UI_SHIFT;
    if((key&(ui::UI_LEFT|ui::UI_RIGHT|ui::UI_BACKSPACE|ui::UI_DELETE))&&
       (event.mod&SDL_KMOD_CTRL)&&!(event.mod&(SDL_KMOD_ALT|SDL_KMOD_GUI)))
        in.keys_pressed|=ui::UI_WORD;
    return true;
}
// Translate one native text event only. Borrowed bytes are consumed
// synchronously by the current router and never retained as SDL pointers.
inline bool ui_text_event(ui::UiInput &in,const SDL_Event &event){
    if(event.type==SDL_EVENT_TEXT_EDITING){
        in.preedit={event.edit.text,event.edit.text?strlen(event.edit.text):0,event.edit.start,event.edit.length,true};
        return true;
    }
    if(event.type!=SDL_EVENT_TEXT_INPUT)return false;
    in.text=event.text.text;in.text_bytes=in.text?strlen(in.text):0;return true;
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
        return ui_keyboard(*out,event.key)?UiEventKind::input:UiEventKind::ignored;
    case SDL_EVENT_TEXT_EDITING:
    case SDL_EVENT_TEXT_INPUT:
        *out=ui_snapshot(state);
        ui_text_event(*out,event);
        return UiEventKind::input;
    default:
        break;
    }
    return UiEventKind::ignored;
}
// SDL expects logical window coordinates and an x offset relative to the
// integer area. Preserve the actual clipped text geometry; update only on change.
inline bool ui_apply_text_area(SDL_Window *window,const ui::UiTextInputArea &area){
    const auto r=area.rect;
    const double x=floor(double(r.x)),y=floor(double(r.y));
    const double right=ceil(double(r.x)+r.width),bottom=ceil(double(r.y)+r.height);
    if(!window||!isfinite(x)||!isfinite(y)||!isfinite(right)||!isfinite(bottom)||
       !isfinite(area.cursor)||x<INT_MIN||y<INT_MIN||right>INT_MAX||bottom>INT_MAX||
       right<=x||bottom<=y||right-x>INT_MAX||bottom-y>INT_MAX)return false;
    const SDL_Rect desired{int(x),int(y),int(right-x),int(bottom-y)};
    const int cursor=int(fmax(0,fmin(right-x,round(double(r.x)+area.cursor)-x)));
    SDL_Rect old{};int old_cursor{};
    if(SDL_GetTextInputArea(window,&old,&old_cursor)&&old.x==desired.x&&old.y==desired.y&&
       old.w==desired.w&&old.h==desired.h&&old_cursor==cursor)return true;
    return SDL_SetTextInputArea(window,&desired,cursor);
}
// Keep SDL text input active only while the host's actual editable
// focus is live. Main-thread bridge; native candidates remain OS-owned.
// Focus/Escape cancellation must also dismiss any platform composition.
inline bool ui_sync_text_input(SDL_Window *window,bool focused,bool before,bool after,const ui::UiInput &in,
                               const ui::UiTextInputArea *area){
    if(!window)return false;
    if(before&&!after&&!in.preedit.updated&&!in.text_bytes&&SDL_TextInputActive(window))
        if(!SDL_ClearComposition(window)&&!SDL_StopTextInput(window))return false;
    if(focused!=SDL_TextInputActive(window))
        if(!(focused?SDL_StartTextInput(window):SDL_StopTextInput(window)))return false;
    return !focused||!area||ui_apply_text_area(window,*area);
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
