#include "../ui_input.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/ui/tree.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include <GL/glew.h>
#include <fontconfig/fontconfig.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::ui;
using namespace veingine::ui_gl;
using namespace veingine::ecs;
using namespace veingine::graphics;
using namespace veingine::platform;
struct Palette {
    UiColor canvas, panel, normal, hover, held, accent, muted, text, border;
};
// Demo content only. The core uses no knowledge of these entities/actions/colors.
static Palette palette(bool light) {
    if (light)
        return {{.92f, .94f, .91f, 1}, {.98f, .99f, .97f, 1}, {.86f, .91f, .86f, 1},
                {.76f, .87f, .80f, 1}, {.64f, .80f, .71f, 1}, {.20f, .52f, .42f, 1},
                {.39f, .48f, .43f, 1}, {.13f, .24f, .20f, 1}, {.68f, .76f, .70f, 1}};
    return {{.055f, .07f, .10f, 1}, {.10f, .13f, .18f, 1}, {.16f, .21f, .29f, 1},
            {.20f, .32f, .43f, 1},  {.24f, .43f, .58f, 1}, {.22f, .64f, .82f, 1},
            {.57f, .66f, .76f, 1},  {.92f, .95f, .98f, 1}, {.23f, .31f, .42f, 1}};
}
enum ActionKind { INCREMENT, TOGGLE, SLIDE, SELECT };
struct Action {
    ActionKind kind;
    uint32_t value;
};
struct Demo {
    EcsWorld *world;
    UiComponents ids;
    EcsComponent action;
    const UiFont *font;
    Palette colors;
    EcsEntity root, inc, toggle, track, fill, count_label, toggle_label, exposure_label, selected_label;
    uint32_t count = 0, selected = 0;
    bool enabled = true;
    float exposure = .65f;
    char count_text[64]{}, toggle_text[64]{}, exposure_text[64]{}, selected_text[64]{};
    char rows[32][40]{};
};
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "UI ECS demo: %s\n", label);
        exit(1);
    }
}
static EcsEntity node(Demo &d, EcsEntity parent, int order, Node n) {
    EcsEntity e{};
    check(ui_node_spawn(d.world, d.ids, n, {parent, order}, &e) == ECS_OK, "spawn");
    return e;
}
static void add(Demo &d, EcsEntity e, EcsComponent type, const void *data) {
    check(ecs_add(d.world, e, type, data) == ECS_OK, "add data component");
}
static void paint(Demo &d, EcsEntity e, UiColor color, float radius = 0, bool border = false) {
    BackgroundColor b{color};
    add(d, e, d.ids.background, &b);
    if (radius > 0) {
        BorderRadius r{{radius, radius, radius, radius}};
        add(d, e, d.ids.radius, &r);
    }
    if (border) {
        BorderColor c{d.colors.border};
        add(d, e, d.ids.border, &c);
    }
}
static void text(Demo &d, EcsEntity e, const char *value, UiColor color, float size,
                 TextAlign align = TextAlign::Left) {
    Text t{value, strlen(value)};
    TextFont f{d.font, size};
    TextColor c{color};
    TextLayout layout{align, true};
    add(d, e, d.ids.text, &t);
    add(d, e, d.ids.text_font, &f);
    add(d, e, d.ids.text_color, &c);
    add(d, e, d.ids.text_layout, &layout);
}
static EcsEntity label(Demo &d, EcsEntity p, int order, const char *value, UiColor color, float size = 18,
                       float height = 30) {
    Node n{};
    n.height = px(height);
    n.flex_shrink = 0;
    auto e = node(d, p, order, n);
    text(d, e, value, color, size);
    return e;
}
static EcsEntity button(Demo &d, EcsEntity p, int order, const char *value, Action action,
                        float height = 36) {
    Node n{};
    n.height = px(height);
    n.flex_shrink = 0;
    n.padding = {px(2), px(12), px(2), px(12)};
    n.border = all(px(1));
    auto e = node(d, p, order, n);
    paint(d, e, d.colors.normal, 7, true);
    text(d, e, value, d.colors.text, 17, TextAlign::Left);
    Interaction interaction{};
    add(d, e, d.ids.interaction, &interaction);
    add(d, e, d.action, &action);
    return e;
}
static Node panel_node() {
    Node n{};
    n.flex_direction = FlexDirection::Column;
    n.row_gap = px(10);
    n.padding = all(px(16));
    n.border = all(px(1));
    return n;
}
static GridTrack cols[] = {fr(1), fr(1), fr(1)}, rows[] = {fr(1), fr(1)};
static void construct(Demo &d) {
    Node root{};
    root.width = percent(100);
    root.height = percent(100);
    root.flex_direction = FlexDirection::Column;
    root.row_gap = px(12);
    root.padding = all(px(12));
    d.root = node(d, {}, 0, root);
    paint(d, d.root, d.colors.canvas);
    Node header{};
    header.height = px(48);
    header.flex_shrink = 0;
    header.padding = all(px(12));
    header.border = all(px(1));
    auto h = node(d, d.root, 0, header);
    paint(d, h, d.colors.panel, 8, true);
    text(d, h, "VEINGINE  /  ECS UI   •   Typed components + flex/grid", d.colors.text, 19);
    Node body{};
    body.flex_grow = 1;
    body.min_height = px(0);
    body.column_gap = px(12);
    auto main = node(d, d.root, 1, body);
    Node side = panel_node();
    side.width = px(220);
    side.flex_shrink = 0;
    auto left = node(d, main, 0, side);
    paint(d, left, d.colors.panel, 10, true);
    label(d, left, 0, "HIERARCHY", d.colors.accent, 17);
    Node list{};
    list.flex_direction = FlexDirection::Column;
    list.flex_grow = 1;
    list.min_height = px(0);
    list.row_gap = px(4);
    list.overflow_y = Overflow::Scroll;
    auto container = node(d, left, 1, list);
    ScrollPosition scroll{};
    add(d, container, d.ids.scroll, &scroll);
    for (uint32_t i = 0; i < 32; ++i) {
        snprintf(d.rows[i], sizeof(d.rows[i]), "%02u  Node", i + 1);
        button(d, container, int(i), d.rows[i], {SELECT, i}, 32);
    }
    Node center = panel_node();
    center.flex_grow = 1;
    center.min_width = px(0);
    auto middle = node(d, main, 1, center);
    paint(d, middle, d.colors.panel, 10, true);
    label(d, middle, 0, "COMPONENT-DRIVEN CONTROLS", d.colors.accent, 18);
    label(d, middle, 1, "Node + BackgroundColor + Interaction", d.colors.muted, 16, 24);
    d.inc = button(d, middle, 2, "Increment counter", {INCREMENT, 0}, 42);
    d.toggle = button(d, middle, 3, "Toggle preview", {TOGGLE, 0}, 40);
    label(d, middle, 4, "Exposure / drag to change Node.width", d.colors.muted, 16, 24);
    Node track{};
    track.height = px(28);
    track.flex_shrink = 0;
    track.padding = all(px(2));
    track.border = all(px(1));
    d.track = node(d, middle, 5, track);
    paint(d, d.track, d.colors.normal, 10, true);
    Interaction inter{};
    Action action{SLIDE, 0};
    add(d, d.track, d.ids.interaction, &inter);
    add(d, d.track, d.action, &action);
    Node fill{};
    fill.width = percent(d.exposure * 100);
    fill.height = percent(100);
    fill.flex_shrink = 0;
    d.fill = node(d, d.track, 0, fill);
    paint(d, d.fill, d.colors.accent, 8);
    label(d, middle, 6, "Grid: fractional tracks", d.colors.muted, 16, 24);
    Node grid{};
    grid.display = Display::Grid;
    grid.flex_grow = 1;
    grid.min_height = px(0);
    grid.column_gap = px(10);
    grid.row_gap = px(10);
    auto grid_e = node(d, middle, 7, grid);
    GridTemplate template_{cols, 3, rows, 2};
    add(d, grid_e, d.ids.grid, &template_);
    static const char *names[] = {"1fr", "1fr", "1fr", "Span 2", "Auto cell"};
    for (int i = 0; i < 5; ++i) {
        Node cell{};
        cell.border = all(px(1));
        auto e = node(d, grid_e, i, cell);
        paint(d, e, d.colors.normal, 10, true);
        text(d, e, names[i], d.colors.text, 17, TextAlign::Center);
        if (i == 3) {
            GridPlacement placement{0, 1, 2, 1};
            add(d, e, d.ids.placement, &placement);
        }
    }
    Node right = side;
    right.width = px(254);
    auto inspector = node(d, main, 2, right);
    paint(d, inspector, d.colors.panel, 10, true);
    label(d, inspector, 0, "INSPECTOR", d.colors.accent, 18);
    d.count_label = label(d, inspector, 1, d.count_text, d.colors.text);
    d.toggle_label = label(d, inspector, 2, d.toggle_text, d.colors.text);
    d.exposure_label = label(d, inspector, 3, d.exposure_text, d.colors.text);
    d.selected_label = label(d, inspector, 4, d.selected_text, d.colors.text);
    label(d, inspector, 5, "All values live in ECS", d.colors.muted, 16, 26);
    Node footer{};
    footer.height = px(30);
    footer.flex_shrink = 0;
    auto foot = node(d, d.root, 2, footer);
    text(d, foot, "Native flex/grid layout  |  Typed styling  |  No CSS parser  |  ECS interaction",
         d.colors.muted, 15);
}
static void set_text(Demo &d, EcsEntity e, const char *str) {
    Text t{str, strlen(str)};
    check(ecs_set(d.world, e, d.ids.text, &t) == ECS_OK, "update text");
}
static void update(Demo &d, const UiInput &in) {
    EcsQuery q{};
    EcsComponent types[] = {d.ids.interaction, d.action};
    check(ecs_query_begin(d.world, {types, 2}, {}, &q) == ECS_OK, "action query");
    EcsBatch batch{};
    while (ecs_query_next(&q, &batch) == ECS_OK)
        for (uint32_t i = 0; i < batch.count; ++i) {
            EcsEntity e = batch.entities[i];
            auto *a = static_cast<Action *>(ecs_get(d.world, e, d.action));
            auto *state = static_cast<Interaction *>(ecs_get(d.world, e, d.ids.interaction));
            if (!a || !state)
                continue;
            if (state->clicked) {
                if (a->kind == INCREMENT)
                    ++d.count;
                else if (a->kind == TOGGLE)
                    d.enabled = !d.enabled;
                else if (a->kind == SELECT)
                    d.selected = a->value;
            }
            if (a->kind == SLIDE && (state->held || state->pressed || state->released)) {
                auto *n = static_cast<ComputedNode *>(ecs_get(d.world, e, d.ids.computed));
                if (n && n->rect.width > 0)
                    d.exposure = fminf(1, fmaxf(0, (in.mouse.x - n->rect.x) / n->rect.width));
            }
            UiColor color = state->held ? d.colors.held : state->hovered ? d.colors.hover : d.colors.normal;
            if (a->kind == SELECT && a->value == d.selected)
                color = d.colors.hover;
            BackgroundColor b{color};
            ecs_set(d.world, e, d.ids.background, &b);
        }
    auto *fill = static_cast<Node *>(ecs_get(d.world, d.fill, d.ids.node));
    fill->width = percent(d.exposure * 100);
    BackgroundColor fill_color{d.enabled ? d.colors.accent : d.colors.muted};
    ecs_set(d.world, d.fill, d.ids.background, &fill_color);
    snprintf(d.count_text, sizeof(d.count_text), "Clicks: %u", d.count);
    snprintf(d.toggle_text, sizeof(d.toggle_text), "Preview: %s", d.enabled ? "enabled" : "disabled");
    snprintf(d.exposure_text, sizeof(d.exposure_text), "Exposure: %.2f", d.exposure);
    snprintf(d.selected_text, sizeof(d.selected_text), "Selected: %02u", d.selected + 1);
    set_text(d, d.count_label, d.count_text);
    set_text(d, d.toggle_label, d.toggle_text);
    set_text(d, d.exposure_label, d.exposure_text);
    set_text(d, d.selected_label, d.selected_text);
}
static const char *font_path(FcConfig **fc, FcPattern **match) {
    *fc = FcInitLoadConfigAndFonts();
    if (!*fc)
        return nullptr;
    auto *p = FcNameParse(reinterpret_cast<const FcChar8 *>("sans-serif"));
    if (!p)
        return nullptr;
    FcConfigSubstitute(*fc, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcResult result;
    *match = FcFontMatch(*fc, p, &result);
    FcPatternDestroy(p);
    FcChar8 *f = nullptr;
    return *match && FcPatternGetString(*match, FC_FILE, 0, &f) == FcResultMatch
               ? reinterpret_cast<const char *>(f)
               : nullptr;
}
static bool capture(int w, int h, const char *path, RenderError *e) {
    if (w <= 0 || h <= 0 || w > INT_MAX / 4 || size_t(w) > SIZE_MAX / 4 / size_t(h))
        return false;
    size_t bytes = size_t(w) * h * 4;
    auto *pixels = static_cast<uint8_t *>(malloc(bytes));
    if (!pixels)
        return false;
    bool ok = read_rgba({0, 0, w, h}, pixels, bytes, e);
    if (ok && path) {
        auto *surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, pixels, w * 4);
        ok = surface && SDL_FlipSurface(surface, SDL_FLIP_VERTICAL) && SDL_SaveBMP(surface, path);
        if (surface)
            SDL_DestroySurface(surface);
    }
    if (ok) {
        size_t bright = 0, dark = 0;
        for (size_t i = 0; i < bytes; i += 4) {
            bright += pixels[i] > 170 && pixels[i + 1] > 170 && pixels[i + 2] > 170;
            dark += pixels[i] < 85 && pixels[i + 1] < 100 && pixels[i + 2] < 115;
        }
        ok = bright > 100 && dark > 100;
    }
    free(pixels);
    return ok;
}
int main(int argc, char **argv) {
    bool smoke = false, light = false;
    const char *capture_path = nullptr, *path = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--smoke"))
            smoke = true;
        else if (!strcmp(argv[i], "--light"))
            light = true;
        else if (!strcmp(argv[i], "--capture") && i + 1 < argc)
            capture_path = argv[++i];
        else if (!strcmp(argv[i], "--font") && i + 1 < argc)
            path = argv[++i];
        else
            return 2;
    }
    FcConfig *fc = nullptr;
    FcPattern *match = nullptr;
    if (!path)
        path = font_path(&fc, &match);
    UiFontAtlas atlas{};
    UiCodepointRange ranges[] = {{32, 126}, {0x400, 0x4ff}, {0x2022, 0x2022}};
    check(path && ui_font_build(&atlas, {path, 20, 1024, 512, 512, ranges, 3, '?'}) == UI_OK, "build font");
    if (match)
        FcPatternDestroy(match);
    if (fc)
        FcConfigDestroy(fc);
    Window window{};
    WindowError we{};
    RenderError error{};
    Texture font_texture{};
    UiGlRenderer render{};
    check(window_open(&window, {"Veingine ECS UI", 1120, 700, 3, 3, 0, smoke, true}, &we), we.message);
    SDL_SetWindowMinimumSize(window.handle, 720, 560);
    check(texture_create(&font_texture, int(atlas.width), int(atlas.height), TextureFormat::mask8,
                         TextureFilter::linear, atlas.pixels, &error) &&
              ui_gl_create(&render, &error),
          error.message);
    atlas.font.texture = font_texture.id;
    ui_font_release_pixels(&atlas);
    auto *ctx =
        ui_create({100000, 2048, 16, font_texture.id, UiStyle{}, {.5f / atlas.width, .5f / atlas.height}});
    auto *tree = ui_tree_create({256, 16, 30});
    Demo demo{};
    demo.world = ecs_create({256, 32, 8});
    demo.font = &atlas.font;
    demo.colors = palette(light);
    check(ctx && tree && demo.world && ui_register_components(demo.world, &demo.ids) == ECS_OK &&
              ecs_register(demo.world, {sizeof(Action), alignof(Action), ECS_SPARSE}, &demo.action) == ECS_OK,
          "data registry");
    construct(demo);
    update(demo, {});
    bool running = true, success = false, pending_cancel = false;
    veingine::examples::UiEventState input_state{};
    input_state.modifiers = SDL_GetModState();
    unsigned frames = 0;
    while (running) {
        uint64_t start = SDL_GetTicksNS();
        namespace ex = veingine::examples;
        int w = 0, h = 0, pw = 0, ph = 0;
        auto sizes = [&] {
            return window_sizes(window, &w, &h, &pw, &ph) && w > 0 && h > 0 && pw > 0 && ph > 0;
        };
        bool ready = sizes(), ok = true;
        auto dispatch = [&](const UiInput &event) {
            if (!ready) {
                pending_cancel = true;
                input_state.down = false;
                return true;
            }
            const UiRect viewport{0, 0, float(w), float(h)};
            if (ui_tree_layout(tree, demo.world, demo.ids, viewport) != TREE_OK ||
                ui_tree_interact(tree, event) != TREE_OK)
                return false;
            update(demo, event);
            return true;
        };
        auto deliver = [&](const SDL_Event &ev) {
            // Cancel a capture left behind by a temporarily unavailable drawable
            // before translating the next event, rather than dropping its new edge.
            if (pending_cancel && ready) {
                pending_cancel = false;
                if (!dispatch(ex::ui_cancel(input_state)))
                    return false;
            }
            UiInput event{};
            const auto kind = ex::ui_event(input_state, ev, &event);
            if (kind == ex::UiEventKind::close) {
                running = false;
                return true;
            }
            if (kind == ex::UiEventKind::resized) {
                ready = sizes();
                if (ready)
                    pending_cancel = false; // event is already a cancellation
            }
            return kind == ex::UiEventKind::ignored || dispatch(event);
        };

        SDL_Event ev{};
        while (ok && running && SDL_PollEvent(&ev))
            ok = deliver(ev);
        if (!running || !ok)
            break;
        ready = sizes();
        if (!ready) {
            pending_cancel = true;
            input_state.down = false;
            SDL_Delay(16);
            continue;
        }
        if (pending_cancel) {
            pending_cancel = false;
            if (!dispatch(ex::ui_cancel(input_state)))
                break;
        }
        const UiRect viewport{0, 0, float(w), float(h)};
        if (ui_tree_layout(tree, demo.world, demo.ids, viewport) != TREE_OK)
            break;
        if (smoke && frames <= 2) {
            const EcsEntity e = frames == 0 ? demo.inc : frames == 1 ? demo.toggle : demo.track;
            const auto *n = static_cast<const ComputedNode *>(ecs_get(demo.world, e, demo.ids.computed));
            const UiPoint point{n->rect.x + n->rect.width * (frames == 2 ? .25f : .5f),
                                n->rect.y + n->rect.height * .5f};
            if (frames == 0) {
                // Press outside, release inside, and focus loss during capture
                // are not clicks even when queued in a single render frame.
                SDL_Event lost{};
                lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
                ok = deliver(ex::ui_button_event({-1, -1}, true)) &&
                     deliver(ex::ui_button_event(point, false)) &&
                     deliver(ex::ui_button_event(point, true)) && deliver(lost) &&
                     deliver(ex::ui_button_event(point, false)) && demo.count == 0;
            }
            ok =
                ok && deliver(ex::ui_button_event(point, true)) && deliver(ex::ui_button_event(point, false));
        }
        if (!ok || !dispatch(ex::ui_snapshot(input_state)) ||
            ui_tree_layout(tree, demo.world, demo.ids, viewport) != TREE_OK ||
            ui_begin(ctx, viewport, ex::ui_snapshot(input_state)) != UI_OK ||
            ui_tree_draw(tree, ctx) != TREE_OK || ui_end(ctx) != UI_OK)
            break;
        UiDrawData data{};
        if (ui_draw_data(ctx, &data) != UI_OK)
            break;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        if (!ui_gl_draw(&render, data, w, h, {0, 0, pw, ph}, &error))
            break;
        if (smoke && frames == 3) {
            success = demo.count == 1 && !demo.enabled && fabsf(demo.exposure - .25f) < .001f &&
                      capture(pw, ph, capture_path, &error);
            printf("ECS UI: nodes=%u vertices=%u commands=%u clicks=%u enabled=%d exposure=%.2f\n",
                   ui_tree_stats(tree).nodes, data.vertex_count, data.command_count, demo.count, demo.enabled,
                   demo.exposure);
            break;
        }
        if (!smoke && capture_path && frames == 0 && !capture(pw, ph, capture_path, &error))
            break;
        if (!window_present(window, &we)) {
            fprintf(stderr, "%s\n", we.message);
            break;
        }
        ++frames;
        if (!smoke) {
            uint64_t elapsed = SDL_GetTicksNS() - start;
            if (elapsed < 16666667)
                SDL_DelayPrecise(16666667 - elapsed);
        } else if (frames > 4)
            break;
    }
    if (!smoke && !running)
        success = true;
    if (!success && error.message[0])
        fprintf(stderr, "%s\n", error.message);
    ui_tree_destroy(tree);
    ecs_destroy(demo.world);
    ui_destroy(ctx);
    ui_gl_destroy(&render);
    texture_destroy(&font_texture);
    window_close(&window);
    ui_font_destroy(&atlas);
    return success ? 0 : 1;
}
