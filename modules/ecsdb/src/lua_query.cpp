#include "veingine/ecsdb/lua_query.hpp"
#include "veingine/algorithm/identity.hpp"
#include "veingine/algorithm/heap_sort.hpp"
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
struct Grant {uint32_t component,first,count;bool all;};
struct LuaColumn {uint32_t first,count;};
struct LuaField {const schema::Property *property;uint32_t ordinal;size_t offset,bytes;};
struct Layout {
    size_t total{},filters{},workspace{},entities{},wire{},decoded{},wire_bytes{},key_bytes{};
    size_t grants{},allowed{},plans{},columns{},fields{},selected{};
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
    bool running{},scoped{};
    uint32_t scope_id{UINT32_MAX},grant_count{},max_columns{},max_fields{},plan_count{};
    size_t base_bytes{},row_bytes{};
    Grant *grants{};uint32_t *allowed{},*selected{};
    detail::QueryProjection *plans{};LuaColumn *columns{};LuaField *fields{};
};
struct Install {const char *name;const Database *db;LuaQueryLimits limits;Layout layout;const LuaQueryScope *scope;LuaQueryBinding result{};script::ScriptStatus status{script::SCRIPT_OK};};
struct Delivery {lua_State *lua;BindingState *binding;int trampoline;int error{};uint32_t delivered{};};
bool region(Layout &l,size_t alignment,size_t count,size_t width,size_t *offset){
    if(l.total>SIZE_MAX-(alignment-1)||(width&&count>SIZE_MAX/width))return false;
    const auto at=(l.total+alignment-1)&~(alignment-1),bytes=count*width;
    if(bytes>SIZE_MAX-at)return false;
    *offset=at;l.total=at+bytes;return true;
}
bool make_layout(const Database *db,LuaQueryLimits limits,const LuaQueryScope *scope,Layout *out){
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
    if(scope){
        if(!scope->grants||!scope->grant_count||scope->grant_count>l.types||!scope->required_scope||
           !*scope->required_scope||scope->max_columns>scope->grant_count)return false;
        size_t allowed_count=0;
        for(uint32_t i=0;i<scope->grant_count;++i){
            const auto &g=scope->grants[i];
            const auto *e=g.component?schema::registry_find(db,g.component):nullptr;
            if(!e||g.field_count>e->binding.schema->property_count||
               bool(g.fields)!=bool(g.field_count)||(g.all_fields&&g.field_count)||
               g.field_count>UINT32_MAX-allowed_count)return false;
            allowed_count+=g.field_count;
        }
        if(!region(l,alignof(Grant),scope->grant_count,sizeof(Grant),&l.grants)||
           !region(l,alignof(uint32_t),allowed_count,sizeof(uint32_t),&l.allowed)||
           !region(l,alignof(detail::QueryProjection),scope->max_columns,sizeof(detail::QueryProjection),&l.plans)||
           !region(l,alignof(LuaColumn),scope->max_columns,sizeof(LuaColumn),&l.columns)||
           !region(l,alignof(LuaField),scope->max_fields,sizeof(LuaField),&l.fields)||
           !region(l,alignof(uint32_t),scope->max_fields,sizeof(uint32_t),&l.selected))return false;
        largest_wire=largest_native=0;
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
const Grant *grant(const BindingState &s,uint32_t component){
    uint32_t lo=0,hi=s.grant_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(s.grants[mid].component<component)lo=mid+1;else hi=mid;}
    return lo<s.grant_count&&s.grants[lo].component==component?s.grants+lo:nullptr;
}
bool field_allowed(const BindingState &s,const Grant &g,uint32_t field){
    if(g.all)return true;
    uint32_t lo=0,hi=g.count;const auto *first=s.allowed+g.first;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(first[mid]<field)lo=mid+1;else hi=mid;}
    return lo<g.count&&first[lo]==field;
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
        ids[i]=schema::registry_index(s.db,e);
        if(s.scoped&&!grant(s,ids[i]))return false;
        ++*count;
        lua_pop(l,1);
    }
    return *count==n;
}
bool selected_fields(lua_State *l,int table,BindingState &s,const Grant &g,
    const schema::Schema &schema,uint32_t *ids,uint32_t limit,uint32_t *count){
    if(!lua_istable(l,table)||lua_getmetatable(l,table))return false;
    if(!charge(l,script::script_native_memory_used(l))){budget_error(l);return false;}
    const size_t n=lua_objlen(l,table);if(!n||n>limit||n>schema.property_count)return false;
    uint32_t seen=0;lua_pushnil(l);
    while(lua_next(l,table)){
        uint32_t i{};
        if(!charge(l,1)){budget_error(l);return false;}
        if(seen>=n||!index(l,-2,uint32_t(n),&i))return false;
        const auto *name=key(l,-1,s,schema.property_count);
        const auto *p=name?find_property(schema,name):nullptr;
        if(!p)return false;
        const auto ordinal=uint32_t(p-schema.properties);
        if(!field_allowed(s,g,ordinal))return false;
        ids[i]=ordinal;++seen;lua_pop(l,1);
    }
    if(seen!=n)return false;
    if(!charge(l,n,n)){budget_error(l);return false;}
    algorithm::heap_sort(ids,uint32_t(n),[](auto a,auto b){return a<b;});
    for(uint32_t i=1;i<n;++i)if(ids[i-1]==ids[i])return false;
    *count=uint32_t(n);return true;
}
bool parse_projection(lua_State *l,int table,BindingState &s){
    s.plan_count=0;s.row_bytes=0;
    if(lua_isnil(l,table))return true;
    if(!lua_istable(l,table)||lua_getmetatable(l,table))return false;
    if(!charge(l,script::script_native_memory_used(l))){budget_error(l);return false;}
    uint32_t selected=0;lua_pushnil(l);
    while(lua_next(l,table)){
        if(s.plan_count==s.max_columns)return false;
        const auto *name=key(l,-2,s,s.types);
        const auto *entry=name?schema::registry_find(s.db,name):nullptr;
        if(!entry)return false;
        const auto *g=grant(s,schema::registry_index(s.db,entry));
        if(!g)return false;
        auto &plan=s.plans[s.plan_count++];plan={};plan.entry=entry;
        if(lua_type(l,-1)==LUA_TBOOLEAN){
            if(!lua_toboolean(l,-1)||!g->all)return false;
        }else{
            uint32_t count{};
            if(!selected_fields(l,lua_gettop(l),s,*g,*entry->binding.schema,s.selected+selected,
                s.max_fields-selected,&count))return false;
            plan.fields=s.selected+selected;plan.field_count=count;selected+=count;
        }
        lua_pop(l,1);
    }
    if(!charge(l,s.plan_count,s.plan_count))return false;
    algorithm::heap_sort(s.plans,s.plan_count,[&](const auto &a,const auto &b){
        return schema::registry_index(s.db,a.entry)<schema::registry_index(s.db,b.entry);});
    uint32_t used=0;
    for(uint32_t c=0;c<s.plan_count;++c){
        auto &plan=s.plans[c];const auto &schema=*plan.entry->binding.schema;
        const auto n=plan.field_count?plan.field_count:schema.property_count;
        if(n>s.max_fields-used||!charge(l,n))return false;
        auto &column=s.columns[c];column={used,n};
        size_t offset=0;
        for(uint32_t i=0;i<n;++i){
            const auto ordinal=plan.field_count?plan.fields[i]:i;size_t bytes{};
            if(!schema::registry_wire_selected_size(*plan.entry,&ordinal,1,&bytes)||bytes>SIZE_MAX-offset)return false;
            s.fields[used++]={schema.properties+ordinal,ordinal,offset,bytes};offset+=bytes;
        }
        if(offset>SIZE_MAX-s.row_bytes)return false;
        s.row_bytes+=offset;
    }
    return true;
}
bool projected_scratch(lua_State *l,BindingState &s,uint32_t *capacity){
    *capacity=s.limits.batch_rows;
    if(!s.row_bytes)return true;
    const auto remaining=s.limits.max_scratch_bytes-s.base_bytes;
    const auto fit=remaining/s.row_bytes;
    if(!fit)return false;
    if(fit<*capacity)*capacity=uint32_t(fit);
    const auto bytes=size_t(*capacity)*s.row_bytes;
    if(bytes>s.wire_capacity){
        if(!charge(l,bytes)){budget_error(l);return false;}
        // Allocation occurs in the outer protected call before acquiring
        // ECS. Query closure pins high-water userdata; stale accessors only
        // pin the binding, and cannot read after their epoch expires.
        // Drop the previous high-water buffer first: on a tight VM
        // allocation failure, GC can reclaim it and no dangling pointer
        // remains in the binding. Unreachable Lua allocations are always
        // charged to the global VM allocator until collection.
        lua_pushnil(l);lua_replace(l,lua_upvalueindex(2));s.wire=nullptr;s.wire_capacity=0;
        auto *wire=static_cast<uint8_t *>(lua_newuserdata(l,bytes));
        lua_replace(l,lua_upvalueindex(2));s.wire=wire;s.wire_capacity=bytes;
    }
    return true;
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
int push_field(lua_State *l,const schema::Property &p,const uint8_t *src){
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
        auto scalar=p;scalar.offset=0;
        if(!schema::property_format(scalar,src,exact,sizeof(exact)))return luaL_error(l,"invalid exact integer");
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
int scoped_field(lua_State *l,BindingState &s,uint32_t row){
    const auto *component=key(l,2,s,s.types);
    const auto *entry=component?schema::registry_find(s.db,component):nullptr;
    uint32_t c=0;
    for(;c<s.plan_count&&s.plans[c].entry!=entry;++c){}
    if(!entry||c==s.plan_count)return luaL_error(l,"unknown projected component");
    const auto &column=s.columns[c];const auto &plan=s.plans[c];
    const auto *name=key(l,3,s,column.count);
    if(!name)return luaL_error(l,"unknown projected field");
    for(uint32_t i=0;i<column.count;++i){
        const auto &f=s.fields[column.first+i];if(strcmp(f.property->key,name))continue;
        if(!charge(l,f.bytes,2))return budget_error(l);
        const auto *wire=s.wire+size_t(row)*s.row_bytes+plan.offset+f.offset;
        if(f.property->type==schema::PropertyType::text)return push_field(l,*f.property,wire);
        uint8_t decoded[8]{};
        if(!schema::registry_wire_field_decode(*entry,f.ordinal,wire,f.bytes,decoded,sizeof(decoded)))
            return luaL_error(l,"projected field decode failed");
        return push_field(l,*f.property,decoded);
    }
    return luaL_error(l,"unknown projected field");
}
int field_value(lua_State *l){
    auto *s=active_batch(l);uint32_t row{};
    if(!index(l,1,s->count,&row))return luaL_error(l,"invalid query row");
    if(s->scoped)return scoped_field(l,*s,row);
    if(!s->projection)return luaL_error(l,"no query projection");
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
    return push_field(l,*p,s->decoded+p->offset);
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
    s->projection=nullptr;uint32_t capacity=s->limits.batch_rows;
    if(s->scoped){
        bool within=false;for(uint32_t i=0;i<required;++i)within|=s->filters[i]==s->scope_id;
        if(!within)return luaL_error(l,"required query scope missing");
        if(!parse_projection(l,3,*s))return luaL_error(l,"invalid or denied scoped projection");
        if(!projected_scratch(l,*s,&capacity))return luaL_error(l,"query scratch cannot fit one row");
    }else if(!lua_isnil(l,3)){
        const auto *name=key(l,3,*s,s->types);
        s->projection=name?schema::registry_find(s->db,name):nullptr;
        if(!s->projection)return luaL_error(l,"unknown query projection");
        projection=schema::registry_index(s->db,s->projection);
    }
    const auto terms=uint64_t(required)+excluded+1+(s->scoped?s->plan_count:0);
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
    const auto row_bytes=s->scoped?s->row_bytes:s->projection?s->projection->wire_size:0;
    // Create the protected trampoline before acquiring the native read lock.
    lua_pushvalue(l,lua_upvalueindex(1));lua_pushvalue(l,4);lua_pushcclosure(l,delivery_frame,2);
    Delivery d{l,s,lua_gettop(l)};const detail::QueryControl control{s->limits.max_rows,meter_rows,&d};
    s->running=true;
    detail::QueryResult result{};
    if(s->scoped){
        const detail::QueryRequest request{s->filters,required,s->filters+required,excluded,capacity,
            s->entities,row_bytes?s->wire:nullptr,row_bytes?s->wire_capacity:0};
        result=detail::query_execute_projected(s->db,s->id,s->workspace,request,s->plans,s->plan_count,deliver_lua,&d,&control);
    }else{
        const vng_query_v2 request{s->filters,required,s->filters+required,excluded,projection,capacity,
            s->entities,row_bytes?s->wire:nullptr,row_bytes?s->wire_capacity:0};
        result=detail::query_execute(s->db,s->id,s->workspace,request,deliver_lua,&d,&control);
    }
    s->running=false;s->projection=nullptr;s->plan_count=0;s->active_epoch=0;s->count=0;s->decoded_row=UINT32_MAX;
    if(d.error)return script::script_rethrow_protected_error(l,d.error);
    if(!script::script_charge_native_work(l,0))return budget_error(l);
    if(result.status!=VNG_OK&&result.status!=VNG_QUERY_STOP)return luaL_error(l,"%s",result.message?result.message:"query failed");
    lua_pushnumber(l,d.delivered);lua_pushboolean(l,result.status==VNG_QUERY_STOP);return 2;
}
int revoke(lua_State *l){
    auto *s=context(l);if(s->running)return luaL_error(l,"query still active");
    s->db=nullptr;s->projection=nullptr;s->plan_count=0;s->active_epoch=0;
    // Remove only this binding's public name if it is still our closure.
    // Callback environments/escaped copies keep the revoked userdata.
    lua_pushvalue(l,lua_upvalueindex(2));
    lua_rawget(l,LUA_GLOBALSINDEX);
    const bool own=lua_rawequal(l,-1,lua_upvalueindex(3));
    lua_pop(l,1);
    if(own){lua_pushvalue(l,lua_upvalueindex(2));lua_pushnil(l);lua_rawset(l,LUA_GLOBALSINDEX);}
    return 0;
}
bool install_scope(BindingState &s,const Database *db,const LuaQueryScope &scope){
    s.scoped=true;s.grant_count=scope.grant_count;s.max_columns=scope.max_columns;s.max_fields=scope.max_fields;
    uint32_t used=0;
    for(uint32_t i=0;i<scope.grant_count;++i){
        const auto &in=scope.grants[i];const auto *entry=schema::registry_find(db,in.component);
        if(!entry)return false;
        auto &g=s.grants[i];g={schema::registry_index(db,entry),used,in.field_count,in.all_fields};
        for(uint32_t f=0;f<in.field_count;++f){
            const auto *p=in.fields[f]?find_property(*entry->binding.schema,in.fields[f]):nullptr;
            if(!p)return false;
            s.allowed[used++]=uint32_t(p-entry->binding.schema->properties);
        }
        auto *first=s.allowed+g.first;algorithm::heap_sort(first,g.count,[](auto a,auto b){return a<b;});
        for(uint32_t f=1;f<g.count;++f)if(first[f-1]==first[f])return false;
    }
    algorithm::heap_sort(s.grants,s.grant_count,[](const auto &a,const auto &b){return a.component<b.component;});
    for(uint32_t i=1;i<s.grant_count;++i)if(s.grants[i-1].component==s.grants[i].component)return false;
    const auto *required=schema::registry_find(db,scope.required_scope);
    if(!required)return false;
    s.scope_id=schema::registry_index(db,required);return grant(s,s.scope_id)!=nullptr;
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
    s->wire=base+layout.wire;s->decoded=base+layout.decoded;s->wire_capacity=layout.wire_bytes;s->base_bytes=layout.total;
    if(in.scope){
        s->grants=reinterpret_cast<Grant *>(base+layout.grants);s->allowed=reinterpret_cast<uint32_t *>(base+layout.allowed);
        s->plans=reinterpret_cast<detail::QueryProjection *>(base+layout.plans);s->columns=reinterpret_cast<LuaColumn *>(base+layout.columns);
        s->fields=reinterpret_cast<LuaField *>(base+layout.fields);s->selected=reinterpret_cast<uint32_t *>(base+layout.selected);
        if(!install_scope(*s,in.db,*in.scope))luaL_error(l,"invalid query access scope");
    }
    s->id=algorithm::next_identity(next_binding_id);if(!s->id)luaL_error(l,"query identity exhausted");
    const int userdata=lua_gettop(l);
    // Build both closures and the key before pinning the private revoker.
    // The binding stays inert until final global publication succeeds.
    lua_pushstring(l,in.name);lua_pushvalue(l,userdata);lua_pushnil(l);lua_pushcclosure(l,query,2);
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
static script::ScriptStatus bind(script::ScriptVm *vm,const char *name,const Database *db,
    LuaQueryLimits limits,const LuaQueryScope *scope,LuaQueryBinding *out,char *error,size_t capacity){
    Layout layout{};
    if(!script::script_is_restricted(vm)||!name||!*name||!out||out->revoke.vm_id||out->allocated_bytes||!make_layout(db,limits,scope,&layout)){
        diagnostic(error,capacity,"invalid restricted ECSDB query binding or scratch limit");return script::SCRIPT_INVALID;
    }
    Install in{name,db,limits,layout,scope};
    const auto result=script::script_protect(vm,install,&in,error,capacity);
    if(result!=script::SCRIPT_OK||in.status!=script::SCRIPT_OK){
        // Any partial publication was inert; release the private reference.
        if(in.result.revoke.vm_id)script::script_release_ref(vm,in.result.revoke,nullptr,0);
        if(result==script::SCRIPT_OK)diagnostic(error,capacity,"query revocation reference unavailable");
        return result==script::SCRIPT_OK?in.status:result;
    }
    *out=in.result;return script::SCRIPT_OK;
}
script::ScriptStatus lua_query_bind(script::ScriptVm *vm,const char *name,const Database *db,
    LuaQueryLimits limits,LuaQueryBinding *out,char *error,size_t capacity){
    return bind(vm,name,db,limits,nullptr,out,error,capacity);
}
script::ScriptStatus lua_query_bind_scoped(script::ScriptVm *vm,const char *name,const Database *db,
    LuaQueryLimits limits,const LuaQueryScope &scope,LuaQueryBinding *out,char *error,size_t capacity){
    return bind(vm,name,db,limits,&scope,out,error,capacity);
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
