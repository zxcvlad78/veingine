#include "veingine/console/lua.hpp"
#include "veingine/script/reference.hpp"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
namespace veingine::console {
struct LuaCommand {LuaConsole *owner;script::ScriptRef ref;const schema::Schema *schema;};
struct LuaConsole {
    script::ScriptVm *vm{};LuaConfig config{};LuaCommand *commands{};uint32_t count{};
    char *text{},*output{};size_t output_capacity{},output_size{};bool evaluating{};
};
namespace {
struct Invocation {LuaCommand *command;const void *payload;char *output;size_t capacity;bool success;};
int arguments(lua_State *state,void *opaque){
    const auto &p=*static_cast<Invocation *>(opaque);auto &c=*p.command->owner;const auto *s=p.command->schema;
    lua_createtable(state,0,s?int(s->property_count):0);
    if(s)for(uint32_t i=0;i<s->property_count;++i){const auto &field=s->properties[i];
        if(!schema::property_format(field,p.payload,c.text,c.config.max_field_text_bytes))return luaL_error(state,"console field exceeds text budget");
        lua_pushstring(state,c.text);lua_setfield(state,-2,field.key);
    }return 1;
}
void results(lua_State *state,int,void *opaque){
    auto &p=*static_cast<Invocation *>(opaque);
    if(lua_type(state,1)!=LUA_TBOOLEAN||(lua_type(state,2)!=LUA_TSTRING&&!lua_isnil(state,2)))return;
    if(lua_type(state,2)==LUA_TSTRING){size_t n{};const char *text=lua_tolstring(state,2,&n);
        if(!p.capacity||n>=p.capacity||memchr(text,'\0',n))return;
        memcpy(p.output,text,n);p.output[n]='\0';}
    p.success=lua_toboolean(state,1)!=0;
}
bool execute(void *opaque,const void *payload,char *output,size_t capacity){
    auto *command=static_cast<LuaCommand *>(opaque);Invocation p{command,payload,output,capacity,false};
    char error[256]{};const auto status=script::script_call_ref(command->owner->vm,command->ref,arguments,2,results,&p,error,sizeof(error));
    if(status!=script::SCRIPT_OK&&output&&capacity)snprintf(output,capacity,"%s",error);
    return status==script::SCRIPT_OK&&p.success;
}
int print(lua_State *state){
    auto &c=*static_cast<LuaConsole *>(script::script_native_context(state));
    if(!c.evaluating)return luaL_error(state,"console_print is available only in local eval");
    size_t n{};const char *s=luaL_checklstring(state,1,&n);
    if(memchr(s,'\0',n)||!c.output_capacity||n>=c.output_capacity-c.output_size||c.output_capacity-c.output_size-n<2)
        return luaL_error(state,"console output budget exceeded");
    memcpy(c.output+c.output_size,s,n);c.output_size+=n;c.output[c.output_size++]='\n';c.output[c.output_size]='\0';return 0;
}
}
LuaConsole *console_lua_create(LuaConfig config,char *error,size_t capacity){
    if(error&&capacity)*error='\0';
    if(config.limits.policy!=script::SCRIPT_RESTRICTED||!config.limits.max_references||
       config.max_field_text_bytes<128||size_t(config.limits.max_references)>SIZE_MAX/sizeof(LuaCommand))return nullptr;
    auto *c=static_cast<LuaConsole *>(calloc(1,sizeof(LuaConsole)));if(!c)return nullptr;
    c->config=config;c->commands=static_cast<LuaCommand *>(calloc(config.limits.max_references,sizeof(LuaCommand)));
    c->text=static_cast<char *>(malloc(config.max_field_text_bytes));c->vm=script::script_create(config.limits,error,capacity);
    if(!c->commands||!c->text||!c->vm||(config.allow_local_eval&&script::script_register(c->vm,nullptr,"console_print",print,c,error,capacity)!=script::SCRIPT_OK)){
        console_lua_destroy(c);return nullptr;}
    return c;
}
void console_lua_destroy(LuaConsole *c){if(!c||c->evaluating||(c->vm&&!script::script_is_owner(c->vm)))return;script::script_destroy(c->vm);free(c->commands);free(c->text);free(c);}
Status console_lua_register(LuaConsole *c,Console *console,const char *key,const char *help,const schema::Schema *s,
                            uint64_t required,bool remember,const char *source,size_t length,char *error,size_t capacity){
    if(!c||!console||!key||!help||!source||!script::script_is_owner(c->vm)||c->evaluating)return INVALID;
    if(c->count==c->config.limits.max_references)return LIMIT;
    if(s){if(!schema::schema_valid(*s)||s->property_count>INT32_MAX)return INVALID;
        for(uint32_t i=0;i<s->property_count;++i)if(s->properties[i].text_capacity>c->config.max_field_text_bytes)return LIMIT;}
    script::ScriptRef ref{};const auto loaded=script::script_load_ref(c->vm,key,source,length,&ref,error,capacity);
    if(loaded!=script::SCRIPT_OK)return loaded==script::SCRIPT_REFERENCE_LIMIT||loaded==script::SCRIPT_MEMORY?LIMIT:FAILED;
    auto &entry=c->commands[c->count];entry={c,ref,s};
    const auto result=console_register(console,{key,help,s,required,execute,&entry,remember});
    if(result!=OK){script::script_release_ref(c->vm,ref,nullptr,0);entry={};return result;}
    ++c->count;return OK;
}
script::ScriptStatus console_lua_eval(LuaConsole *c,const char *source,size_t length,char *output,size_t capacity){
    if(output&&capacity)*output='\0';
    if(!c||!c->config.allow_local_eval||c->evaluating||!source||(!output&&capacity)||!script::script_is_owner(c->vm))return script::SCRIPT_INVALID;
    c->output=output;c->output_capacity=capacity;c->output_size=0;c->evaluating=true;
    char error[256]{};const auto status=script::script_load(c->vm,"local console",source,length,error,sizeof(error));
    c->evaluating=false;c->output=nullptr;c->output_capacity=c->output_size=0;
    if(status!=script::SCRIPT_OK&&output&&capacity)snprintf(output,capacity,"%s",error);
    return status;
}
} // namespace veingine::console
