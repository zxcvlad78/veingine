#include "app.hpp"
#include "transform_fields.hpp"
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
static bool parse_float(const char *s, float *out) {
    if (!s || !*s || !out)
        return false;
    char *end = nullptr;
    errno = 0;
    float n = strtof(s, &end);
    if (errno || end == s || *end || !isfinite(n))
        return false;
    *out = n;
    return true;
}
void begin_field(App &a, Field f) {
    if (f == Field::none || f >= Field::count || (f != Field::file && !a.selected))
        return;
    if (a.focus == f)
        return;
    if (!editor_ui_field_value(a.ui, f, a.entry, sizeof(a.entry)))
        return;
    if (!copy(a.original_entry, sizeof(a.original_entry), a.entry))
        return;
    a.pending = ActionKind::none;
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
    size_t n = strlen(input), len = a.all_selected ? 0 : strlen(a.entry);
    if (n >= sizeof(a.entry) - len) {
        message(a, "Input is too long");
        return;
    }
    // Paste/text events are single-line entries; do not silently insert controls.
    for (size_t i = 0; i < n; ++i)
        if (uint8_t(input[i]) < 32 || uint8_t(input[i]) == 127)
            return;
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
        bool ok = copy(a.path, sizeof(a.path), a.entry);
        if (ok)
            close_field(a);
        return ok;
    }
    Object o{};
    if (!document_get(a.doc, a.selected, &o))
        return false;
    bool ok = true;
    float v{};
    switch (a.focus) {
    case Field::name:
        ok = copy(o.name, sizeof(o.name), a.entry) && o.name[0];
        break;
    case Field::mesh:
        ok = copy(o.mesh, sizeof(o.mesh), a.entry);
        break;
    case Field::parent:
        ok = parse_u64(a.entry, &o.parent);
        break;
    case Field::tx:
    case Field::ty:
    case Field::tz:
    case Field::sx:
    case Field::sy:
    case Field::sz:
        ok = parse_float(a.entry, &v);
        if (ok) {
            switch (a.focus) {
            case Field::tx:
                o.transform.translation.x = v;
                break;
            case Field::ty:
                o.transform.translation.y = v;
                break;
            case Field::tz:
                o.transform.translation.z = v;
                break;
            case Field::sx:
                o.transform.scale.x = v;
                break;
            case Field::sy:
                o.transform.scale.y = v;
                break;
            case Field::sz:
                o.transform.scale.z = v;
                break;
            default:
                break;
            }
        }
        break;
    case Field::rx:
    case Field::ry:
    case Field::rz: {
        ok = parse_float(a.entry, &v);
        if (ok) {
            float angles[3];
            quaternion_euler(o.transform.rotation, angles);
            angles[size_t(a.focus) - size_t(Field::rx)] = v;
            o.transform.rotation = euler_quaternion(angles);
        }
        break;
    }
    default:
        ok = false;
        break;
    }
    if (ok)
        ok = document_edit(a.doc, o);
    if (ok) {
        close_field(a);
        a.pending = ActionKind::none;
        a.dirty_close = false;
        message(a, "Property updated");
    } else
        message(a, "Invalid property, parent cycle, path or value; edit not applied");
    return ok;
}
void key(App &a, const SDL_KeyboardEvent &key, graphics::RenderError &e) {
    if (key.repeat && a.focus == Field::none)
        return;
    bool ctrl = (key.mod & SDL_KMOD_CTRL) != 0;
    auto command = [&](ActionKind k) { act(a, {k, 0}, {}, e); };
    if (a.focus != Field::none) {
        const auto k = key.scancode;
        if (k == SDL_SCANCODE_ESCAPE) {
            close_field(a);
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
        command(ActionKind::save);
    else if (ctrl && key.scancode == SDL_SCANCODE_O)
        command(ActionKind::open);
    else if (ctrl && key.scancode == SDL_SCANCODE_N)
        command(ActionKind::create_document);
    else if (ctrl && key.scancode == SDL_SCANCODE_Z)
        command((key.mod & SDL_KMOD_SHIFT) ? ActionKind::redo : ActionKind::undo);
    else if (ctrl && key.scancode == SDL_SCANCODE_Y)
        command(ActionKind::redo);
    else if (key.scancode == SDL_SCANCODE_DELETE)
        command(ActionKind::remove);
    else if (key.scancode == SDL_SCANCODE_F)
        command(ActionKind::focus);
}

} // namespace veingine::editor
