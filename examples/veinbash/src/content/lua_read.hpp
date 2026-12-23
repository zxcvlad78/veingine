#pragma once
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <string.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

namespace veingine::examples::veinbash::lua_read {
// Primitive validation only. Each loader owns its schema, arena accounting and
// asset-specific error codes. These helpers run inside protected Lua calls.
inline void require(lua_State *l, bool valid, const char *label) {
    if (!valid) luaL_error(l, "%s", label);
}
inline void field(lua_State *l, int table, const char *key) {
    if (table < 0 && table > LUA_REGISTRYINDEX) table = lua_gettop(l) + table + 1;
    lua_pushstring(l, key);
    lua_rawget(l, table);
}
inline double number(lua_State *l, int table, const char *key, double lo = -DBL_MAX, double hi = DBL_MAX) {
    field(l, table, key);
    const double value = lua_tonumber(l, -1);
    require(l, lua_type(l, -1) == LUA_TNUMBER && isfinite(value) && value >= lo && value <= hi, key);
    lua_pop(l, 1);
    return value;
}
inline float real(lua_State *l, int table, const char *key, float lo, float hi) {
    return float(number(l, table, key, lo, hi));
}
inline uint64_t integer(lua_State *l, int table, const char *key, uint64_t lo, uint64_t hi) {
    // Native Lua numbers are binary64; do not cast an inexact UINT64_MAX bound.
    constexpr uint64_t exact_max = UINT64_C(9007199254740991);
    require(l, lo <= hi && hi <= exact_max, key);
    const double value = number(l, table, key, double(lo), double(hi));
    require(l, floor(value) == value, key);
    return uint64_t(value);
}
inline void string_at(lua_State *l, int index, char *out, size_t capacity,
                      const char *label, bool allow_empty = false) {
    require(l, lua_type(l, index) == LUA_TSTRING, label);
    size_t n{};
    const char *value = lua_tolstring(l, index, &n);
    require(l, value && (allow_empty || n) && n < capacity && !memchr(value, 0, n), label);
    memcpy(out, value, n);
    out[n] = 0;
}
inline uint32_t dense_array(lua_State *l, int table, size_t length, int value_type = LUA_TNONE) {
    require(l, lua_istable(l, table) && length <= UINT32_MAX, "invalid array length");
    uint32_t seen = 0;
    lua_pushnil(l);
    while (lua_next(l, table)) {
        const double index = lua_tonumber(l, -2);
        require(l, lua_type(l, -2) == LUA_TNUMBER && index >= 1 && index <= double(length) &&
                    floor(index) == index && (value_type == LUA_TNONE || lua_type(l, -1) == value_type),
                "dense typed array required");
        ++seen;
        lua_pop(l, 1);
    }
    require(l, seen == length, "array holes");
    return seen;
}
template<size_t N> void keys(lua_State *l, int table, const char *const (&allowed)[N]) {
    require(l, lua_istable(l, table), "expected definition table");
    lua_pushnil(l);
    while (lua_next(l, table)) {
        require(l, lua_type(l, -2) == LUA_TSTRING, "expected named field");
        size_t n{};
        const char *name = lua_tolstring(l, -2, &n);
        bool known = false;
        for (const char *key : allowed) known |= strlen(key) == n && !memcmp(key, name, n);
        require(l, known, "unknown definition field");
        lua_pop(l, 1);
    }
}
inline bool key_valid(const char *text, size_t n) {
    if (!text || !n) return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = text[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == ':')) return false;
    }
    return true;
}
// Lua 5.1 indexed array access uses int; arena and VM budgets bound memory.
// This is an API/address-space limit, not a fixed number of game definitions.
template <typename T> constexpr uint32_t max_array_size() {
    return SIZE_MAX / sizeof(T) < size_t(INT_MAX) ? uint32_t(SIZE_MAX / sizeof(T)) : uint32_t(INT_MAX);
}
inline void string(lua_State *l, int t, const char *key, char *dst, size_t cap) {
    field(l, t, key);
    string_at(l, -1, dst, cap, key);
    lua_pop(l, 1);
}
inline uint32_t array(lua_State *l, int t, const char *key, uint32_t max) {
    field(l, t, key);
    require(l, lua_istable(l, -1) && lua_objlen(l, -1) <= max, key);
    const uint32_t size = uint32_t(lua_objlen(l, -1));
    const int index = lua_gettop(l);
    return dense_array(l,index,size);
}
inline void rgb(lua_State *l, int t, const char *key, float out[3],float upper=1) {
    require(l, array(l, t, key, 3) == 3, key);
    for (int i = 0; i < 3; ++i) {
        lua_rawgeti(l, -1, i + 1);
        const double v = lua_tonumber(l, -1);
        require(l, lua_type(l, -1) == LUA_TNUMBER && isfinite(v) && v >= 0 && v <= upper, key);
        out[i] = float(v);
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
}
} // namespace veingine::examples::veinbash::lua_read
