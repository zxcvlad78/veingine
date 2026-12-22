#include "client_audio.hpp"
#include "hud.hpp"
#include "mods.hpp"
#include "platform.hpp"
#include "renderer.hpp"
#include "simulation.hpp"
#include <math.h>

using namespace rts;
using namespace rts::client;
using glm::vec2;
using glm::vec3;
struct App {
    Scenario scenario;
    CombatRules rules;
    LuaMods mods;
    Simulation world;
    Platform platform;
    Renderer *renderer{};
    Hud *hud{};
    ClientAudio audio{};
    Array<uint32_t> selected;
    Array<double> timings;
};
static void cleanup(App &app) {
    audio_dispose(app.audio);
    destroy_hud(app.hud);
    app.hud = nullptr;
    destroy_renderer(app.renderer);
    app.renderer = nullptr;
    if (app.platform.handle)
        destroy_platform(app.platform);
    free_simulation(app.world);
    free_mods(app.mods);
    free_scenario(app.scenario);
    free_rules(app.rules);
    release(app.selected);
    release(app.timings);
}
static void push_mouse(Uint32 type, Uint8 button, vec2 p) {
    SDL_Event event{};
    event.type = type;
    event.button.button = button;
    event.button.x = p.x;
    event.button.y = p.y;
    if (!SDL_PushEvent(&event))
        fail("%s", SDL_GetError());
}
static const Unit *find_unit(const Simulation &world, uint32_t id) {
    for (const auto &u : sim_units(world))
        if (u.id == id)
            return &u;
    return nullptr;
}
static SDL_Keymod modifier(const char *name) {
    if (same(name, "Shift"))
        return SDL_KMOD_SHIFT;
    if (same(name, "Ctrl"))
        return SDL_KMOD_CTRL;
    if (same(name, "Alt"))
        return SDL_KMOD_ALT;
    if (same(name, "Gui"))
        return SDL_KMOD_GUI;
    fail("unknown control modifier: %s", name);
}
static int compare_double(const void *a, const void *b) {
    double x = *static_cast<const double *>(a), y = *static_cast<const double *>(b);
    return (x > y) - (x < y);
}
static void load_content(App &a, const char *root, const ClientConfig &cfg,
                         const Array<const char *> &scripts) {
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/maps/%s.rts", root, cfg.map);
    if (n < 0 || static_cast<size_t>(n) >= sizeof(path))
        fail("asset path too long");
    FILE *f = open_file(path, "r");
    try {
        a.scenario = read_scenario(f);
    } catch (...) {
        fclose(f);
        throw;
    }
    fclose(f);
    n = snprintf(path, sizeof(path), "%s/%s", root, cfg.rules);
    if (n < 0 || static_cast<size_t>(n) >= sizeof(path))
        fail("asset path too long");
    f = open_file(path, "r");
    try {
        a.rules = read_combat_rules(f);
    } catch (...) {
        fclose(f);
        throw;
    }
    fclose(f);
    for (const char *script : scripts)
        load_mod(a.mods, script, a.scenario, a.rules);
    a.world = create_simulation(a.scenario, a.rules);
}
static int run(App &app, const char *root, bool smoke, const char *capture, int benchmark,
               const Array<const char *> &scripts, const ClientConfig &cfg) {
    load_content(app, root, cfg, scripts);
    auto &world = app.world;
    auto &selected = app.selected;
    auto &timings = app.timings;
    app.platform = create_platform(cfg, smoke || benchmark > 0);
    app.renderer = create_renderer(root, cfg.map, sim_grid(world), cfg.visual);
    app.hud = create_hud(root);
    if (!benchmark)
        audio_init(app.audio, root, cfg.audio_profile, smoke);
    HudState hud_state{};
    const auto &grid = sim_grid(world);
    const auto &units = sim_units(world);
    const auto &rules = sim_rules(world);
    float anim_time = 0;
    Camera camera{{grid.width * .5f, 0, grid.height * .5f},
                  clamp_value(grid.height * cfg.camera.start_factor + cfg.camera.start_offset,
                              cfg.camera.min_zoom, cfg.camera.max_zoom),
                  cfg.camera};
    const auto &terrain = cfg.visual.terrain;
    SDL_Scancode bindings[9], skill_bindings[64];
    const SDL_Keymod learn_modifier = modifier(cfg.learn_modifier),
                     select_modifier = modifier(cfg.select_modifier);
    for (size_t i = 0; i < 9; ++i) {
        bindings[i] = SDL_GetScancodeFromName(cfg.keys[i]);
        if (bindings[i] == SDL_SCANCODE_UNKNOWN)
            fail("unknown control key %s", cfg.keys[i]);
    }
    for (size_t i = 0; i < cfg.skill_count; ++i) {
        skill_bindings[i] = SDL_GetScancodeFromName(cfg.skill_keys[i]);
        if (skill_bindings[i] == SDL_SCANCODE_UNKNOWN)
            fail("unknown skill key");
    }

    bool running = true, drag = false;
    vec2 start{}, mouse{};
    SDL_GetMouseState(&mouse.x, &mouse.y);
    float accumulator = 0;
    const float step = world.scenario.tick_ms / 1000.0f;
    Uint64 last = SDL_GetTicksNS();
    int frames = 0, w = 1, h = 1, total_height = 1;
    reserve(timings, static_cast<size_t>(benchmark));
    if (smoke && !units.size)
        fail("smoke requires at least one unit");
    const Unit *smoke_unit = smoke ? find_unit(world, cfg.smoke_unit) : nullptr;
    if (smoke && (!smoke_unit || smoke_unit->owner != cfg.player))
        fail("invalid smoke fixture unit");
    const auto smoke_id = cfg.smoke_unit;
    const Cell destination{cfg.smoke_x, cfg.smoke_z};
    const size_t smoke_skill = smoke ? skill_index(rules, cfg.smoke_skill) : 0;
    if (smoke && smoke_skill >= cfg.skill_count)
        fail("smoke skill has no binding");
    uint32_t smoke_enemy = 0;
    bool smoke_cast = false, smoke_learn = false;
    while (running) {
        const Uint64 now = SDL_GetTicksNS();
        const float elapsed = smoke ? step
                              : benchmark > 0
                                  ? 1.0f / cfg.fps
                                  : min_value(cfg.max_frame_delta, static_cast<float>(now - last) * 1e-9f);
        last = now;
        SDL_GetWindowSize(app.platform.handle, &w, &total_height);
        w = max_value(w, 1);
        total_height = max_value(total_height, 1);
        const auto layout = hud_layout(*app.hud, w, total_height);
        h = layout.world_height;
        auto view = camera_matrix(camera, w, h);
        if (smoke && frames == 0) {
            HudState trial{};
            const size_t page_count = static_cast<size_t>(layout.columns * layout.rows);
            hud_page(trial, layout, page_count * 3, 1);
            const auto card_hit = hud_hit(*app.hud, layout, trial, page_count * 3,
                                          hud_skill_center(layout, page_count, trial.page));
            if (card_hit.kind != HudHitKind::skill || card_hit.skill != page_count)
                fail("HUD paging or hit test failed");
            const auto prev_hit =
                hud_hit(*app.hud, layout, trial, page_count * 3,
                        {layout.prev.x + layout.prev.w * .5f, layout.prev.y + layout.prev.h * .5f});
            if (prev_hit.kind != HudHitKind::previous)
                fail("HUD page button failed");
            if (rules.skills.size > page_count) {
                vec2 button{layout.next.x + layout.next.w * .5f, layout.next.y + layout.next.h * .5f};
                push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, cfg.select_button, button);
                push_mouse(SDL_EVENT_MOUSE_BUTTON_UP, cfg.select_button, button);
            }
            // Drive the minimap through the same actual pointer events used in normal play.
            vec2 map_point{layout.map.x + layout.map.w * .25f, layout.map.y + layout.map.h * .25f};
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, cfg.select_button, map_point);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_UP, cfg.select_button, map_point);
        }
        if (smoke && frames == 1) {
            if (rules.skills.size > static_cast<size_t>(layout.columns * layout.rows)) {
                if (hud_state.page != 1)
                    fail("HUD live page advance failed");
                vec2 button{layout.prev.x + layout.prev.w * .5f, layout.prev.y + layout.prev.h * .5f};
                push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, cfg.select_button, button);
                push_mouse(SDL_EVENT_MOUSE_BUTTON_UP, cfg.select_button, button);
            }
            if (fabsf(camera.center.x - grid.width * .25f) > .02f ||
                fabsf(camera.center.z - grid.height * .25f) > .02f)
                fail("HUD minimap camera failed");
            vec2 map_point{layout.map.x + layout.map.w * .5f, layout.map.y + layout.map.h * .5f};
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, cfg.select_button, map_point);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_UP, cfg.select_button, map_point);
        }
        if (smoke && frames == 2) {
            if (hud_state.page != 0)
                fail("HUD live page rewind failed");
            auto click = project(position(terrain, *smoke_unit, 0) + vec3{0, cfg.pick_height, 0}, view, w, h);
            auto target = project(ground(terrain, destination.x + .5f, destination.z + .5f), view, w, h);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, cfg.select_button, click);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_UP, cfg.select_button, click);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, cfg.order_button, target);
        }
        if (smoke && !smoke_learn && smoke_unit->cell == destination) {
            hud_state.page = smoke_skill / static_cast<size_t>(layout.columns * layout.rows);
            auto center = hud_skill_center(layout, smoke_skill, hud_state.page);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, cfg.select_button, center);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_UP, cfg.select_button, center);
            smoke_learn = true;
        } else if (smoke && smoke_learn && !smoke_cast &&
                   smoke_unit->combat.skills.data[smoke_skill].learned) {
            const Unit *enemy = nullptr;
            for (const auto &u : units)
                if (u.owner != cfg.player && sim_alive(world, u) &&
                    abs(u.cell.x - destination.x) + abs(u.cell.z - destination.z) <=
                        rules.skills.data[smoke_skill].range) {
                    enemy = &u;
                    break;
                }
            if (!enemy)
                fail("smoke requires enemy within skill range");
            smoke_enemy = enemy->id;
            auto target = project(ground(terrain, enemy->cell.x + .5f, enemy->cell.z + .5f), view, w, h);
            auto center = hud_skill_center(layout, smoke_skill, hud_state.page);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, cfg.select_button, center);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_UP, cfg.select_button, center);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, cfg.select_button, target);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_UP, cfg.select_button, target);
            smoke_cast = true;
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == bindings[0]))
                running = false;
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && selected.size) {
                for (size_t index = 0; index < cfg.skill_count && index < rules.skills.size; ++index)
                    if (e.key.scancode == skill_bindings[index]) {
                        if (e.key.mod & learn_modifier)
                            sim_learn(world, cfg.player, selected.data[0], index);
                        else
                            sim_cast(world, cfg.player, selected.data[0], index,
                                     pick(terrain, mouse.x, mouse.y, view, w, h));
                        break;
                    }
            }
            if (e.type == SDL_EVENT_MOUSE_WHEEL) {
                const auto hit = hud_hit(*app.hud, layout, hud_state, rules.skills.size, mouse);
                if (hit.kind == HudHitKind::outside)
                    camera.zoom = clamp_value(camera.zoom - e.wheel.y * cfg.camera.zoom_step,
                                              cfg.camera.min_zoom, cfg.camera.max_zoom);
                else
                    hud_page(hud_state, layout, rules.skills.size, e.wheel.y < 0 ? 1 : -1);
            }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == cfg.select_button) {
                mouse = {e.button.x, e.button.y};
                const auto hit = hud_hit(*app.hud, layout, hud_state, rules.skills.size, mouse);
                if (hit.kind != HudHitKind::outside) {
                    audio_event(app.audio, SoundEvent::panel);
                    drag = false;
                    switch (hit.kind) {
                    case HudHitKind::map:
                        camera.center.x = hit.map_point.x * grid.width;
                        camera.center.z = hit.map_point.y * grid.height;
                        break;
                    case HudHitKind::previous:
                        hud_page(hud_state, layout, rules.skills.size, -1);
                        break;
                    case HudHitKind::next:
                        hud_page(hud_state, layout, rules.skills.size, 1);
                        break;
                    case HudHitKind::skill:
                        if (selected.size) {
                            const auto *u = find_unit(world, selected.data[0]);
                            if (u && sim_alive(world, *u) && u->owner == cfg.player) {
                                if (!u->combat.skills.data[hit.skill].learned)
                                    sim_learn(world, cfg.player, u->id, hit.skill);
                                else if (can_cast(u->combat, rules, hit.skill, world.tick)) {
                                    if (rules.skills.data[hit.skill].target == Target::self)
                                        sim_cast(world, cfg.player, u->id, hit.skill, u->cell);
                                    else
                                        hud_state.armed = hit.skill;
                                }
                            }
                        }
                        break;
                    default:
                        break;
                    }
                    continue;
                }
                if (hud_state.armed != SIZE_MAX) {
                    if (selected.size)
                        audio_event(app.audio, SoundEvent::order);
                    if (selected.size)
                        sim_cast(world, cfg.player, selected.data[0], hud_state.armed,
                                 pick(terrain, mouse.x, mouse.y, view, w, h));
                    hud_state.armed = SIZE_MAX;
                    drag = false;
                    continue;
                }
                drag = true;
                start = mouse;
            }
            if (e.type == SDL_EVENT_MOUSE_MOTION)
                mouse = {e.motion.x, e.motion.y};
            if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == cfg.select_button && drag) {
                mouse = {e.button.x, e.button.y};
                drag = false;
                if (!(SDL_GetModState() & select_modifier))
                    clear(selected);
                hud_state.armed = SIZE_MAX;
                const bool click = glm::length(mouse - start) < cfg.drag_threshold;
                float closest = cfg.click_radius;
                uint32_t candidate = 0;
                for (const auto &u : units)
                    if (u.owner == cfg.player && sim_alive(world, u)) {
                        vec2 p =
                            project(position(terrain, u, accumulator / step) + vec3{0, cfg.pick_height, 0},
                                    view, w, h);
                        if (click) {
                            float d = glm::length(p - mouse);
                            if (d < closest) {
                                closest = d;
                                candidate = u.id;
                            }
                        } else if (p.x >= min_value(start.x, mouse.x) && p.x <= max_value(start.x, mouse.x) &&
                                   p.y >= min_value(start.y, mouse.y) && p.y <= max_value(start.y, mouse.y) &&
                                   !contains(selected, u.id))
                            push(selected, u.id);
                    }
                if (candidate && !contains(selected, candidate))
                    push(selected, candidate);
            }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == cfg.order_button) {
                if (hud_state.armed != SIZE_MAX) {
                    hud_state.armed = SIZE_MAX;
                    continue;
                }
                const auto hit =
                    hud_hit(*app.hud, layout, hud_state, rules.skills.size, {e.button.x, e.button.y});
                if (hit.kind == HudHitKind::outside && selected.size) {
                    audio_event(app.audio, SoundEvent::order);
                    sim_move(world, cfg.player, selected.data, selected.size,
                             pick(terrain, e.button.x, e.button.y, view, w, h));
                }
            }
        }
        const bool *keys = SDL_GetKeyboardState(nullptr);
        float pan = camera.zoom * elapsed * cfg.camera.pan_speed;
        if (keys[bindings[1]] || keys[bindings[2]])
            camera.center.x -= pan;
        if (keys[bindings[3]] || keys[bindings[4]])
            camera.center.x += pan;
        if (keys[bindings[5]] || keys[bindings[6]])
            camera.center.z -= pan;
        if (keys[bindings[7]] || keys[bindings[8]])
            camera.center.z += pan;
        camera.center.x = clamp_value(camera.center.x, 0.0f, static_cast<float>(grid.width));
        camera.center.z = clamp_value(camera.center.z, 0.0f, static_cast<float>(grid.height));
        anim_time += elapsed;
        accumulator += elapsed;
        while (accumulator >= step) {
            mods_before_tick(app.mods, world);
            sim_step(world);
            accumulator -= step;
        }

        int pw = 1, ph = 1;
        SDL_GetWindowSizeInPixels(app.platform.handle, &pw, &ph);
        auto render_start = SDL_GetTicksNS();
        const int world_ph = max_value(1, ph * h / total_height);
        render(*app.renderer, world, camera, {w, h, pw, world_ph, ph - world_ph}, selected,
               {drag, start, mouse}, accumulator / step, anim_time);
        render_hud(*app.hud, layout, hud_state, world, camera, selected, cfg.player, mouse, w, total_height,
                   pw, ph);
        if (benchmark > 0) {
            finish_render();
            if (frames >= cfg.benchmark_warmup)
                push(timings, static_cast<double>(SDL_GetTicksNS() - render_start) / 1e6);
            if (static_cast<int>(timings.size) == benchmark) {
                qsort(timings.data, timings.size, sizeof(double), compare_double);
                printf("Render submit + GPU completion, %dx%d, %zu units, %zu frames: median %.6f ms, p95 "
                       "%.6f ms; %s\n",
                       pw, ph, units.size, timings.size, timings.data[timings.size / 2],
                       timings.data[(timings.size - 1) * 95 / 100], gpu_name());
                running = false;
            }
        }
        if (smoke && (smoke_cast || frames == cfg.smoke_frames)) {
            auto *enemy = find_unit(world, smoke_enemy);
            if (!enemy || enemy->combat.health >= rules.health ||
                !smoke_unit->combat.skills.data[smoke_skill].learned)
                fail("skill SDL test failed");
            if (!contains(selected, smoke_id) || smoke_unit->cell != destination)
                fail("input movement smoke failed");
            for (auto events : app.audio.audible_events)
                if (!events)
                    fail("audio input smoke failed");
            printf("Offline input audio: panel=%u, order=%u nonzero blocks\n",
                   app.audio.audible_events[static_cast<unsigned>(SoundEvent::panel)],
                   app.audio.audible_events[static_cast<unsigned>(SoundEvent::order)]);
            finish_render();
            unsigned char sample[4]{};
            sample_pixel(pw / 2, ph - world_ph + world_ph / 2, sample);
            if (sample[1] < 40)
                fail("graphics smoke failed");
            if (capture) {
                auto pixels = capture_frame(pw, ph);
                try {
                    save_bmp(capture, pixels.data, pw, ph);
                } catch (...) {
                    release(pixels);
                    throw;
                }
                release(pixels);
            }
            printf("Mouse selection, move, HUD learn and cast passed in %d frames; GPU: %s; sample RGB: "
                   "%d,%d,%d\n",
                   frames + 1, gpu_name(), sample[0], sample[1], sample[2]);
            running = false;
        }
        veingine::window_present(app.platform);
        ++frames;
        if (!smoke && benchmark == 0) {
            const auto frame_ns = SDL_GetTicksNS() - now;
            const Uint64 target = 1000000000ull / static_cast<unsigned>(cfg.fps);
            if (frame_ns < target)
                SDL_DelayNS(target - frame_ns);
        }
    }
    return 0;
}
int main(int argc, char **argv) {
    App app{};
    Array<const char *> scripts{};
    int result = 0;
    try {
        bool smoke = false;
        int benchmark = 0;
        const char *root = "assets";
        const char *profile_path = nullptr;
        const char *capture = nullptr;
        for (int i = 1; i < argc; ++i) {
            const char *arg = argv[i];
            if (same(arg, "--smoke"))
                smoke = true;
            else if (same(arg, "--assets") && i + 1 < argc)
                root = argv[++i];
            else if (same(arg, "--profile") && i + 1 < argc)
                profile_path = argv[++i];
            else if (same(arg, "--capture") && i + 1 < argc)
                capture = argv[++i];
            else if (same(arg, "--mod") && i + 1 < argc)
                push(scripts, static_cast<const char *>(argv[++i]));
            else if (same(arg, "--benchmark") && i + 1 < argc)
                benchmark = number(argv[++i], 1, 2000);
            else
                fail("unknown argument: %s", arg);
        }
        if (smoke && benchmark)
            fail("choose smoke or benchmark");
        char default_path[4096];
        int path_size = snprintf(default_path, sizeof(default_path), "%s/client.cfg", root);
        if (path_size < 0 || static_cast<size_t>(path_size) >= sizeof(default_path))
            fail("profile path too long");
        FILE *file = open_file(profile_path ? profile_path : default_path, "r");
        ClientConfig cfg{};
        try {
            cfg = read_client_config(file);
        } catch (...) {
            fclose(file);
            throw;
        }
        fclose(file);
        result = run(app, root, smoke, capture, benchmark, scripts, cfg);
    } catch (const Error &e) {
        fprintf(stderr, "%s\n", e.message);
        result = 1;
    } catch (...) {
        fprintf(stderr, "unexpected failure\n");
        result = 1;
    }
    cleanup(app);
    release(scripts);
    return result;
}
