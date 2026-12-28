#include "client/ui/console_model.hpp"
#include <stdio.h>
#include <string.h>
using namespace veingine::examples::veinbash;
using namespace veingine::examples::veinbash::client;
#define CHECK(v) do{if(!(v)){fprintf(stderr,"Console model assertion %d: %s\n",__LINE__,#v);return 1;}}while(0)
int main(){
    ConsoleSettings s{};s.enabled=true;s.local_eval=true;s.line_bytes=2048;s.history_entries=3;s.scrollback_rows=8;s.commands=8;s.fields=4;
    strcpy(s.prompt,"> ");s.lua_memory_kib=512;s.lua_source_bytes=1024;s.lua_instructions=10000;s.lua_references=4;
    ConsoleCommandAsset def{"custom","A local test","custom.lua"};
    s.custom_count=1;s.custom=&def;
    auto *m=console_model_create(s,nullptr,nullptr);CHECK(m);
    constexpr char source[]="return function(args) return true, 'custom result' end";
    CHECK(console_model_register(m,def,nullptr,source,sizeof(source)-1));
    ConsoleCommandAsset duplicate{"echo","duplicate","custom.lua"};CHECK(!console_model_register(m,duplicate,nullptr,source,sizeof(source)-1));
    auto line=[&](const char *text){strcpy(console_model_line(m),text);return console_model_submit(m);};
    auto output=[&](const char *text){const auto *row=console_model_row(m,0);return row&&!strcmp(row,text);};
    strcpy(console_model_line(m),"ec");CHECK(console_model_complete(m)&&!strcmp(console_model_line(m),"echo "));
    strcpy(console_model_line(m),"echo te");CHECK(console_model_complete(m)&&!strcmp(console_model_line(m),"echo text="));
    CHECK(line("echo text=\"Hello world\"")&&output("Hello world"));
    CHECK(console_model_history(m,true)&&!strcmp(console_model_line(m),"echo text=\"Hello world\""));
    CHECK(console_model_history(m,false)&&!*console_model_line(m));
    CHECK(line("custom")&&output("custom result"));
    CHECK(line("lua code=\"console_print(42)\"")&&output("42"));
    CHECK(line("lua code=\"while true do end\"")&&console_model_rows(m)>0);
    CHECK(line("does_not_exist")&&output("Unknown command"));
    const auto full=console_model_window(m);CHECK(full.count==s.scrollback_rows&&full.next>full.count);
    for(uint32_t i=0;i<2*s.scrollback_rows;++i){char row[32]{};snprintf(row,sizeof(row),"row-%u",i);console_model_log(m,row);}
    const auto wrapped=console_model_window(m);CHECK(wrapped.count==s.scrollback_rows&&wrapped.next==full.next+2*s.scrollback_rows);
    for(uint32_t i=0;i<wrapped.count;++i){char row[32]{};snprintf(row,sizeof(row),"row-%u",2*s.scrollback_rows-1-i);CHECK(!strcmp(console_model_row(m,i),row));}
    CHECK(line("clear")&&console_model_rows(m)==0);
    const auto cleared=console_model_window(m);CHECK(cleared.next==wrapped.next+2&&!cleared.count);
    console_model_log(m,"after clear");const auto next=console_model_window(m);CHECK(next.next==cleared.next+1&&next.count==1&&output("after clear"));
    console_model_destroy(m);
    s.local_eval=false;s.custom_count=1;m=console_model_create(s,nullptr,nullptr);CHECK(m);
    CHECK(console_model_register(m,def,nullptr,source,sizeof(source)-1));
    CHECK(line("custom")&&output("custom result"));
    constexpr char schema_text[]="veingine-schema\t1\ncomponent\tconsole.typed\tTyped\tsparse\toptional\nfield\tidentity\tIdentity\tu64\t0\nfield\tlabel\tLabel\ttext:32\tExample\nend\n";
    char error[128]{};
    auto *file=veingine::schema::schema_file_decode(schema_text,sizeof(schema_text)-1,{},error,sizeof(error));CHECK(file);
    uint32_t count{};const auto *args=veingine::schema::schema_file_data(file,&count);CHECK(args&&count==1);
    ConsoleCommandAsset typed{"typed","Typed command","typed.lua","typed.txt"};
    constexpr char typed_source[]="return function(args) return true,args.identity..'/'..args.label end";
    CHECK(console_model_register(m,typed,args,typed_source,sizeof(typed_source)-1));
    strcpy(console_model_line(m),"typed ident");CHECK(console_model_complete(m)&&!strcmp(console_model_line(m),"typed identity="));
    CHECK(line("typed identity=18446744073709551615 label=example")&&output("18446744073709551615/example"));
    CHECK(line("typed identity=18446744073709551616 label=example")&&output("Invalid typed arguments; use Tab for field names"));
    CHECK(line("typed identity=1")&&output("Invalid typed arguments; use Tab for field names"));
    CHECK(line("typed identity=1 label=a label=b")&&output("Invalid typed arguments; use Tab for field names"));
    CHECK(line("lua")&&output("Unknown command"));
    console_model_destroy(m);veingine::schema::schema_file_destroy(file);return 0;
}
