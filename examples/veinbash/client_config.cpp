#include "client_config.hpp"
#include "veingine/script/native.hpp"
#include <math.h>
#include <limits.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}
namespace veingine::examples::veinbash {
namespace {
constexpr size_t source_limit = 64 * 1024;
// Lua 5.1 indexed array access uses int; arena and VM budgets bound memory.
// This is an API/address-space limit, not a fixed number of game definitions.
template <typename T> constexpr uint32_t max_array_size() {
    return SIZE_MAX / sizeof(T) < size_t(INT_MAX) ? uint32_t(SIZE_MAX / sizeof(T)) : uint32_t(INT_MAX);
}
struct Parse {
    assets::AssetArena *arena;
    ClientConfig *out;
    bool assigned;
};
void require(lua_State *l, bool ok, const char *label) {
    if (!ok)
        luaL_error(l, "%s", label);
}
float number(lua_State *l, int table, const char *key, float lower, float upper) {
    lua_getfield(l, table, key);
    double value = lua_tonumber(l, -1);
    require(l, lua_type(l, -1) == LUA_TNUMBER && isfinite(value) && value >= lower && value <= upper, key);
    lua_pop(l, 1);
    return float(value);
}
uint32_t integer(lua_State *l, int table, const char *key, uint32_t lo, uint32_t hi) {
    lua_getfield(l, table, key);
    const double value = lua_tonumber(l, -1);
    require(l,
            lua_type(l, -1) == LUA_TNUMBER && isfinite(value) && value >= lo && value <= hi &&
                value == floor(value),
            key);
    lua_pop(l, 1);
    return uint32_t(value);
}
void string_at(lua_State *l, int index, char *dst, size_t cap) {
    require(l, lua_type(l, index) == LUA_TSTRING, "invalid client string");
    size_t n{};
    const char *v = lua_tolstring(l, index, &n);
    require(l, lua_type(l, index) == LUA_TSTRING && v && n && n < cap && !memchr(v, 0, n),
            "invalid client string");
    memcpy(dst, v, n);
    dst[n] = 0;
}
void string(lua_State *l, int t, const char *key, char *dst, size_t cap) {
    lua_getfield(l, t, key);
    string_at(l, -1, dst, cap);
    lua_pop(l, 1);
}
uint32_t array(lua_State *l, int t, const char *key, uint32_t max) {
    lua_getfield(l, t, key);
    require(l, lua_istable(l, -1) && lua_objlen(l, -1) <= max, key);
    const uint32_t size = uint32_t(lua_objlen(l, -1));
    const int index = lua_gettop(l);
    uint32_t seen = 0;
    lua_pushnil(l);
    while (lua_next(l, index)) {
        const double k = lua_tonumber(l, -2);
        require(l, lua_type(l, -2) == LUA_TNUMBER && isfinite(k) && k >= 1 && k <= size && k == floor(k),
                key);
        ++seen;
        lua_pop(l, 1);
    }
    require(l, seen == size, key);
    return size;
}
void rgb(lua_State *l, int t, const char *key, float out[3]) {
    require(l, array(l, t, key, 3) == 3, key);
    for (int i = 0; i < 3; ++i) {
        lua_rawgeti(l, -1, i + 1);
        const double v = lua_tonumber(l, -1);
        require(l, lua_type(l, -1) == LUA_TNUMBER && isfinite(v) && v >= 0 && v <= 1, key);
        out[i] = float(v);
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
}
int parse(lua_State *l) {
    auto &p = *static_cast<Parse *>(script::script_native_context(l));
    require(l, !p.assigned && lua_istable(l, 1), "one client_config table required");
    auto &c = *p.out;
    string(l, 1, "title", c.title, sizeof(c.title));
    string(l, 1, "scenario_title", c.scenario_title, sizeof(c.scenario_title));
    string(l, 1, "font", c.font, sizeof(c.font));
    string(l, 1, "ruin_mesh", c.ruin_mesh, sizeof(c.ruin_mesh));
    c.player_count = array(l, 1, "players", max_array_size<ClientPlayer>());
    require(l, c.player_count > 0, "at least one player required");
    auto *players = static_cast<ClientPlayer *>(assets::asset_allocate(
        p.arena, size_t(c.player_count) * sizeof(ClientPlayer), alignof(ClientPlayer)));
    require(l, players != nullptr, "player budget exceeded");
    uint32_t local_count = 0;
    for (uint32_t i = 0; i < c.player_count; ++i) {
        lua_rawgeti(l, -1, int(i + 1));
        require(l, lua_istable(l, -1), "player table");
        int t = lua_gettop(l);
        auto &player = players[i];
        player = {};
        string(l, t, "id", player.id, sizeof(player.id));
        string(l, t, "start", player.start, sizeof(player.start));
        rgb(l, t, "tint", player.tint);
        lua_getfield(l, t, "controlled");
        require(l, lua_type(l, -1) == LUA_TBOOLEAN, "player controlled flag");
        player.controlled = lua_toboolean(l, -1);
        lua_pop(l, 1);
        if (player.controlled) ++local_count;
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    require(l, local_count == 1, "one locally controlled player required");
    qsort(players, c.player_count, sizeof(ClientPlayer), [](const void *a, const void *b) {
        return strcmp(static_cast<const ClientPlayer *>(a)->id, static_cast<const ClientPlayer *>(b)->id);
    });
    for (uint32_t i = 0; i < c.player_count; ++i) {
        if (i) require(l, strcmp(players[i-1].id, players[i].id) != 0, "duplicate player id");
        if (players[i].controlled) c.local_player = i;
    }
    c.players = players;
    require(l, array(l, 1, "input", 7) == 7, "seven control keys required");
    for (int i = 0; i < 7; ++i) {
        lua_rawgeti(l, -1, i + 1);
        string_at(l, -1, c.input[i], sizeof(c.input[i]));
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
#define N(k, lo, hi) c.k = number(l, 1, #k, lo, hi)
    N(camera_pitch, .45f, 1.5f);
    N(camera_fov, .35f, 1.5f);
    N(min_height, 1, 100);
    N(max_height, c.min_height, 500);
    N(camera_height, c.min_height, c.max_height);
    N(camera_speed, .1f, 100);
    N(zoom_step, .01f, 1);
    N(drag_threshold, 1, 100);
    N(pick_radius, 1, 100);
#undef N
#define I(k, lo, hi) c.k = integer(l, 1, #k, lo, hi)
    I(window_width, 960, 3840);
    I(window_height, 640, 2160);
    I(hud_height, 120, 240);
    I(map_side, 64, c.hud_height - 24);
    I(header_height, 30, 80);
    I(tick_hz, 15, 240);
    I(frame_hz, 20, 240);
    I(max_catchup, 1, 8);
    I(route_count, 1, 64);
    I(flow_budget_mib, 1, 64);
    I(terrain_budget_mib, 1, 64);
    I(workers, 0, 3);
    I(job_grain, 1, 65536);
    I(job_min_items, 1, 1000000);
    I(job_min_cost, 1, 100000000);
    I(estimated_move_cost, 1, 1000000);
#undef I
    require(l, uint64_t(c.route_count) * c.flow_budget_mib <= 256,
            "aggregate route budget exceeds client limit");
    lua_getfield(l, 1, "colors");
    require(l, lua_istable(l, -1), "colors");
    int color = lua_gettop(l);
#define RGB(k) rgb(l, color, #k, c.colors.k)
    RGB(clear);
    RGB(light);
    RGB(ambient);
    RGB(ground);
    RGB(rough);
    RGB(blocked);
    RGB(ui_panel);
    RGB(ui_accent);
    RGB(ui_text);
    RGB(ui_muted);
    RGB(ui_warning);
#undef RGB
    lua_pop(l, 1);
    c.spawn_count = array(l, 1, "spawns", max_array_size<ClientSpawn>());
    require(l, c.spawn_count > 0, "empty initial deployment");
    auto *spawns = static_cast<ClientSpawn *>(
        assets::asset_allocate(p.arena, size_t(c.spawn_count) * sizeof(ClientSpawn), alignof(ClientSpawn)));
    require(l, spawns != nullptr, "spawn budget exceeded");
    uint32_t local = 0;
    for (uint32_t i = 0; i < c.spawn_count; ++i) {
        lua_rawgeti(l, -1, int(i + 1));
        require(l, lua_istable(l, -1), "spawn table");
        int t = lua_gettop(l);
        auto &s = spawns[i];
        s = {};
        string(l, t, "definition", s.definition, sizeof(s.definition));
        char owner[128]{};
        string(l, t, "owner", owner, sizeof(owner));
        uint32_t lo = 0, hi = c.player_count;
        while (lo < hi) {
            const uint32_t mid = lo + (hi - lo) / 2;
            if (strcmp(c.players[mid].id, owner) < 0) lo = mid + 1;
            else hi = mid;
        }
        require(l, lo < c.player_count && !strcmp(c.players[lo].id, owner), "unknown spawn owner");
        s.owner = lo;
        local += s.owner == c.local_player;
        s.x = number(l, t, "x", -1e6f, 1e6f);
        s.z = number(l, t, "z", -1e6f, 1e6f);
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    require(l, local > 0, "no local deployment");
    c.spawns = spawns;
    p.assigned = true;
    return 0;
}
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *, void **out) {
    if (!in.bytes || !in.size || in.size > source_limit)
        return {assets::ASSET_DECODE, 0};
    auto *c = static_cast<ClientConfig *>(
        assets::asset_allocate(arena, sizeof(ClientConfig), alignof(ClientConfig)));
    if (!c)
        return {assets::asset_allocation_status(arena), 0};
    *c = {};
    Parse p{arena, c, false};
    char error[256]{};
    auto *vm = script::script_create({8 * 1024 * 1024, source_limit, 1000000}, error, sizeof(error));
    bool ok = vm &&
              script::script_register(vm, nullptr, "client_config", parse, &p, error, sizeof(error)) ==
                  script::SCRIPT_OK &&
              script::script_load(vm, in.path, reinterpret_cast<const char *>(in.bytes), in.size, error,
                                  sizeof(error)) == script::SCRIPT_OK &&
              p.assigned;
    script::script_destroy(vm);
    if (!ok) {
        fprintf(stderr, "Client config: %s\n", error);
        return {assets::ASSET_DECODE, 0};
    }
    *out = c;
    return {assets::ASSET_OK, 0};
}
} // namespace
assets::AssetLoader client_config_loader() { return {decode, nullptr, nullptr, nullptr}; }
} // namespace veingine::examples::veinbash
