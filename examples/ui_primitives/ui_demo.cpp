#include "veingine/graphics/device.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/ui/context.hpp"
#include "veingine/ui/draw.hpp"
#include "veingine/ui/layout.hpp"
#include "veingine/ui/widgets.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include <GL/glew.h>
#include <fontconfig/fontconfig.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
using namespace veingine::ui;
using namespace veingine::ui_gl;
using namespace veingine::graphics;
using namespace veingine::platform;
static UiStyle demo_style() {
    return {{.09f, .105f, .13f, 1},
            {.16f, .19f, .23f, 1},
            {.22f, .28f, .34f, 1},
            {.27f, .39f, .50f, 1},
            {.28f, .32f, .38f, 1},
            {.93f, .95f, .97f, 1},
            {.22f, .61f, .84f, 1},
            8,
            1,
            6};
}
struct Demo {
    bool enabled = true;
    float exposure = .65f, scroll = 0;
    uint32_t counter = 0;
    char name[128] = "Демонстрация UI";
    int selected = 0;
};
struct Regions {
    UiRect left, center, right, button, checkbox, slider, edit;
};
static Regions regions(int w, int h) {
    float left = fminf(228, w * .25f), right = fminf(286, w * .30f), content = float(w) - left - right - 36;
    float y = 64, body = float(h) - 104;
    UiRect center{left + 16, y, content, body};
    return {{12, y, left - 8, body},
            center,
            {center.x + center.width + 12, y, right - 8, body},
            {center.x + 22, center.y + 90, center.width - 44, 42},
            {center.x + 22, center.y + 145, center.width - 44, 42},
            {center.x + 22, center.y + 208, center.width - 44, 28},
            {center.x + 22, center.y + 281, center.width - 44, 42}};
}
static void label(UiContext *ctx, const UiFont &font, UiRect r, const char *text, UiColor color) {
    ui_text(ctx, font, {r.x, r.y}, text, strlen(text), color);
}
static bool frame(UiContext *ctx, const UiFont &font, int w, int h, const UiInput &in, Demo &d) {
    if (ui_begin(ctx, {0, 0, float(w), float(h)}, in) != UI_OK)
        return false;
    const auto g = regions(w, h);
    const UiColor text{.93f, .95f, .97f, 1}, muted{.56f, .65f, .73f, 1}, accent{.24f, .68f, .91f, 1};
    ui_fill(ctx, {0, 0, float(w), float(h)}, {.06f, .072f, .095f, 1});
    ui_fill(ctx, {0, 0, float(w), 50}, {.105f, .125f, .16f, 1});
    ui_fill(ctx, {0, 49, float(w), 1}, {.25f, .31f, .40f, 1});
    label(ctx, font, {18, 15, 0, 0}, "VEINGINE   /   UI WORKBENCH", text);
    label(ctx, font, {float(w) - 236, 15, 0, 0}, "IMMEDIATE MODE  •  GPU", accent);
    ui_panel(ctx, g.left);
    ui_panel(ctx, g.center);
    ui_panel(ctx, g.right);
    label(ctx, font, {g.left.x + 14, g.left.y + 16, 0, 0}, "COMPONENTS", muted);
    UiRect list{g.left.x + 10, g.left.y + 48, g.left.width - 20, g.left.height - 58}, scroll{};
    if (ui_scroll_begin(ctx, list, 24 * 36, 30, &d.scroll, &scroll)) {
        if (ui_layout_begin(ctx, scroll, UI_VERTICAL, 4)) {
            for (int i = 0; i < 24; ++i) {
                char name[48];
                snprintf(name, sizeof(name), "%02d  Control", i + 1);
                UiRect r = ui_layout_next(ctx, 32);
                if (i == d.selected)
                    ui_fill(ctx, r, {.20f, .34f, .45f, 1});
                if (ui_button(ctx, ui_id(name, ui_id("component-list")), r, font, name))
                    d.selected = i;
            }
            ui_layout_end(ctx);
        }
        ui_scroll_end(ctx);
    }
    label(ctx, font, {g.center.x + 22, g.center.y + 16, 0, 0}, "INTERACTION", accent);
    label(ctx, font, {g.center.x + 22, g.center.y + 43, 0, 0}, "Live widgets and UTF-8 entry", muted);
    if (ui_button(ctx, ui_id("count"), g.button, font, "Increment counter"))
        ++d.counter;
    ui_checkbox(ctx, ui_id("enable"), g.checkbox, font, "Enable preview", &d.enabled);
    label(ctx, font, {g.slider.x, g.slider.y - 22, 0, 0}, "Exposure", muted);
    ui_slider(ctx, ui_id("exposure"), g.slider, 0, 1, &d.exposure);
    label(ctx, font, {g.edit.x, g.edit.y - 22, 0, 0}, "Scene name (UTF-8)", muted);
    ui_text_input(ctx, ui_id("scene name"), g.edit, font, d.name, sizeof(d.name));
    UiRect preview{g.center.x + 22, g.edit.y + g.edit.height + 20, g.center.width - 44,
                   fmaxf(0, g.center.y + g.center.height - g.edit.y - g.edit.height - 42)};
    ui_fill(ctx, preview, {.075f, .092f, .12f, 1});
    ui_border(ctx, preview, 1, {.25f, .31f, .40f, 1});
    if (ui_push_clip(ctx, preview)) {
        for (int i = 0; i < 7; ++i) {
            float value = float(i + 1) / 7 * d.exposure;
            float bar = (preview.width - 28) / 7 - 6;
            ui_fill(ctx,
                    {preview.x + 14 + i * (bar + 6),
                     preview.y + preview.height - 14 - preview.height * .65f * value, bar,
                     preview.height * .65f * value},
                    d.enabled ? UiColor{.22f, .61f, .84f, 1} : UiColor{.25f, .28f, .32f, 1});
        }
        ui_pop_clip(ctx);
    }
    label(ctx, font, {g.right.x + 14, g.right.y + 16, 0, 0}, "PROPERTIES", accent);
    char tmp[128];
    snprintf(tmp, sizeof(tmp), "Clicked: %u", d.counter);
    label(ctx, font, {g.right.x + 14, g.right.y + 60, 0, 0}, tmp, text);
    snprintf(tmp, sizeof(tmp), "Selection: %02d", d.selected + 1);
    label(ctx, font, {g.right.x + 14, g.right.y + 92, 0, 0}, tmp, text);
    snprintf(tmp, sizeof(tmp), "Exposure: %.2f", d.exposure);
    label(ctx, font, {g.right.x + 14, g.right.y + 124, 0, 0}, tmp, text);
    if (ui_push_clip(ctx, {g.right.x + 14, g.right.y + 158, g.right.width - 28, 32})) {
        label(ctx, font, {g.right.x + 14, g.right.y + 158, 0, 0}, d.name, muted);
        ui_pop_clip(ctx);
    }
    UiRect swatch{g.right.x + 14, g.right.y + 208, g.right.width - 28, 72};
    ui_fill(ctx, swatch, {d.exposure * .22f, d.exposure * .61f, d.exposure * .84f, 1});
    ui_border(ctx, swatch, 1, muted);
    label(ctx, font, {16, float(h) - 28, 0, 0},
          "UI core  |  clipped layout  |  bounded draw stream  |  single GPU upload", muted);
    return ui_end(ctx) == UI_OK;
}
static const char *system_font(FcConfig **config, FcPattern **match) {
    *config = FcInitLoadConfigAndFonts();
    if (!*config)
        return nullptr;
    FcPattern *p = FcNameParse(reinterpret_cast<const FcChar8 *>("sans-serif"));
    if (!p)
        return nullptr;
    FcConfigSubstitute(*config, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcResult result;
    *match = FcFontMatch(*config, p, &result);
    FcPatternDestroy(p);
    FcChar8 *file = nullptr;
    return *match && FcPatternGetString(*match, FC_FILE, 0, &file) == FcResultMatch
               ? reinterpret_cast<const char *>(file)
               : nullptr;
}
static bool capture(int w, int h, const char *path, RenderError *error) {
    size_t bytes = size_t(w) * h * 4;
    auto *pixels = static_cast<uint8_t *>(malloc(bytes));
    if (!pixels)
        return false;
    bool ok = read_rgba({0, 0, w, h}, pixels, bytes, error);
    if (ok && path) {
        SDL_Surface *surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, pixels, w * 4);
        ok = surface && SDL_FlipSurface(surface, SDL_FLIP_VERTICAL) && SDL_SaveBMP(surface, path);
        if (surface)
            SDL_DestroySurface(surface);
    }
    if (ok) {
        size_t light = 0;
        for (size_t i = 0; i < bytes; i += 4)
            light += pixels[i] > 170 && pixels[i + 1] > 170 && pixels[i + 2] > 170;
        ok = light > 100;
    }
    free(pixels);
    return ok;
}
static uint32_t key(SDL_Keycode k) {
    switch (k) {
    case SDLK_LEFT:
        return UI_LEFT;
    case SDLK_RIGHT:
        return UI_RIGHT;
    case SDLK_HOME:
        return UI_HOME;
    case SDLK_END:
        return UI_END;
    case SDLK_BACKSPACE:
        return UI_BACKSPACE;
    case SDLK_DELETE:
        return UI_DELETE;
    case SDLK_RETURN:
        return UI_ENTER;
    case SDLK_ESCAPE:
        return UI_ESCAPE;
    default:
        return 0;
    }
}
int main(int argc, char **argv) {
    bool smoke = false;
    const char *capture_path = nullptr, *font_path = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--smoke"))
            smoke = true;
        else if (!strcmp(argv[i], "--capture") && i + 1 < argc)
            capture_path = argv[++i];
        else if (!strcmp(argv[i], "--font") && i + 1 < argc)
            font_path = argv[++i];
        else {
            fprintf(stderr, "Usage: %s [--smoke] [--capture path.bmp] [--font file.ttf]\n", argv[0]);
            return 2;
        }
    }
    FcConfig *fc = nullptr;
    FcPattern *match = nullptr;
    UiFontAtlas atlas{};
    if (!font_path)
        font_path = system_font(&fc, &match);
    const UiCodepointRange ranges[] = {
        {32, 126}, {0x400, 0x4ff}, {0x2022, 0x2022}}; // sorted below: 0x2022 follows Cyrillic
    auto fs =
        font_path ? ui_font_build(&atlas, {font_path, 18, 1024, 512, 512, ranges, 3, '?'}) : UI_FONT_ERROR;
    if (match)
        FcPatternDestroy(match);
    if (fc)
        FcConfigDestroy(fc);
    if (fs != UI_OK) {
        fprintf(stderr, "Font build failure %d\n", fs);
        return 1;
    }
    Window window{};
    WindowError we{};
    RenderError error{};
    Texture font_texture{};
    UiGlRenderer render{};
    UiContext *ctx = nullptr;
    bool success = false;
    do {
        if (!window_open(&window, {"Veingine UI", 1120, 700, 3, 3, 0, smoke, true}, &we)) {
            fprintf(stderr, "%s\n", we.message);
            break;
        }
        SDL_SetWindowMinimumSize(window.handle, 720, 560);
        if (!texture_create(&font_texture, int(atlas.width), int(atlas.height), TextureFormat::mask8,
                            TextureFilter::linear, atlas.pixels, &error) ||
            !ui_gl_create(&render, &error))
            break;
        atlas.font.texture = font_texture.id;
        ui_font_release_pixels(&atlas);
        UiConfig config{100000,          2048,         16,
                        font_texture.id, demo_style(), {.5f / atlas.width, .5f / atlas.height}};
        ctx = ui_create(config);
        if (!ctx)
            break;
        SDL_StartTextInput(window.handle);
        Demo demo{};
        bool running = true, down = false;
        float mx = 0, my = 0;
        uint32_t frames = 0;
        size_t initial = ui_stats(ctx).allocated_bytes;
        while (running) {
            uint64_t started = SDL_GetTicksNS();
            char text[1024]{};
            size_t used = 0;
            UiInput in{};
            SDL_Event ev{};
            while (SDL_PollEvent(&ev)) {
                if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                    running = false;
                else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                    mx = ev.motion.x;
                    my = ev.motion.y;
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_LEFT) {
                    mx = ev.button.x;
                    my = ev.button.y;
                    down = true;
                    in.left_pressed = true;
                } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_LEFT) {
                    mx = ev.button.x;
                    my = ev.button.y;
                    down = false;
                    in.left_released = true;
                } else if (ev.type == SDL_EVENT_MOUSE_WHEEL)
                    in.wheel_y += ev.wheel.y * (ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.f : 1.f);
                else if (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                    down = false;
                    in.left_released = true;
                } else if (ev.type == SDL_EVENT_KEY_DOWN) {
                    in.keys_pressed |= key(ev.key.key);
                    if (ev.key.key == SDLK_A && (ev.key.mod & SDL_KMOD_CTRL))
                        in.keys_pressed |= UI_SELECT_ALL;
                } else if (ev.type == SDL_EVENT_TEXT_INPUT) {
                    size_t n = strlen(ev.text.text);
                    if (n < sizeof(text) - used) {
                        memcpy(text + used, ev.text.text, n);
                        used += n;
                    }
                }
            }
            if (!running)
                break;
            in.mouse = {mx, my};
            in.left_down = down;
            in.text = text;
            in.text_bytes = used;
            if (SDL_GetModState() & SDL_KMOD_SHIFT)
                in.keys_pressed |= UI_SHIFT;
            int w = 0, h = 0, pw = 0, ph = 0;
            if (!window_sizes(window, &w, &h, &pw, &ph) || w <= 0 || h <= 0 || pw <= 0 || ph <= 0) {
                SDL_Delay(16);
                continue;
            }
            if (smoke) {
                auto g = regions(w, h);
                if (frames == 0)
                    in = {{g.button.x + 10, g.button.y + 10}, 0, false, true, true, 0, nullptr, 0};
                else if (frames == 1)
                    in = {{g.checkbox.x + 10, g.checkbox.y + 10}, 0, false, true, true, 0, nullptr, 0};
                else if (frames == 2) {
                    const char *value = "Проверка UTF-8";
                    in = {{g.edit.x + 10, g.edit.y + 10},
                          0,
                          false,
                          true,
                          true,
                          UI_SELECT_ALL,
                          value,
                          strlen(value)};
                } else
                    in = {};
            }
            if (!frame(ctx, atlas.font, w, h, in, demo)) {
                fprintf(stderr, "UI frame failed\n");
                break;
            }
            UiDrawData data{};
            if (ui_draw_data(ctx, &data) != UI_OK)
                break;
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glClearColor(.06f, .07f, .09f, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            if (!ui_gl_draw(&render, data, w, h, {0, 0, pw, ph}, &error))
                break;
            if (smoke && frames == 3) {
                success = demo.counter == 1 && !demo.enabled && !strcmp(demo.name, "Проверка UTF-8") &&
                          capture(pw, ph, capture_path, &error) && ui_stats(ctx).allocated_bytes == initial;
                printf("UI smoke: glyphs=%u, vertices=%u, batches=%u, counter=%u, enabled=%d, text=%s, "
                       "memory=%zu\n",
                       atlas.font.glyph_count, data.vertex_count, data.command_count, demo.counter,
                       demo.enabled, demo.name, initial);
                break;
            }
            if (!smoke && capture_path && frames == 0 && !capture(pw, ph, capture_path, &error))
                break;
            window_present(window);
            ++frames;
            if (!smoke) {
                uint64_t elapsed = SDL_GetTicksNS() - started;
                constexpr uint64_t period = 16666667;
                if (elapsed < period)
                    SDL_DelayPrecise(period - elapsed);
            } else if (frames > 4)
                break;
        }
        if (!smoke && !running)
            success = true;
        SDL_StopTextInput(window.handle);
    } while (false);
    if (!success && error.message[0])
        fprintf(stderr, "%s\n", error.message);
    ui_destroy(ctx);
    ui_gl_destroy(&render);
    texture_destroy(&font_texture);
    window_close(&window);
    ui_font_destroy(&atlas);
    return success ? 0 : 1;
}
