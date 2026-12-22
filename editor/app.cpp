#include "app.hpp"
#include "veingine/graphics/device.hpp"
#include <dirent.h>
#include <fontconfig/fontconfig.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::editor {
void message(App &a, const char *s) { snprintf(a.status, sizeof(a.status), "%s", s); }
bool copy(char *dst, size_t cap, const char *s) {
    if (!s || strlen(s) >= cap)
        return false;
    memcpy(dst, s, strlen(s) + 1);
    return true;
}
bool join(char *dst, size_t cap, const char *dir, const char *name) {
    if (!dir || !name || !*dir)
        return false;
    size_t len = strlen(dir);
    int n = snprintf(dst, cap, "%s%s%s", dir, dir[len - 1] == '/' ? "" : "/", name);
    return n >= 0 && size_t(n) < cap;
}
static bool suffix(const char *s, const char *tail) {
    size_t n = strlen(s), m = strlen(tail);
    return n >= m && !strcmp(s + n - m, tail);
}
static int theme_order(const void *x, const void *y) {
    return strcmp(static_cast<const ThemeEntry *>(x)->filename, static_cast<const ThemeEntry *>(y)->filename);
}
bool catalog(App &a, const char *dir, const char *chosen) {
    auto *d = opendir(dir);
    if (!d) {
        fprintf(stderr, "Theme directory: %s\n", dir);
        return false;
    }
    while (auto *entry = readdir(d)) {
        if (!suffix(entry->d_name, ".theme"))
            continue;
        if (a.theme_count == theme_limit) {
            closedir(d);
            fprintf(stderr, "Theme limit exceeded\n");
            return false;
        }
        char path[PATH_MAX];
        ThemeError e{};
        ThemeEntry t{};
        if (!join(path, sizeof(path), dir, entry->d_name) ||
            !copy(t.filename, sizeof(t.filename), entry->d_name))
            continue;
        if (!theme_load(path, &t.theme, &e)) {
            fprintf(stderr, "%s:%u: %s\n", path, e.line, e.message);
            continue;
        }
        a.themes[a.theme_count++] = t;
    }
    closedir(d);
    qsort(a.themes, a.theme_count, sizeof(ThemeEntry), theme_order);
    if (!a.theme_count)
        return false;
    const char *want = chosen ? chosen : "adwaita-dark.theme";
    for (uint32_t i = 0; i < a.theme_count; ++i) {
        if (!strcmp(want, a.themes[i].filename) || !strcmp(want, a.themes[i].theme.name)) {
            a.theme_index = i;
            return true;
        }
    }
    if (!chosen) {
        fprintf(stderr, "Default Adwaita Dark is absent; select --theme explicitly\n");
        return false;
    }
    ThemeError e{};
    ThemeEntry t{};
    if (a.theme_count == theme_limit || !theme_load(chosen, &t.theme, &e)) {
        fprintf(stderr, "Theme: %s\n", e.message);
        return false;
    }
    const char *base = strrchr(chosen, '/');
    base = base ? base + 1 : chosen;
    if (!copy(t.filename, sizeof(t.filename), base))
        return false;
    a.theme_index = a.theme_count;
    a.themes[a.theme_count++] = t;
    return true;
}
bool build_font(App &a, const char *path) {
    FcConfig *fc = nullptr;
    FcPattern *match = nullptr;
    if (!path) {
        fc = FcInitLoadConfigAndFonts();
        FcPattern *p = fc ? FcNameParse(reinterpret_cast<const FcChar8 *>("Adwaita Sans")) : nullptr;
        if (p) {
            FcConfigSubstitute(fc, p, FcMatchPattern);
            FcDefaultSubstitute(p);
            FcResult r;
            match = FcFontMatch(fc, p, &r);
            FcPatternDestroy(p);
        }
        FcChar8 *f = nullptr;
        if (match && FcPatternGetString(match, FC_FILE, 0, &f) == FcResultMatch)
            path = reinterpret_cast<const char *>(f);
    }
    const ui::UiCodepointRange ranges[] = {{32, 126}, {0x400, 0x4ff}, {0x2022, 0x2022}, {0x2212, 0x2212}};
    bool ok = path && ui::ui_font_build(&a.atlas, {path, 24, 1024, 512, 512, ranges, 4, '?'}) == ui::UI_OK;
    if (ok)
        fprintf(stdout, "Editor font: %s\n", path);
    if (match)
        FcPatternDestroy(match);
    if (fc)
        FcConfigDestroy(fc);
    return ok;
}
bool switch_theme(App &a, uint32_t index) {
    if (index >= a.theme_count)
        return false;
    for (uint32_t i = 0; i < a.theme_count; ++i)
        a.theme_names[i] = a.themes[i].theme.name;
    EditorUi *ui = editor_ui_create({a.max_objects,
                                     &a.atlas.font,
                                     &a.themes[index].theme,
                                     a.font_texture.id,
                                     {.5f / a.atlas.width, .5f / a.atlas.height},
                                     a.theme_names,
                                     a.theme_count,
                                     index});
    if (!ui)
        return false;
    int w{}, h{}, pw{}, ph{};
    if (!platform::window_sizes(a.window, &w, &h, &pw, &ph) || !editor_ui_layout(ui, w, h) ||
        editor_ui_viewport(ui).width < 64 || editor_ui_viewport(ui).height < 64) {
        editor_ui_destroy(ui);
        return false;
    }
    if (!viewport_set_theme(a.viewport, a.themes[index].theme.palette)) {
        editor_ui_destroy(ui);
        return false;
    }
    editor_ui_destroy(a.ui);
    a.ui = ui;
    a.theme_index = index;
    a.theme_menu = false;
    a.has_layout = false;
    close_field(a);
    return true;
}
bool dirty(const App &a) { return document_revision(a.doc) != a.saved_revision; }
bool changed_ok(App &a, bool success, const char *good, const char *fail) {
    message(a, success ? good : fail);
    if (a.selected) {
        Object o{};
        if (!document_get(a.doc, a.selected, &o))
            a.selected = 0;
    }
    return success;
}
static bool new_doc(App &a, graphics::RenderError &err) {
    auto *d = document_create(a.max_objects, a.history, 2, 3, 4);
    if (!d)
        return false;
    // Keep authored scene and history alive until the candidate viewport binds.
    if (!viewport_bind(a.viewport, d, &err)) {
        document_destroy(d);
        return false;
    }
    document_destroy(a.doc);
    a.doc = d;
    a.selected = 0;
    a.previous_failed = 0;
    a.path[0] = 0;
    a.saved_revision = document_revision(d);
    a.dirty_close = false;
    close_field(a);
    a.has_layout = false;
    return true;
}
static bool confirm_discard(App &a, ActionKind kind) {
    if (!dirty(a))
        return true;
    if (a.pending == kind) {
        a.pending = ActionKind::none;
        return true;
    }
    a.pending = kind;
    message(a, "Unsaved changes. Repeat this action to discard them.");
    return false;
}
bool inside(ui::UiRect r, float x, float y) {
    return r.width > 0 && r.height > 0 && x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height;
}
void act(App &a, Action action, const ui::UiInput &in, graphics::RenderError &error) {
    if (a.theme_menu && action.kind != ActionKind::theme && action.kind != ActionKind::theme_choose) {
        if (action.kind != ActionKind::none || in.left_released) {
            a.theme_menu = false;
            editor_ui_theme_menu(a.ui, false);
        }
        return;
    }
    if (action.kind == ActionKind::none)
        return;
    if (action.kind != a.pending)
        a.pending = ActionKind::none;
    if (action.kind != ActionKind::field && a.focus != Field::none)
        close_field(a);
    const uint64_t before_revision = document_revision(a.doc);
    switch (action.kind) {
    case ActionKind::create_document:
        if (confirm_discard(a, action.kind))
            changed_ok(a, new_doc(a, error), "New scene", "Could not create document");
        break;
    case ActionKind::open:
        if (!*a.path) {
            begin_field(a, Field::file);
            message(a, "Enter scene file path, then Open");
            break;
        }
        if (confirm_discard(a, action.kind)) {
            auto *candidate = document_create(a.max_objects, a.history, 2, 3, 4);
            if (candidate && document_load(candidate, a.path) &&
                viewport_bind(a.viewport, candidate, &error)) {
                document_destroy(a.doc);
                a.doc = candidate;
                a.has_layout = false;
                a.selected = 0;
                a.previous_failed = 0;
                a.saved_revision = document_revision(a.doc);
                a.dirty_close = false;
                message(a, "Scene opened");
            } else {
                document_destroy(candidate);
                message(a, "Open failed; current scene unchanged");
            }
        }
        break;
    case ActionKind::save:
        if (!*a.path) {
            begin_field(a, Field::file);
            message(a, "Enter scene file path, then Save");
            break;
        }
        if (document_save(a.doc, a.path)) {
            a.saved_revision = document_revision(a.doc);
            a.dirty_close = false;
            message(a, "Scene saved");
        } else
            message(a, "Save failed; previous file unchanged");
        break;
    case ActionKind::undo:
        changed_ok(a, document_undo(a.doc), "Undo", "Nothing to undo");
        break;
    case ActionKind::redo:
        changed_ok(a, document_redo(a.doc), "Redo", "Nothing to redo");
        break;
    case ActionKind::theme:
        a.theme_menu = !a.theme_menu;
        editor_ui_theme_menu(a.ui, a.theme_menu);
        break;
    case ActionKind::theme_choose:
        changed_ok(a, switch_theme(a, action.value), "Theme switched", "Theme could not be applied");
        break;
    case ActionKind::add: {
        Object o{};
        copy(o.name, sizeof(o.name), "Entity");
        o.transform = scene::Transform{};
        ObjectId id{};
        if (document_add(a.doc, o, &id)) {
            a.selected = id;
            message(a, "Entity added");
        } else
            message(a, "Could not add entity");
        break;
    }
    case ActionKind::remove:
        if (a.selected)
            changed_ok(a, document_remove(a.doc, a.selected), "Entity removed",
                       "Remove child entities first");
        break;
    case ActionKind::select:
        a.selected = editor_ui_row_id(a.ui, action.value);
        message(a, "Entity selected");
        break;
    case ActionKind::field:
        begin_field(a, Field(action.value));
        break;
    case ActionKind::viewport:
        if (a.has_layout && inside(a.last_view, in.mouse.x, in.mouse.y)) {
            float x = (in.mouse.x - a.last_view.x) * a.last_pixel_w / a.last_view.width;
            float y = (in.mouse.y - a.last_view.y) * a.last_pixel_h / a.last_view.height;
            a.selected = viewport_pick(a.viewport, x, y);
            Object selected{};
            if (a.selected && !document_get(a.doc, a.selected, &selected))
                a.selected = 0;
            message(a, a.selected ? "Entity selected in viewport" : "Selection cleared");
        }
        break;
    case ActionKind::focus:
        changed_ok(a, viewport_focus(a.viewport, a.doc, a.selected), "Focused entity",
                   "Cannot focus entity at this camera precision");
        break;
    default:
        break;
    }
    if (document_revision(a.doc) != before_revision) {
        a.pending = ActionKind::none;
        a.dirty_close = false;
    }
}
bool snapshot(int w, int h, const char *path, graphics::RenderError &e) {
    if (w <= 0 || h <= 0 || w > INT_MAX / 4 || size_t(w) > SIZE_MAX / 4 / size_t(h))
        return false;
    size_t n = size_t(w) * h * 4;
    auto *p = static_cast<uint8_t *>(malloc(n));
    if (!p)
        return false;
    bool ok = graphics::read_rgba({0, 0, w, h}, p, n, &e);
    if (ok && path) {
        auto *s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, p, w * 4);
        ok = s && SDL_FlipSurface(s, SDL_FLIP_VERTICAL) && SDL_SaveBMP(s, path);
        if (s)
            SDL_DestroySurface(s);
    }
    if (ok) {
        size_t varied = 0;
        for (size_t i = 4; i < n; i += 4)
            varied += memcmp(p, p + i, 3) != 0;
        ok = varied > 1000;
    }
    free(p);
    return ok;
}
void cleanup(App &a) {
    editor_ui_destroy(a.ui);
    viewport_destroy(a.viewport);
    document_destroy(a.doc);
    ui_gl::ui_gl_destroy(&a.gl_ui);
    graphics::texture_destroy(&a.font_texture);
    platform::window_close(&a.window);
    ui::ui_font_destroy(&a.atlas);
}

} // namespace veingine::editor
