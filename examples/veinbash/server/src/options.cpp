#include "options.hpp"
#include "content/map_seed.hpp"
#include <string.h>
namespace veingine::examples::veinbash::server {
namespace {
bool integer(const char *text,uint64_t *out){
    if(!text||!*text)return false;
    uint64_t value=0;
    for(const char *s=text;*s;++s){
        if(*s<'0'||*s>'9')return false;
        const unsigned digit=unsigned(*s-'0');
        if(value>(UINT64_MAX-digit)/10)return false;
        value=value*10+digit;
    }
    *out=value;return true;
}
}
bool options_parse(int argc,const char *const *argv,const char **scratch,Options *out){
    if(!out||argc<1||!argv||!scratch)return false;
    Options value{};value.mods=scratch;value.seats=scratch+argc;
    bool file_limit=false,scratch_limit=false,row_limit=false,projection_rows=false,projection_bytes=false,projection_pending=false,bind_address=false;
    for(int i=1;i<argc;){
        if(!argv[i]||i+1>=argc||!argv[i+1]||!*argv[i+1])return false;
        const char *key=argv[i++],*arg=argv[i++];
        if(!strcmp(key,"--assets")&&!value.root)value.root=arg;
        else if(!strcmp(key,"--catalog")&&!value.catalog)value.catalog=arg;
        else if(!strcmp(key,"--map")&&!value.map)value.map=arg;
        else if(!strcmp(key,"--map-seed")&&!value.has_map_seed){
            if(!parse_map_seed(arg,&value.map_seed))return false;
            value.has_map_seed=true;
        }
        else if(!strcmp(key,"--mod"))value.mods[value.mod_count++]=arg;
        else if(!strcmp(key,"--ticks")&&!value.ticks&&integer(arg,&value.ticks)&&value.ticks){}
        else if(!strcmp(key,"--load-save")&&!value.load_save)value.load_save=arg;
        else if(!strcmp(key,"--save-on-stop")&&!value.save_on_stop)value.save_on_stop=arg;
        else if(!strcmp(key,"--replace-save")&&!value.replace_save&&!strcmp(arg,"yes"))value.replace_save=true;
        else if(!strcmp(key,"--save-file-mib")&&!file_limit){
            uint64_t n{};if(!integer(arg,&n)||!n||n>SIZE_MAX/(1u<<20))return false;
            value.save_limits.file_bytes=size_t(n)*(1u<<20);file_limit=true;
        }else if(!strcmp(key,"--save-scratch-mib")&&!scratch_limit){
            uint64_t n{};if(!integer(arg,&n)||!n||n>SIZE_MAX/(1u<<20))return false;
            value.save_limits.scratch_bytes=size_t(n)*(1u<<20);scratch_limit=true;
        }else if(!strcmp(key,"--save-row-limit")&&!row_limit){
            uint64_t n{};if(!integer(arg,&n)||!n||n>UINT32_MAX)return false;
            value.save_limits.rows=uint32_t(n);row_limit=true;
        }
        else if(!strcmp(key,"--snapshot-rows")&&!projection_rows){
            uint64_t n{};if(!integer(arg,&n)||!n||n>UINT32_MAX)return false;value.projection_limits.entity_rows=uint32_t(n);projection_rows=true;
        }else if(!strcmp(key,"--snapshot-mib")&&!projection_bytes){
            uint64_t n{};if(!integer(arg,&n)||!n||n>UINT32_MAX/(1u<<20))return false;value.projection_limits.logical_bytes=uint32_t(n)*(1u<<20);projection_bytes=true;
        }else if(!strcmp(key,"--snapshot-pending-mib")&&!projection_pending){
            uint64_t n{};if(!integer(arg,&n)||!n||n>SIZE_MAX/(1u<<20))return false;value.projection_pending_bytes=size_t(n)*(1u<<20);projection_pending=true;
        }
        else if(!strcmp(key,"--tls-cert")&&!value.tls_cert)value.tls_cert=arg;
        else if(!strcmp(key,"--tls-key")&&!value.tls_key)value.tls_key=arg;
        else if(!strcmp(key,"--admission-file")&&!value.admission_file)value.admission_file=arg;
        else if(!strcmp(key,"--admission-pending")&&!value.admission_pending){
            uint64_t n{};if(!integer(arg,&n)||!n||n>UINT32_MAX)return false;value.admission_pending=uint32_t(n);
        }else if(!strcmp(key,"--admission-timeout-ms")&&!value.admission_timeout_ms){
            if(!integer(arg,&value.admission_timeout_ms)||!value.admission_timeout_ms||value.admission_timeout_ms>UINT32_MAX)return false;
        }
        else if(!strcmp(key,"--seat"))value.seats[value.seat_count++]=arg;
        else if(!strcmp(key,"--bind-address")&&!bind_address){value.bind_address=arg;bind_address=true;}
        else if((!strcmp(key,"--port")||!strcmp(key,"--loopback-port"))&&!value.listening){
            uint64_t port{};if(!integer(arg,&port)||port>UINT16_MAX)return false;
            value.port=uint16_t(port);value.listening=true;value.loopback_only=!strcmp(key,"--loopback-port");
        }
        else return false;
    }
    net::NetAddress endpoint{};
    if(!value.root||!value.catalog||!value.map||value.listening!=bool(value.seat_count||value.admission_file)||
       (bind_address&&!value.listening)||net::net_tcp_endpoint(&endpoint,value.bind_address,value.port,true).status!=net::net_ok||
       (!net::net_address_is_loopback(&endpoint)&&(value.loopback_only||!value.tls_cert||!value.admission_file))||
       bool(value.tls_cert)!=bool(value.tls_key)||(value.tls_cert&&!value.listening)||
       (value.admission_file&&(!value.tls_cert||value.seat_count))||
       (!value.admission_file&&(value.admission_pending||value.admission_timeout_ms))||(value.replace_save&&!value.save_on_stop)||
       ((file_limit||scratch_limit||row_limit)&&!value.load_save&&!value.save_on_stop)||
       ((projection_rows||projection_bytes||projection_pending)&&!value.listening)||!projection_limits_valid(value.projection_limits))return false;
    *out=value;return true;
}
} // namespace veingine::examples::veinbash::server
