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
    const char *themes{}, *theme{}, *asset_root{}, *project{}, *schema{}, *font{}, *capture{};
    bool demo{}, smoke{};
    int width = 1280, height = 800;
    uint32_t max_objects = default_object_limit, history = default_history_limit, max_assets = 1024, asset_depth = 32;
    uint32_t frame_hz=60,background_frame_hz=20;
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
        else if (!strcmp(arg, "--schema") && i + 1 < argc)
            out->schema = argv[++i];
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
        } else if ((!strcmp(arg, "--max-assets") || !strcmp(arg, "--asset-depth")) && i + 1 < argc) {
            uint64_t n{};
            const bool depth = !strcmp(arg, "--asset-depth");
            if (!parse_u64(argv[++i], &n) || !n || n > (depth ? 128u : 4096u))
                return false;
            (depth ? out->asset_depth : out->max_assets) = uint32_t(n);
        } else if ((!strcmp(arg,"--fps")||!strcmp(arg,"--background-fps"))&&i+1<argc){
            uint64_t n{};if(!parse_u64(argv[++i],&n)||!n||n>60)return false;
            (!strcmp(arg,"--fps")?out->frame_hz:out->background_frame_hz)=uint32_t(n);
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
    return !(out->project && out->demo)&&out->background_frame_hz<=out->frame_hz;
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
        fprintf(stderr, "Usage: veingine_editor [--demo|--project FILE] [--schema FILE] [--asset-root DIR] [--themes DIR] "
                        "[--theme NAME|FILE] [--font FILE] [--size W H] [--max-objects N] [--history N] "
                        "[--max-assets N] [--asset-depth N] [--fps N] [--background-fps N] [--smoke] [--capture BMP]\n");
        return 2;
    }
    auto *a = static_cast<App *>(calloc(1, sizeof(App)));
    if (!a)
        return 1;
    a->running = true;
    a->max_objects = opt.max_objects;
    a->history = opt.history;
    a->active_tool = ActionKind::gizmo_translate;
    a->max_assets = opt.max_assets;
    a->asset_depth = opt.asset_depth;
    const char *base = SDL_GetBasePath();
    char themes[PATH_MAX], assets[PATH_MAX], sample[PATH_MAX], sample_schema[PATH_MAX], temp_path[PATH_MAX]{},
        temp_dir[] = "/tmp/veingine-editor-XXXXXX";
    if (!base || !join(themes, sizeof(themes), base, "themes") ||
        !join(assets, sizeof(assets), base, "assets") ||
        !join(sample, sizeof(sample), opt.asset_root ? opt.asset_root : assets, "sample.vein") ||
        !join(sample_schema, sizeof(sample_schema), assets, "project.schema") ||
        !catalog(*a, opt.themes ? opt.themes : themes, opt.theme) || !build_font(*a, opt.font)) {
        cleanup(*a);
        free(a);
        return 1;
    }
    char project_error[256]{};
    const char *schema_path = opt.schema ? opt.schema : (opt.demo || opt.smoke ? sample_schema : nullptr);
    if (schema_path && !(a->schemas = veingine::schema::schema_file_load(schema_path, project_error, sizeof(project_error)))) {
        fprintf(stderr, "Project schema: %s\n", project_error);
        cleanup(*a);
        free(a);
        return 1;
    }
    a->asset_root = opt.asset_root ? opt.asset_root : assets;
    a->assets = veingine::assets::asset_catalog_create(a->asset_root, a->max_assets, a->asset_depth, entry_capacity,
                                     project_error, sizeof(project_error));
    if (!a->assets) {
        fprintf(stderr, "Asset catalog: %s\n", project_error);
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
        a->doc = create_document(*a);
        a->viewport = viewport_create(opt.asset_root ? opt.asset_root : assets, a->max_objects, &error);
        ok = a->doc && a->viewport;
    }
    bool temp_created = false;
    const char *load = opt.project ? opt.project : (opt.demo || opt.smoke ? sample : nullptr);
    if (ok && load)
        ok = veingine::level::document_load(a->doc, load);
    if (ok)
        ok = viewport_bind(a->viewport, a->doc, &a->runtimes[a->runtime_index], &error) && switch_theme(*a, a->theme_index);
    if (ok && opt.project)
        ok = copy(a->document_path, sizeof(a->document_path), opt.project) &&
             copy(a->draft_path, sizeof(a->draft_path), opt.project);
    if (ok && opt.smoke) {
        temp_created = mkdtemp(temp_dir) != nullptr;
        ok = temp_created && join(temp_path, sizeof(temp_path), temp_dir, "scene.vein") &&
             copy(a->draft_path, sizeof(a->draft_path), temp_path);
    }
    if (!ok) {
        fprintf(stderr, "Editor initialization failed: %s\n", error.message);
        cleanup(*a);
        if (temp_created)
            rmdir(temp_dir);
        free(a);
        return 1;
    }
    a->saved_content_state = veingine::level::document_content_state(a->doc);
    message(*a, "Ready • Ctrl+S Save  Ctrl+Shift+S Save As  Ctrl+O Open");
    uint32_t initial_count = veingine::level::document_count(a->doc);
    veingine::level::Object first{};
    if (initial_count)
        veingine::level::document_object_at(a->doc, 0, &first);
    float mx = 0, my = 0;
    bool down = false, gizmo_press = false;
    uint8_t drag = 0;
    bool success = false;
    int frame = 0;
    bool captured = false;
    while (a->running && ok) {
        uint64_t started = SDL_GetTicksNS();
        u::UiInput in{};
        int w = 0, h = 0, pw = 0, ph = 0;
        auto sizes = [&] {
            return p::window_sizes(a->window, &w, &h, &pw, &ph) && w > 0 && h > 0 && pw > 0 && ph > 0;
        };
        bool layout_ready = sizes();
        auto refresh = [&] {
            return editor_ui_sync(a->ui, a->doc, a->selected, a->focus, a->entry, a->cursor, a->all_selected,
                                  a->document_path,a->draft_path, a->status, dirty(*a)) &&
                   editor_ui_layout(a->ui, w, h);
        };
        if (layout_ready && !a->has_layout && !refresh()) {
            ok = false;
            break;
        }
        // Deliver button edges with the coordinates belonging to that edge.
        // Never collapse a press/release pair at different coordinates into a click.
        auto dispatch = [&](u::UiInput event) {
            if (!layout_ready)
                return true;
            Action click{};
            if (!editor_ui_input(a->ui, event, &click))
                return false;
            const bool theme_before = a->theme_menu, asset_before = a->asset_menu;
            act(*a, click, event, error);
            return (click.kind == ActionKind::none && event.wheel_y == 0 && theme_before == a->theme_menu && asset_before == a->asset_menu) ||
                   refresh();
        };
        if (opt.smoke && frame == 0 && !smoke_input_events(*a)) {
            ok = false;
            break;
        }
        auto local_x = [&](float x) { return (x - a->last_view.x) * a->last_pixel_w / a->last_view.width; };
        auto local_y = [&](float y) { return (y - a->last_view.y) * a->last_pixel_h / a->last_view.height; };
        SDL_Event ev{};
        bool close_seen = false;
        while (ok && a->running && SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                if (close_seen)
                    continue;
                close_seen = true;
                if (viewport_gizmo_active(a->viewport))
                    viewport_gizmo_end(a->viewport, a->doc, false);
                if (dirty(*a) && !a->dirty_close) {
                    a->dirty_close = true;
                    message(*a, "Unsaved changes. Close again to discard.");
                } else
                    a->running = false;
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                mx = ev.motion.x;
                my = ev.motion.y;
                if (gizmo_press && viewport_gizmo_active(a->viewport) && a->has_layout)
                    viewport_gizmo_move(a->viewport, a->doc, local_x(mx), local_y(my));
                else if (drag == SDL_BUTTON_RIGHT)
                    viewport_orbit(a->viewport, ev.motion.xrel, ev.motion.yrel);
                else if (drag == SDL_BUTTON_MIDDLE && a->has_layout && a->last_view.width > 0 &&
                         a->last_view.height > 0)
                    viewport_pan(a->viewport, ev.motion.xrel * a->last_pixel_w / a->last_view.width,
                                 ev.motion.yrel * a->last_pixel_h / a->last_view.height);
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    if (!a->theme_menu && !a->asset_menu && a->has_layout && a->selected &&
                        inside(a->last_view, mx, my) &&
                        viewport_gizmo_begin(a->viewport, a->doc, a->selected, local_x(mx), local_y(my))) {
                        close_field(*a);
                        gizmo_press = true;
                        down = false;
                        drag = 0;
                        continue;
                    }
                    down = true;
                    u::UiInput edge{};
                    edge.mouse = {mx, my};
                    edge.left_down = true;
                    edge.left_pressed = true;
                    ok = dispatch(edge);
                } else if (a->has_layout && !a->theme_menu && !a->asset_menu && !gizmo_press && inside(a->last_view, mx, my) &&
                           (ev.button.button == SDL_BUTTON_RIGHT || ev.button.button == SDL_BUTTON_MIDDLE))
                    drag = ev.button.button;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                mx = ev.button.x;
                my = ev.button.y;
                if (ev.button.button == SDL_BUTTON_LEFT) {
                    if (gizmo_press) {
                        gizmo_press = false;
                        down = false;
                        if (viewport_gizmo_active(a->viewport)) {
                            const bool moved = a->has_layout &&
                                viewport_gizmo_move(a->viewport, a->doc, local_x(mx), local_y(my));
                            const bool committed = viewport_gizmo_end(a->viewport, a->doc, moved);
                            message(*a, moved && committed ? "Transform applied • Ctrl+Z to undo" : "Transform canceled");
                            a->pending = ActionKind::none;
                            a->dirty_close = false;
                        }
                        if (layout_ready)
                            ok = refresh();
                        continue;
                    }
                    u::UiInput edge{};
                    edge.mouse = {mx, my};
                    edge.left_released = down;
                    down = false;
                    ok = dispatch(edge);
                }
                if (drag == ev.button.button)
                    drag = 0;
            } else if (ev.type == SDL_EVENT_MOUSE_WHEEL) {
                mx = ev.wheel.mouse_x;
                my = ev.wheel.mouse_y;
                const float wheel = ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y;
                if (a->has_layout && !a->theme_menu && !a->asset_menu && !gizmo_press && inside(a->last_view, mx, my))
                    viewport_zoom(a->viewport, wheel);
                else {
                    u::UiInput scroll{};
                    scroll.mouse = {mx, my};
                    scroll.left_down = down;
                    scroll.wheel_y = wheel;
                    ok = dispatch(scroll);
                }
            } else if (ev.type == SDL_EVENT_TEXT_INPUT)
                insert_text(*a, ev.text.text);
            else if (ev.type == SDL_EVENT_KEY_DOWN) {
                key(*a, ev.key, error);
                if (layout_ready)
                    ok = refresh();
            } else if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                down = false;
                gizmo_press = false;
                drag = 0;
                if (viewport_gizmo_active(a->viewport))
                    viewport_gizmo_end(a->viewport, a->doc, false);
                // Clear the active UI node without synthesizing a click.
                u::UiInput cancel{};
                cancel.mouse = {mx, my};
                ok = dispatch(cancel);
            } else if (ev.type == SDL_EVENT_WINDOW_RESIZED ||
                       ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
                layout_ready = sizes();
                a->has_layout = false;
                drag = 0;
                down = false;
                gizmo_press = false;
                if (viewport_gizmo_active(a->viewport))
                    viewport_gizmo_end(a->viewport, a->doc, false);
                u::UiInput cancel{};
                cancel.mouse = {mx, my};
                if (layout_ready)
                    ok = refresh() && dispatch(cancel);
            }
        }
        if (!a->running) {
            success = true;
            break;
        }
        if (!ok) {
            fprintf(stderr, "UI input/layout failed\n");
            break;
        }
        // Minimized windows do not render. Hidden smoke is an explicit test
        // mode, but still uses the same bounded draw rate (no uncapped loop).
        const auto window_flags=SDL_GetWindowFlags(a->window.handle);
        const uint32_t hz=opt.smoke||(window_flags&SDL_WINDOW_INPUT_FOCUS)?opt.frame_hz:opt.background_frame_hz;
        const uint64_t period=(UINT64_C(1000000000)+hz-1)/hz;
        const auto pace=[&]{const uint64_t spent=SDL_GetTicksNS()-started;if(spent<period)SDL_DelayNS(period-spent);};
        if(!sizes()||(window_flags&SDL_WINDOW_MINIMIZED)){
            a->has_layout=false;pace();continue;
        }
        layout_ready = true;
        in.mouse = {mx, my};
        in.left_down = down;
        poll_asset_choice(*a);
        if (!refresh()) {
            ok = false;
            break;
        }
        if (opt.smoke && !smoke_step(*a, frame, &in, error, initial_count, first.id)) {
            ok = false;
            break;
        }
        if (!dispatch(in) || (opt.smoke && !refresh())) {
            fprintf(stderr, "UI updated layout failed\n");
            ok = false;
            break;
        }
        auto view = editor_ui_viewport(a->ui);
        const double pixel_width = round(double(view.width) * pw / w);
        const double pixel_height = round(double(view.height) * ph / h);
        if (!(view.width > 0) || !(view.height > 0) || !isfinite(pixel_width) || !isfinite(pixel_height) ||
            pixel_width > INT_MAX || pixel_height > INT_MAX) {
            fprintf(stderr, "Viewport dimensions exceed integer pixel range\n");
            ok = false;
            break;
        }
        const int vw = int(fmax(1.0, pixel_width)), vh = int(fmax(1.0, pixel_height));
        if (!viewport_draw(a->viewport, a->doc, vw, vh, a->selected, &error)) {
            fprintf(stderr, "Viewport: %s\n", error.message);
            ok = false;
            break;
        }
        if(a->asset_choice.accepted)cancel_asset_choice(*a);
        a->last_view = view;
        a->last_pixel_w = vw;
        a->last_pixel_h = vh;
        a->has_layout = true;
        const auto stats = viewport_stats(a->viewport);
        if (stats.failed && stats.failed != a->previous_failed)
            message(*a, "Mesh unavailable: check asset path, format or singular transform");
        a->previous_failed = stats.failed;
        if(stats.reload_failed&&stats.reload_failed!=a->previous_reload_failed)
            message(*a,"Mesh reload failed; last valid geometry retained");
        a->previous_reload_failed=stats.reload_failed;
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
        if (opt.smoke && frame >= 43 && viewport_stats(a->viewport).meshes == initial_count &&
            !viewport_stats(a->viewport).loading && !viewport_stats(a->viewport).failed) {
            ok = snapshot(pw, ph, opt.capture, error);
            success = ok;
            printf("Editor smoke: %u authored entities, %u mesh instances, theme=%s, inspector "
                   "schema properties, components, duplicate, undo/redo/save/load "
                   "verified\n",
                   veingine::level::document_count(a->doc), viewport_stats(a->viewport).meshes,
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
        if (!p::window_present(a->window, &we)) {
            fprintf(stderr, "Window presentation: %s\n", we.message);
            ok = false;
            break;
        }
        if (opt.smoke)
            ++frame;
        pace();
    }
    if (temp_created) {
        if (*temp_path)
            unlink(temp_path);
        rmdir(temp_dir);
    }
    cleanup(*a);
    free(a);
    return ok && success ? 0 : 1;
}
