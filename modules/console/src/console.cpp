#include "veingine/console/console.hpp"
#include "veingine/memory/aligned.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::console {
struct Console {
    Config config{};Command *commands{};uint32_t count{},history_count{},history_next{};
    char *line{},*history{};void *native{};uint8_t *seen{};bool busy{};
};
namespace {
bool allowed(const Command &c,uint64_t permissions){return (permissions&c.required)==c.required;}
bool whitespace(char ch){return ch==' '||ch=='\t';}
bool valid_key(const char *s){
    if(!s||!*s)return false;
    for(;*s;++s)if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||*s=='.'||*s=='_'||*s=='-'))return false;
    return true;
}
bool power_of_two(size_t n){return n&&!(n&(n-1));}
uint32_t lower(const Console &c,const char *key){uint32_t lo=0,hi=c.count;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(strcmp(c.commands[mid].key,key)<0)lo=mid+1;else hi=mid;}return lo;}
void remember(Console &c,const char *line,size_t length){
    if(!c.config.history_entries)return;
    if(c.history_count){const auto *last=console_history(&c,0);if(strlen(last)==length&&!memcmp(last,line,length))return;}
    auto *dst=c.history+size_t(c.history_next)*c.config.max_line_bytes;
    memmove(dst,line,length);dst[length]='\0';
    if(c.history_count<c.config.history_entries)++c.history_count;
    if(++c.history_next==c.config.history_entries)c.history_next=0;
}
void skip(char *&p){while(whitespace(*p))++p;}
// Tokenize in place. Quoted values may use only escaped quote/backslash;
// controls, unclosed quotes and trailing non-space text are rejected.
bool value_token(char *&p,char **out){
    if(*p=='"'){
        char *dst=++p;*out=dst;
        while(*p&&*p!='"'){
            if(*p=='\\'){++p;if(*p!='\\'&&*p!='"')return false;}
            *dst++=*p++;
        }
        if(*p!='"')return false;
        ++p;if(*p&&!whitespace(*p))return false;
        *dst='\0';skip(p);return true;
    }
    if(!*p||whitespace(*p))return false;
    *out=p;while(*p&&!whitespace(*p)){if(*p=='"'||*p=='\\')return false;++p;}
    if(*p){*p++='\0';skip(p);}return true;
}
bool arguments(Console &c,const Command &command,char *p){
    if(!command.arguments)return !*p;
    const auto &s=*command.arguments;
    if(s.storage.size)memset(c.native,0,s.storage.size);
    if(s.property_count)memset(c.seen,0,s.property_count);
    uint32_t parsed=0;
    while(*p){
        char *name=p;while(*p&&*p!='='&&!whitespace(*p))++p;
        if(*p!='='||p==name)return false;
        *p++='\0';uint32_t i=0;
        while(i<s.property_count&&strcmp(s.properties[i].key,name))++i;
        if(i==s.property_count||c.seen[i])return false;
        char *value{};if(!value_token(p,&value)||!schema::property_parse(s.properties[i],c.native,value))return false;
        c.seen[i]=1;++parsed;
    }
    return parsed==s.property_count&&schema::schema_value_valid(s,s.storage.size?c.native:nullptr);
}
}
Console *console_create(Config config){
    if(!config.max_commands||!config.max_fields||config.max_line_bytes<2||!config.max_native_bytes||
       config.native_alignment<alignof(void *)||!power_of_two(config.native_alignment)||
       size_t(config.max_commands)>SIZE_MAX/sizeof(Command)||
       (config.history_entries&&size_t(config.history_entries)>SIZE_MAX/config.max_line_bytes))return nullptr;
    auto *c=static_cast<Console *>(calloc(1,sizeof(Console)));if(!c)return nullptr;
    c->config=config;c->commands=static_cast<Command *>(calloc(config.max_commands,sizeof(Command)));
    c->line=static_cast<char *>(malloc(config.max_line_bytes));c->seen=static_cast<uint8_t *>(malloc(config.max_fields));
    if(config.history_entries)c->history=static_cast<char *>(malloc(size_t(config.history_entries)*config.max_line_bytes));
    c->native=memory::allocate_aligned(config.max_native_bytes,config.native_alignment);
    if(!c->native||!c->commands||!c->line||!c->seen||
       (config.history_entries&&!c->history)){console_destroy(c);return nullptr;}
    return c;
}
void console_destroy(Console *c){if(!c||c->busy)return;free(c->commands);free(c->line);free(c->history);free(c->seen);memory::free_aligned(c->native);free(c);}
Status console_register(Console *c,const Command &command){
    if(!c||c->busy||!valid_key(command.key)||!command.help||!command.execute||strlen(command.key)>=c->config.max_line_bytes)return INVALID;
    if(command.arguments){const auto &s=*command.arguments;
        if(!schema::schema_valid(s)||s.storage.size>c->config.max_native_bytes||s.storage.alignment>c->config.native_alignment||s.property_count>c->config.max_fields)return INVALID;
        for(uint32_t i=0;i<s.property_count;++i)if(!valid_key(s.properties[i].key))return INVALID;
    }
    const uint32_t at=lower(*c,command.key);
    if(at<c->count&&!strcmp(c->commands[at].key,command.key))return DUPLICATE;
    if(c->count==c->config.max_commands)return LIMIT;
    memmove(c->commands+at+1,c->commands+at,size_t(c->count-at)*sizeof(Command));c->commands[at]=command;++c->count;return OK;
}
Status console_execute(Console *c,const char *line,size_t length,uint64_t permissions,char *output,size_t capacity){
    if(output&&capacity)*output='\0';
    if(!c||c->busy||!line||!length||(!output&&capacity))return INVALID;
    if(length>=c->config.max_line_bytes)return LIMIT;
    // Deliberately admit tab (token whitespace), never other C0/DEL bytes.
    for(size_t i=0;i<length;++i){const auto ch=static_cast<unsigned char>(line[i]);if((ch<32&&ch!='\t')||ch==127)return INVALID;}
    memcpy(c->line,line,length);c->line[length]='\0';char *p=c->line;skip(p);if(!*p)return INVALID;
    char *key=p;while(*p&&!whitespace(*p))++p;
    if(*p){*p++='\0';skip(p);}if(!valid_key(key))return INVALID;
    const uint32_t i=lower(*c,key);if(i==c->count||strcmp(c->commands[i].key,key))return UNKNOWN;
    const auto &command=c->commands[i];if(!allowed(command,permissions))return DENIED;
    if(!arguments(*c,command,p))return ARGUMENTS;
    c->busy=true;const bool ok=command.execute(command.context,command.arguments&&command.arguments->storage.size?c->native:nullptr,output,capacity);c->busy=false;
    if(output&&capacity)output[capacity-1]='\0';
    if(!ok)return FAILED;
    if(command.remember)remember(*c,line,length);
    return OK;
}
uint32_t console_complete(const Console *c,const char *prefix,size_t length,uint64_t permissions,const Command **out,uint32_t capacity){
    if(!c||(!prefix&&length)||(!out&&capacity)||length>=c->config.max_line_bytes)return 0;
    uint32_t total=0;for(uint32_t i=0;i<c->count;++i){const auto &command=c->commands[i];
        if(!allowed(command,permissions)||(length&&(strlen(command.key)<length||memcmp(command.key,prefix,length))))continue;
        if(total<capacity)out[total]=&command;
        ++total;}
    return total;
}
uint32_t console_complete_fields(const Console *c,const char *key,const char *prefix,size_t length,uint64_t permissions,const schema::Property **out,uint32_t capacity){
    if(!c||!valid_key(key)||(!prefix&&length)||(!out&&capacity)||length>=c->config.max_line_bytes)return 0;
    const uint32_t i=lower(*c,key);if(i==c->count||strcmp(c->commands[i].key,key)||!allowed(c->commands[i],permissions))return 0;
    const auto *s=c->commands[i].arguments;if(!s)return 0;
    uint32_t total=0;for(uint32_t j=0;j<s->property_count;++j){const auto &field=s->properties[j];
        if(length&&(strlen(field.key)<length||memcmp(field.key,prefix,length)))continue;
        if(total<capacity)out[total]=&field;
        ++total;
    }return total;
}
uint32_t console_history_count(const Console *c){return c?c->history_count:0;}
const char *console_history(const Console *c,uint32_t index){
    if(!c||index>=c->history_count)return nullptr;
    const uint32_t last=c->history_next?c->history_next-1:c->config.history_entries-1;
    const uint32_t slot=index<=last?last-index:c->config.history_entries-(index-last);
    return c->history+size_t(slot)*c->config.max_line_bytes;
}
} // namespace veingine::console
