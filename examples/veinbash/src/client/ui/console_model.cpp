#include "client/ui/console_model.hpp"
#include "veingine/console/console.hpp"
#include "veingine/console/lua.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::client {
namespace co=veingine::console;
namespace {
constexpr uint64_t local_permission=1u,local_eval_permission=2u;

}
struct ConsoleModel {
    co::Console *core{};
    co::LuaConsole *lua{};
    ConsoleStatusProbe probe{};void *context{};
    char *storage{},*line{},*draft{},*output{},*rows{};
    size_t bytes{};
    uint32_t row_capacity{},row_count{},head{},history_position{};
    uint64_t row_next{};
    uint32_t command_capacity{},field_capacity{};
    const co::Command **commands{};const schema::Property **fields{};
    uint64_t permissions{};
    char prompt[sizeof(ConsoleSettings::prompt)]{};
    schema::Property echo_field{},lua_field{};
    schema::Schema echo_schema{},lua_schema{};
};
namespace {
void append(ConsoleModel &m,const char *text,size_t size){
    if(!text||m.row_next==UINT64_MAX)return;
    const size_t n=size<m.bytes-1?size:m.bytes-1;
    auto *row=m.rows+size_t(m.head)*m.bytes;
    for(size_t i=0;i<n;++i){const unsigned char ch=text[i];row[i]=ch<32||ch==127?' ':char(ch);}
    row[n]=0;
    if(m.row_count<m.row_capacity)++m.row_count;
    m.head=(m.head+1)%m.row_capacity;++m.row_next;
}
bool copy_text(char *dst,size_t cap,const char *s){
    if(!s)return false;
    const size_t n=strlen(s);if(n>=cap)return false;memcpy(dst,s,n+1);return true;
}
bool clear(void *ctx,const void *,char *,size_t){
    auto &m=*static_cast<ConsoleModel *>(ctx);m.row_count=m.head=0;if(m.row_next!=UINT64_MAX)++m.row_next;return true;
}
bool echo(void *,const void *payload,char *out,size_t cap){return copy_text(out,cap,static_cast<const char *>(payload));}
bool status(void *ctx,const void *,char *out,size_t cap){
    auto &m=*static_cast<ConsoleModel *>(ctx);
    return m.probe?m.probe(m.context,out,cap):copy_text(out,cap,"Local console");
}
bool help(void *ctx,const void *,char *,size_t){
    auto &m=*static_cast<ConsoleModel *>(ctx);
    const auto n=co::console_complete(m.core,"",0,m.permissions,m.commands,m.command_capacity);
    for(uint32_t i=0;i<n;++i){
        snprintf(m.output,m.bytes,"%s - %s",m.commands[i]->key,m.commands[i]->help);console_model_log(&m,m.output);
        const auto *args=m.commands[i]->arguments;
        if(args)for(uint32_t j=0;j<args->property_count;++j){
            snprintf(m.output,m.bytes,"  %s= (%s)",args->properties[j].key,args->properties[j].label);console_model_log(&m,m.output);
        }
    }
    *m.output=0;return true;
}
bool eval(void *ctx,const void *payload,char *out,size_t cap){
    auto &m=*static_cast<ConsoleModel *>(ctx);const auto *arg=static_cast<const char *>(payload);
    return co::console_lua_eval(m.lua,arg,strlen(arg),out,cap)==script::SCRIPT_OK;
}
const char *status_name(co::Status s){
    switch(s){case co::OK:return "OK";case co::INVALID:return "Invalid console input";case co::LIMIT:return "Console budget exceeded";
    case co::DUPLICATE:return "Duplicate command";case co::UNKNOWN:return "Unknown command";case co::DENIED:return "Permission denied";
    case co::ARGUMENTS:return "Invalid typed arguments; use Tab for field names";case co::FAILED:return "Command failed";}
    return "Unknown console status";
}
}
ConsoleModel *console_model_create(const ConsoleSettings &s,ConsoleStatusProbe probe,void *context){
    if(!s.enabled||s.line_bytes<64||s.line_bytes>4096||!s.history_entries||!s.scrollback_rows||s.commands<5||!s.fields)return nullptr;
    auto *m=static_cast<ConsoleModel *>(calloc(1,sizeof(ConsoleModel)));if(!m)return nullptr;
    m->row_next=1;m->bytes=size_t(s.line_bytes)+1;m->row_capacity=s.scrollback_rows;m->command_capacity=s.commands;m->field_capacity=s.fields;
    if(size_t(m->row_capacity)>SIZE_MAX/m->bytes-3){console_model_destroy(m);return nullptr;}
    m->storage=static_cast<char *>(calloc(size_t(m->row_capacity)+3,m->bytes));
    m->commands=static_cast<const co::Command **>(calloc(s.commands,sizeof(*m->commands)));
    m->fields=static_cast<const schema::Property **>(calloc(s.fields,sizeof(*m->fields)));
    m->core=co::console_create({s.commands,s.fields,s.history_entries,m->bytes,m->bytes,alignof(void *)});
    if(!m->storage||!m->commands||!m->fields||!m->core){console_model_destroy(m);return nullptr;}
    m->line=m->storage;m->draft=m->line+m->bytes;m->output=m->draft+m->bytes;m->rows=m->output+m->bytes;
    m->probe=probe;m->context=context;m->permissions=local_permission;
    memcpy(m->prompt,s.prompt,sizeof(m->prompt));m->prompt[sizeof(m->prompt)-1]=0;
    if(s.local_eval||s.custom_count){
        const script::ScriptLimits limits{size_t(s.lua_memory_kib)*1024,s.lua_source_bytes,int(s.lua_instructions),s.lua_references,script::SCRIPT_RESTRICTED};
        m->lua=co::console_lua_create({limits,m->bytes<128?128:m->bytes,s.local_eval},m->output,m->bytes);
        if(!m->lua){console_model_destroy(m);return nullptr;}
        if(s.local_eval)m->permissions|=local_eval_permission;
    }
    const size_t code_capacity=size_t(s.lua_source_bytes)+1<m->bytes?size_t(s.lua_source_bytes)+1:m->bytes;
    m->echo_field={"text","Text",schema::PropertyType::text,0,m->bytes};
    m->lua_field={"code","Lua source",schema::PropertyType::text,0,code_capacity};
    m->echo_schema={"console.echo","Echo",&m->echo_field,nullptr,{m->bytes,alignof(char),ecs::ECS_SPARSE},1,false};
    m->lua_schema={"console.lua","Local Lua",&m->lua_field,nullptr,{code_capacity,alignof(char),ecs::ECS_SPARSE},1,false};
    const co::Command commands[]{{"help","List permitted commands and original schema fields",nullptr,local_permission,help,m,false},
        {"clear","Clear local output",nullptr,local_permission,clear,m,false},
        {"status","Read local client status",nullptr,local_permission,status,m,true},
        {"echo","Print text", &m->echo_schema,local_permission,echo,m,true}};
    for(const auto &c:commands)if(co::console_register(m->core,c)!=co::OK){console_model_destroy(m);return nullptr;}
    if(s.local_eval&&co::console_register(m->core,{"lua","Evaluate limited local Lua; no file/network/world natives",&m->lua_schema,local_eval_permission,eval,m,false})!=co::OK){
        console_model_destroy(m);return nullptr;
    }
    *m->output=0;return m;
}
bool console_model_register_local(ConsoleModel *m,const char *key,const char *help,co::Execute callback,void *context,const schema::Schema *arguments){
    return m&&co::console_register(m->core,{key,help,arguments,local_permission,callback,context,false})==co::OK;
}
bool console_model_register(ConsoleModel *m,const ConsoleCommandAsset &entry,const schema::Schema *arguments,const char *source,size_t bytes){
    if(!m||!m->lua||!source)return false;
    return co::console_lua_register(m->lua,m->core,entry.key,entry.help,arguments,local_permission,true,source,bytes,m->output,m->bytes)==co::OK;
}
void console_model_destroy(ConsoleModel *m){
    if(!m)return;
    co::console_destroy(m->core);co::console_lua_destroy(m->lua);
    free(m->storage);free(m->commands);free(m->fields);free(m);
}
char *console_model_line(ConsoleModel *m){return m?m->line:nullptr;}
size_t console_model_line_capacity(const ConsoleModel *m){return m?m->bytes:0;}
void console_model_changed(ConsoleModel *m){if(m)m->history_position=0;}
void console_model_log(ConsoleModel *m,const char *text){
    if(!m||!text)return;
    for(const char *p=text;*p;){
        const char *end=strchr(p,'\n');if(!end)end=p+strlen(p);
        append(*m,p,size_t(end-p));p=*end?end+1:end;
    }
}
ConsoleRows console_model_window(const ConsoleModel *m){return m?ConsoleRows{m->row_next,m->row_count}:ConsoleRows{};}
uint32_t console_model_rows(const ConsoleModel *m){return console_model_window(m).count;}
const char *console_model_row(const ConsoleModel *m,uint32_t newest){
    if(!m||newest>=m->row_count)return nullptr;
    const auto index=(m->head+m->row_capacity-1-newest)%m->row_capacity;
    return m->rows+size_t(index)*m->bytes;
}
bool console_model_submit(ConsoleModel *m){
    if(!m)return false;
    const char *end=static_cast<const char *>(memchr(m->line,0,m->bytes));if(!end)return false;
    const size_t n=size_t(end-m->line);if(!n)return true;
    // Display key only (never copy script source or arbitrary arguments into output history).
    size_t begin=0;while(begin<n&&(m->line[begin]==' '||m->line[begin]=='\t'))++begin;
    size_t end_key=begin;while(end_key<n&&m->line[end_key]!=' '&&m->line[end_key]!='\t')++end_key;
    const size_t key=end_key-begin;
    if(key){
        snprintf(m->output,m->bytes,"%s%.*s",m->prompt,int(key),m->line+begin);
        console_model_log(m,m->output);
    }
    const auto result=co::console_execute(m->core,m->line,n,m->permissions,m->output,m->bytes);
    if(result!=co::OK)console_model_log(m,status_name(result));
    if(*m->output)console_model_log(m,m->output);
    else if(result==co::OK&&key==3&&!memcmp(m->line+begin,"lua",3))console_model_log(m,"OK");
    *m->line=0;m->history_position=0;*m->draft=0;return true;
}
bool console_model_history(ConsoleModel *m,bool older){
    if(!m)return false;
    const uint32_t count=co::console_history_count(m->core);
    if(older){
        if(m->history_position>=count)return false;
        if(!m->history_position&&!copy_text(m->draft,m->bytes,m->line))return false;
        const auto *line=co::console_history(m->core,m->history_position);
        if(!copy_text(m->line,m->bytes,line))return false;
        ++m->history_position;return true;
    }
    if(!m->history_position)return false;
    --m->history_position;
    return copy_text(m->line,m->bytes,m->history_position?co::console_history(m->core,m->history_position-1):m->draft);
}
bool console_model_complete(ConsoleModel *m){
    if(!m)return false;
    char *line=m->line;const auto *end=static_cast<const char *>(memchr(line,0,m->bytes));if(!end)return false;
    const size_t length=size_t(end-line);
    size_t key_end=0;while(key_end<length&&line[key_end]!=' '&&line[key_end]!='\t')++key_end;
    if(key_end==length){
        const auto n=co::console_complete(m->core,line,length,m->permissions,m->commands,m->command_capacity);
        if(n==1){const auto *key=m->commands[0]->key;const size_t size=strlen(key);
            if(size+2>m->bytes)return false;
            memcpy(line,key,size);line[size]=' ';line[size+1]=0;console_model_changed(m);return true;}
        for(uint32_t i=0;i<n;++i)console_model_log(m,m->commands[i]->key);
        return false;
    }
    // Completion is token-prefix assistance only, not a second command parser.
    // Decline inside a quoted value or a partially typed field value.
    bool quoted=false,escaped=false;size_t token=key_end;
    for(size_t i=key_end+1;i<length;++i){
        const char ch=line[i];
        if(escaped){escaped=false;continue;}
        if(quoted&&ch=='\\'){escaped=true;continue;}
        if(ch=='"'){quoted=!quoted;continue;}
        if(!quoted&&(ch==' '||ch=='\t'))token=i;
    }
    if(quoted||escaped)return false;
    ++token;
    if(memchr(line+token,'=',length-token))return false;
    const char saved=line[key_end];line[key_end]=0;
    const auto n=co::console_complete_fields(m->core,line,line+token,length-token,m->permissions,m->fields,m->field_capacity);
    line[key_end]=saved;
    if(n==1){
        const char *field=m->fields[0]->key;const size_t size=strlen(field);
        if(size+2>m->bytes-token)return false;
        memcpy(line+token,field,size);line[token+size]='=';line[token+size+1]=0;console_model_changed(m);return true;
    }
    for(uint32_t i=0;i<n;++i)console_model_log(m,m->fields[i]->key);
    return false;
}
}
