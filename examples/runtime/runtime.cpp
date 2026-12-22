#include "veingine/assets/mesh.hpp"
#include "veingine/assets/pcm.hpp"
#include "veingine/audio/asset.hpp"
#include "veingine/audio/system.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/device.hpp"
#include "veingine/loop/core.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/renderer2d/system.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/scene/hierarchy.hpp"
#include "veingine/schedule/schedule.hpp"
#include "veingine/script/asset.hpp"
#include "veingine/script/system.hpp"
#include "veingine/session/replication.hpp"
#include "veingine/ui/tree.hpp"
#include "veingine/ui_gl/renderer.hpp"
#include <GL/glew.h>
#include <arpa/inet.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
namespace assets = veingine::assets;
namespace ecs = veingine::ecs;
namespace scene = veingine::scene;
namespace sched = veingine::schedule;
namespace r2 = veingine::renderer2d;
namespace r3 = veingine::renderer3d;
namespace audio = veingine::audio;
namespace script = veingine::script;
namespace net = veingine::net;
namespace session = veingine::session;
namespace ui = veingine::ui;
namespace ug = veingine::ui_gl;
namespace gfx = veingine::graphics;
namespace platform = veingine::platform;
namespace loop = veingine::loop;
constexpr int width = 640, height = 360;
struct Runtime {
    ecs::EcsWorld *world{}, *remote{};
    scene::SceneComponents scene{};
    r2::RenderComponents render2{};
    r3::RenderComponents render3{};
    audio::AudioComponents audio{};
    ui::UiComponents ui{};
    ecs::EcsComponent counter{}, remote_counter{};
    ecs::EcsEntity player{}, camera2{}, camera3{}, sun{}, listener{}, bar{}, replica{};
    scene::Hierarchy *hierarchy{};
    r2::RenderScratch *graphics2{};
    r3::RenderScratch *graphics3{};
    audio::AudioSystem *sound{};
    net::Replicator *sender{}, *receiver{};
    session::NetServer server{};
    session::NetClient client{};
    session::NetPeerId peer{};
    ui::UiTree *tree{};
    ui::UiContext *ui_context{};
    ug::UiGlRenderer ui_gl{};
    r2::SpriteInstanceBatch sprites{};
    assets::AssetServer *assets{};
    assets::AssetTypeId texture_type{}, mesh_type{}, clip_type{}, script_type{};
    assets::AssetHandle mesh{}, sprite_texture{}, clip_asset{}, script_asset{};
    r3::LitProgram program{};
    gfx::RenderTarget target{};
    gfx::Texture white{};
    gfx::RenderError error{};
    uint64_t sequence{};
    uint32_t received{}, draw2{}, draw3{};
    bool audible{}, smoke{};
    audio::AudioMixer *mixer{};
};
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Runtime: %s\n", label);
        exit(1);
    }
}
static void ready(assets::AssetServer *server, assets::AssetHandle h) {
    const auto deadline = SDL_GetTicks() + 2000;
    while (SDL_GetTicks() < deadline) {
        assets::asset_pump(server, 4);
        assets::AssetInfo info{};
        check(assets::asset_info(server, h, &info) == assets::ASSET_OK, "asset info");
        if (!info.pending) {
            check(info.state == assets::ASSET_READY, "asset ready");
            return;
        }
        SDL_Delay(1);
    }
    check(false, "asset timeout");
}
static ecs::EcsEntity spawn(Runtime &d, ecs::EcsComponent id, const void *data, scene::Vec3 p) {
    ecs::EcsEntity e{};
    check(ecs::ecs_spawn(d.world, {&id, 1}, &e) == ecs::ECS_OK &&
              ecs::ecs_set(d.world, e, id, data) == ecs::ECS_OK,
          "entity");
    auto *t = static_cast<scene::Transform *>(ecs::ecs_get(d.world, e, d.scene.local));
    check(t, "required Transform");
    t->translation = p;
    return e;
}
static bool encode(const void *p, uint8_t *wire, size_t n) {
    if (n != 4)
        return false;
    const uint32_t value = htonl(*static_cast<const uint32_t *>(p));
    memcpy(wire, &value, 4);
    return true;
}
static bool decode(const uint8_t *wire, size_t n, void *p) {
    if (n != 4)
        return false;
    uint32_t v{};
    memcpy(&v, wire, 4);
    *static_cast<uint32_t *>(p) = ntohl(v);
    return true;
}
static int native_tick(lua_State *l) {
    auto &d = *static_cast<Runtime *>(script::script_native_context(l));
    uint32_t fields[2]{};
    for (int i = 0; i < 2; ++i) {
        const double value = lua_tonumber(l, i + 1);
        if (lua_type(l, i + 1) != LUA_TNUMBER || !isfinite(value) || value < 0 || value > UINT32_MAX ||
            floor(value) != value)
            return luaL_error(l, "invalid entity handle");
        fields[i] = uint32_t(value);
    }
    ecs::EcsEntity e{fields[0], fields[1]};
    auto *counter = static_cast<uint32_t *>(ecs::ecs_get(d.world, e, d.counter));
    auto *t = static_cast<scene::Transform *>(ecs::ecs_get(d.world, e, d.scene.local));
    if (counter && t) {
        ++*counter;
        t->translation.x = sinf(float(*counter) * .03f) * .7f;
    }
    return 0;
}
static bool update_assets(ecs::EcsWorld *, const sched::SystemFrame &, void *opaque) {
    auto &d = *static_cast<Runtime *>(opaque);
    assets::asset_pump(d.assets, 4); // explicit publication budget on owner thread
    return true;
}
static bool update_scene(ecs::EcsWorld *w, const sched::SystemFrame &, void *opaque) {
    auto &d = *static_cast<Runtime *>(opaque);
    return scene::hierarchy_update(d.hierarchy, w, d.scene) == scene::HIERARCHY_OK;
}
static bool update_audio(ecs::EcsWorld *, const sched::SystemFrame &, void *opaque) {
    auto &d = *static_cast<Runtime *>(opaque);
    if (!audio::audio_system_update(d.sound, d.listener))
        return false;
    float pcm[128]{};
    if (!audio::audio_mix(d.mixer, pcm, 64))
        return false;
    for (float sample : pcm)
        d.audible |= fabsf(sample) > .001f;
    return true;
}
static bool healthy_session_event(const session::NetSessionEvent &event) {
    return event.kind == session::net_session_none || event.kind == session::net_session_connected ||
           event.kind == session::net_session_message;
}
static bool update_network(ecs::EcsWorld *, const sched::SystemFrame &, void *opaque) {
    auto &d = *static_cast<Runtime *>(opaque);
    const auto sent = session::replica_send_server(d.sender, &d.server, d.peer, 2, 1, ++d.sequence);
    if (sent.status != net::net_ok && (d.smoke || sent.status != net::net_backpressure))
        return false;
    // Visible demo never waits for a network reply in the frame. Only deterministic
    // smoke verification waits for its expected snapshot, with a bounded deadline.
    const auto deadline = SDL_GetTicks() + 100;
    do {
        session::NetSessionEvent server_event{}, event{};
        const auto now = SDL_GetTicks();
        if (session::net_server_poll(&d.server, now, &server_event).status != net::net_ok ||
            !healthy_session_event(server_event) ||
            session::net_client_poll(&d.client, now, &event).status != net::net_ok ||
            !healthy_session_event(event))
            return false;
        if (event.kind == session::net_session_message) {
            if (session::replica_receive(d.receiver, event, 2, 1) != net::REPLICA_OK)
                return false;
            const auto *received =
                static_cast<const uint32_t *>(ecs::ecs_get_const(d.remote, d.replica, d.remote_counter));
            if (!received)
                return false;
            d.received = *received;
            auto *node = static_cast<ui::Node *>(ecs::ecs_get(d.world, d.bar, d.ui.node));
            if (!node)
                return false;
            node->width = ui::percent(float(d.received % 100));
            return true;
        }
        if (!d.smoke)
            return true;
        SDL_Delay(1);
    } while (SDL_GetTicks() < deadline);
    return false;
}
static bool render_frame(ecs::EcsWorld *w, const sched::SystemFrame &, void *opaque) {
    auto &d = *static_cast<Runtime *>(opaque);
    gfx::target_bind(&d.target);
    glViewport(0, 0, width, height);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(.035f, .055f, .08f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!r3::render_draw(d.graphics3, w, d.render3, d.camera3, d.sun, d.program, nullptr, &d.error))
        return false;
    d.draw3 = r3::render_stats(d.graphics3).draw_calls;
    if (!r2::render_draw(d.graphics2, w, d.render2, d.camera2, &d.sprites, width, height,
                         {0, 0, width, height}, &d.error))
        return false;
    d.draw2 = r2::render_stats(d.graphics2).draw_calls;
    if (ui::ui_tree_layout(d.tree, w, d.ui, {0, 0, width, height}) != ui::TREE_OK ||
        ui::ui_begin(d.ui_context, {0, 0, width, height}, {}) != ui::UI_OK ||
        ui::ui_tree_draw(d.tree, d.ui_context) != ui::TREE_OK || ui::ui_end(d.ui_context) != ui::UI_OK)
        return false;
    ui::UiDrawData draw{};
    return ui::ui_draw_data(d.ui_context, &draw) == ui::UI_OK &&
           ug::ui_gl_draw(&d.ui_gl, draw, width, height, {0, 0, width, height}, &d.error);
}
int main(int argc, char **argv) {
    Runtime d{};
    d.smoke = argc == 2 && !strcmp(argv[1], "--smoke");
    if (argc > 1 && !d.smoke)
        return 2;
    platform::Window window{};
    platform::WindowError we{};
    check(
        platform::window_open(&window, {"Veingine ECS runtime", width, height, 3, 3, 0, d.smoke, false}, &we),
        we.message);
    d.world = ecs::ecs_create({32, 64, 32});
    d.remote = ecs::ecs_create({8, 8, 8});
    check(d.world && d.remote && scene::scene_register(d.world, &d.scene) == ecs::ECS_OK &&
              r2::render_register(d.world, d.scene, &d.render2) == ecs::ECS_OK &&
              r3::render_register(d.world, d.scene, &d.render3) == ecs::ECS_OK &&
              audio::audio_register_components(d.world, d.scene, &d.audio) == ecs::ECS_OK &&
              ui::ui_register_components(d.world, &d.ui) == ecs::ECS_OK,
          "world components");
    ecs::EcsComponent instance{}, netid{}, remote_id{};
    check(script::script_register_component(d.world, &instance) == ecs::ECS_OK &&
              net::net_register_identity(d.world, &netid) == ecs::ECS_OK &&
              net::net_register_identity(d.remote, &remote_id) == ecs::ECS_OK &&
              ecs::ecs_register(d.world, {4, 4, ecs::ECS_ARCHETYPE}, &d.counter) == ecs::ECS_OK &&
              ecs::ecs_register(d.remote, {4, 4, ecs::ECS_ARCHETYPE}, &d.remote_counter) == ecs::ECS_OK,
          "service types");
    d.hierarchy = scene::hierarchy_create(32);
    d.assets = assets::asset_server_create({nullptr, 16, 8, 8, 1, 128, 1 << 20, 4 << 20, 4096});
    gfx::TextureAssetSettings texture_settings{gfx::TextureFormat::rgba8, gfx::TextureFilter::nearest};
    r3::MeshAssetSettings mesh_settings{gfx::BufferUsage::immutable};
    check(d.assets &&
              assets::asset_register(d.assets, gfx::texture_asset_loader(&texture_settings),
                                     &d.texture_type) == assets::ASSET_OK &&
              assets::asset_register(d.assets, r3::mesh_asset_loader(&mesh_settings), &d.mesh_type) ==
                  assets::ASSET_OK,
          "asset loaders");
    d.graphics2 = r2::render_create(32, d.assets, d.texture_type);
    d.graphics3 = r3::render_create(32, d.assets, d.mesh_type, d.texture_type);
    d.tree = ui::ui_tree_create({16, 4, 20});
    const unsigned char white[]{255, 255, 255, 255};
    check(
        d.hierarchy && d.graphics2 && d.graphics3 && d.tree &&
            gfx::target_create(&d.target, width, height, true, true, gfx::TextureFilter::nearest, &d.error) &&
            gfx::texture_create(&d.white, 1, 1, gfx::TextureFormat::rgba8, gfx::TextureFilter::nearest, white,
                                &d.error) &&
            r2::sprite_instance_batch_create(&d.sprites, &d.error) &&
            r3::lit_program_create(&d.program, &d.error) && ug::ui_gl_create(&d.ui_gl, &d.error),
        "graphics resources");
    const r3::Vertex3D verts[]{{{-.45f, -.45f, 0}, {.15f, .65f, .95f}, {0, 0, 1}},
                               {{.45f, -.45f, 0}, {.15f, .65f, .95f}, {0, 0, 1}},
                               {{0, .55f, 0}, {.15f, .65f, .95f}, {0, 0, 1}}};
    uint8_t mesh_bytes[16 + sizeof(verts)]{};
    uint8_t image[]{1, 0, 0, 0, 1, 0, 0, 0, 255, 255, 255, 255};
    check(assets::mesh_asset_encode(mesh_bytes, sizeof(mesh_bytes), verts, 3, 1, nullptr, 0, false) &&
              assets::asset_request_memory(d.assets, d.mesh_type, "runtime/triangle", 0, mesh_bytes,
                                           sizeof(mesh_bytes), &d.mesh) == assets::ASSET_OK &&
              assets::asset_request_memory(d.assets, d.texture_type, "runtime/sprite", 0, image,
                                           sizeof(image), &d.sprite_texture) == assets::ASSET_OK,
          "GPU assets");
    ready(d.assets, d.mesh);
    ready(d.assets, d.sprite_texture);
    r3::MeshRenderer mesh{};
    mesh.mesh = d.mesh;
    d.player = spawn(d, d.render3.mesh, &mesh, {0, 0, 0});
    spawn(d, d.render3.mesh, &mesh, {1, 0, 0});
    r3::Camera3D c3{1.1f, float(width) / height, .1f, 50};
    d.camera3 = spawn(d, d.render3.camera, &c3, {0, 0, 3});
    r3::DirectionalLight light{{1, 1, 1}, {0, 0, 0}};
    d.sun = spawn(d, d.render3.light, &light, {0, 0, 0});
    r2::Camera2D c2{{0, 0}, 1};
    d.camera2 = spawn(d, d.render2.camera, &c2, {0, 0, 0});
    r2::Sprite2D sprite{};
    sprite.size = {40, 40};
    sprite.texture = d.sprite_texture;
    sprite.tint[0] = .9f;
    sprite.tint[1] = .5f;
    sprite.tint[2] = .15f;
    spawn(d, d.render2.sprite, &sprite, {24, 280, 0});
    d.ui_context = ui::ui_create({4096, 32, 8, d.white.id, ui::UiStyle{}});
    ui::Node root{};
    root.width = ui::px(width);
    root.height = ui::px(24);
    ecs::EcsEntity panel{};
    ui::BackgroundColor bg{{.1f, .14f, .2f, 1}}, accent{{.15f, .8f, .55f, 1}};
    ui::Node bar{};
    bar.width = ui::percent(0);
    bar.height = ui::px(24);
    bar.flex_shrink = 0;
    check(d.ui_context && ui::ui_node_spawn(d.world, d.ui, root, {}, &panel) == ecs::ECS_OK &&
              ecs::ecs_add(d.world, panel, d.ui.background, &bg) == ecs::ECS_OK &&
              ui::ui_node_spawn(d.world, d.ui, bar, {panel, 0}, &d.bar) == ecs::ECS_OK &&
              ecs::ecs_add(d.world, d.bar, d.ui.background, &accent) == ecs::ECS_OK,
          "ECS UI");
    d.mixer = audio::audio_create({48000, 4, 4, 64, 32768, 1});
    check(d.mixer, "mixer");
    float pcm[64];
    for (unsigned i = 0; i < 64; ++i)
        pcm[i] = sinf(float(i) * .1f) * .2f;
    audio::AudioSource source{};
    uint8_t pcm_bytes[12 + sizeof(pcm)]{};
    check(assets::asset_register(d.assets, audio::pcm_asset_loader(d.mixer), &d.clip_type) ==
                  assets::ASSET_OK &&
              assets::pcm_asset_encode(pcm_bytes, sizeof(pcm_bytes), pcm, 64, 1, 48000) &&
              assets::asset_request_memory(d.assets, d.clip_type, "runtime/tone", 0, pcm_bytes,
                                           sizeof(pcm_bytes), &d.clip_asset) == assets::ASSET_OK,
          "audio asset");
    ready(d.assets, d.clip_asset);
    source.clip = d.clip_asset;
    source.requested = true;
    source.loop = true;
    check(ecs::ecs_add(d.world, d.player, d.audio.source, &source) == ecs::ECS_OK, "audio on same entity");
    d.listener = spawn(d, d.audio.listener, nullptr, {0, 0, 0});
    d.sound = audio::audio_system_create(d.world, d.mixer, d.audio, 4, d.assets, d.clip_type);
    check(d.sound, "audio system");
    char error[256]{};
    auto *vm =
        script::script_create({1 << 20, 4096, 10000, 8, script::SCRIPT_RESTRICTED}, error, sizeof(error));
    check(vm, error);
    check(script::script_register(vm, nullptr, "native_tick", native_tick, &d, error, sizeof(error)) ==
              script::SCRIPT_OK,
          error);
    if (d.smoke) {
        const char invalid[] = "native_tick(0/0, 1)";
        const char huge[] = "native_tick(1e100, 1)";
        check(script::script_load(vm, "invalid-handle", invalid, sizeof(invalid) - 1, error, sizeof(error)) ==
                      script::SCRIPT_RUNTIME &&
                  script::script_load(vm, "overflow-handle", huge, sizeof(huge) - 1, error, sizeof(error)) ==
                      script::SCRIPT_RUNTIME,
              "Lua native handle validation");
    }
    const char *code = "return function(i,g,dt) native_tick(i,g) end";
    check(assets::asset_register(d.assets, script::callback_asset_loader(vm), &d.script_type) ==
                  assets::ASSET_OK &&
              assets::asset_request_memory(d.assets, d.script_type, "runtime/tick.lua", 0, code, strlen(code),
                                           &d.script_asset) == assets::ASSET_OK,
          "script asset");
    ready(d.assets, d.script_asset);
    script::ScriptInstance script_instance{d.script_asset, sched::Phase::Fixed, 0, true};
    net::NetworkIdentity stable{1};
    uint32_t counter = 0;
    check(ecs::ecs_add(d.world, d.player, instance, &script_instance) == ecs::ECS_OK &&
              ecs::ecs_add(d.world, d.player, netid, &stable) == ecs::ECS_OK &&
              ecs::ecs_add(d.world, d.player, d.counter, &counter) == ecs::ECS_OK &&
              ecs::ecs_spawn(d.remote, {&remote_id, 1}, &d.replica) == ecs::ECS_OK &&
              ecs::ecs_set(d.remote, d.replica, remote_id, &stable) == ecs::ECS_OK &&
              ecs::ecs_add(d.remote, d.replica, d.remote_counter, &counter) == ecs::ECS_OK,
          "script/network on same local entity");
    auto *scripts = script::script_system_create(d.world, instance, vm, 8, d.assets, d.script_type);
    check(scripts, "script system");
    const net::Field a{1, d.counter, 4, encode, decode}, b{1, d.remote_counter, 4, encode, decode};
    d.sender = net::replica_create(d.world, netid, &a, 1, {8, 8, 256, 256});
    d.receiver = net::replica_create(d.remote, remote_id, &b, 1, {8, 8, 256, 256});
    net::NetAddress address{};
    session::NetSessionConfig cfg{{256, 512}, 1, 2000, 1000};
    check(d.sender && d.receiver && net::net_address(&address, "127.0.0.1", 0).status == net::net_ok &&
              session::net_server_open(&d.server, &address, 4, 1, cfg).status == net::net_ok &&
              net::net_local_address(d.server.listener, &address).status == net::net_ok &&
              session::net_client_open(&d.client, &address, cfg, SDL_GetTicks()).status == net::net_ok,
          "localhost session");
    bool connected = false;
    const auto deadline = SDL_GetTicks() + 3000;
    while (SDL_GetTicks() < deadline && (!d.peer.generation || !connected)) {
        session::NetSessionEvent e{};
        check(session::net_server_poll(&d.server, SDL_GetTicks(), &e).status == net::net_ok &&
                  healthy_session_event(e),
              "server handshake");
        if (e.kind == session::net_session_connected)
            d.peer = e.peer;
        check(session::net_client_poll(&d.client, SDL_GetTicks(), &e).status == net::net_ok &&
                  healthy_session_event(e),
              "client handshake");
        connected |= e.kind == session::net_session_connected;
        SDL_Delay(1);
    }
    check(connected && d.peer.generation, "connected");
    auto *schedule = sched::schedule_create(d.world, nullptr, {6, 0, 4});
    sched::SystemId ids[6]{};
    check(schedule &&
              sched::schedule_add(
                  schedule,
                  {sched::Phase::Fixed, script::script_system_callback, scripts, nullptr, 0, false, 0},
                  &ids[0]) == sched::SCHEDULE_OK &&
              sched::schedule_add(schedule, {sched::Phase::Update, update_assets, &d, nullptr, 0, false, 0},
                                  &ids[5]) == sched::SCHEDULE_OK &&
              sched::schedule_add(schedule, {sched::Phase::Update, update_scene, &d, nullptr, 0, false, 0},
                                  &ids[1]) == sched::SCHEDULE_OK &&
              sched::schedule_add(schedule, {sched::Phase::Update, update_audio, &d, nullptr, 0, false, 0},
                                  &ids[2]) == sched::SCHEDULE_OK &&
              sched::schedule_add(schedule, {sched::Phase::Update, update_network, &d, nullptr, 0, false, 0},
                                  &ids[3]) == sched::SCHEDULE_OK &&
              sched::schedule_add(schedule, {sched::Phase::Render, render_frame, &d, nullptr, 0, false, 0},
                                  &ids[4]) == sched::SCHEDULE_OK &&
              sched::schedule_before(schedule, ids[5], ids[1]) == sched::SCHEDULE_OK &&
              sched::schedule_before(schedule, ids[1], ids[2]) == sched::SCHEDULE_OK &&
              sched::schedule_compile(schedule) == sched::SCHEDULE_OK,
          "schedule");
    loop::LoopState state{};
    constexpr uint64_t step = 16666667;
    const uint64_t initial_ns = d.smoke ? 0 : SDL_GetTicksNS();
    check(loop::loop_init(&state, {step, step * 4, 4, 0}, initial_ns) == loop::LOOP_OK, "loop");
    bool running = true;
    for (uint32_t frame = 0; running && (!d.smoke || frame < 6); ++frame) {
        SDL_Event e{};
        while (SDL_PollEvent(&e))
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                running = false;
        if (!running)
            break;
        const uint64_t now = d.smoke ? uint64_t(frame + 1) * step : SDL_GetTicksNS();
        check(loop::loop_frame(&state, now, sched::schedule_callbacks(schedule)) == loop::LOOP_OK,
              d.error.message[0] ? d.error.message : script::script_system_error(scripts));
        if (!d.smoke) {
            int logical_width{}, logical_height{}, pixel_width{}, pixel_height{};
            check(
                platform::window_sizes(window, &logical_width, &logical_height, &pixel_width, &pixel_height),
                "window dimensions");
            if (pixel_width > 0 && pixel_height > 0) {
                glBindFramebuffer(GL_READ_FRAMEBUFFER, d.target.framebuffer);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                glBlitFramebuffer(0, 0, width, height, 0, 0, pixel_width, pixel_height, GL_COLOR_BUFFER_BIT,
                                  GL_NEAREST);
                check(platform::window_present(window, &we), we.message);
            }
            const uint64_t spent = SDL_GetTicksNS() - now;
            if (spent < step)
                SDL_DelayNS(step - spent);
        }
    }
    if (d.smoke) {
        gfx::target_bind(&d.target);
        unsigned char pixel[4]{};
        check(d.received == 6 && d.draw3 == 1 && d.draw2 == 1 && d.audible &&
                  audio::audio_system_stats(d.sound).playing == 1 &&
                  gfx::read_rgba({5, height - 5, 1, 1}, pixel, 4, &d.error) && pixel[1] > 150,
              "Lua → ECS transform/render + audio + replication → UI pixel");
        printf("Runtime: %u replicated ticks, 3D draws=%u 2D draws=%u, audio PCM=%s, UI=%u commands\n",
               d.received, d.draw3, d.draw2, d.audible ? "yes" : "no", ui::ui_stats(d.ui_context).commands);
    }
    sched::schedule_destroy(schedule);
    script::script_system_destroy(scripts);

    audio::audio_system_destroy(d.sound);

    net::replica_destroy(d.receiver);
    net::replica_destroy(d.sender);
    session::net_client_close(&d.client);
    session::net_server_close(&d.server);
    ui::ui_destroy(d.ui_context);
    ui::ui_tree_destroy(d.tree);
    ug::ui_gl_destroy(&d.ui_gl);
    r2::render_destroy(d.graphics2);
    r3::render_destroy(d.graphics3);
    scene::hierarchy_destroy(d.hierarchy);
    ecs::ecs_destroy(d.remote);
    ecs::ecs_destroy(d.world);
    r3::lit_program_destroy(&d.program);
    assets::asset_release(d.assets, d.script_asset);
    assets::asset_release(d.assets, d.clip_asset);
    assets::asset_release(d.assets, d.mesh);
    assets::asset_release(d.assets, d.sprite_texture);
    assets::asset_server_destroy(d.assets);
    script::script_destroy(vm);
    audio::audio_destroy(d.mixer);
    r2::sprite_instance_batch_destroy(&d.sprites);
    gfx::texture_destroy(&d.white);
    gfx::target_destroy(&d.target);
    platform::window_close(&window);
}
