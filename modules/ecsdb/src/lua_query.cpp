#include "veingine/ecsdb/lua_query.hpp"
#include "veingine/algorithm/identity.hpp"
#include "veingine/ecs/world.hpp"
#include "query_internal.hpp"
#include "detail.hpp"
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace veingine::ecsdb {
namespace {
constexpr uint64_t last_epoch=9007199254740991ULL; // exact binary64 integer
uint64_t next_binding_id{};
struct Layout {
    size_t total{},filters{},workspace{},entities{},wire{},decoded{},wire_bytes{},key_bytes{};
    uint32_t types{};
};
struct BindingState {
    const Database *db{};
    LuaQueryLimits limits{};
    uint64_t id{},epoch{},active_epoch{};
    uint32_t types{},count{},decoded_row{UINT32_MAX};
    size_t key_bytes{},wire_capacity{};
    uint32_t *filters{};
    ecs::EcsComponent *workspace{};
    vng_entity *entities{};
    uint8_t *wire{},*decoded{};
    const Entry *projection{};
    bool running{};
};
struct Install {const char *name;const Database *db;LuaQueryLimits limits;Layout layout;LuaQueryBinding result{};script::ScriptStatus status{script::SCRIPT_OK};};
struct Delivery {lua_State *lua;BindingState *binding;int trampoline;int error{};uint32_t delivered{};};
bool region(Layout &l,size_t alignment,size_t count,size_t width,size_t *offset){
    if(l.total>SIZE_MAX-(alignment-1)||(width&&count>SIZE_MAX/width))return false;
    const auto at=(l.total+alignment-1)&~(alignment-1),bytes=count*width;
    if(bytes>SIZE_MAX-at)return false;
    *offset=at;l.total=at+bytes;return true;
}
bool make_layout(const Database *db,LuaQueryLimits limits,Layout *out){
    if(!db||!schema::registry_world(db)||!limits.batch_rows||limits.batch_rows>INT_MAX||
       limits.max_rows<limits.batch_rows||!limits.max_scratch_bytes)return false;
    Layout l{};l.total=sizeof(BindingState);l.types=database_count(db);
    if(!l.types||l.types>INT_MAX)return false;
    size_t largest_wire=0,largest_native=0;
    for(uint32_t i=0;i<l.types;++i){
        const auto *e=schema::registry_entry(db,i);
        const auto &s=*e->binding.schema;
        if(e->wire_size>largest_wire)largest_wire=e->wire_size;
        if(s.storage.size>largest_native)largest_native=s.storage.size;
        const size_t key=strlen(s.key);if(key>l.key_bytes)l.key_bytes=key;
        for(uint32_t p=0;p<s.property_count;++p){
            const auto length=strlen(s.properties[p].key);if(length>l.key_bytes)l.key_bytes=length;
        }
    }
    if(!region(l,alignof(uint32_t),l.types,sizeof(uint32_t),&l.filters)||
       !region(l,alignof(ecs::EcsComponent),l.types,sizeof(ecs::EcsComponent),&l.workspace)||
       !region(l,alignof(vng_entity),limits.batch_rows,sizeof(vng_entity),&l.entities)||
       !region(l,1,limits.batch_rows,largest_wire,&l.wire)||
       !region(l,1,1,largest_native,&l.decoded)||l.total>limits.max_scratch_bytes)return false;
    l.wire_bytes=size_t(limits.batch_rows)*largest_wire;*out=l;return true;
}
// Logical native work units, not elapsed time. All products checked before
// work starts; overflow deliberately latches the VM budget failure.
bool charge(lua_State *l,uint64_t a,uint64_t b=1){
    if(b&&a>UINT64_MAX/b){
        script::script_charge_native_work(l,UINT64_MAX);
        return script::script_charge_native_work(l,1);
    }
    return script::script_charge_native_work(l,a*b);
}
int budget_error(lua_State *l){return luaL_error(l,"query native work budget exceeded");}
BindingState *context(lua_State *l){return static_cast<BindingState *>(lua_touserdata(l,lua_upvalueindex(1)));}
const char *key(lua_State *l,int i,BindingState &s,uint32_t lookups){
    if(lua_type(l,i)!=LUA_TSTRING)return nullptr;
    size_t n{};const char *v=lua_tolstring(l,i,&n);
    if(!n||n>s.key_bytes)return nullptr;
    // Bound the exact string scan and conservative metadata lookup count.
    if(!charge(l,n,1+uint64_t(lookups))){budget_error(l);return nullptr;}
    return memchr(v,0,n)?nullptr:v;
}
bool index(lua_State *l,int i,uint32_t limit,uint32_t *out){
    if(lua_type(l,i)!=LUA_TNUMBER)return false;
    const double v=lua_tonumber(l,i);
    if(!(v>=1&&v<=limit)||trunc(v)!=v)return false;
    *out=uint32_t(v)-1;return true;
}
bool filter(lua_State *l,int table,BindingState &s,uint32_t *ids,uint32_t limit,uint32_t *count){
    *count=0;if(lua_isnil(l,table))return true;
    if(!lua_istable(l,table)||lua_getmetatable(l,table))return false;
    // lua_next may scan deleted/empty slots in a formerly huge table.
    // Live allocator bytes conservatively bound that traversal even if empty.
    if(!charge(l,script::script_native_memory_used(l))){budget_error(l);return false;}
    const size_t n=lua_objlen(l,table);
    if(n>limit)return false;
    lua_pushnil(l);
    while(lua_next(l,table)){
        uint32_t i{};
        if(!charge(l,1)){budget_error(l);return false;}
        if(*count>=n||!index(l,-2,uint32_t(n),&i))return false;
        const auto *name=key(l,-1,s,s.types);
        const auto *e=name?schema::registry_find(s.db,name):nullptr;
        if(!e)return false;
        ids[i]=schema::registry_index(s.db,e);++*count;
        lua_pop(l,1);
    }
    return *count==n;
}
// A caller may retain the closure, not the native borrow. All closures pin
// the small binding userdata; each captures a distinct exact epoch.
BindingState *active_batch(lua_State *l){
    auto *s=context(l);
    if(!s||!s->db||!s->running||!s->active_epoch||
       double(s->active_epoch)!=lua_tonumber(l,lua_upvalueindex(2))){
        luaL_error(l,"expired ECSDB query batch");return nullptr;
    }
    return s;
}
int entity_value(lua_State *l){
    auto *s=active_batch(l);uint32_t row{};
    if(!index(l,1,s->count,&row))return luaL_error(l,"invalid query row");
    if(!charge(l,1))return budget_error(l);
    lua_pushnumber(l,s->entities[row].index);lua_pushnumber(l,s->entities[row].generation);return 2;
}
template<class T>T load_value(const uint8_t *p){T value{};memcpy(&value,p,sizeof(value));return value;}
int push_field(lua_State *l,BindingState &s,const schema::Property &p){
    const auto *src=s.decoded+p.offset;
    using schema::PropertyType;
    switch(p.type){
    case PropertyType::f32:lua_pushnumber(l,load_value<float>(src));break;
    case PropertyType::f64:lua_pushnumber(l,load_value<double>(src));break;
    case PropertyType::i32:lua_pushnumber(l,load_value<int32_t>(src));break;
    case PropertyType::u32:lua_pushnumber(l,load_value<uint32_t>(src));break;
    case PropertyType::boolean:lua_pushboolean(l,*src!=0);break;
    case PropertyType::i64:case PropertyType::u64:{
        // Signed/unsigned 64-bit values never pass through a Lua double.
        char exact[32];if(!charge(l,sizeof(exact)))return budget_error(l);
        if(!schema::property_format(p,s.decoded,exact,sizeof(exact)))return luaL_error(l,"invalid exact integer");
        lua_pushstring(l,exact);break;
    }
    case PropertyType::text:{
        if(!charge(l,p.text_capacity))return budget_error(l);
        const auto *str=reinterpret_cast<const char *>(src);
        lua_pushlstring(l,str,strnlen(str,p.text_capacity));break;
    }
    default:return luaL_error(l,"unsupported query field type");
    }
    return 1;
}
int field_value(lua_State *l){
    auto *s=active_batch(l);uint32_t row{};
    if(!index(l,1,s->count,&row)||!s->projection)return luaL_error(l,"invalid query row or no projection");
    const auto &schema=*s->projection->binding.schema;
    const auto *name=key(l,2,*s,schema.property_count);
    const auto *p=name?find_property(schema,name):nullptr;
    if(!p)return luaL_error(l,"unknown query field");
    if(s->decoded_row!=row){
        // Reuse a single aligned-byte scratch row, never decode an extreme
        // repeated field lookup without charging the actual wire work.
        if(!charge(l,s->projection->wire_size,2)||!charge(l,schema.property_count,2))return budget_error(l);
        if(!schema::registry_wire_decode(*s->projection,s->wire+size_t(row)*s->projection->wire_size,
            s->projection->wire_size,s->decoded))return luaL_error(l,"query decode failed");
        s->decoded_row=row;
    }
    return push_field(l,*s,*p);
}
void accessor(lua_State *l,BindingState &s,lua_CFunction function){
    lua_pushvalue(l,lua_upvalueindex(1));lua_pushnumber(l,double(s.active_epoch));
    lua_pushcclosure(l,function,2);
}
int delivery_frame(lua_State *l){
    auto &s=*context(l);
    // All allocations, including accessor closures, are inside this
    // protected trampoline, never above the ECS read lock.
    lua_pushvalue(l,lua_upvalueindex(2));lua_pushnumber(l,s.count);
    accessor(l,s,entity_value);accessor(l,s,field_value);
    lua_call(l,3,1);
    if(!lua_isnil(l,-1)&&lua_type(l,-1)!=LUA_TBOOLEAN)return luaL_error(l,"query visitor must return nil or boolean");
    return 1;
}
bool meter_rows(void *opaque,uint32_t count,size_t bytes,uint32_t fields){
    auto &d=*static_cast<Delivery *>(opaque);
    return charge(d.lua,count,1+uint64_t(fields))&&charge(d.lua,count,bytes);
}
vng_status deliver_lua(void *opaque,const vng_entity *,const void *,uint32_t count,uint64_t){
    auto &d=*static_cast<Delivery *>(opaque);auto &s=*d.binding;
    if(s.epoch==last_epoch||!charge(d.lua,1))return VNG_LIMIT;
    s.active_epoch=++s.epoch;s.count=count;s.decoded_row=UINT32_MAX;
    // Existing stack slot and pre-reserved capacity, no allocation until pcall.
    lua_pushvalue(d.lua,d.trampoline);
    d.error=lua_pcall(d.lua,0,1,0);
    s.active_epoch=0;s.count=0;s.decoded_row=UINT32_MAX;
    if(d.error)return VNG_BACKEND_ERROR; // original error object on stack
    const bool stop=lua_type(d.lua,-1)==LUA_TBOOLEAN&&!lua_toboolean(d.lua,-1);
    lua_pop(d.lua,1);
    if(!script::script_charge_native_work(d.lua,0))return VNG_LIMIT;
    d.delivered+=count;
    return stop?VNG_QUERY_STOP:VNG_OK;
}
int query(lua_State *l){
    auto *s=context(l);
    if(!s||!s->db)return luaL_error(l,"revoked ECSDB query binding");
    if(s->running||detail::query_scope_active)return luaL_error(l,"nested ECSDB query is not allowed");
    if(lua_gettop(l)!=4||lua_type(l,4)!=LUA_TFUNCTION)return luaL_error(l,"query(required, excluded, projection, visitor)");
    if(!lua_checkstack(l,16))return luaL_error(l,"insufficient query stack");
    uint32_t required{},excluded{},projection=VNG_ECSDB_NO_PROJECTION;
    if(!filter(l,1,*s,s->filters,s->types,&required)||
       !filter(l,2,*s,s->filters+required,s->types-required,&excluded))return luaL_error(l,"invalid dense query filters");
    s->projection=nullptr;
    if(!lua_isnil(l,3)){
        const auto *name=key(l,3,*s,s->types);
        s->projection=name?schema::registry_find(s->db,name):nullptr;
        if(!s->projection)return luaL_error(l,"unknown query projection");
        projection=schema::registry_index(s->db,s->projection);
    }
    const auto terms=uint64_t(required)+excluded+1;
    auto *world=schema::registry_world(s->db);
    // A next() call can skip arbitrarily many nonmatching rows. Charge a
    // conservative whole traversal bound up front, even for empty results
    // or early stop. Up to all live entities plus all configured archetypes,
    // component terms for candidate/table/sparse checks and type validation.
    const auto config=ecs::ecs_config(world);
    const auto candidates=uint64_t(ecs::ecs_entity_count(world))+config.max_archetypes+1;
    // Archetype column_slot uses a binary phase followed by a short
    // linear tail; allow the comparison depth plus fixed per-term work.
    // Charge for a projected column too (terms already includes one).
    uint64_t term_work=16;
    for(uint32_t capacity=config.max_components;capacity;capacity>>=1)++term_work;
    if(!charge(l,terms,terms)||!charge(l,candidates,terms*term_work))return budget_error(l);
    const auto row_bytes=s->projection?s->projection->wire_size:0;
    const vng_query_v2 request{s->filters,required,s->filters+required,excluded,projection,s->limits.batch_rows,
        s->entities,row_bytes?s->wire:nullptr,row_bytes?s->wire_capacity:0};
    lua_pushvalue(l,lua_upvalueindex(1));
    lua_pushvalue(l,4);lua_pushcclosure(l,delivery_frame,2);
    Delivery d{l,s,lua_gettop(l)};
    const detail::QueryControl control{s->limits.max_rows,meter_rows,&d};
    s->running=true;
    const auto result=detail::query_execute(s->db,s->id,s->workspace,request,deliver_lua,&d,&control);
    s->running=false;s->projection=nullptr;s->active_epoch=0;s->count=0;s->decoded_row=UINT32_MAX;
    if(d.error)return script::script_rethrow_protected_error(l,d.error);
    if(!script::script_charge_native_work(l,0))return budget_error(l);
    if(result.status!=VNG_OK&&result.status!=VNG_QUERY_STOP)return luaL_error(l,"%s",result.message?result.message:"query failed");
    lua_pushnumber(l,d.delivered);lua_pushboolean(l,result.status==VNG_QUERY_STOP);return 2;
}
int revoke(lua_State *l){
    auto *s=context(l);if(s->running)return luaL_error(l,"query still active");
    s->db=nullptr;s->projection=nullptr;s->active_epoch=0;
    // Remove only this binding's public name if it is still our closure.
    // Callback environments/escaped copies keep the revoked userdata.
    lua_pushvalue(l,lua_upvalueindex(2));
    lua_rawget(l,LUA_GLOBALSINDEX);
    const bool own=lua_rawequal(l,-1,lua_upvalueindex(3));
    lua_pop(l,1);
    if(own){lua_pushvalue(l,lua_upvalueindex(2));lua_pushnil(l);lua_rawset(l,LUA_GLOBALSINDEX);}
    return 0;
}
void install(lua_State *l,void *opaque){
    auto &in=*static_cast<Install *>(opaque);const auto &layout=in.layout;
    lua_pushstring(l,in.name);lua_rawget(l,LUA_GLOBALSINDEX);
    if(!lua_isnil(l,-1))luaL_error(l,"query global already in use");
    lua_pop(l,1);
    auto *s=static_cast<BindingState *>(lua_newuserdata(l,layout.total));
    *s={};s->limits=in.limits;s->types=layout.types;s->key_bytes=layout.key_bytes;
    auto *base=reinterpret_cast<uint8_t *>(s);
    s->filters=reinterpret_cast<uint32_t *>(base+layout.filters);
    s->workspace=reinterpret_cast<ecs::EcsComponent *>(base+layout.workspace);
    s->entities=reinterpret_cast<vng_entity *>(base+layout.entities);
    s->wire=base+layout.wire;s->decoded=base+layout.decoded;s->wire_capacity=layout.wire_bytes;
    s->id=algorithm::next_identity(next_binding_id);if(!s->id)luaL_error(l,"query identity exhausted");
    const int userdata=lua_gettop(l);
    // Build both closures and the key before pinning the private revoker.
    // The binding stays inert until final global publication succeeds.
    lua_pushstring(l,in.name);lua_pushvalue(l,userdata);lua_pushcclosure(l,query,1);
    const int public_closure=lua_gettop(l),public_name=public_closure-1;
    lua_pushvalue(l,userdata);lua_pushvalue(l,public_name);lua_pushvalue(l,public_closure);
    lua_pushcclosure(l,revoke,3);
    in.status=script::script_capture_ref(l,-1,&in.result.revoke);
    if(in.status!=script::SCRIPT_OK)return;
    lua_pop(l,1);lua_rawset(l,LUA_GLOBALSINDEX);
    s->db=in.db;in.result.allocated_bytes=layout.total;
}
void diagnostic(char *error,size_t capacity,const char *message){
    if(error&&capacity)snprintf(error,capacity,"%s",message);
}
}
script::ScriptStatus lua_query_bind(script::ScriptVm *vm,const char *name,const Database *db,
    LuaQueryLimits limits,LuaQueryBinding *out,char *error,size_t capacity){
    Layout layout{};
    if(!script::script_is_restricted(vm)||!name||!*name||!out||out->revoke.vm_id||out->allocated_bytes||!make_layout(db,limits,&layout)){
        diagnostic(error,capacity,"invalid restricted ECSDB query binding or scratch limit");return script::SCRIPT_INVALID;
    }
    Install in{name,db,limits,layout};
    const auto result=script::script_protect(vm,install,&in,error,capacity);
    if(result!=script::SCRIPT_OK||in.status!=script::SCRIPT_OK){
        // Any partial publication was inert; release the private reference.
        if(in.result.revoke.vm_id)script::script_release_ref(vm,in.result.revoke,nullptr,0);
        if(result==script::SCRIPT_OK)diagnostic(error,capacity,"query revocation reference unavailable");
        return result==script::SCRIPT_OK?in.status:result;
    }
    *out=in.result;return script::SCRIPT_OK;
}
script::ScriptStatus lua_query_revoke(script::ScriptVm *vm,LuaQueryBinding *binding,char *error,size_t capacity){
    if(!binding||!binding->revoke.vm_id){diagnostic(error,capacity,"invalid query binding");return script::SCRIPT_INVALID;}
    const auto result=script::script_call_ref(vm,binding->revoke,nullptr,0,nullptr,nullptr,error,capacity);
    if(result!=script::SCRIPT_OK)return result;
    const auto released=script::script_release_ref(vm,binding->revoke,error,capacity);
    if(released==script::SCRIPT_OK)*binding={};
    return released;
}
} // namespace veingine::ecsdb
