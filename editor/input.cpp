#include "app.hpp"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::editor {
void close_field(App &a) {
    a.focus = Field::none;
    a.cursor = 0;
    a.all_selected = false;
    SDL_StopTextInput(a.window.handle);
}
bool parse_u64(const char *s, uint64_t *out) {
    if (!s || !*s || !out)
        return false;
    uint64_t n = 0;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9')
            return false;
        uint64_t d = uint64_t(*s - '0');
        if (n > (UINT64_MAX - d) / 10)
            return false;
        n = n * 10 + d;
    }
    *out = n;
    return true;
}
void begin_field(App &a, Field f) {
    if (f == Field::none || (f != Field::file && !a.selected))
        return;
    if (a.focus == f)
        return;
    if (f==Field::file?!copy(a.entry,sizeof(a.entry),a.draft_path):
                       !editor_ui_field_value(a.ui, f, a.entry, sizeof(a.entry)))
        return;
    if (!copy(a.original_entry, sizeof(a.original_entry), a.entry))
        return;
    a.pending = ActionKind::none;
    a.save_confirmation={};
    a.dirty_close = false;
    a.focus = f;
    a.cursor = strlen(a.entry);
    a.all_selected = true;
    SDL_StartTextInput(a.window.handle);
    message(a, "Enter to apply • Escape to cancel");
}
static size_t prev_scalar(const char *s, size_t n) {
    if (n == 0)
        return 0;
    --n;
    while (n && ((uint8_t(s[n]) & 0xc0) == 0x80))
        --n;
    return n;
}
static size_t next_scalar(const char *s, size_t n) {
    size_t size = strlen(s);
    if (n >= size)
        return size;
    ++n;
    while (n < size && ((uint8_t(s[n]) & 0xc0) == 0x80))
        ++n;
    return n;
}
static void clear_selection(App &a) {
    if (a.all_selected) {
        a.entry[0] = 0;
        a.cursor = 0;
        a.all_selected = false;
    }
}
void insert_text(App &a, const char *input) {
    if (a.focus == Field::none || !input)
        return;
    const size_t len = a.all_selected ? 0 : strnlen(a.entry,sizeof(a.entry));
    if(len>=sizeof(a.entry)||(!a.all_selected&&(a.cursor>len||
       (a.cursor<len&&(uint8_t(a.entry[a.cursor])&0xc0)==0x80)))){
        message(a,"Invalid text cursor");return;
    }
    const size_t capacity=sizeof(a.entry)-len;
    const size_t n=strnlen(input,capacity);
    if(n>=capacity){message(a,"Input is too long");return;}
    // Validate the entire paste before modifying the selection. The engine's
    // UTF-8 decoder consumes malformed sequences bytewise as U+FFFD; an
    // actually encoded replacement scalar remains legal.
    for(size_t i=0;i<n;){
        const size_t before=i;const auto cp=ui::ui_utf8_next(input,n,&i);
        if((cp==0xfffd&&i-before==1)||cp<32||(cp>=127&&cp<=159)||cp==0x2028||cp==0x2029){
            message(a,"Invalid single-line UTF-8 text");return;
        }
    }
    clear_selection(a);
    memmove(a.entry + a.cursor + n, a.entry + a.cursor, strlen(a.entry) - a.cursor + 1);
    memcpy(a.entry + a.cursor, input, n);
    a.cursor += n;
}
bool apply_field(App &a) {
    if (a.focus == Field::none)
        return true;
    if (!strcmp(a.entry, a.original_entry)) {
        close_field(a);
        message(a, "No property change");
        return true;
    }
    if (a.focus == Field::file) {
        bool ok = copy(a.draft_path, sizeof(a.draft_path), a.entry);
        if (ok){
            a.pending=ActionKind::none;
            a.save_confirmation={};
            close_field(a);
            message(a,"Path entered. Use Open or Save As; Save writes the current document.");
        }
        return ok;
    }
    uint32_t schema{}, property{};
    const bool ok = editor_ui_property_at(a.ui, a.focus, &schema, &property) &&
                    veingine::level::document_property_set(a.doc, a.selected, schema, property, a.entry);
    if (ok) {
        close_field(a);
        a.pending = ActionKind::none;
        a.dirty_close = false;
        message(a, "Property updated");
    } else
        message(a, "Property invalid or unavailable; edit not applied");
    return ok;
}
void key(App &a, const SDL_KeyboardEvent &key, graphics::RenderError &e) {
    if (viewport_gizmo_active(a.viewport)) {
        if (key.scancode == SDL_SCANCODE_ESCAPE) {
            viewport_gizmo_end(a.viewport, a.doc, false);
            message(a, "Transform canceled");
        }
        return;
    }
    if (key.repeat && a.focus == Field::none)
        return;
    bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
    auto command = [&](ActionKind k) { act(a, {k, 0}, {}, e); };
    if (a.focus != Field::none) {
        const auto k = key.scancode;
        if (k == SDL_SCANCODE_ESCAPE) {
            close_field(a);
            a.pending=ActionKind::none;a.save_confirmation={};
            message(a, "Edit canceled");
            return;
        }
        if (k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER) {
            apply_field(a);
            return;
        }
        if (ctrl && k == SDL_SCANCODE_A) {
            a.all_selected = true;
            return;
        }
        if (ctrl && k == SDL_SCANCODE_V) {
            char *p = SDL_GetClipboardText();
            if (p) {
                insert_text(a, p);
                SDL_free(p);
            }
            return;
        }
        if (k == SDL_SCANCODE_BACKSPACE) {
            if (a.all_selected)
                clear_selection(a);
            else if (a.cursor) {
                size_t p = prev_scalar(a.entry, a.cursor);
                memmove(a.entry + p, a.entry + a.cursor, strlen(a.entry + a.cursor) + 1);
                a.cursor = p;
            }
            return;
        }
        if (k == SDL_SCANCODE_DELETE) {
            if (a.all_selected)
                clear_selection(a);
            else {
                size_t n = next_scalar(a.entry, a.cursor);
                memmove(a.entry + a.cursor, a.entry + n, strlen(a.entry + n) + 1);
            }
            return;
        }
        if (k == SDL_SCANCODE_LEFT) {
            a.all_selected = false;
            a.cursor = prev_scalar(a.entry, a.cursor);
        }
        if (k == SDL_SCANCODE_RIGHT) {
            a.all_selected = false;
            a.cursor = next_scalar(a.entry, a.cursor);
        }
        if (k == SDL_SCANCODE_HOME) {
            a.all_selected = false;
            a.cursor = 0;
        }
        if (k == SDL_SCANCODE_END) {
            a.all_selected = false;
            a.cursor = strlen(a.entry);
        }
        return;
    }
    if (ctrl && key.scancode == SDL_SCANCODE_S)
        command((key.mod & SDL_KMOD_SHIFT)?ActionKind::save_as:ActionKind::save);
    else if (ctrl && key.scancode == SDL_SCANCODE_O)
        command(ActionKind::open);
    else if (ctrl && key.scancode == SDL_SCANCODE_N)
        command(ActionKind::create_document);
    else if (ctrl && key.scancode == SDL_SCANCODE_Z)
        command((key.mod & SDL_KMOD_SHIFT) ? ActionKind::redo : ActionKind::undo);
    else if (ctrl && key.scancode == SDL_SCANCODE_Y)
        command(ActionKind::redo);
    else if (ctrl && key.scancode == SDL_SCANCODE_D)
        command(ActionKind::duplicate);
    else if (!ctrl && key.scancode == SDL_SCANCODE_G)
        command(ActionKind::gizmo_translate);
    else if (!ctrl && key.scancode == SDL_SCANCODE_R)
        command(ActionKind::gizmo_rotate);
    else if (!ctrl && key.scancode == SDL_SCANCODE_S)
        command(ActionKind::gizmo_scale);
    else if (key.scancode == SDL_SCANCODE_ESCAPE) {
        a.pending=ActionKind::none;a.save_confirmation={};
        if (a.theme_menu) {
            a.theme_menu = false;
            editor_ui_theme_menu(a.ui, false);
        }
        if (a.asset_menu) {
            a.asset_menu = false;
            editor_ui_asset_menu(a.ui, false);
        }
    }
    else if (key.scancode == SDL_SCANCODE_DELETE)
        command(ActionKind::remove);
    else if (key.scancode == SDL_SCANCODE_F)
        command(ActionKind::focus);
}

} // namespace veingine::editor
