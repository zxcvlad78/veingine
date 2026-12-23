#include "content.hpp"
#include "veingine/script/native.hpp"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern "C" {
#include <lauxlib.h>
#include <lua.h>
}

namespace veingine::examples::veinbash {
void content_destroy(Content *c) {
    if (!c)
        return;
    free(const_cast<ResourceDef *>(c->resources));
    free(const_cast<ActorDef *>(c->actors));
    free(const_cast<BuildingDef *>(c->buildings));
    free(const_cast<StartSite *>(c->starts));
    free(const_cast<MapObject *>(c->objects));
    free(const_cast<MapPath *>(c->paths));
    free(const_cast<char *>(c->strings));
    free(const_cast<uint16_t *>(c->terrain.costs));
    free(const_cast<float *>(c->terrain.heights));
    free(const_cast<BridgeDef *>(c->terrain.bridges));
    *c = {};
}
namespace {
template <typename T> bool find(const T *defs, uint32_t count, const char *id, uint32_t *index) {
    if (!id || !index || (count && !defs))
        return false;
    uint32_t lo = 0, hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (strcmp(defs[mid].id, id) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo == count || strcmp(defs[lo].id, id))
        return false;
    *index = lo;
    return true;
}
void message(char *error, size_t capacity, const char *text) {
    if (error && capacity)
        snprintf(error, capacity, "%s", text);
}
bool valid_limits(const ContentLimits &l) {
    return l.max_entries && l.max_entries < uint32_t(INT_MAX) && l.max_host_bytes && l.lua_memory_bytes &&
           l.max_source_bytes && l.instruction_budget > 0;
}
struct Parse {
    Content data;
    const ContentLimits *limits;
    const char *source;
    size_t source_size, string_bytes, written;
    uint32_t entries;
    bool copying;
    uint32_t height_count;
    assets::AssetArena *arena;
    assets::AssetStatus allocation_error;
};
void require(lua_State *l, bool condition, const char *reason) {
    if (!condition)
        luaL_error(l, "%s", reason);
}
void field(lua_State *l, int table, const char *key) {
    lua_pushstring(l, key);
    lua_rawget(l, table);
}
bool key_valid(const char *text, size_t n) {
    if (!n)
        return false;
    for (size_t i = 0; i < n; ++i) {
        const char c = text[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
              c == '-' || c == '.' || c == ':'))
            return false;
    }
    return true;
}
bool text_valid(const char *text, size_t n) {
    if (!n)
        return false;
    const auto *p = reinterpret_cast<const uint8_t *>(text);
    for (size_t i = 0; i < n;) {
        const uint8_t first = p[i++];
        uint32_t cp = first, minimum = 0;
        unsigned rest = 0;
        if (first < 0x80) {
        } else if (first >= 0xc2 && first <= 0xdf) {
            cp = first & 0x1f;
            minimum = 0x80;
            rest = 1;
        } else if (first >= 0xe0 && first <= 0xef) {
            cp = first & 0x0f;
            minimum = 0x800;
            rest = 2;
        } else if (first >= 0xf0 && first <= 0xf4) {
            cp = first & 7;
            minimum = 0x10000;
            rest = 3;
        } else
            return false;
        if (rest > n - i)
            return false;
        for (unsigned j = 0; j < rest; ++j) {
            const uint8_t next = p[i++];
            if ((next & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (next & 0x3f);
        }
        if (cp < minimum || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) || cp < 0x20 ||
            (cp >= 0x7f && cp <= 0x9f))
            return false;
    }
    return true;
}
bool path_valid(const char *text, size_t n) {
    if (!text_valid(text, n))
        return false;
    size_t start = 0;
    for (size_t i = 0; i <= n; ++i) {
        if (i < n && (text[i] == '\\' || text[i] == ':'))
            return false;
        if (i == n || text[i] == '/') {
            const size_t count = i - start;
            if (!count || (count == 1 && text[start] == '.') ||
                (count == 2 && text[start] == '.' && text[start + 1] == '.'))
                return false;
            start = i + 1;
        }
    }
    return true;
}
enum struct StringKind { key, label, path };
const char *string_field(lua_State *l, Parse &p, int table, const char *key, StringKind kind, bool retain) {
    field(l, table, key);
    require(l, lua_type(l, -1) == LUA_TSTRING, key);
    size_t size = 0;
    const char *text = lua_tolstring(l, -1, &size);
    const bool valid = kind == StringKind::key    ? key_valid(text, size)
                       : kind == StringKind::path ? path_valid(text, size)
                                                  : text_valid(text, size);
    require(l, valid, key);
    const char *result = text;
    if (retain) {
        if (!p.copying) {
            require(l, size < p.limits->max_host_bytes - p.string_bytes, "definition string budget exceeded");
            p.string_bytes += size + 1;
        } else {
            require(l, size < p.string_bytes - p.written, "internal string size mismatch");
            char *dst = const_cast<char *>(p.data.strings) + p.written;
            memcpy(dst, text, size + 1);
            result = dst;
            p.written += size + 1;
        }
    }
    lua_pop(l, 1);
    return result;
}
float number_field(lua_State *l, int table, const char *key, bool positive, bool nonnegative = false) {
    field(l, table, key);
    require(l, lua_type(l, -1) == LUA_TNUMBER, key);
    const double n = lua_tonumber(l, -1);
    lua_pop(l, 1);
    require(l, isfinite(n) && n >= -double(FLT_MAX) && n <= double(FLT_MAX), key);
    const float value = float(n);
    require(l, (!positive || value > 0) && (!nonnegative || n >= 0) && (n == 0 || value != 0), key);
    return value;
}
float optional_nonnegative(lua_State *l,int table,const char *name) {
    field(l, table, name);
    const bool absent = lua_isnil(l,-1);
    lua_pop(l,1);
    return absent ? 0 : number_field(l, table, name, false, true);
}
template <size_t N> void keys(lua_State *l, int table, const char *const (&allowed)[N]) {
    require(l, lua_type(l, table) == LUA_TTABLE, "expected definition table");
    lua_pushnil(l);
    while (lua_next(l, table)) {
        require(l, lua_type(l, -2) == LUA_TSTRING, "non-string definition field");
        size_t size = 0;
        const char *key = lua_tolstring(l, -2, &size);
        bool known = false;
        for (const char *name : allowed)
            known |= strlen(name) == size && !memcmp(name, key, size);
        require(l, known, "unknown definition field");
        lua_pop(l, 1);
    }
}
uint32_t array(lua_State *l, Parse &p, int parent, const char *name, uint32_t expected,
               bool optional = false) {
    field(l, parent, name);
    const int table = lua_gettop(l);
    if (optional && lua_isnil(l, table)) {
        require(l, !p.copying || expected == 0, "internal absent array size mismatch");
        return 0; // caller still pops the field
    }
    require(l, lua_type(l, table) == LUA_TTABLE, name);
    const size_t size = lua_objlen(l, table);
    require(l, size < size_t(INT_MAX) && size <= p.limits->max_entries, "definition count exceeded");
    uint32_t n = 0;
    lua_pushnil(l);
    while (lua_next(l, table)) {
        require(l, lua_type(l, -2) == LUA_TNUMBER, "array has non-index field");
        const double key = lua_tonumber(l, -2);
        require(l, key >= 1 && key <= double(size) && floor(key) == key && lua_type(l, -1) == LUA_TTABLE,
                "definitions must be dense arrays of tables");
        lua_pop(l, 1);
        ++n;
    }
    require(l, n == size, "definition array has holes");
    if (p.copying)
        require(l, n == expected, "internal array size mismatch");
    else {
        require(l, n <= p.limits->max_entries - p.entries, "aggregate definition count exceeded");
        p.entries += n;
    }
    return n;
}
template <typename T> int compare(const void *a, const void *b) {
    return strcmp(static_cast<const T *>(a)->id, static_cast<const T *>(b)->id);
}
template <typename T> void sort(lua_State *l, T *data, uint32_t count) {
    if (count < 2)
        return;
    qsort(data, count, sizeof(T), compare<T>);
    for (uint32_t i = 1; i < count; ++i)
        require(l, strcmp(data[i - 1].id, data[i].id) != 0, "duplicate stable definition ID");
}
ResourceDef resource(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"id", "name", "unit_mass"};
    keys(l, t, allowed);
    return {string_field(l, p, t, "id", StringKind::key, true),
            string_field(l, p, t, "name", StringKind::label, true), number_field(l, t, "unit_mass", true)};
}
uint64_t object_integer(lua_State *l,int table,const char *name);
ActorDef actor(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"id", "name", "mesh", "hp", "speed", "radius", "sight", "attack"};
    keys(l, t, allowed);
    ActorDef result{string_field(l, p, t, "id", StringKind::key, true),
            string_field(l, p, t, "name", StringKind::label, true),
            string_field(l, p, t, "mesh", StringKind::path, true),
            number_field(l, t, "hp", true),
            number_field(l, t, "speed", false, true),
            number_field(l, t, "radius", true), optional_nonnegative(l,t,"sight")};
    field(l,t,"attack");
    if(!lua_isnil(l,-1)){
        const int a=lua_gettop(l);
        const char *const fields[]{"damage","reach","period_ns","impact_ns"};
        keys(l,a,fields);
        result.attack_damage=number_field(l,a,"damage",true);
        result.attack_reach=number_field(l,a,"reach",true);
        result.attack_period_ns=object_integer(l,a,"period_ns");
        field(l,a,"impact_ns");const bool custom_impact=!lua_isnil(l,-1);lua_pop(l,1);
        result.attack_impact_ns=custom_impact?object_integer(l,a,"impact_ns"):result.attack_period_ns;
        require(l,result.attack_impact_ns<=result.attack_period_ns,"attack impact after cycle");
    }
    lua_pop(l,1);
    return result;
}
BuildingDef building(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"id", "name", "mesh", "hp", "width", "depth", "foundation_max_height_delta", "sight"};
    keys(l, t, allowed);
    return {string_field(l, p, t, "id", StringKind::key, true),
            string_field(l, p, t, "name", StringKind::label, true),
            string_field(l, p, t, "mesh", StringKind::path, true),
            number_field(l, t, "hp", true),
            number_field(l, t, "width", true),
            number_field(l, t, "depth", true), optional_nonnegative(l,t,"foundation_max_height_delta"), optional_nonnegative(l,t,"sight")};
}
StartSite start(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"id", "building", "x", "z"};
    keys(l, t, allowed);
    StartSite s{};
    s.id = string_field(l, p, t, "id", StringKind::key, true);
    const char *building_id = string_field(l, p, t, "building", StringKind::key, false);
    s.x = number_field(l, t, "x", false);
    s.z = number_field(l, t, "z", false);
    if (p.copying) {
        require(l, find(p.data.buildings, p.data.building_count, building_id, &s.building),
                "start references unknown building");
        const auto &b = p.data.buildings[s.building];
        require(l, terrain_footprint_clear(p.data.terrain, s.x, s.z, b.width, b.depth),
                "start building footprint outside map or blocked terrain");
        require(l, terrain_foundation_clear(p.data.terrain,s.x,s.z,b.width,b.depth,b.foundation_max_height_delta),
                "start building foundation too uneven");
    }
    return s;
}
template <typename T, T (*Read)(lua_State *, Parse &, int)>
void definitions(lua_State *l, Parse &p, int parent, const char *name, T *data, uint32_t &count) {
    count = array(l, p, parent, name, count);
    const int table = lua_gettop(l);
    for (uint32_t i = 0; i < count; ++i) {
        lua_rawgeti(l, table, int(i + 1));
        T def = Read(l, p, lua_gettop(l));
        lua_pop(l, 1);
        if (p.copying)
            data[i] = def;
    }
    lua_pop(l, 1);
    if (p.copying)
        sort(l, data, count);
}
uint32_t dimension(lua_State *l, int table, const char *name) {
    field(l, table, name);
    require(l, lua_type(l, -1) == LUA_TNUMBER, name);
    const double n = lua_tonumber(l, -1);
    lua_pop(l, 1);
    require(l, n >= 1 && n <= UINT32_MAX && floor(n) == n, name);
    return uint32_t(n);
}
void terrain(lua_State *l, Parse &p, int map) {
    auto &def = p.data.terrain;
    def.columns = dimension(l, map, "columns");
    def.rows = dimension(l, map, "rows");
    def.cell_size = number_field(l, map, "cell_size", true);
    uint32_t count = 0;
    require(l,
            terrain_dimensions(def.columns, def.rows, def.cell_size, &count, &p.data.map_width,
                               &p.data.map_depth),
            "invalid terrain extent or cell size");
    require(l, size_t(count) <= p.limits->max_host_bytes / sizeof(uint16_t), "terrain byte budget exceeded");
    field(l, map, "costs");
    const int table = lua_gettop(l);
    require(l, lua_type(l, table) == LUA_TTABLE && lua_objlen(l, table) == count,
            "terrain costs must be a dense row-major array matching dimensions");
    uint32_t seen = 0;
    lua_pushnil(l);
    while (lua_next(l, table)) {
        require(l, lua_type(l, -2) == LUA_TNUMBER && lua_type(l, -1) == LUA_TNUMBER,
                "terrain indices and costs must be numbers");
        const double index = lua_tonumber(l, -2), cost = lua_tonumber(l, -1);
        require(l,
                index >= 1 && index <= count && floor(index) == index && cost >= 0 && cost <= UINT16_MAX &&
                    floor(cost) == cost,
                "invalid terrain index or movement cost");
        if (p.copying)
            const_cast<uint16_t *>(def.costs)[uint32_t(index) - 1] = uint16_t(cost);
        ++seen;
        lua_pop(l, 1);
    }
    require(l, seen == count, "terrain costs contain holes");
    lua_pop(l, 1);
    field(l,map,"heights");
    if (lua_isnil(l,-1)) {
        lua_pop(l,1);
        field(l,map,"max_gradient");
        require(l,lua_isnil(l,-1),"max_gradient requires heights");
        lua_pop(l,1);
        return;
    }
    const int height_table=lua_gettop(l);
    uint32_t vertices{};
    require(l,terrain_vertex_count(def,&vertices) && size_t(vertices)<=p.limits->max_host_bytes/sizeof(float) &&
            lua_istable(l,height_table) && lua_objlen(l,height_table)==vertices,
            "terrain heights must match (columns+1)*(rows+1)");
    def.max_gradient = number_field(l,map,"max_gradient",true);
    require(l,!p.copying || p.height_count==vertices,"terrain vertex count changed");
    p.height_count=vertices;
    seen=0;
    lua_pushnil(l);
    while(lua_next(l,height_table)) {
        require(l,lua_type(l,-2)==LUA_TNUMBER && lua_type(l,-1)==LUA_TNUMBER,"height indices/values must be numbers");
        const double index=lua_tonumber(l,-2),value=lua_tonumber(l,-1);
        require(l,index>=1 && index<=vertices && floor(index)==index && isfinite(value) &&
                fabs(value)<=FLT_MAX,"invalid terrain height");
        const float h=float(value);
        require(l,value==0 || h!=0,"height underflow");
        if(p.copying) const_cast<float *>(def.heights)[uint32_t(index)-1]=h;
        ++seen;
        lua_pop(l,1);
    }
    require(l,seen==vertices,"terrain heights contain holes");
    lua_pop(l,1);
}
uint32_t grid_index(lua_State *l,int table,const char *name,uint32_t maximum) {
    field(l,table,name);
    require(l,lua_type(l,-1)==LUA_TNUMBER,name);
    const double n=lua_tonumber(l,-1);
    lua_pop(l,1);
    require(l,n>=0&&n<=maximum&&floor(n)==n,name);
    return uint32_t(n);
}
void map_surfaces(lua_State *l,Parse &p,int map) {
    auto &def=p.data.terrain;
    field(l,map,"water_level");
    def.water_enabled=!lua_isnil(l,-1);
    lua_pop(l,1);
    def.water_level=def.water_enabled?number_field(l,map,"water_level",false):0;
    def.bridge_count=array(l,p,map,"bridges",def.bridge_count,true);
    const int list=lua_gettop(l);
    for(uint32_t i=0;i<def.bridge_count;++i) {
        lua_rawgeti(l,list,int(i+1));
        const int t=lua_gettop(l);
        const char *const allowed[]{"x0","z0","x1","z1","height","cost","along_x"};
        keys(l,t,allowed);
        BridgeDef b{};
        b.x0=grid_index(l,t,"x0",def.columns);b.x1=grid_index(l,t,"x1",def.columns);
        b.z0=grid_index(l,t,"z0",def.rows);b.z1=grid_index(l,t,"z1",def.rows);
        b.height=number_field(l,t,"height",false);
        const uint32_t cost=dimension(l,t,"cost");
        require(l,cost<=UINT16_MAX&&b.x0<b.x1&&b.z0<b.z1,"invalid bridge rectangle or cost");
        b.cost=uint16_t(cost);
        field(l,t,"along_x");
        require(l,lua_type(l,-1)==LUA_TBOOLEAN,"bridge along_x must be boolean");
        b.along_x=lua_toboolean(l,-1)!=0;
        lua_pop(l,1);
        if(p.copying)const_cast<BridgeDef *>(def.bridges)[i]=b;
        lua_pop(l,1);
    }
    lua_pop(l,1);
    if(p.copying)
        require(l,terrain_apply_surface_costs(def,const_cast<uint16_t *>(def.costs)),
                "invalid water/bridge surface, overlap, obstruction, elevation or inaccessible approach");
}
uint64_t object_integer(lua_State *l,int table,const char *name){
    field(l,table,name);
    require(l,lua_type(l,-1)==LUA_TNUMBER,name);
    const double n=lua_tonumber(l,-1);
    lua_pop(l,1);
    // LuaJIT numbers represent integer quantities exactly only through 2^53.
    require(l,n>0&&n<=9007199254740991.&&floor(n)==n,name);
    return uint64_t(n);
}
void map_objects(lua_State *l, Parse &p, int map) {
    auto &data = p.data;
    data.object_count = array(l, p, map, "objects", data.object_count, true);
    const int list = lua_gettop(l);
    const double half_w = double(data.terrain.columns) * data.terrain.cell_size / 2;
    const double half_d = double(data.terrain.rows) * data.terrain.cell_size / 2;
    for (uint32_t i = 0; i < data.object_count; ++i) {
        lua_rawgeti(l, list, int(i + 1));
        const int t = lua_gettop(l);
        const char *const allowed[]{"mesh", "x", "z", "yaw", "scale", "width", "depth", "harvest"};
        keys(l, t, allowed);
        MapObject object{string_field(l, p, t, "mesh", StringKind::path, true),
                               number_field(l, t, "x", false),
                               number_field(l, t, "z", false),
                               number_field(l, t, "yaw", false),
                               number_field(l, t, "scale", true),
                               number_field(l, t, "width", false, true),
                               number_field(l, t, "depth", false, true)};
        field(l,t,"harvest");
        if(!lua_isnil(l,-1)){
            const int h=lua_gettop(l);
            const char *const fields[]{"resource","required_tool","quantity","work_ns","interact_range"};
            keys(l,h,fields);
            object.resource=string_field(l,p,h,"resource",StringKind::key,true);
            field(l,h,"required_tool");const bool tool= !lua_isnil(l,-1);lua_pop(l,1);
            if(tool)object.required_tool=string_field(l,p,h,"required_tool",StringKind::key,true);
            object.quantity=object_integer(l,h,"quantity");
            object.work_ns=object_integer(l,h,"work_ns");
            object.interact_range=number_field(l,h,"interact_range",true);
        }
        lua_pop(l,1);
        const double left = double(object.x) - double(object.width) / 2;
        const double right = double(object.x) + double(object.width) / 2;
        const double bottom = double(object.z) - double(object.depth) / 2;
        const double top = double(object.z) + double(object.depth) / 2;
        require(l, object.x >= -half_w && object.x < half_w &&
                       object.z >= -half_d && object.z < half_d &&
                       ((object.width == 0 && object.depth == 0) ||
                        (object.width > 0 && object.depth > 0 && left < right && bottom < top &&
                         left >= -half_w && right <= half_w && bottom >= -half_d && top <= half_d)),
                "invalid static object footprint or position");
        if (p.copying)
            const_cast<MapObject *>(data.objects)[i] = object;
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
}
void map_paths(lua_State *l, Parse &p, int map) {
    auto &data = p.data;
    data.path_count = array(l, p, map, "paths", data.path_count, true);
    const int list = lua_gettop(l);
    const double half_w = double(data.terrain.columns) * data.terrain.cell_size / 2;
    const double half_d = double(data.terrain.rows) * data.terrain.cell_size / 2;
    for (uint32_t i = 0; i < data.path_count; ++i) {
        lua_rawgeti(l, list, int(i + 1));
        const int t = lua_gettop(l);
        const char *const allowed[]{"x0", "z0", "x1", "z1", "width", "cost"};
        keys(l, t, allowed);
        MapPath path{number_field(l, t, "x0", false), number_field(l, t, "z0", false),
                     number_field(l, t, "x1", false), number_field(l, t, "z1", false),
                     number_field(l, t, "width", true), 0};
        const uint32_t cost = dimension(l, t, "cost");
        require(l, cost <= UINT16_MAX && (path.x0 != path.x1 || path.z0 != path.z1) &&
                       path.x0 >= -half_w && path.x0 < half_w && path.x1 >= -half_w && path.x1 < half_w &&
                       path.z0 >= -half_d && path.z0 < half_d && path.z1 >= -half_d && path.z1 < half_d,
                "invalid path segment or cost");
        path.cost = uint16_t(cost);
        if (p.copying)
            const_cast<MapPath *>(data.paths)[i] = path;
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
}
void parse_tables(lua_State *l, Parse &p, int root) {
    const char *const allowed[]{"version", "resources", "actors", "buildings", "map"};
    keys(l, root, allowed);
    field(l, root, "version");
    require(l, lua_type(l, -1) == LUA_TNUMBER && lua_tonumber(l, -1) == 2, "unsupported content version");
    lua_pop(l, 1);
    definitions<ResourceDef, resource>(l, p, root, "resources", const_cast<ResourceDef *>(p.data.resources),
                                       p.data.resource_count);
    definitions<ActorDef, actor>(l, p, root, "actors", const_cast<ActorDef *>(p.data.actors),
                                 p.data.actor_count);
    definitions<BuildingDef, building>(l, p, root, "buildings", const_cast<BuildingDef *>(p.data.buildings),
                                       p.data.building_count);
    field(l, root, "map");
    const int map = lua_gettop(l);
    const char *const map_keys[]{"columns", "rows", "cell_size", "costs", "starts", "heights", "max_gradient", "objects", "paths", "water_level", "bridges"};
    keys(l, map, map_keys);
    terrain(l, p, map);
    map_surfaces(l,p,map);
    map_objects(l, p, map);
    map_paths(l, p, map);
    definitions<StartSite, start>(l, p, map, "starts", const_cast<StartSite *>(p.data.starts),
                                  p.data.start_count);
    require(l, p.data.start_count > 0, "map must define at least one start site");
    lua_pop(l, 1);
}
template <typename T> void account(lua_State *l, Parse &p, uint32_t count) {
    require(l, size_t(count) <= (p.limits->max_host_bytes - p.data.allocated_bytes) / sizeof(T),
            "definition storage budget exceeded");
    p.data.allocated_bytes += size_t(count) * sizeof(T);
}
void *allocate_bytes(lua_State *l, Parse &p, size_t size, size_t alignment) {
    if (!size)
        return nullptr;
    void *data = p.arena ? assets::asset_allocate(p.arena, size, alignment) : malloc(size);
    if (!data) {
        p.allocation_error = p.arena ? assets::asset_allocation_status(p.arena) : assets::ASSET_MEMORY;
        luaL_error(l, "definition allocation failed");
    }
    return data;
}
template <typename T> T *allocate(lua_State *l, Parse &p, uint32_t count) {
    return static_cast<T *>(allocate_bytes(l, p, size_t(count) * sizeof(T), alignof(T)));
}
void parse_content(lua_State *l, void *opaque) {
    auto &p = *static_cast<Parse *>(opaque);
    if (luaL_loadbufferx(l, p.source, p.source_size, "veinbash-content", "t") != 0)
        lua_error(l);
    lua_call(l, 0, 1);
    require(l, lua_type(l, -1) == LUA_TTABLE, "content chunk must return a table");
    const int root = lua_gettop(l);
    // Cold first pass validates and measures every array/string; one exact
    // allocation per immutable array and one string pool follow.
    parse_tables(l, p, root);
    p.data.allocated_bytes = p.string_bytes;
    account<ResourceDef>(l, p, p.data.resource_count);
    account<ActorDef>(l, p, p.data.actor_count);
    account<BuildingDef>(l, p, p.data.building_count);
    account<StartSite>(l, p, p.data.start_count);
    account<MapObject>(l, p, p.data.object_count);
    account<MapPath>(l, p, p.data.path_count);
    account<BridgeDef>(l,p,p.data.terrain.bridge_count);
    const uint32_t terrain_count = p.data.terrain.columns * p.data.terrain.rows;
    account<uint16_t>(l, p, terrain_count);
    account<float>(l,p,p.height_count);
    p.data.terrain.heights = allocate<float>(l,p,p.height_count);
    p.data.terrain.bridges = allocate<BridgeDef>(l,p,p.data.terrain.bridge_count);
    p.data.terrain.costs = allocate<uint16_t>(l, p, terrain_count);
    p.data.resources = allocate<ResourceDef>(l, p, p.data.resource_count);
    p.data.actors = allocate<ActorDef>(l, p, p.data.actor_count);
    p.data.buildings = allocate<BuildingDef>(l, p, p.data.building_count);
    p.data.starts = allocate<StartSite>(l, p, p.data.start_count);
    p.data.objects = allocate<MapObject>(l, p, p.data.object_count);
    p.data.paths = allocate<MapPath>(l, p, p.data.path_count);
    p.data.strings = static_cast<char *>(allocate_bytes(l, p, p.string_bytes, alignof(char)));
    p.copying = true;
    parse_tables(l, p, root);
    require(l, p.written == p.string_bytes, "internal string accounting mismatch");
}
script::ScriptStatus run_parse(Parse &p, char *error, size_t capacity) {
    const auto &limits = *p.limits;
    auto *vm = script::script_create(
        {limits.lua_memory_bytes, limits.max_source_bytes, limits.instruction_budget}, error, capacity);
    if (!vm)
        return script::SCRIPT_MEMORY;
    const auto status = script::script_protect(vm, parse_content, &p, error, capacity);
    script::script_destroy(vm);
    return status;
}
assets::AssetError decode_content(const assets::AssetInput &in, assets::AssetArena *arena, void *user,
                                  void **out) {
    const auto *limits = static_cast<const ContentLimits *>(user);
    if (!arena || !out || !limits || !valid_limits(*limits))
        return {assets::ASSET_INVALID, 0};
    const char *suffix = in.path ? strrchr(in.path, '.') : nullptr;
    if (!in.bytes || !in.size || !suffix || strcmp(suffix, ".lua"))
        return {assets::ASSET_DECODE, 0};
    if (in.size > limits->max_source_bytes)
        return {assets::ASSET_LIMIT, 0};
    Parse p{};
    p.source = reinterpret_cast<const char *>(in.bytes);
    p.source_size = in.size;
    p.limits = limits;
    p.arena = arena;
    const auto status = run_parse(p, nullptr, 0);
    if (status != script::SCRIPT_OK) {
        if (p.allocation_error != assets::ASSET_OK)
            return {p.allocation_error, int(status)};
        if (status == script::SCRIPT_MEMORY)
            return {assets::ASSET_MEMORY, int(status)};
        if (status == script::SCRIPT_BUDGET)
            return {assets::ASSET_LIMIT, int(status)};
        return {assets::ASSET_DECODE, int(status)};
    }
    auto *resident = static_cast<Content *>(assets::asset_allocate(arena, sizeof(Content), alignof(Content)));
    if (!resident)
        return {assets::asset_allocation_status(arena), 0};
    *resident = p.data;
    *out = resident;
    return {assets::ASSET_OK, 0};
}
} // namespace

const void *content_asset_type_tag() {
    static uint8_t tag{};
    return &tag;
}
assets::AssetLoader content_asset_loader(const ContentLimits *limits) {
    return {decode_content, nullptr, nullptr, const_cast<ContentLimits *>(limits), content_asset_type_tag()};
}
bool content_find_resource(const Content &c, const char *id, uint32_t *index) {
    return find(c.resources, c.resource_count, id, index);
}
bool content_find_actor(const Content &c, const char *id, uint32_t *index) {
    return find(c.actors, c.actor_count, id, index);
}
bool content_find_building(const Content &c, const char *id, uint32_t *index) {
    return find(c.buildings, c.building_count, id, index);
}
bool content_find_start(const Content &c, const char *id, uint32_t *index) {
    return find(c.starts, c.start_count, id, index);
}
bool content_load(Content *out, const char *source, size_t size, const ContentLimits &limits, char *error,
                  size_t capacity) {
    if (!out || !source || !size || !valid_limits(limits) || size > limits.max_source_bytes) {
        message(error, capacity, "invalid or oversized content source/limits");
        return false;
    }
    Parse p{};
    p.source = source;
    p.source_size = size;
    p.limits = &limits;
    const auto status = run_parse(p, error, capacity);
    if (status != script::SCRIPT_OK) {
        content_destroy(&p.data);
        return false;
    }
    content_destroy(out);
    *out = p.data;
    return true;
}
} // namespace veingine::examples::veinbash
