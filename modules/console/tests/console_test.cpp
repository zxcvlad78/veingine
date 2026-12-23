#include "veingine/console/console.hpp"
#include "veingine/console/lua.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
namespace c=veingine::console;
namespace s=veingine::schema;
namespace e=veingine::ecs;
static void check(bool valid,const char *msg){if(!valid){fprintf(stderr,"console: %s\n",msg);exit(1);}}
struct alignas(64) Arguments {uint64_t number;char text[32];float gain;bool enabled;};
static bool validate(const void *p){const auto &a=*static_cast<const Arguments *>(p);return a.gain>=0&&a.gain<=1&&a.number>0;}
static constexpr s::Property properties[]{
    {"number","Number",s::PropertyType::u64,offsetof(Arguments,number),0},
    {"text","Text",s::PropertyType::text,offsetof(Arguments,text),sizeof(Arguments::text)},
    {"gain","Gain",s::PropertyType::f32,offsetof(Arguments,gain),0},
    {"enabled","Enabled",s::PropertyType::boolean,offsetof(Arguments,enabled),0}};
static const s::Schema arguments{"test.console","Arguments",properties,nullptr,{sizeof(Arguments),alignof(Arguments),e::ECS_ARCHETYPE},4,false,validate,1};
struct Probe{c::Console *console{};uint32_t calls{};Arguments last{};};
static bool execute(void *p,const void *payload,char *out,size_t cap){
    auto &probe=*static_cast<Probe *>(p);++probe.calls;
    if(payload){check(!(uintptr_t(payload)%alignof(Arguments)),"aligned native arguments");probe.last=*static_cast<const Arguments *>(payload);}
    check(c::console_execute(probe.console,"hello",5,0,nullptr,0)==c::INVALID,"reject callback reentry");
    if(out&&cap)snprintf(out,cap,"ok");
    return true;
}
static bool fail(void *,const void *,char *,size_t){return false;}
static void lua_commands(){
    namespace script=veingine::script;
    char output[128]{};auto *console=c::console_create({4,4,0,128,sizeof(Arguments),alignof(Arguments)});
    check(console,"Lua console registry");
    const script::ScriptLimits limits{1024*1024,4096,10000,4,script::SCRIPT_RESTRICTED};
    auto *lua=c::console_lua_create({limits,128,false},output,sizeof(output));check(lua,"restricted Lua console");
    const char *source="return function(args) return true,args.number..\":\"..args.text end";
    const char *spin="return function(args) while true do end end";
    const char *unsafe="return function(args) return true,type(ffi)..\":\"..type(os)..\":\"..type(io) end";
    check(c::console_lua_register(lua,console,"custom.echo","Registered Lua command",&arguments,4,false,source,strlen(source),output,sizeof(output))==c::OK&&
          c::console_lua_register(lua,console,"custom.echo","Duplicate",&arguments,4,false,source,strlen(source),output,sizeof(output))==c::DUPLICATE&&
          c::console_lua_register(lua,console,"custom.spin","Budget",nullptr,0,false,spin,strlen(spin),output,sizeof(output))==c::OK&&
          c::console_lua_register(lua,console,"custom.inspect","Restricted",nullptr,0,false,unsafe,strlen(unsafe),output,sizeof(output))==c::OK,"actual Lua refs registered and duplicate rollback");
    auto run=[&](const char *line,uint64_t access=0){return c::console_execute(console,line,strlen(line),access,output,sizeof(output));};
    check(run("custom.echo number=18446744073709551615 text=hello gain=1 enabled=true",0)==c::DENIED&&
          run("custom.echo number=18446744073709551615 text=hello gain=1 enabled=true",4)==c::OK&&!strcmp(output,"18446744073709551615:hello"),"Lua exact integer and permission");
    check(run("custom.inspect")==c::OK&&!strcmp(output,"nil:nil:nil")&&run("custom.spin")==c::FAILED&&strstr(output,"budget"),"restricted globals and instruction quota");
    check(c::console_lua_eval(lua,"x=1",3,output,sizeof(output))==script::SCRIPT_INVALID,"eval disabled by default");
    c::console_destroy(console);c::console_lua_destroy(lua);
    lua=c::console_lua_create({limits,128,true},output,sizeof(output));check(lua,"explicit local eval");
    const char *eval="console_print(2+3)";check(c::console_lua_eval(lua,eval,strlen(eval),output,sizeof(output))==script::SCRIPT_OK&&!strcmp(output,"5\n"),"actual local eval output");
    const char *overflow="console_print(string.rep(\"a\",500))";check(c::console_lua_eval(lua,overflow,strlen(overflow),output,sizeof(output))!=script::SCRIPT_OK,"bounded eval output");
    const char *escape="return require(\"ffi\")";check(c::console_lua_eval(lua,escape,strlen(escape),output,sizeof(output))!=script::SCRIPT_OK,"no FFI require");
    c::console_lua_destroy(lua);
}
int main(){
    lua_commands();
    check(!c::console_create({0,4,0,128,64,64})&&!c::console_create({5,4,UINT32_MAX,SIZE_MAX,64,64})&&!c::console_create({5,4,0,128,64,3}),"invalid budgets");
    auto *console=c::console_create({4,4,2,128,sizeof(Arguments),alignof(Arguments)});check(console,"create");Probe probe{console};
    check(c::console_register(console,{"secret.change","Restricted",&arguments,4,execute,&probe,true})==c::OK&&
          c::console_register(console,{"hello","Greeting",nullptr,0,execute,&probe,true})==c::OK&&
          c::console_register(console,{"hide","Private history",nullptr,0,execute,&probe,false})==c::OK&&
          c::console_register(console,{"fail","Fails",nullptr,0,fail,nullptr,true})==c::OK&&
          c::console_register(console,{"hello","Duplicate",nullptr,0,execute,&probe,true})==c::DUPLICATE&&
          c::console_register(console,{"extra","Full",nullptr,0,execute,&probe,true})==c::LIMIT&&
          c::console_register(console,{"bad key","Invalid",nullptr,0,execute,&probe,true})==c::INVALID,"registration and capacity");
    const c::Command *suggestions[4]{};
    check(c::console_complete(console,"",0,0,suggestions,4)==3&&!strcmp(suggestions[0]->key,"fail")&&!strcmp(suggestions[1]->key,"hello")&&
          c::console_complete(console,"sec",3,0,suggestions,4)==0&&c::console_complete(console,"sec",3,4,suggestions,1)==1&&suggestions[0]->arguments==&arguments,
          "completion and help use permission filtered descriptors and typed fields");
    const s::Property *fields[4]{};
    check(c::console_complete_fields(console,"secret.change","n",1,0,fields,4)==0&&
          c::console_complete_fields(console,"secret.change","n",1,4,fields,4)==1&&fields[0]==properties&&fields[0]->type==s::PropertyType::u64,
          "field completion returns original typed property, not hidden descriptors");
    char text[16]{};auto run=[&](const char *line,uint64_t access=0){return c::console_execute(console,line,strlen(line),access,text,sizeof(text));};
    check(run("bogus")==c::UNKNOWN&&run("secret.change") ==c::DENIED&&run("hello x=1")==c::ARGUMENTS&&run("fail")==c::FAILED&&!probe.calls&&!c::console_history_count(console),"unknown, permissions, arity, failed callback no history");
    const char *invalid[]{"secret.change number=0 text=a gain=1 enabled=true","secret.change number=1 number=2 text=a gain=1 enabled=true",
        "secret.change text=a gain=1 enabled=true","secret.change number=18446744073709551616 text=a gain=1 enabled=true",
        "secret.change number=1 text=a gain=nan enabled=true","secret.change number=1 text=a gain=2 enabled=true",
        "secret.change number=1 text=\"a gain=1 enabled=true","secret.change number=1 text=\"a\"b gain=1 enabled=true",
        "secret.change number=1 text=\"bad\\q\" gain=1 enabled=true","secret.change number=1 x=a gain=1 enabled=true",
        "secret.change number=1 text=a gain=1 enabled=1","secret.change number=1 text=abcdefghijklmnopqrstuvwxyz01234567 gain=1 enabled=true"};
    for(auto line:invalid)check(run(line,4)==c::ARGUMENTS,"malformed or invalid typed argument");
    const char embedded[]{'h','e','l','l','o','\0','x'};
    char long_line[128];memset(long_line,'x',sizeof(long_line));
    check(c::console_execute(console,embedded,sizeof(embedded),0,text,sizeof(text))==c::INVALID&&
          c::console_execute(console,long_line,sizeof(long_line),0,text,sizeof(text))==c::LIMIT&&
          run("hello\nhello")==c::INVALID&&!probe.calls,"bounded input and controls");
    const char *valid=" secret.change enabled=true text=\"two \\\"quoted\\\" words\" gain=0.25 number=18446744073709551615";
    check(run(valid,4)==c::OK&&probe.calls==1&&probe.last.enabled&&probe.last.number==UINT64_MAX&&probe.last.gain==.25f&&
          !strcmp(probe.last.text,"two \"quoted\" words")&&!strcmp(text,"ok")&&!strcmp(c::console_history(console,0),valid),"actual native custom callback exact typed values");
    check(run("hello")==c::OK&&run("hello")==c::OK&&run("hide")==c::OK&&c::console_history_count(console)==2&&
          !strcmp(c::console_history(console,0),"hello")&&!strcmp(c::console_history(console,1),valid),"dedup and no sensitive history");
    check(run("hello ")==c::OK&&c::console_history_count(console)==2&&!strcmp(c::console_history(console,0),"hello ")&&
          !strcmp(c::console_history(console,1),"hello")&&!c::console_history(console,2),"bounded history wraps newest first");
    c::console_destroy(console);puts("bounded console registry, schema parser, permissions, history, completion PASS");
}
