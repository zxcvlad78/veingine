#pragma once
#include "veingine/ui/context.hpp"
#include <SDL3/SDL.h>
#include <string.h>

namespace veingine::examples {
namespace clipboard_detail {
inline bool write(void *,const char *bytes,size_t count) {
    if(!bytes||count==SIZE_MAX)return false;
    auto *text=static_cast<char *>(SDL_malloc(count+1));
    if(!text)return false;
    memcpy(text,bytes,count);text[count]=0;
    const bool ok=SDL_SetClipboardText(text);
    SDL_free(text);return ok;
}
inline bool read(void *,size_t limit,ui::UiClipboardText *out) {
    char *text=SDL_GetClipboardText();
    if(!text)return false;
    size_t count=0;
    while(count<limit&&text[count])++count;
    *out={text,count};return true;
}
inline void release(void *,ui::UiClipboardText value) noexcept {
    SDL_free(const_cast<char *>(value.bytes));
}
inline constexpr ui::UiClipboard adapter{nullptr,write,read,release};
}
// No OS clipboard access here. The focused text reducer is the only caller
// of the adapter, after routing an explicit non-repeating shortcut.
inline bool ui_text_shortcut(ui::UiInput &in,const SDL_KeyboardEvent &event,uint32_t allowed) {
    if(event.repeat||!(event.mod&(SDL_KMOD_CTRL|SDL_KMOD_GUI))||(event.mod&SDL_KMOD_ALT))
        return false;
    const auto code=event.scancode==SDL_SCANCODE_UNKNOWN?SDL_GetScancodeFromKey(event.key,nullptr):event.scancode;
    uint32_t key{};
    switch(code){
        case SDL_SCANCODE_A:key=ui::UI_SELECT_ALL;break;
        case SDL_SCANCODE_C:key=ui::UI_COPY;break;
        case SDL_SCANCODE_X:key=ui::UI_CUT;break;
        case SDL_SCANCODE_V:key=ui::UI_PASTE;break;
        case SDL_SCANCODE_Z:key=(event.mod&SDL_KMOD_SHIFT)?ui::UI_REDO:ui::UI_UNDO;break;
        case SDL_SCANCODE_Y:key=ui::UI_REDO;break;
        default:return false;
    }
    if((key&(ui::UI_UNDO|ui::UI_REDO))&&!(allowed&key))return false;
    in.keys_pressed|=key;
    if(key&(ui::UI_COPY|ui::UI_CUT|ui::UI_PASTE))in.clipboard=&clipboard_detail::adapter;
    return true;
}
}
