#include "app.hpp"
#include <GL/glew.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace veingine::editor {
namespace {
struct Options {
    const char *themes{}, *theme{}, *asset_root{}, *project{}, *font{}, *capture{};
    bool demo{}, smoke{};
    int width = 1280, height = 800;
    uint32_t max_objects = default_object_limit, history = default_history_limit;
};
bool parse(int argc, char **argv, Options *out) {
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!strcmp(arg, "--demo"))
            out->demo = true;
        else if (!strcmp(arg, "--smoke"))
            out->smoke = true;
        else if (!strcmp(arg, "--project") && i + 1 < argc)
            out->project = argv[++i];
        else if (!strcmp(arg, "--asset-root") && i + 1 < argc)
            out->asset_root = argv[++i];
        else if (!strcmp(arg, "--themes") && i + 1 < argc)
            out->themes = argv[++i];
        else if (!strcmp(arg, "--theme") && i + 1 < argc)
            out->theme = argv[++i];
        else if (!strcmp(arg, "--font") && i + 1 < argc)
            out->font = argv[++i];
        else if (!strcmp(arg, "--capture") && i + 1 < argc)
            out->capture = argv[++i];
        else if (!strcmp(arg, "--max-objects") && i + 1 < argc) {
            uint64_t n{};
            if (!parse_u64(argv[++i], &n) || !n || n > 4096)
                return false;
            out->max_objects = uint32_t(n);
        } else if (!strcmp(arg, "--history") && i + 1 < argc) {
            uint64_t n{};
            if (!parse_u64(argv[++i], &n) || n > 4096)
                return false;
            out->history = uint32_t(n);
        } else if (!strcmp(arg, "--size") && i + 2 < argc) {
            uint64_t w{}, h{};
            if (!parse_u64(argv[++i], &w) || !parse_u64(argv[++i], &h) || w < 960 || h < 580 || w > 3840 ||
                h > 2160)
                return false;
            out->width = int(w);
            out->height = int(h);
        } else
            return false;
    }
    return !(out->project && out->demo);
}
} // namespace
} // namespace veingine::editor

int main(int argc, char **argv) {
    using namespace veingine::editor;
    namespace p = veingine::platform;
    namespace g = veingine::graphics;
    namespace u = veingine::ui;
    namespace ug = veingine::ui_gl;
    Options opt{};
    if (!parse(argc, argv, &opt)) {
        fprintf(stderr, "Usage: veingine_editor [--demo|--project FILE] [--asset-root DIR] [--themes DIR] "
                        "[--theme NAME|FILE] [--font FILE] [--size W H] [--max-objects N] [--history N] "
                        "[--smoke] [--capture BMP]\n");
        return 2;
    }
    auto *a = static_cast<App *>(calloc(1, sizeof(App)));
    if (!a)
        return 1;
    a->running = true;
    a->max_objects = opt.max_objects;
    a->history = opt.history;
    const char *base = SDL_GetBasePath();
    char themes[PATH_MAX], assets[PATH_MAX], sample[PATH_MAX], temp_dir[] = "/tmp/veingine-editor-XXXXXX";
    if (!base || !join(themes, sizeof(themes), base, "themes") ||
        !join(assets, sizeof(assets), base, "assets") ||
        !join(sample, sizeof(sample), opt.asset_root ? opt.asset_root : assets, "sample.vein") ||
        !catalog(*a, opt.themes ? opt.themes : themes, opt.theme) || !build_font(*a, opt.font)) {
        cleanup(*a);
        free(a);
        return 1;
    }
    p::WindowError we{};
    g::RenderError error{};
    bool ok =
        p::window_open(&a->window, {"Veingine Editor", opt.width, opt.height, 3, 3, 0, opt.smoke, true}, &we);
    if (!ok) {
        fprintf(stderr, "%s\n", we.message);
        cleanup(*a);
        free(a);
        return 1;
    }
    SDL_SetWindowMinimumSize(a->window.handle, 960, 580);
    ok = g::texture_create(&a->font_texture, int(a->atlas.width), int(a->atlas.height),
                           g::TextureFormat::mask8, g::TextureFilter::linear, a->atlas.pixels, &error) &&
         ug::ui_gl_create(&a->gl_ui, &error);
    a->atlas.font.texture = a->font_texture.id;
    u::ui_font_release_pixels(&a->atlas);
    if (ok) {
        a->doc = document_create(a->max_objects, a->history, 2, 3, 4);
        a->viewport = viewport_create(opt.asset_root ? opt.asset_root : assets, a->max_objects, &error);
        ok = a->doc && a->viewport;
    }
    bool temp_created = false;
    const char *load = opt.project ? opt.project : (opt.demo || opt.smoke ? sample : nullptr);
    if (ok && load)
        ok = document_load(a->doc, load);
    if (ok)
        ok = viewport_bind(a->viewport, a->doc, &error) && switch_theme(*a, a->theme_index);
    if (ok && opt.project)
        ok = copy(a->path, sizeof(a->path), opt.project);
    if (ok && opt.smoke) {
        temp_created = mkdtemp(temp_dir) != nullptr;
        ok = temp_created && join(a->path, sizeof(a->path), temp_dir, "scene.vein");
    }
    if (!ok) {
        fprintf(stderr, "Editor initialization failed: %s\n", error.message);
        cleanup(*a);
        if (temp_created)
            rmdir(temp_dir);
        free(a);
        return 1;
    }
    a->saved_revision = document_revision(a->doc);
    message(*a, "Ready • Ctrl+S Save   Ctrl+O Open");
    uint32_t initial_count = document_count(a->doc);
    Object first{};
    if (initial_count)
        document_object_at(a->doc, 0, &first);
    float mx = 0, my = 0;
    bool down = false;
    uint8_t drag = 0;
    bool success = false;
    int frame = 0;
    bool captured = false;
    while (a->running && ok) {
        uint64_t started = SDL_GetTicksNS();
        u::UiInput in{};
        SDL_Event ev{};
        bool close_seen = false;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (close_seen)
                    continue;
                close_seen = true;
                if (dirty(*a) && !a->dirty_close) {
                    a->dirty_close = true;
                    message(*a, "Unsaved changes. Close again to discard.");
                } else
                    a->running = false;
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                mx = ev.motion.x;
                my = ev.motion.y;
                if (drag == SDL_BUTTON_RIGHT)
                    viewport_orbit(a->viewport, ev.motion.xrel, ev.motion.yrel);
                else if (drag == SDL_BUTTON_MIDDLE)
                    viewport_pan(a->viewport, ev.motion.xrel, ev.motion.yrel);
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    down = true;
                    in.left_pressed = true;
                } else if (inside(a->last_view, mx, my))
                    drag = ev.button.button;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    down = false;
                    in.left_released = true;
                }
                if (drag == ev.button.button)
                    drag = 0;
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                if (inside(a->last_view, mx, my))
                    viewport_zoom(a->viewport, ev.wheel.y);
                else
                    in.wheel_y += ev.wheel.y;
            } else if (ev.type == SDL_EVENT_TEXT_INPUT)
                insert_text(*a, ev.text.text);
            else if (ev.type == SDL_EVENT_KEY_DOWN)
                key(*a, ev.key, error);
            else if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                down = false;
                drag = 0;
                in.left_released = true;
            }
        }
        if (!a->running) {
            success = true;
            break;
        }
        in.mouse = {mx, my};
        in.left_down = down;
        int w = 0, h = 0, pw = 0, ph = 0;
        if (!p::window_sizes(a->window, &w, &h, &pw, &ph) || w <= 0 || h <= 0 || pw <= 0 || ph <= 0) {
            SDL_Delay(16);
            continue;
        }
        ok = editor_ui_sync(a->ui, a->doc, a->selected, a->focus, a->entry, a->cursor, a->all_selected,
                            a->path, a->status, dirty(*a)) &&
             editor_ui_layout(a->ui, w, h);
        if (!ok) {
            fprintf(stderr, "UI layout/sync failed\n");
            break;
        }
        if (opt.smoke && !smoke_step(*a, frame, &in, error, initial_count, first.id)) {
            ok = false;
            break;
        }
        Action click{};
        ok = editor_ui_input(a->ui, in, &click);
        if (!ok) {
            fprintf(stderr, "UI input failed\n");
            break;
        }
        const bool menu_before = a->theme_menu;
        act(*a, click, in, error);
        if (opt.smoke || click.kind != ActionKind::none || in.wheel_y != 0 || menu_before != a->theme_menu) {
            ok = editor_ui_sync(a->ui, a->doc, a->selected, a->focus, a->entry, a->cursor, a->all_selected,
                                a->path, a->status, dirty(*a)) &&
                 editor_ui_layout(a->ui, w, h);
            if (!ok) {
                fprintf(stderr, "UI updated layout failed\n");
                break;
            }
        }
        auto view = editor_ui_viewport(a->ui);
        int vw = int(fmaxf(1, roundf(view.width * float(pw) / w))),
            vh = int(fmaxf(1, roundf(view.height * float(ph) / h)));
        if (view.width <= 0 || view.height <= 0 ||
            !viewport_draw(a->viewport, a->doc, vw, vh, a->selected, &error)) {
            fprintf(stderr, "Viewport: %s\n", error.message);
            ok = false;
            break;
        }
        a->last_view = view;
        a->last_pixel_w = vw;
        a->last_pixel_h = vh;
        a->has_layout = true;
        const auto stats = viewport_stats(a->viewport);
        if (stats.failed && stats.failed != a->previous_failed)
            message(*a, "Mesh unavailable: check asset path, format or singular transform");
        a->previous_failed = stats.failed;
        u::UiDrawData draw{};
        ok = editor_ui_draw(a->ui, viewport_texture(a->viewport), in, &draw);
        if (!ok) {
            fprintf(stderr, "UI draw failed\n");
            break;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, pw, ph);
        const auto &bg = a->themes[a->theme_index].theme.palette.background;
        glClearColor(bg.r, bg.g, bg.b, bg.a);
        glClear(GL_COLOR_BUFFER_BIT);
        if (!ug::ui_gl_draw(&a->gl_ui, draw, w, h, {0, 0, pw, ph}, &error)) {
            fprintf(stderr, "UI GPU: %s\n", error.message);
            ok = false;
            break;
        }
        if (opt.smoke && frame >= 20 && viewport_stats(a->viewport).meshes > 0) {
            ok = snapshot(pw, ph, opt.capture, error);
            success = ok;
            printf("Editor smoke: %u authored entities, %u mesh instances, theme=%s, inspector "
                   "name/transform, undo/redo/save/load "
                   "verified\n",
                   document_count(a->doc), viewport_stats(a->viewport).meshes,
                   a->themes[a->theme_index].theme.name);
            break;
        }
        if (opt.smoke && frame > 240) {
            fprintf(stderr, "Smoke mesh did not become ready\n");
            ok = false;
            break;
        }
        if (!opt.smoke && opt.capture && !captured) {
            captured = snapshot(pw, ph, opt.capture, error);
            if (!captured) {
                ok = false;
                break;
            }
        }
        p::window_present(a->window);
        ++frame;
        const uint64_t spent = SDL_GetTicksNS() - started;
        if (opt.smoke)
            SDL_Delay(1);
        else if (spent < 16666667)
            SDL_DelayNS(16666667 - spent);
    }
    if (temp_created) {
        unlink(a->path);
        rmdir(temp_dir);
    }
    cleanup(*a);
    free(a);
    return ok && success ? 0 : 1;
}
