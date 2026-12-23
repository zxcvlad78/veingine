#include "detail.hpp"
#include "veingine/ecsdb/lua.hpp"
#include <math.h>
#include <locale.h>
#include <stdio.h>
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
const schema::Property *property(const schema::Schema &s,const char *key){
    if(!key)return nullptr;
    for(uint32_t i=0;i<s.property_count;++i)if(!strcmp(key,s.properties[i].key))return s.properties+i;
    return nullptr;
}
bool set_field(lua_State *l,Draft *a,const Entry &e,const schema::Property &p,int i){
    using schema::PropertyType;
    const char *text=nullptr;char number[64];const int type=lua_type(l,i);
    if(p.type==PropertyType::boolean){if(type!=LUA_TBOOLEAN)return false;text=lua_toboolean(l,i)?"true":"false";}
    else if(p.type==PropertyType::text){text=string_exact(l,i);}
    else if(type==LUA_TNUMBER){
        const double n=lua_tonumber(l,i);if(!isfinite(n))return false;
        const bool integer=p.type!=PropertyType::f32&&p.type!=PropertyType::f64;
        if(integer&&(trunc(n)!=n||fabs(n)>9007199254740991.0))return false;
        locale_t locale=newlocale(LC_NUMERIC_MASK,"C",nullptr);if(!locale)return false;
        const locale_t previous=uselocale(locale);
        if(!previous){freelocale(locale);return false;}
        const int length=snprintf(number,sizeof(number),integer?"%.0f":"%.17g",n);
        uselocale(previous);freelocale(locale);
        if(length<=0||size_t(length)>=sizeof(number))return false;
        text=number;
    }else if(type==LUA_TSTRING&&(p.type==PropertyType::i64||p.type==PropertyType::u64))text=string_exact(l,i);
    return text&&schema::property_parse(p,a->bytes+e.offset,text);
}
bool parse(Draft *a,lua_State *l,int table){
    lua_pushnil(l);
    while(lua_next(l,table)){
        const auto *e=find_entry(a->db,string_exact(l,-2));
        if(!e||lua_type(l,-1)!=LUA_TTABLE||!draft_add_entry(a,e))return false;
        const int fields=lua_gettop(l);lua_pushnil(l);
        while(lua_next(l,fields)){
            const auto *p=property(*e->binding.schema,string_exact(l,-2));
            if(!p||!set_field(l,a,*e,*p,-1))return false;
            lua_pop(l,1);
        }
        if(!schema::schema_value_valid(*e->binding.schema,e->binding.schema->storage.size?a->bytes+e->offset:nullptr))return false;
        lua_pop(l,1);
    }
    return true;
}
}
bool draft_read_lua(Draft *a,lua_State *l,int table){
    if(!a||!l)return false;
    draft_reset(a);const int top=lua_gettop(l);
    if(table<0&&table>LUA_REGISTRYINDEX)table=top+table+1;
    if(table<=0||table>top||lua_type(l,table)!=LUA_TTABLE||!lua_checkstack(l,4))return false;
    const bool ok=parse(a,l,table);lua_settop(l,top);if(!ok)draft_reset(a);return ok;
}
} // namespace veingine::ecsdb
