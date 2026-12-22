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
    Array<uint32_t> selected;
    Array<double> timings;
};
static void cleanup(App &app) {
    destroy_renderer(app.renderer);
    app.renderer = nullptr;
    if (app.platform.window)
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
static int compare_double(const void *a, const void *b) {
    double x = *static_cast<const double *>(a), y = *static_cast<const double *>(b);
    return (x > y) - (x < y);
}
static void title(SDL_Window *window, const Simulation &world, const Array<uint32_t> &selected,
                  char *previous, size_t capacity) {
    if (!selected.size)
        return;
    const Unit *u = find_unit(world, selected.data[0]);
    if (!u)
        return;
    const auto &c = u->combat;
    char text[1024];
    int n = snprintf(text, sizeof(text), "RTS | HP %d | Mana %d | Points %d | ", c.health, c.mana, c.points);
    if (n < 0 || static_cast<size_t>(n) >= sizeof(text))
        return;
    for (size_t i = 0; i < c.skills.size && i < 9; ++i) {
        int count = snprintf(text + n, sizeof(text) - n, "%zu:%s%s ", i + 1,
                             sim_rules(world).skills.data[i].id, c.skills.data[i].learned ? "*" : "");
        if (count < 0 || static_cast<size_t>(count) >= sizeof(text) - n)
            break;
        n += count;
    }
    if (!same(text, previous)) {
        SDL_SetWindowTitle(window, text);
        copy_string(previous, capacity, text);
    }
}
static void load_content(App &a, const char *root, const Array<const char *> &scripts) {
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/maps/diagnostic.rts", root);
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
    n = snprintf(path, sizeof(path), "%s/rules/combat.rts", root);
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
               const Array<const char *> &scripts) {
    load_content(app, root, scripts);
    auto &world = app.world;
    auto &selected = app.selected;
    auto &timings = app.timings;
    app.platform = create_platform(smoke || benchmark > 0);
    app.renderer = create_renderer(root, "diagnostic", sim_grid(world));
    const auto &grid = sim_grid(world);
    const auto &units = sim_units(world);
    const auto &rules = sim_rules(world);
    float anim_time = 0;
    Camera camera{{grid.width * .5f, 0, grid.height * .5f}, grid.height * .5f + .8f};
    char previous_title[1024]{};
    bool running = true, drag = false;
    vec2 start{}, mouse{};
    SDL_GetMouseState(&mouse.x, &mouse.y);
    float accumulator = 0;
    const float step = world.scenario.tick_ms / 1000.0f;
    Uint64 last = SDL_GetTicksNS();
    int frames = 0, w = 1, h = 1;
    reserve(timings, static_cast<size_t>(benchmark));
    if (smoke && !units.size)
        fail("smoke requires at least one unit");
    const auto smoke_id = smoke ? units.data[0].id : 0u;
    const Cell destination{grid.width - 2, grid.height - 2};
    uint32_t smoke_enemy = 0;
    bool smoke_cast = false;
    while (running) {
        const Uint64 now = SDL_GetTicksNS();
        const float elapsed = smoke           ? step
                              : benchmark > 0 ? 1.0f / 60.0f
                                              : min_value(.2f, static_cast<float>(now - last) * 1e-9f);
        last = now;
        SDL_GetWindowSize(app.platform.window, &w, &h);
        w = max_value(w, 1);
        h = max_value(h, 1);
        auto view = camera_matrix(camera, w, h);
        if (smoke && frames == 0) {
            auto click = project(position(units.data[0], 0) + vec3{0, .7f, 0}, view, w, h);
            auto target = project(ground(destination.x + .5f, destination.z + .5f), view, w, h);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, click);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT, click);
            push_mouse(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_RIGHT, target);
        }
        if (smoke && !smoke_cast && units.data[0].cell == destination) {
            const Unit *enemy = nullptr;
            for (const auto &u : units)
                if (u.owner != units.data[0].owner && sim_alive(world, u) &&
                    abs(u.cell.x - destination.x) + abs(u.cell.z - destination.z) <=
                        rules.skills.data[0].range) {
                    enemy = &u;
                    break;
                }
            if (!enemy)
                fail("smoke requires enemy within skill range");
            smoke_enemy = enemy->id;
            auto target = project(ground(enemy->cell.x + .5f, enemy->cell.z + .5f), view, w, h);
            SDL_Event motion{};
            motion.type = SDL_EVENT_MOUSE_MOTION;
            motion.motion.x = target.x;
            motion.motion.y = target.y;
            if (!SDL_PushEvent(&motion))
                fail("%s", SDL_GetError());
            SDL_Event key{};
            key.type = SDL_EVENT_KEY_DOWN;
            key.key.scancode = SDL_SCANCODE_1;
            key.key.mod = SDL_KMOD_SHIFT;
            if (!SDL_PushEvent(&key))
                fail("%s", SDL_GetError());
            key.key.mod = SDL_KMOD_NONE;
            if (!SDL_PushEvent(&key))
                fail("%s", SDL_GetError());
            smoke_cast = true;
        }
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT ||
                (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE))
                running = false;
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && selected.size &&
                e.key.scancode >= SDL_SCANCODE_1 && e.key.scancode <= SDL_SCANCODE_9) {
                size_t index = static_cast<size_t>(e.key.scancode - SDL_SCANCODE_1);
                if (index < rules.skills.size) {
                    if (e.key.mod & SDL_KMOD_SHIFT)
                        sim_learn(world, 1, selected.data[0], index);
                    else
                        sim_cast(world, 1, selected.data[0], index, pick(mouse.x, mouse.y, view, w, h));
                }
            }
            if (e.type == SDL_EVENT_MOUSE_WHEEL)
                camera.zoom = clamp_value(camera.zoom - e.wheel.y * .65f, 3.0f, 26.0f);
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
                drag = true;
                start = mouse = {e.button.x, e.button.y};
            }
            if (e.type == SDL_EVENT_MOUSE_MOTION)
                mouse = {e.motion.x, e.motion.y};
            if (e.type == SDL_EVENT_MOUSE_BUTTON_UP && e.button.button == SDL_BUTTON_LEFT && drag) {
                mouse = {e.button.x, e.button.y};
                drag = false;
                if (!(SDL_GetModState() & SDL_KMOD_SHIFT))
                    clear(selected);
                const bool click = glm::length(mouse - start) < 6;
                float closest = 24;
                uint32_t candidate = 0;
                for (const auto &u : units)
                    if (u.owner == 1 && sim_alive(world, u)) {
                        vec2 p = project(position(u, accumulator / step) + vec3{0, .7f, 0}, view, w, h);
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
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_RIGHT)
                sim_move(world, 1, selected.data, selected.size, pick(e.button.x, e.button.y, view, w, h));
        }
        const bool *keys = SDL_GetKeyboardState(nullptr);
        float pan = camera.zoom * elapsed;
        if (keys[SDL_SCANCODE_A] || keys[SDL_SCANCODE_LEFT])
            camera.center.x -= pan;
        if (keys[SDL_SCANCODE_D] || keys[SDL_SCANCODE_RIGHT])
            camera.center.x += pan;
        if (keys[SDL_SCANCODE_W] || keys[SDL_SCANCODE_UP])
            camera.center.z -= pan;
        if (keys[SDL_SCANCODE_S] || keys[SDL_SCANCODE_DOWN])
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
        title(app.platform.window, world, selected, previous_title, sizeof(previous_title));
        int pw = 1, ph = 1;
        SDL_GetWindowSizeInPixels(app.platform.window, &pw, &ph);
        auto render_start = SDL_GetTicksNS();
        render(*app.renderer, world, camera, {w, h, pw, ph}, selected, {drag, start, mouse},
               accumulator / step, anim_time);
        if (benchmark > 0) {
            finish_render();
            if (frames >= 20)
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
        if (smoke && (smoke_cast || frames == 120)) {
            auto *enemy = find_unit(world, smoke_enemy);
            if (!enemy || enemy->combat.health >= rules.health ||
                !units.data[0].combat.skills.data[0].learned)
                fail("skill SDL test failed");
            if (!contains(selected, smoke_id) || units.data[0].cell != destination)
                fail("input movement smoke failed");
            finish_render();
            unsigned char sample[4]{};
            sample_pixel(pw / 2, ph / 2, sample);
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
            printf(
                "Mouse selection, move, learn and cast passed in %d frames; GPU: %s; sample RGB: %d,%d,%d\n",
                frames + 1, gpu_name(), sample[0], sample[1], sample[2]);
            running = false;
        }
        SDL_GL_SwapWindow(app.platform.window);
        ++frames;
        if (!smoke && benchmark == 0) {
            const auto frame_ns = SDL_GetTicksNS() - now;
            constexpr Uint64 target = 1000000000ull / 60;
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
        const char *capture = nullptr;
        for (int i = 1; i < argc; ++i) {
            const char *arg = argv[i];
            if (same(arg, "--smoke"))
                smoke = true;
            else if (same(arg, "--assets") && i + 1 < argc)
                root = argv[++i];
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
        result = run(app, root, smoke, capture, benchmark, scripts);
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
