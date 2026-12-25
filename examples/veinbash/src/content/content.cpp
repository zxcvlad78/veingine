#include "content/content.hpp"
#include "content/seeded_map.hpp"
#include "content/map_seed.hpp"
#include "content/lua_read.hpp"
#include "content/text.hpp"
#include "veingine/ecsdb/lua.hpp"
#include "veingine/schema/asset.hpp"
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
    free(const_cast<PrefabDefinition *>(c->prefabs));
    free(const_cast<PrefabComponent *>(c->prefab_components));
    free(const_cast<void *>(c->prefab_values));
    free(const_cast<const PrefabDefinition **>(c->resources));
    free(const_cast<const PrefabDefinition **>(c->actors));
    free(const_cast<const PrefabDefinition **>(c->buildings));
    free(const_cast<StartSite *>(c->starts));
    free(const_cast<MapObject *>(c->objects));
    free(const_cast<MapPath *>(c->paths));
    free(const_cast<char *>(c->strings));
    free(const_cast<uint16_t *>(c->terrain.costs));
    free(const_cast<float *>(c->terrain.heights));
    free(const_cast<BridgeDef *>(c->terrain.bridges));
    free(const_cast<uint8_t *>(c->biome_surface));
    *c = {};
}
namespace {
using lua_read::require;
using lua_read::field;
using lua_read::key_valid;
using lua_read::keys;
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
           l.max_source_bytes && l.instruction_budget > 0 && (!l.storage_grid_profile||l.physical_inventory_profile) &&
           (!l.additional_schema_count||l.additional_schemas)&&(!l.schema_bundle||(!l.additional_schema_count&&!l.additional_schemas))&&(!l.has_seed_override||map_generation_supported(l.generation_version_override));
}
struct Parse {
    Content data;
    const ContentLimits *limits;
    const char *source;
    size_t source_size, string_bytes, written;
    uint32_t entries;
    bool copying;
    uint32_t height_count;
    size_t biome_bytes;
    ecsdb::Database *database;ecsdb::Draft *draft;
    size_t prefab_component_count,prefab_component_written,prefab_value_bytes,prefab_value_written,prefab_value_alignment;
    assets::AssetArena *arena;
    assets::AssetStatus allocation_error;
};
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
    const uint32_t n = lua_read::dense_array(l, table, size, LUA_TTABLE);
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
bool find_catalog(const PrefabDefinition *const *defs,uint32_t count,const char *id,uint32_t *index){
    if(!id||!index||(count&&!defs))return false;
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(defs[mid]->id,id)<0)lo=mid+1;else hi=mid;}
    if(lo==count||strcmp(defs[lo]->id,id))return false;
    *index=lo;return true;
}
void require_component_table(lua_State *l,ecsdb::Draft *draft,const char *context){
    ecsdb::DraftDiagnostic diagnostic{};
    if(ecsdb::draft_read_lua(draft,l,-1,&diagnostic))return;
    char detail[256]{};
    ecsdb::draft_diagnostic_format(diagnostic,detail,sizeof(detail));
    luaL_error(l,"%s: %s",context,detail);
}
void parse_prefabs(lua_State *l,Parse &p,int root){
    auto &data=p.data;
    data.prefab_count=array(l,p,root,"prefabs",data.prefab_count);
    const int list=lua_gettop(l);uint32_t items=0,movers=0,structures=0;
    for(uint32_t i=0;i<data.prefab_count;++i){
        lua_rawgeti(l,list,int(i+1));const int t=lua_gettop(l);
        const char *const allowed[]{"id","components"};keys(l,t,allowed);
        PrefabDefinition prefab{};prefab.id=string_field(l,p,t,"id",StringKind::key,true);
        field(l,t,"components");
        require_component_table(l,p.draft,prefab.id);lua_pop(l,1);
        const auto *health=static_cast<const Health *>(ecsdb::draft_value(p.draft,health_schema.key));
        const auto *motion=static_cast<const Motion *>(ecsdb::draft_value(p.draft,motion_schema.key));
        const auto *appearance=static_cast<const Appearance *>(ecsdb::draft_value(p.draft,appearance_schema.key));
        const bool item=ecsdb::draft_value(p.draft,item_mass_schema.key)!=nullptr;
        const bool structure=ecsdb::draft_value(p.draft,footprint_schema.key)!=nullptr;
        const bool individual=ecsdb::draft_value(p.draft,instance_item_schema.key)!=nullptr;
        if(p.limits->physical_inventory_profile){
            const bool physical=ecsdb::draft_value(p.draft,physical_inventory_schema.key)!=nullptr;
            const auto *lift=static_cast<const BodyLift *>(ecsdb::draft_value(p.draft,body_lift_schema.key));
            const bool capacity=ecsdb::draft_value(p.draft,inventory_capacity_schema.key)!=nullptr;
            require(l,physical==bool(lift)&&(!physical||(!capacity&&!individual&&body_lift_valid(*lift))),"physical root requires separate positive BodyLift and forbids pooled capacity/instance item");
            require(l,!(individual&&capacity)||(!motion&&!structure),"capacity-bearing items cannot be movers or structures");
        }
        if(p.limits->storage_grid_profile){
            const auto *grid=static_cast<const StorageGrid *>(ecsdb::draft_value(p.draft,storage_grid_schema.key));
            const auto *shape=static_cast<const StorageFootprint *>(ecsdb::draft_value(p.draft,storage_footprint_schema.key));
            const bool capacity=ecsdb::draft_value(p.draft,inventory_capacity_schema.key)!=nullptr;
            require(l,!grid||(capacity&&individual&&!motion&&!structure&&item),"storage grid requires an actual capacity-bearing item");
            require(l,!shape||(item&&(!individual||shape->max_stack==1)),"storage footprint requires mass; unique items have stack size one");
        }
        require(l,!ecsdb::draft_value(p.draft,locomotion_profile_schema.key)||motion,"locomotion profile requires Motion");
        require(l,!individual||item,"instance item requires physical mass");
        require(l,!ecsdb::draft_value(p.draft,cargo_visible_schema.key)||item,"visible cargo requires physical mass");
        require(l,!ecsdb::draft_value(p.draft,durability_schema.key)||individual,"durability requires instance item");
        // Catalogs express system capabilities, never exclusive prefab categories.
        require(l,!health||health->hp>0,"authored initial health must be positive");
        require(l,!motion||double(motion->radius)*(appearance?appearance->scale_max:1.f)<FLT_MAX*.5,"scaled body radius overflow");
        items+=item;movers+=motion!=nullptr;structures+=structure;
        const size_t first=p.prefab_component_written;
        for(uint32_t j=0;j<ecsdb::database_count(p.database);++j){
            const void *value=ecsdb::draft_value(p.draft,j);if(!value)continue;
            const auto &schema=*ecsdb::database_binding(p.database,j)->schema;
            ++prefab.component_count;
            size_t &offset=p.copying?p.prefab_value_written:p.prefab_value_bytes;
            const size_t mask=schema.storage.alignment-1;
            require(l,offset<=SIZE_MAX-mask,"prefab alignment overflow");
            offset=(offset+mask)&~mask;
            require(l,offset<=p.limits->max_host_bytes&&schema.storage.size<=p.limits->max_host_bytes-offset,"prefab payload budget");
            if(p.copying){
                require(l,p.prefab_component_written<p.prefab_component_count&&offset<=p.prefab_value_bytes&&schema.storage.size<=p.prefab_value_bytes-offset,"prefab measurement mismatch");
                const void *stored=&schema; // presence-only tag: no allocation or pointer arithmetic
                if(schema.storage.size){
                    auto *dest=static_cast<uint8_t *>(const_cast<void *>(data.prefab_values))+offset;
                    memcpy(dest,value,schema.storage.size);stored=dest;
                }
                const_cast<PrefabComponent *>(data.prefab_components)[p.prefab_component_written++]={&schema,stored};
            }else{
                require(l,p.prefab_component_count<p.limits->max_host_bytes/sizeof(PrefabComponent),"prefab descriptor budget");
                ++p.prefab_component_count;
                if(schema.storage.alignment>p.prefab_value_alignment)p.prefab_value_alignment=schema.storage.alignment;
            }
            offset+=schema.storage.size;
        }
        require(l,prefab.component_count,"empty prefab composition");
        if(p.copying){prefab.components=data.prefab_components+first;const_cast<PrefabDefinition *>(data.prefabs)[i]=prefab;}
        lua_pop(l,1);
    }
    lua_pop(l,1);
    if(!p.copying){data.resource_count=items;data.actor_count=movers;data.building_count=structures;return;}
    require(l,items==data.resource_count&&movers==data.actor_count&&structures==data.building_count,"prefab catalog measurement mismatch");
    sort(l,const_cast<PrefabDefinition *>(data.prefabs),data.prefab_count);
    items=movers=structures=0;
    for(uint32_t i=0;i<data.prefab_count;++i){
        const auto *prefab=data.prefabs+i;
        if(prefab_item_mass(*prefab))const_cast<const PrefabDefinition **>(data.resources)[items++]=prefab;
        if(prefab_motion(*prefab))const_cast<const PrefabDefinition **>(data.actors)[movers++]=prefab;
        if(prefab_footprint(*prefab))const_cast<const PrefabDefinition **>(data.buildings)[structures++]=prefab;
    }
}
uint64_t object_integer(lua_State *l,int table,const char *name);
StartSite start(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"id", "building", "x", "z"};
    keys(l, t, allowed);
    StartSite s{};
    s.id = string_field(l, p, t, "id", StringKind::key, true);
    const char *building_id = string_field(l, p, t, "building", StringKind::key, false);
    s.x = number_field(l, t, "x", false);
    s.z = number_field(l, t, "z", false);
    if (p.copying) {
        require(l, find_catalog(p.data.buildings, p.data.building_count, building_id, &s.building),
                "start references unknown building");
        require(l,!prefab_motion(*p.data.buildings[s.building]),"starting headquarters cannot have Motion");
        const auto &b = *prefab_footprint(*p.data.buildings[s.building]);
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
        const char *const allowed[]{"prefab", "components", "mesh", "x", "z", "yaw", "scale", "width", "depth", "harvest"};
        keys(l, t, allowed);
        MapObject object{};
        object.x=number_field(l,t,"x",false);object.z=number_field(l,t,"z",false);
        object.yaw=number_field(l,t,"yaw",false);object.scale=number_field(l,t,"scale",true);
        field(l,t,"prefab");const bool named=!lua_isnil(l,-1);lua_pop(l,1);
        if(named){
            const char *id=string_field(l,p,t,"prefab",StringKind::key,false);
            const char *const duplicates[]{"mesh","width","depth"};
            for(const char *key:duplicates){field(l,t,key);const bool absent=lua_isnil(l,-1);lua_pop(l,1);
                require(l,absent,"named map placement cannot duplicate prefab mesh/footprint");}
            if(p.copying){
                require(l,content_find_prefab(data,id,&object.prefab),"map placement references unknown prefab");
                require(l,!prefab_motion(*map_object_prefab(data,object)),"static map placement cannot have Motion");
            }
        }else{
            object.mesh=string_field(l,p,t,"mesh",StringKind::path,true);
            object.width=number_field(l,t,"width",false,true);object.depth=number_field(l,t,"depth",false,true);
        }
        // Instance dimensions use the same registered native schema and
        // numeric codec as prefab payloads. Only Footprint replacement is
        // supported here: it must already exist in the shared prefab, and
        // its final physical dimensions are not multiplied by visual scale.
        field(l,t,"components");
        if(!lua_isnil(l,-1)){
            require(l,named&&lua_type(l,-1)==LUA_TTABLE,"map instance components require a named prefab");
            const char *const overrides[]{"footprint"};keys(l,lua_gettop(l),overrides);
            require_component_table(l,p.draft,"map instance components");
            const auto *shape=static_cast<const Footprint *>(ecsdb::draft_value(p.draft,footprint_schema.key));
            require(l,shape&&(!p.copying||prefab_footprint(*map_object_prefab(data,object))),"instance footprint requires shared native Footprint");
            object.width=shape->width;object.depth=shape->depth;object.foundation_max_height_delta=shape->foundation_max_height_delta;
        }
        lua_pop(l,1);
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
        Footprint shape{};
        require(l,map_object_shape(data,object,&shape),"invalid map placement prefab footprint");
        const double left = double(object.x) - double(shape.width) / 2;
        const double right = double(object.x) + double(shape.width) / 2;
        const double bottom = double(object.z) - double(shape.depth) / 2;
        const double top = double(object.z) + double(shape.depth) / 2;
        require(l, object.x >= -half_w && object.x < half_w &&
                       object.z >= -half_d && object.z < half_d &&
                       ((shape.width == 0 && shape.depth == 0) ||
                        (shape.width > 0 && shape.depth > 0 && left < right && bottom < top &&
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
    const char *const allowed[]{"version", "prefabs", "map"};
    keys(l, root, allowed);
    field(l, root, "version");
    require(l, lua_type(l, -1) == LUA_TNUMBER && lua_tonumber(l, -1) == 3, "unsupported content version");
    lua_pop(l, 1);
    parse_prefabs(l,p,root);
    field(l, root, "map");
    const int map = lua_gettop(l);
    const char *const map_keys[]{"columns", "rows", "cell_size", "costs", "starts", "heights", "max_gradient", "objects", "paths", "water_level", "bridges", "generation", "biome_surface", "biome_strength"};
    keys(l, map, map_keys);
    field(l,map,"generation");
    if(!lua_isnil(l,-1)){
        const char *const generation_keys[]{"version","seed","slot_cells","groundcover_first"};
        const int generation=lua_gettop(l);keys(l,generation,generation_keys);
        p.data.generation_version=uint32_t(lua_read::integer(l,generation,"version",map_generation_version,map_generation_biome_version));
        p.data.generation_seed=uint32_t(lua_read::integer(l,generation,"seed",0,UINT32_MAX));
        p.data.generation_slot_cells=uint32_t(lua_read::integer(l,generation,"slot_cells",3,UINT32_MAX));
        if(map_generation_natural(p.data.generation_version))p.data.generation_groundcover_first=uint32_t(lua_read::integer(l,generation,"groundcover_first",0,UINT32_MAX));
    }
    lua_pop(l,1);
    require(l,!p.limits->has_seed_override||(p.data.generation_version==p.limits->generation_version_override&&p.data.generation_seed==p.limits->seed_override),
            "scenario did not honor requested generation seed");
    terrain(l, p, map);
    field(l,map,"biome_surface");
    if(p.data.generation_version==map_generation_biome_version){
        require(l,lua_type(l,-1)==LUA_TSTRING,"invalid biome surface type");
        size_t bytes{};const char *raw=lua_tolstring(l,-1,&bytes);
        const uint64_t expected=uint64_t(p.data.terrain.columns)*p.data.terrain.rows*4;
        require(l,lua_type(l,-1)==LUA_TSTRING&&raw&&expected<=p.limits->max_host_bytes&&bytes==expected&&
                    (!p.copying||bytes==p.biome_bytes),"invalid biome surface extent");
        const auto *pixels=reinterpret_cast<const uint8_t *>(raw);
        for(size_t i=0;i<bytes;i+=4)require(l,unsigned(pixels[i])+pixels[i+1]+pixels[i+2]+pixels[i+3]==255,"invalid biome surface weights");
        if(p.copying)memcpy(const_cast<uint8_t *>(p.data.biome_surface),pixels,bytes);
        p.biome_bytes=bytes;
    }else require(l,lua_isnil(l,-1),"legacy map does not accept biome surface");
    lua_pop(l,1);
    if(p.data.generation_version==map_generation_biome_version)p.data.biome_strength=uint8_t(lua_read::integer(l,map,"biome_strength",1,255));
    else{field(l,map,"biome_strength");require(l,lua_isnil(l,-1),"legacy map does not accept biome strength");lua_pop(l,1);}
    map_surfaces(l,p,map);
    map_objects(l, p, map);
    map_paths(l, p, map);
    definitions<StartSite, start>(l, p, map, "starts", const_cast<StartSite *>(p.data.starts),
                                  p.data.start_count);
    require(l, p.data.start_count > 0, "map must define at least one start site");
    lua_pop(l, 1);
}
template <typename T> void account(lua_State *l, Parse &p, size_t count) {
    require(l, size_t(count) <= (p.limits->max_host_bytes - p.data.allocated_bytes) / sizeof(T),
            "definition storage budget exceeded");
    p.data.allocated_bytes += size_t(count) * sizeof(T);
}
void *allocate_bytes(lua_State *l, Parse &p, size_t size, size_t alignment) {
    if (!size)
        return nullptr;
    void *data=nullptr;
    if(p.arena)data=assets::asset_allocate(p.arena,size,alignment);
    else if(alignment<=alignof(max_align_t))data=malloc(size);
    else if(posix_memalign(&data,alignment,size)!=0)data=nullptr;
    if (!data) {
        p.allocation_error = p.arena ? assets::asset_allocation_status(p.arena) : assets::ASSET_MEMORY;
        luaL_error(l, "definition allocation failed");
    }
    return data;
}
template <typename T> T *allocate(lua_State *l, Parse &p, size_t count) {
    return static_cast<T *>(allocate_bytes(l, p, size_t(count) * sizeof(T), alignof(T)));
}
void parse_content(lua_State *l, void *opaque) {
    auto &p = *static_cast<Parse *>(opaque);
    seeded_map_register(l,p.limits);
    if (luaL_loadbufferx(l, p.source, p.source_size, "veinbash-content", "t") != 0)
        lua_error(l);
    if(p.limits->has_seed_override){lua_pushnumber(l,p.limits->seed_override);lua_pushnumber(l,p.limits->generation_version_override);}
    lua_call(l, p.limits->has_seed_override?2:0, 1);
    require(l, lua_type(l, -1) == LUA_TTABLE, "content chunk must return a table");
    const int root = lua_gettop(l);
    // Cold first pass validates and measures every array/string; one exact
    // allocation per immutable array and one string pool follow.
    parse_tables(l, p, root);
    p.data.allocated_bytes = p.string_bytes;
    account<PrefabDefinition>(l,p,p.data.prefab_count);
    account<PrefabComponent>(l,p,p.prefab_component_count);
    account<uint8_t>(l,p,p.prefab_value_bytes);
    account<const PrefabDefinition *>(l,p,p.data.resource_count);
    account<const PrefabDefinition *>(l,p,p.data.actor_count);
    account<const PrefabDefinition *>(l,p,p.data.building_count);
    account<StartSite>(l, p, p.data.start_count);
    account<MapObject>(l, p, p.data.object_count);
    account<MapPath>(l, p, p.data.path_count);
    account<BridgeDef>(l,p,p.data.terrain.bridge_count);
    const uint32_t terrain_count = p.data.terrain.columns * p.data.terrain.rows;
    account<uint16_t>(l, p, terrain_count);
    account<float>(l,p,p.height_count);
    account<uint8_t>(l,p,p.biome_bytes);
    p.data.biome_surface=allocate<uint8_t>(l,p,p.biome_bytes);
    p.data.terrain.heights = allocate<float>(l,p,p.height_count);
    p.data.terrain.bridges = allocate<BridgeDef>(l,p,p.data.terrain.bridge_count);
    p.data.terrain.costs = allocate<uint16_t>(l, p, terrain_count);
    p.data.prefabs=allocate<PrefabDefinition>(l,p,p.data.prefab_count);
    p.data.prefab_components=allocate<PrefabComponent>(l,p,p.prefab_component_count);
    p.data.prefab_values=allocate_bytes(l,p,p.prefab_value_bytes,p.prefab_value_alignment);
    p.data.resources=allocate<const PrefabDefinition *>(l,p,p.data.resource_count);
    p.data.actors=allocate<const PrefabDefinition *>(l,p,p.data.actor_count);
    p.data.buildings=allocate<const PrefabDefinition *>(l,p,p.data.building_count);
    p.data.starts = allocate<StartSite>(l, p, p.data.start_count);
    p.data.objects = allocate<MapObject>(l, p, p.data.object_count);
    p.data.paths = allocate<MapPath>(l, p, p.data.path_count);
    p.data.strings = static_cast<char *>(allocate_bytes(l, p, p.string_bytes, alignof(char)));
    p.copying = true;
    parse_tables(l, p, root);
    seeded_map_validate(l,p.data,*p.limits);
    require(l,p.written==p.string_bytes&&p.prefab_component_written==p.prefab_component_count&&p.prefab_value_written==p.prefab_value_bytes,"internal content accounting mismatch");
}
script::ScriptStatus run_parse(Parse &p, char *error, size_t capacity) {
    const auto &limits = *p.limits;
    p.data.physical_inventory_profile=limits.physical_inventory_profile;
    p.data.storage_grid_profile=limits.storage_grid_profile;
    uint32_t native_count{};const auto *schemas=prefab_schemas(&native_count,limits.physical_inventory_profile,limits.storage_grid_profile);
    uint32_t additional_count=limits.additional_schema_count;const auto *additional=limits.additional_schemas;
    if(limits.schema_bundle){additional=schema::schema_bundle_data(limits.schema_bundle,&additional_count);p.data.schema_bundle=limits.schema_bundle;}
    if(additional_count>UINT32_MAX-native_count){message(error,capacity,"component registry count overflow");return script::SCRIPT_MEMORY;}
    const uint32_t count=native_count+additional_count;
    if(size_t(count)>SIZE_MAX/sizeof(const schema::Schema *)){message(error,capacity,"component registry allocation overflow");return script::SCRIPT_MEMORY;}
    auto **all=static_cast<const schema::Schema **>(malloc(size_t(count)*sizeof(const schema::Schema *)));
    if(all){
        for(uint32_t i=0;i<count;++i)all[i]=i<native_count?schemas[i]:additional[i-native_count];
        p.database=ecsdb::database_catalog(all,count,limits.max_host_bytes);
        free(all);
    }
    if(p.database)p.draft=ecsdb::draft_create(p.database);
    auto *vm=p.draft?script::script_create({limits.lua_memory_bytes,limits.max_source_bytes,limits.instruction_budget},error,capacity):nullptr;
    if(!vm)message(error,capacity,"component registry/Lua allocation failed");
    const auto status=vm?script::script_protect(vm,parse_content,&p,error,capacity):script::SCRIPT_MEMORY;
    script::script_destroy(vm);ecsdb::draft_destroy(p.draft);ecsdb::database_destroy(p.database);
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
bool content_find_prefab(const Content &c,const char *id,uint32_t *index){return find(c.prefabs,c.prefab_count,id,index);}
bool content_find_resource(const Content &c, const char *id, uint32_t *index) {
    return find_catalog(c.resources, c.resource_count, id, index);
}
bool content_find_actor(const Content &c, const char *id, uint32_t *index) {
    return find_catalog(c.actors, c.actor_count, id, index);
}
bool content_find_building(const Content &c, const char *id, uint32_t *index) {
    return find_catalog(c.buildings, c.building_count, id, index);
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
