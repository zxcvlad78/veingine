#include "detail.hpp"
#include "veingine/ecsdb/lua.hpp"
#include <string.h>
extern "C" {
#include <lua.h>
}
namespace veingine::ecsdb {
namespace {
const char *string_exact(lua_State *l,int i){
    if(lua_type(l,i)!=LUA_TSTRING)return nullptr;
    size_t n{};const char *s=lua_tolstring(l,i,&n);return memchr(s,0,n)?nullptr:s;
}
DraftError set_field(lua_State *l,Draft *a,const Entry &e,const schema::Property &p,int i){
    using schema::PropertyType;
    const char *text=nullptr;const int type=lua_type(l,i);
    if(p.type==PropertyType::boolean){
        if(type!=LUA_TBOOLEAN)return DraftError::wrong_value_type;
        text=lua_toboolean(l,i)?"true":"false";
    }else if(p.type==PropertyType::text){
        if(type!=LUA_TSTRING)return DraftError::wrong_value_type;
        text=string_exact(l,i);
    }else if(type==LUA_TNUMBER){
        return schema::property_number(p,a->bytes+e.native_offset,lua_tonumber(l,i))?DraftError::none:DraftError::invalid_value;
    }else if(type==LUA_TSTRING&&(p.type==PropertyType::i64||p.type==PropertyType::u64))text=string_exact(l,i);
    else return DraftError::wrong_value_type;
    return text&&schema::property_parse(p,a->bytes+e.native_offset,text)?DraftError::none:DraftError::invalid_value;
}
bool parse(Draft *a,lua_State *l,int table,DraftDiagnostic *diagnostic){
    lua_pushnil(l);
    while(lua_next(l,table)){
        const char *key=string_exact(l,-2);
        if(!key||!*key){diagnose(diagnostic,DraftError::invalid_component_key);return false;}
        const auto *e=find_entry(a->db,key);
        if(!e){diagnose(diagnostic,DraftError::unknown_component,key);return false;}
        if(lua_type(l,-1)!=LUA_TTABLE){diagnose(diagnostic,DraftError::expected_table,key);return false;}
        if(!draft_add_entry(a,e)){diagnose(diagnostic,DraftError::duplicate_component,key);return false;}
        const int fields=lua_gettop(l);lua_pushnil(l);
        while(lua_next(l,fields)){
            const char *field=string_exact(l,-2);
            if(!field||!*field){diagnose(diagnostic,DraftError::invalid_field_key,key);return false;}
            const auto *p=find_property(*e->binding.schema,field);
            if(!p){diagnose(diagnostic,DraftError::unknown_field,key,field);return false;}
            const auto error=set_field(l,a,*e,*p,-1);
            if(error!=DraftError::none){diagnose(diagnostic,error,key,field);return false;}
            lua_pop(l,1);
        }
        if(!schema::schema_value_valid(*e->binding.schema,e->binding.schema->storage.size?a->bytes+e->native_offset:nullptr)){
            diagnose(diagnostic,DraftError::invalid_component_value,key);return false;
        }
        lua_pop(l,1);
    }
    return true;
}
}
bool draft_read_lua(Draft *a,lua_State *l,int table,DraftDiagnostic *diagnostic){
    if(diagnostic)*diagnostic={};
    if(!a||!l){diagnose(diagnostic,DraftError::invalid_argument);return false;}
    draft_reset(a);const int top=lua_gettop(l);
    if(table<0&&table>LUA_REGISTRYINDEX)table=top+table+1;
    if(table<=0||table>top||lua_type(l,table)!=LUA_TTABLE){diagnose(diagnostic,DraftError::expected_table);return false;}
    if(!lua_checkstack(l,4)){diagnose(diagnostic,DraftError::stack_limit);return false;}
    const bool ok=parse(a,l,table,diagnostic);lua_settop(l,top);if(!ok)draft_reset(a);return ok;
}
} // namespace veingine::ecsdb
