#include "content/economy_content.hpp"
#include "content/lua_read.hpp"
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
namespace {
using lua_read::require;
using lua_read::field;
using lua_read::keys;
using lua_read::number;
struct Parse {
    const ContentLimits *limits;
    const assets::AssetInput *input;
    assets::AssetArena *arena;
    EconomyContent data;
    uint32_t entries;
    assets::AssetStatus error;
};
void *allocate(lua_State *l, Parse &p, size_t count, size_t width, size_t alignment) {
    if (!count)
        return nullptr;
    if (count > (p.limits->max_host_bytes - p.data.allocated_bytes) / width) {
        p.error = assets::ASSET_LIMIT;
        luaL_error(l, "economy host budget");
    }
    const size_t bytes = count * width;
    void *result = assets::asset_allocate(p.arena, bytes, alignment);
    if (!result) {
        p.error = assets::asset_allocation_status(p.arena);
        if (p.error == assets::ASSET_OK)
            p.error = assets::ASSET_INVALID;
        luaL_error(l, "economy arena budget");
    }
    p.data.allocated_bytes += bytes;
    return result;
}
template <typename T> T *allocate(lua_State *l, Parse &p, size_t count) {
    return static_cast<T *>(allocate(l, p, count, sizeof(T), alignof(T)));
}
const char *key_value(lua_State *l, Parse &p) {
    require(l, lua_type(l, -1) == LUA_TSTRING, "expected stable key");
    size_t n{};
    const char *src = lua_tolstring(l, -1, &n);
    require(l, n > 0 && n < SIZE_MAX, "empty/oversized key");
    require(l, lua_read::key_valid(src, n), "invalid stable key");
    auto *dst = allocate<char>(l, p, n + 1);
    memcpy(dst, src, n + 1);
    return dst;
}
const char *key(lua_State *l, Parse &p, int t, const char *name, bool optional = false) {
    field(l, t, name);
    const char *result = optional && lua_isnil(l, -1) ? nullptr : key_value(l, p);
    lua_pop(l, 1);
    return result;
}
uint64_t integer(lua_State *l, int t, const char *name, bool positive) {
    const double n = number(l, t, name);
    require(l, n >= (positive ? 1 : 0) && n <= 9007199254740991.0 && floor(n) == n, name);
    return uint64_t(n);
}
float real(lua_State *l, int t, const char *name, bool positive) {
    const double n = number(l, t, name);
    require(l, n >= -double(FLT_MAX) && n <= FLT_MAX, name);
    const float f = float(n);
    require(l, (!positive || f > 0) && (n == 0 || f != 0), name);
    return f;
}
uint32_t array(lua_State *l, Parse &p, int parent, const char *name, int value_type) {
    field(l, parent, name);
    const int t = lua_gettop(l);
    require(l, lua_type(l, t) == LUA_TTABLE, name);
    const size_t n = lua_objlen(l, t);
    if (n >= size_t(INT_MAX) || n > p.limits->max_entries - p.entries) {
        p.error = assets::ASSET_LIMIT;
        luaL_error(l, "economy entry budget");
    }
    const uint32_t seen = lua_read::dense_array(l, t, n, value_type);
    p.entries += seen;
    return seen;
}
int compare_strings(const void *x, const void *y) {
    return strcmp(*static_cast<const char *const *>(x), *static_cast<const char *const *>(y));
}
template <typename T> void sort_keys(lua_State *l, T *data, uint32_t count) {
    if (count < 2)
        return;
    // Each definition has its stable primary key as its first member.
    qsort(data, count, sizeof(T), compare_strings);
    for (uint32_t i = 1; i < count; ++i)
        require(l, compare_strings(data + i - 1, data + i) != 0, "duplicate economy stable key");
}
template <typename T, T (*Read)(lua_State *, Parse &, int)>
const T *definitions(lua_State *l, Parse &p, int root, const char *name, uint32_t &count) {
    count = array(l, p, root, name, LUA_TTABLE);
    const int t = lua_gettop(l);
    auto *data = allocate<T>(l, p, count);
    for (uint32_t i = 0; i < count; ++i) {
        lua_rawgeti(l, t, int(i + 1));
        data[i] = Read(l, p, lua_gettop(l));
        lua_pop(l, 1);
    }
    lua_pop(l, 1);
    sort_keys(l, data, count);
    return data;
}
double mass(lua_State *l, int t, const char *name) {
    const double n = number(l, t, name);
    require(l, n >= 0, name);
    return n;
}
ToolDef tool(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"resource"};
    keys(l, t, allowed);
    return {key(l, p, t, "resource")};
}
EconomyWorkSupportDef work_support(lua_State *l,Parse &p,int t){
    const char *const fields[]{"resource","slots","output_slot","release_forward_metres","release_lateral_metres","release_yaw","pickup_ns","pickup_recovery_ns"};keys(l,t,fields);
    EconomyWorkSupportDef def{};def.resource=key(l,p,t,"resource");
    def.slot_count=array(l,p,t,"slots",LUA_TSTRING);
    auto **slots=allocate<const char *>(l,p,def.slot_count);
    for(uint32_t i=0;i<def.slot_count;++i){lua_rawgeti(l,-1,int(i+1));slots[i]=key_value(l,p);lua_pop(l,1);}
    lua_pop(l,1);sort_keys(l,slots,def.slot_count);def.slots=slots;
    def.output_slot=key(l,p,t,"output_slot",true);
    field(l,t,"release_forward_metres");const bool release=!lua_isnil(l,-1);lua_pop(l,1);
    field(l,t,"release_lateral_metres");const bool lateral=!lua_isnil(l,-1);lua_pop(l,1);
    field(l,t,"pickup_ns");const bool pickup=!lua_isnil(l,-1);lua_pop(l,1);
    field(l,t,"release_yaw");const bool yaw=!lua_isnil(l,-1);lua_pop(l,1);
    field(l,t,"pickup_recovery_ns");const bool recovery=!lua_isnil(l,-1);lua_pop(l,1);
    require(l,release==bool(def.output_slot)&&pickup==release&&lateral==release&&(!yaw||release)&&(!recovery||release),"incomplete work contact policy");
    if(recovery)def.pickup_recovery_ns=integer(l,t,"pickup_recovery_ns",false);
    if(yaw)def.release_yaw=real(l,t,"release_yaw",false);
    if(release){def.release_forward_metres=real(l,t,"release_forward_metres",false);def.release_lateral_metres=real(l,t,"release_lateral_metres",false);def.pickup_ns=integer(l,t,"pickup_ns",true);require(l,def.slot_count&&(def.release_forward_metres||def.release_lateral_metres),"contact requires support slots and nonzero offset");}
    return def;
}
EconomySlotDef slot(lua_State *l,Parse &p,int t){
    const char *const fields[]{"id","items","initial","grip","work"};keys(l,t,fields);
    EconomySlotDef s{};s.id=key(l,p,t,"id");s.initial=key(l,p,t,"initial",true);
    s.item_count=array(l,p,t,"items",LUA_TSTRING);
    require(l,s.item_count>0,"equipment slot compatible items");
    auto **items=allocate<const char *>(l,p,s.item_count);
    for(uint32_t i=0;i<s.item_count;++i){lua_rawgeti(l,-1,int(i+1));items[i]=key_value(l,p);lua_pop(l,1);}
    lua_pop(l,1);sort_keys(l,items,s.item_count);
    bool initial=!s.initial;
    for(uint32_t i=0;i<s.item_count;++i)initial|=s.initial&&!strcmp(s.initial,items[i]);
    require(l,initial,"initial item incompatible with equipment slot");
    s.items=items;
    field(l,t,"grip");if(!lua_isnil(l,-1)){
        require(l,p.data.version==2,"grip is a native layout policy");const int row=lua_gettop(l);
        const char *const keys_allowed[]{"units","mass_kg"};keys(l,row,keys_allowed);
        s.grip={integer(l,row,"units",true),mass(l,row,"mass_kg")};
        require(l,grip_capacity_valid(s.grip),"invalid grip policy");
    }
    lua_pop(l,1);
    field(l,t,"work");const bool has_work=!lua_isnil(l,-1);lua_pop(l,1);
    if(has_work){require(l,p.data.version==2,"work support requires native layout");s.work=definitions<EconomyWorkSupportDef,work_support>(l,p,t,"work",s.work_count);}
    return s;
}
InventoryLayoutDef layout(lua_State *l,Parse &p,int t){
    InventoryLayoutDef a{};const char *legacy_tool=nullptr;
    if(p.data.version==1){
        const char *const fields[]{"actor","capacity_units","capacity_kg","equipped_tool","slots"};keys(l,t,fields);
        a.prefab=key(l,p,t,"actor");a.legacy_capacity={integer(l,t,"capacity_units",false),mass(l,t,"capacity_kg")};
        require(l,bool(a.legacy_capacity.units)==bool(a.legacy_capacity.mass_kg>0),"legacy capacity pair");
        legacy_tool=key(l,p,t,"equipped_tool",true);
    }else{
        const char *const fields[]{"prefab","slots"};keys(l,t,fields);
        a.prefab=key(l,p,t,"prefab");
    }
    field(l,t,"slots");const bool supplied=!lua_isnil(l,-1);lua_pop(l,1);
    if(supplied)a.slots=definitions<EconomySlotDef,slot>(l,p,t,"slots",a.slot_count);
    // Only the explicit v1 migration knows the old special slot. Its raw
    // definition is converted once into the normal immutable slot layout.
    if(legacy_tool){
        require(l,p.data.tool_count&&p.data.tools,"legacy tool catalog required");
        bool found=false;
        for(uint32_t i=0;i<p.data.tool_count;++i)found|=!strcmp(legacy_tool,p.data.tools[i].resource);
        require(l,found,"unknown legacy equipped tool");
        if(a.slot_count==UINT32_MAX)luaL_error(l,"legacy slot count overflow");
        auto *merged=allocate<EconomySlotDef>(l,p,size_t(a.slot_count)+1);
        for(uint32_t i=0;i<a.slot_count;++i)merged[i]=a.slots[i];
        auto **items=allocate<const char *>(l,p,p.data.tool_count);
        for(uint32_t i=0;i<p.data.tool_count;++i)items[i]=p.data.tools[i].resource;
        merged[a.slot_count++]={"legacy_held_tool",items,p.data.tool_count,legacy_tool};
        sort_keys(l,merged,a.slot_count);a.slots=merged;
    }
    require(l,p.data.version==1||a.slot_count,"empty layout is absent, not a row");
    return a;
}
EconomyQuantityDef quantity(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"resource", "quantity"};
    keys(l, t, allowed);
    return {key(l, p, t, "resource"), integer(l, t, "quantity", true)};
}
ConstructionPlanDef plan(lua_State *l,Parse &p,int t){
    ConstructionPlanDef b{};
    if(p.data.version==1){
        const char *const fields[]{"building","capacity_units","capacity_kg","access_x","access_z","interact_range","construction"};keys(l,t,fields);
        b.prefab=key(l,p,t,"building");
        b.legacy_capacity={integer(l,t,"capacity_units",false),mass(l,t,"capacity_kg")};
        require(l,bool(b.legacy_capacity.units)==bool(b.legacy_capacity.mass_kg>0),"legacy capacity pair");
        b.legacy_access={real(l,t,"access_x",false),real(l,t,"access_z",false),real(l,t,"interact_range",true)};
    }else{
        const char *const fields[]{"prefab","construction"};keys(l,t,fields);b.prefab=key(l,p,t,"prefab");
    }
    field(l,t,"construction");
    if(!lua_isnil(l,-1)){
        const int c=lua_gettop(l);
        const char *const legacy_fields[]{"duration_ns","inputs"};
        const char *const fields[]{"duration_ns","inputs","work_access"};
        if(p.data.version==1)keys(l,c,legacy_fields);else keys(l,c,fields);
        b.construction_ns=integer(l,c,"duration_ns",true);
        b.construction_inputs=definitions<EconomyQuantityDef,quantity>(l,p,c,"inputs",b.construction_input_count);
        require(l,b.construction_input_count>0,"construction requires materials");
        if(p.data.version!=1){
            field(l,c,"work_access");
            if(!lua_isnil(l,-1)){
                require(l,lua_istable(l,-1),"construction work access table");const int at=lua_gettop(l);
                const char *const access_fields[]{"offset_x","offset_z","range"};keys(l,at,access_fields);
                b.work_access={real(l,at,"offset_x",false),real(l,at,"offset_z",false),real(l,at,"range",true)};
                require(l,interaction_access_valid(b.work_access),"construction work access");
            }
            lua_pop(l,1);
        }
    }
    lua_pop(l,1);
    require(l,p.data.version==1||b.construction_ns,"empty construction plan is absent, not a row");
    return b;
}
DepositDef deposit(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"id", "resource",       "required_tool", "x",
                                "z",  "interact_range", "quantity",      "work_ns"};
    keys(l, t, allowed);
    return {key(l, p, t, "id"),
            key(l, p, t, "resource"),
            key(l, p, t, "required_tool", true),
            integer(l, t, "quantity", true),
            integer(l, t, "work_ns", true),
            real(l, t, "x", false),
            real(l, t, "z", false),
            real(l, t, "interact_range", true)};
}
RecipeDef recipe(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"id", "building", "duration_ns", "inputs", "outputs"};
    keys(l, t, allowed);
    RecipeDef r{key(l, p, t, "id"),
                key(l, p, t, "building"),
                integer(l, t, "duration_ns", true),
                nullptr,
                nullptr,
                0,
                0};
    r.inputs = definitions<EconomyQuantityDef, quantity>(l, p, t, "inputs", r.input_count);
    r.outputs = definitions<EconomyQuantityDef, quantity>(l, p, t, "outputs", r.output_count);
    require(l, r.input_count > 0 && r.output_count > 0, "recipe requires inputs and outputs");
    return r;
}
RecruitmentDef recruitment(lua_State *l, Parse &p, int t) {
    const char *const allowed[]{"id", "building", "actor", "duration_ns", "inputs"};
    keys(l, t, allowed);
    RecruitmentDef r{key(l,p,t,"id"),key(l,p,t,"building"),key(l,p,t,"actor"),
                     integer(l,t,"duration_ns",true),nullptr,0};
    r.inputs=definitions<EconomyQuantityDef,quantity>(l,p,t,"inputs",r.input_count);
    require(l,r.input_count>0,"recruitment requires materials");
    return r;
}
void parse(lua_State *l, void *opaque) {
    auto &p = *static_cast<Parse *>(opaque);
    if (luaL_loadbufferx(l, reinterpret_cast<const char *>(p.input->bytes), p.input->size, "economy", "t") !=
        0)
        lua_error(l);
    lua_call(l, 0, 1);
    const int root = lua_gettop(l);
    const auto version=number(l,root,"version");
    require(l,version==1||version==2,"unsupported economy version");
    auto &d=p.data;d.version=uint32_t(version);
    if(d.version==1){
        const char *const fields[]{"version","tools","actors","buildings","deposits","recipes","recruitments","blocked_retry_ns","handling_ns"};keys(l,root,fields);
    }else{
        const char *const fields[]{"version","equipment_layouts","construction_plans","deposits","recipes","recruitments","blocked_retry_ns","handling_ns"};keys(l,root,fields);
    }
    if(d.version==1)d.tools=definitions<ToolDef,tool>(l,p,root,"tools",d.tool_count);
    d.layouts=definitions<InventoryLayoutDef,layout>(l,p,root,d.version==1?"actors":"equipment_layouts",d.layout_count);
    d.plans=definitions<ConstructionPlanDef,plan>(l,p,root,d.version==1?"buildings":"construction_plans",d.plan_count);
    d.deposits = definitions<DepositDef, deposit>(l, p, root, "deposits", d.deposit_count);
    d.recipes = definitions<RecipeDef, recipe>(l, p, root, "recipes", d.recipe_count);
    field(l,root,"recruitments");
    const bool present=!lua_isnil(l,-1);
    lua_pop(l,1);
    if(present)d.recruitments=definitions<RecruitmentDef,recruitment>(l,p,root,"recruitments",d.recruitment_count);
    field(l,root,"blocked_retry_ns");
    const bool retry_present=!lua_isnil(l,-1);lua_pop(l,1);
    if(retry_present)d.blocked_retry_ns=integer(l,root,"blocked_retry_ns",false);
    field(l,root,"handling_ns");
    const bool handling_present=!lua_isnil(l,-1);lua_pop(l,1);
    if(handling_present)d.handling_ns=integer(l,root,"handling_ns",false);
}
assets::AssetError decode(const assets::AssetInput &in, assets::AssetArena *arena, void *user, void **out) {
    const auto *limits = static_cast<const ContentLimits *>(user);
    if (!arena || !out || !limits || !limits->max_entries || !limits->max_host_bytes ||
        !limits->lua_memory_bytes || !limits->max_source_bytes || limits->instruction_budget <= 0)
        return {assets::ASSET_INVALID, 0};
    *out = nullptr;
    const char *suffix = in.path ? strrchr(in.path, '.') : nullptr;
    if (!in.bytes || !in.size || !suffix || strcmp(suffix, ".lua"))
        return {assets::ASSET_DECODE, 0};
    if (in.size > limits->max_source_bytes || limits->max_host_bytes < sizeof(EconomyContent))
        return {assets::ASSET_LIMIT, 0};
    Parse p{limits, &in, arena, {}, 0, assets::ASSET_OK};
    p.data.allocated_bytes = sizeof(EconomyContent);
    auto *vm = script::script_create(
        {limits->lua_memory_bytes, limits->max_source_bytes, limits->instruction_budget}, nullptr, 0);
    if (!vm)
        return {assets::ASSET_MEMORY, 0};
    const auto status = script::script_protect(vm, parse, &p, nullptr, 0);
    script::script_destroy(vm);
    if (status != script::SCRIPT_OK) {
        if (p.error != assets::ASSET_OK)
            return {p.error, int(status)};
        if (status == script::SCRIPT_MEMORY)
            return {assets::ASSET_MEMORY, int(status)};
        if (status == script::SCRIPT_BUDGET)
            return {assets::ASSET_LIMIT, int(status)};
        return {assets::ASSET_DECODE, int(status)};
    }
    auto *resident = static_cast<EconomyContent *>(
        assets::asset_allocate(arena, sizeof(EconomyContent), alignof(EconomyContent)));
    if (!resident)
        return {assets::asset_allocation_status(arena), 0};
    *resident = p.data;
    *out = resident;
    return {assets::ASSET_OK, 0};
}
} // namespace
const void *economy_content_type_tag() {
    static uint8_t tag{};
    return &tag;
}
assets::AssetLoader economy_content_asset_loader(const ContentLimits *limits) {
    return {decode, nullptr, nullptr, const_cast<ContentLimits *>(limits), economy_content_type_tag()};
}
namespace {
template<typename T>const T *find_prefab_record(const T *data,uint32_t count,const char *id){
    if(!id||(!data&&count))return nullptr;
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(data[mid].prefab,id)<0)lo=mid+1;else hi=mid;}
    return lo<count&&!strcmp(data[lo].prefab,id)?data+lo:nullptr;
}
}
const InventoryLayoutDef *economy_inventory_layout(const EconomyContent &d,const char *id){return find_prefab_record(d.layouts,d.layout_count,id);}
namespace {
template <typename T> T *resolve_array(EconomyDefinitions &out, size_t max, uint32_t count) {
    if (!count)
        return nullptr;
    if (count > (max - out.allocated_bytes) / sizeof(T))
        return nullptr;
    auto *p = static_cast<T *>(calloc(count, sizeof(T)));
    if (p)
        out.allocated_bytes += size_t(count) * sizeof(T);
    return p;
}
bool tool_index(const EconomyContent &data, const Content &content, const char *key, uint32_t *out) {
    if (!key) {
        *out = UINT32_MAX;
        return true;
    }
    if(data.version==2)return content_find_resource(content,key,out);
    uint32_t lo = 0, hi = data.tool_count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (strcmp(data.tools[mid].resource, key) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < data.tool_count && !strcmp(data.tools[lo].resource, key) &&
           content_find_resource(content, key, out);
}
bool point_clear(const Content &c, float x, float z) {
    const auto &t = c.terrain;
    if (!t.costs || !terrain_dimensions(t.columns, t.rows, t.cell_size, nullptr, nullptr, nullptr))
        return false;
    const double cell_x = double(x) / t.cell_size + double(t.columns) / 2;
    const double cell_z = double(z) / t.cell_size + double(t.rows) / 2;
    if (!(cell_x >= 0 && cell_x < t.columns && cell_z >= 0 && cell_z < t.rows))
        return false;
    return t.costs[uint32_t(cell_x) + uint32_t(cell_z) * t.columns] != 0;
}
bool quantity_list(const Content &c, const EconomyQuantityDef *source, uint32_t count, ResourceAmount *out,
                   const InventoryCapacity *store,bool physical_outputs=false) {
    uint64_t units = 0;
    long double mass_kg = 0;
    if(count&&(!source||!out||!store))return false;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t res;
        if (!content_find_resource(c, source[i].resource, &res) || !source[i].quantity ||
            (i&&out[i-1].resource>=res) || source[i].quantity > UINT64_MAX - units)
            return false;
        const auto &prefab=*c.resources[res];
        if(prefab_instance_item(prefab)&&(!physical_outputs||!prefab_passive_instance(prefab)))return false;
        units += source[i].quantity;
        mass_kg += static_cast<long double>(source[i].quantity) * prefab_unit_mass(*c.resources[res]);
        if (!isfinite(mass_kg) || units>store->units||mass_kg>store->mass_kg)
            return false;
        out[i] = {res, source[i].quantity};
    }
    return true;
}
const char *resolve(EconomyDefinitions &out, const EconomyContent &d, const Content &c, size_t max) {
    if (max < sizeof(EconomyDefinitions))
        return "resolved economy byte budget";
    out.allocated_bytes = sizeof(EconomyDefinitions);
    if(d.version!=1&&d.version!=2)return "unsupported economy version";
    if((d.layout_count&&!d.layouts)||(d.plan_count&&!d.plans)||(c.prefab_count&&!c.prefabs))return "missing economy/prefab records";
    auto *prefabs=resolve_array<EconomyPrefab>(out,max,c.prefab_count);out.prefabs=prefabs;out.prefab_count=c.prefab_count;
    auto **actors=resolve_array<const EconomyPrefab *>(out,max,c.actor_count);out.actors=actors;out.actor_count=c.actor_count;
    auto **buildings=resolve_array<const EconomyPrefab *>(out,max,c.building_count);out.buildings=buildings;out.building_count=c.building_count;
    if(c.object_count&&!c.objects)return "missing world objects";
    uint32_t deposit_count=d.deposit_count;
    for(uint32_t i=0;i<c.object_count;++i)if(c.objects[i].resource){
        if(deposit_count==UINT32_MAX)return "deposit count overflow";
        ++deposit_count;
    }
    auto *deposits = resolve_array<EconomyDeposit>(out, max, deposit_count);
    out.deposits = deposits;
    out.deposit_count = deposit_count;
    auto *recipes = resolve_array<EconomyRecipe>(out, max, d.recipe_count);
    out.recipes = recipes;
    out.recipe_count = d.recipe_count;
    auto *recruitments=resolve_array<EconomyRecruitment>(out,max,d.recruitment_count);
    out.recruitments=recruitments;
    out.recruitment_count=d.recruitment_count;
    if ((c.prefab_count&&!prefabs)||(c.actor_count&&!actors) || (c.building_count && !buildings) ||
        (deposit_count && !deposits) || (d.recipe_count && !recipes) ||
        (d.recruitment_count && (!d.recruitments || !recruitments)))
        return "resolved economy allocation";
    for(uint32_t i=0;i<d.tool_count;++i){
        uint32_t resource{};
        if(!content_find_resource(c,d.tools[i].resource,&resource))return "unknown legacy tool resource";
    }
    // Validate every authoring reference once, independent of category.
    for(uint32_t i=0;i<d.layout_count;++i){uint32_t index{};if(!content_find_prefab(c,d.layouts[i].prefab,&index))return "unknown inventory layout prefab";}
    for(uint32_t i=0;i<d.plan_count;++i){uint32_t index{};if(!content_find_prefab(c,d.plans[i].prefab,&index))return "unknown construction plan prefab";}
    for(uint32_t i=0;i<c.prefab_count;++i){
        const auto &def=c.prefabs[i];auto &native=prefabs[i];native={};
        const auto *a=economy_inventory_layout(d,def.id);const auto *b=find_prefab_record(d.plans,d.plan_count,def.id);
        native.capacity=prefab_inventory_capacity(def);native.access=prefab_interaction_access(def);
        if(d.version==1){
            const auto *legacy_a=a&&a->legacy_capacity.units?&a->legacy_capacity:nullptr;
            const auto *legacy_b=b&&b->legacy_capacity.units?&b->legacy_capacity:nullptr;
            if(native.capacity&&(legacy_a||legacy_b))return "duplicate native/legacy inventory authority";
            if(legacy_a&&legacy_b&&(legacy_a->units!=legacy_b->units||legacy_a->mass_kg!=legacy_b->mass_kg))
                return "conflicting legacy capacity for mixed prefab";
            if(!native.capacity)native.capacity=legacy_a?legacy_a:legacy_b;
            if(native.access&&b&&b->legacy_access.range>0)return "duplicate native/legacy access authority";
            if(!native.access&&b&&b->legacy_access.range>0)native.access=&b->legacy_access;
        }
        if(native.capacity&&!inventory_capacity_valid(*native.capacity))return "invalid inventory capacity";
        if(native.access&&!interaction_access_valid(*native.access))return "invalid interaction access";
        const auto *shape=prefab_footprint(def);
        if(shape&&native.access&&fabsf(native.access->offset_x)<=shape->width*.5f&&fabsf(native.access->offset_z)<=shape->depth*.5f)
            return "interaction access lies inside footprint";
        const bool physical=c.physical_inventory_profile&&prefab_physical_inventory(def);
        if(physical&&(!a||!a->slot_count||native.capacity||!prefab_body_lift(def)))return "physical root requires authored empty slot layout and no storage capacity";
        if(a&&a->slot_count){
            if(!a->slots||(!native.capacity&&!physical))return "equipment slots require inventory capability";
            auto *slots=resolve_array<InventoryEquipmentSlot>(out,max,a->slot_count);
            if(!slots)return "equipment slot allocation";
            native.slots=slots;native.slot_count=a->slot_count;
            for(uint32_t j=0;j<a->slot_count;++j)if(!a->slots[j].id||!*a->slots[j].id||(j&&strcmp(a->slots[j-1].id,a->slots[j].id)>=0))return "invalid equipment slot key";
            uint64_t units=0;
            long double mass=0;
            for(uint32_t j=0;j<a->slot_count;++j){
                const auto &s=a->slots[j];
                if(!s.id||!*s.id||!s.items||!s.item_count||(j&&strcmp(a->slots[j-1].id,s.id)>=0))
                    return "invalid equipment slot definition";
                auto *items=resolve_array<uint32_t>(out,max,s.item_count);
                if(!items)return "equipment compatible item allocation";
                slots[j]={s.id,items,s.item_count,inventory_no_item};
                if(s.grip.units||s.grip.mass_kg){
                    if(!physical||!grip_capacity_valid(s.grip))return "grip requires physical inventory root";
                    slots[j].grip=&s.grip;
                }
                for(uint32_t k=0;k<s.item_count;++k){
                    if(!s.items[k]||!content_find_resource(c,s.items[k],&items[k])||(k&&items[k-1]>=items[k]))
                        return "unknown/duplicate equipment resource";
                    if(physical&&!slots[j].grip&&!prefab_instance_item(*c.resources[items[k]]))return "commodity requires authored grip policy";
                }
                if(s.work_count){
                    if(!physical||!s.work)return "work support requires physical inventory root";
                    auto *bindings=resolve_array<InventoryWorkSupport>(out,max,s.work_count);
                    if(!bindings)return "work support allocation";
                    slots[j].work=bindings;slots[j].work_count=s.work_count;
                    for(uint32_t k=0;k<s.work_count;++k){
                        const auto &work=s.work[k];uint32_t resource{};
                        if(!work.resource||!content_find_resource(c,work.resource,&resource)||
                           !prefab_instance_item(*c.resources[resource])||(k&&bindings[k-1].resource>=resource))
                            return "work support requires unique compatible item";
                        bool allowed=false;for(uint32_t x=0;x<s.item_count;++x)allowed|=items[x]==resource;
                        if(!allowed||work.slot_count>=a->slot_count||(work.slot_count&&!work.slots))return "invalid work support";
                        auto *indices=work.slot_count?resolve_array<uint32_t>(out,max,work.slot_count):nullptr;
                        if(work.slot_count&&!indices)return "work support slot allocation";
                        bindings[k]={resource,indices,work.slot_count};
                        for(uint32_t x=0;x<work.slot_count;++x){
                            if(!work.slots[x])return "invalid work support slot";
                            uint32_t lo=0,hi=a->slot_count;
                            while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(a->slots[mid].id,work.slots[x])<0)lo=mid+1;else hi=mid;}
                            if(lo>=a->slot_count||strcmp(a->slots[lo].id,work.slots[x])||lo==j||(x&&indices[x-1]>=lo))
                                return "unknown/duplicate/self support slot";
                            indices[x]=lo;
                        }
                        auto &binding=bindings[k];
                        if(work.output_slot){
                            for(uint32_t x=0;x<work.slot_count;++x)if(!strcmp(a->slots[indices[x]].id,work.output_slot))binding.output_slot=indices[x];
                            if(binding.output_slot==inventory_no_item||!grip_capacity_valid(a->slots[binding.output_slot].grip))return "work output requires actual support grip";
                            binding.release_forward_metres=work.release_forward_metres;binding.release_lateral_metres=work.release_lateral_metres;binding.release_yaw=work.release_yaw;binding.pickup_ns=work.pickup_ns;binding.pickup_recovery_ns=work.pickup_recovery_ns;
                        }else if(work.release_forward_metres||work.release_lateral_metres||work.release_yaw||work.pickup_ns||work.pickup_recovery_ns)return "incomplete work contact";
                        if(!inventory_work_contact_valid(binding))return "invalid work contact";

                    }
                }
                if(s.initial){
                    if(physical)return "physical pilot root starts empty";
                    uint32_t initial{};
                    if(!content_find_resource(c,s.initial,&initial))return "unknown initial equipment";
                    bool permitted=false;
                    for(uint32_t k=0;k<s.item_count;++k)permitted|=items[k]==initial;
                    if(!permitted)return "incompatible initial equipment";
                    slots[j].initial=initial;++units;mass+=prefab_unit_mass(*c.resources[initial]);
                }
            }
            if(native.capacity&&(units>native.capacity->units||mass>native.capacity->mass_kg))return "initial equipment exceeds inventory capacity";
        }
        if(b){
            if(bool(b->construction_ns)!=bool(b->construction_input_count)||bool(b->construction_inputs)!=bool(b->construction_input_count))
                return "invalid construction inputs/duration";
            if(b->construction_ns){
                if(!shape||!native.access||!native.capacity)return "construction needs footprint, inventory and access capabilities";
                auto *inputs=resolve_array<ResourceAmount>(out,max,b->construction_input_count);
                native.construction_ns=b->construction_ns;native.construction_inputs=inputs;native.construction_input_count=b->construction_input_count;
                if(b->work_access.range||b->work_access.offset_x||b->work_access.offset_z){
                    if(!interaction_access_valid(b->work_access))return "invalid construction work access";
                    native.work_access=&b->work_access;
                }
                if(!inputs||!quantity_list(c,b->construction_inputs,b->construction_input_count,inputs,native.capacity))
                    return "construction materials exceed capacity or unknown resource";
            }
        }
    }
    for(uint32_t i=0;i<c.actor_count;++i)actors[i]=prefabs+(c.actors[i]-c.prefabs);
    for(uint32_t i=0;i<c.building_count;++i)buildings[i]=prefabs+(c.buildings[i]-c.prefabs);
    for(uint32_t i=0;i<c.start_count;++i)
        if(c.starts[i].building>=c.building_count||buildings[c.starts[i].building]->construction_ns)
            return "starting building must not require construction";
    for (uint32_t i = 0; i < d.deposit_count; ++i) {
        const auto &dep = d.deposits[i];
        uint32_t res, tool;
        if (!content_find_resource(c, dep.resource, &res) ||prefab_instance_item(*c.resources[res])|| !tool_index(d, c, dep.required_tool, &tool))
            return "unknown deposit resource or required tool";
        if (!point_clear(c, dep.x, dep.z))
            return "deposit outside traversable terrain";
        for (uint32_t j = 0; j < c.start_count; ++j) {
            const auto &start = c.starts[j];
            const auto &b = *c.buildings[start.building];
            if (fabs(double(dep.x) - start.x) <= double(prefab_width(b)) / 2 &&
                fabs(double(dep.z) - start.z) <= double(prefab_depth(b)) / 2)
                return "deposit inside starting building footprint";
        }
        deposits[i] = {res, tool, dep.quantity, dep.work_ns, dep.x, dep.z, dep.interact_range};
    }
    uint32_t next_deposit=d.deposit_count;
    for(uint32_t i=0;i<c.object_count;++i){
        const auto &o=c.objects[i];
        if(!o.resource)continue;
        uint32_t res{},tool{};
        if(!content_find_resource(c,o.resource,&res)||prefab_instance_item(*c.resources[res])||!tool_index(d,c,o.required_tool,&tool))
            return "unknown map object resource or required tool";
        if(!o.quantity||!o.work_ns||!isfinite(o.interact_range)||o.interact_range<=0||
           !isfinite(o.x)||!isfinite(o.z))
            return "invalid map object harvest definition";
        deposits[next_deposit++]={res,tool,o.quantity,o.work_ns,o.x,o.z,o.interact_range,i};
    }
    // A cold projection of actual harvest requirements, not another authored
    // item category. Sorted unique IDs are used only for the tool-choice HUD.
    const uint32_t tool_capacity=deposit_count<c.resource_count?deposit_count:c.resource_count;
    auto *tools=resolve_array<EconomyTool>(out,max,tool_capacity);
    if(tool_capacity&&!tools)return "harvest tool choices allocation";
    out.tools=tools;
    for(uint32_t i=0;i<deposit_count;++i){
        const uint32_t item=deposits[i].required_tool;if(item==inventory_no_tool)continue;
        uint32_t j=0;while(j<out.tool_count&&tools[j].resource<item)++j;
        if(j<out.tool_count&&tools[j].resource==item)continue;
        if(out.tool_count>=tool_capacity)return "harvest tool choices overflow";
        memmove(tools+j+1,tools+j,size_t(out.tool_count-j)*sizeof(*tools));
        tools[j]={item};++out.tool_count;
    }
    for (uint32_t i = 0; i < d.recipe_count; ++i) {
        const auto &recipe = d.recipes[i];
        uint32_t building;
        if (!content_find_building(c, recipe.building, &building))
            return "unknown recipe building";
        auto *inputs = resolve_array<ResourceAmount>(out, max, recipe.input_count);
        auto *outputs = resolve_array<ResourceAmount>(out, max, recipe.output_count);
        recipes[i] = {building, recipe.duration_ns, inputs, outputs, recipe.input_count, recipe.output_count};
        if (!inputs || !outputs)
            return "resolved recipe allocation";
        if(!buildings[building]->access||!quantity_list(c, recipe.inputs, recipe.input_count, inputs,buildings[building]->capacity) ||
            !quantity_list(c, recipe.outputs, recipe.output_count, outputs,buildings[building]->capacity,d.version==2&&c.physical_inventory_profile))
            return "unknown recipe resource or recipe batch exceeds storage";
    }
    for(uint32_t i=0;i<d.recruitment_count;++i){
        const auto &r=d.recruitments[i];
        uint32_t building{},actor{};
        if(!r.duration_ns||!r.input_count||!r.inputs||
           !content_find_building(c,r.building,&building)||!content_find_actor(c,r.actor,&actor))
            return "invalid recruitment building, actor or inputs";
        auto *inputs=resolve_array<ResourceAmount>(out,max,r.input_count);
        recruitments[i]={building,actor,r.duration_ns,inputs,r.input_count};
        if(!inputs||!buildings[building]->access||!quantity_list(c,r.inputs,r.input_count,inputs,buildings[building]->capacity))
            return "recruitment materials exceed capacity or unknown resource";
    }
    out.blocked_retry_ns=d.blocked_retry_ns;out.handling_ns=d.handling_ns;
    out.source = &d;
    out.content = &c;
    return nullptr;
}
} // namespace
void economy_definitions_destroy(EconomyDefinitions *d) {
    if (!d)
        return;
    if(d->recruitments)for(uint32_t i=0;i<d->recruitment_count;++i)
        free(const_cast<ResourceAmount *>(d->recruitments[i].inputs));
    free(const_cast<EconomyRecruitment *>(d->recruitments));
    if (d->recipes)
        for (uint32_t i = 0; i < d->recipe_count; ++i) {
            free(const_cast<ResourceAmount *>(d->recipes[i].inputs));
            free(const_cast<ResourceAmount *>(d->recipes[i].outputs));
        }
    free(const_cast<EconomyRecipe *>(d->recipes));
    free(const_cast<EconomyDeposit *>(d->deposits));
    if(d->prefabs)for(uint32_t i=0;i<d->prefab_count;++i){
        const auto &p=d->prefabs[i];
        if(p.slots)for(uint32_t j=0;j<p.slot_count;++j){
            const auto &slot=p.slots[j];free(const_cast<uint32_t *>(slot.allowed));
            if(slot.work)for(uint32_t k=0;k<slot.work_count;++k)free(const_cast<uint32_t *>(slot.work[k].slots));
            free(const_cast<InventoryWorkSupport *>(slot.work));
        }
        free(const_cast<InventoryEquipmentSlot *>(p.slots));
        free(const_cast<ResourceAmount *>(p.construction_inputs));
    }
    free(const_cast<EconomyPrefab *>(d->prefabs));
    free(const_cast<const EconomyPrefab **>(d->actors));free(const_cast<const EconomyPrefab **>(d->buildings));
    free(const_cast<EconomyTool *>(d->tools));
    *d = {};
}
const EconomyPrefab *economy_prefab(const EconomyDefinitions &d,const PrefabDefinition *p){
    if(!p||!d.content||!d.content->prefabs||!d.prefabs)return nullptr;
    const auto address=reinterpret_cast<uintptr_t>(p),base=reinterpret_cast<uintptr_t>(d.content->prefabs);
    if(address<base||(address-base)%sizeof(PrefabDefinition))return nullptr;
    const auto index=(address-base)/sizeof(PrefabDefinition);
    return index<d.prefab_count?d.prefabs+index:nullptr;
}
bool economy_recipe_unique_outputs(const Content &content,const EconomyRecipe &recipe,uint32_t *out){
    if(!out||(recipe.output_count&&!recipe.outputs))return false;
    uint32_t unique=0;
    for(uint32_t i=0;i<recipe.output_count;++i){
        const auto &amount=recipe.outputs[i];
        if(amount.resource>=content.resource_count||!amount.quantity)return false;
        const auto &prefab=*content.resources[amount.resource];
        if(!prefab_instance_item(prefab))continue;
        if(!content.physical_inventory_profile||!prefab_passive_instance(prefab)||amount.quantity>UINT32_MAX-unique)return false;
        unique+=uint32_t(amount.quantity);
    }
    *out=unique;return true;
}
bool economy_resolve(const EconomyContent &d, const Content &c, EconomyDefinitions *out, size_t max,
                     char *error, size_t error_capacity) {
    EconomyDefinitions candidate{};
    const char *failure = out ? resolve(candidate, d, c, max) : "null economy output";
    if (failure) {
        economy_definitions_destroy(&candidate);
        if (error && error_capacity)
            snprintf(error, error_capacity, "%s", failure);
        return false;
    }
    economy_definitions_destroy(out);
    *out = candidate;
    if (error && error_capacity)
        *error = 0;
    return true;
}
namespace {
template<typename T> const char *authored_key(const T *defs,uint32_t source_count,uint32_t resolved_count,uint32_t index){
    return defs&&source_count==resolved_count&&index<resolved_count?defs[index].id:nullptr;
}
template<typename T> bool authored_index(const T *defs,uint32_t source_count,uint32_t resolved_count,const char *id,uint32_t *out){
    if(!defs||source_count!=resolved_count||!id||!id[0]||!out)return false;
    uint32_t candidate=UINT32_MAX;
    for(uint32_t i=0;i<resolved_count;++i)if(defs[i].id&&!strcmp(defs[i].id,id)){
        if(candidate!=UINT32_MAX)return false;
        candidate=i;
    }
    if(candidate==UINT32_MAX)return false;
    *out=candidate;return true;
}
}
const char *economy_recipe_key(const EconomyDefinitions &d,uint32_t i){
    return d.source?authored_key(d.source->recipes,d.source->recipe_count,d.recipe_count,i):nullptr;
}
bool economy_recipe_index(const EconomyDefinitions &d,const char *id,uint32_t *out){
    return d.source&&authored_index(d.source->recipes,d.source->recipe_count,d.recipe_count,id,out);
}
const char *economy_recruitment_key(const EconomyDefinitions &d,uint32_t i){
    return d.source?authored_key(d.source->recruitments,d.source->recruitment_count,d.recruitment_count,i):nullptr;
}
bool economy_recruitment_index(const EconomyDefinitions &d,const char *id,uint32_t *out){
    return d.source&&authored_index(d.source->recruitments,d.source->recruitment_count,d.recruitment_count,id,out);
}
} // namespace veingine::examples::veinbash
