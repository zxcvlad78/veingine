#include "admission.hpp"
#include "security_config.hpp"
#include "veingine/net/tls.hpp"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#if VEINGINE_NET_TLS
#include <openssl/crypto.h>
#include <openssl/evp.h>
#endif
namespace veingine::examples::veinbash::server {
namespace {
struct Entry {char principal[sizeof(AdmissionRequest::principal)];uint32_t player;uint8_t digest[admission_token_bytes];};
constexpr char header[]="VEINBASH_ADMISSION_V1\n";
constexpr size_t row_limit=sizeof(Entry::principal)-1+1+sizeof(MatchPlayer::id)-1+1+admission_hex_bytes+1;
bool principal_valid(const char *text,size_t n){
    if(!text||!n||n>=sizeof(Entry::principal))return false;
    for(size_t i=0;i<n;++i)if(uint8_t(text[i])<33||uint8_t(text[i])>126)return false;
    return true;
}
int hex(char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;}
bool decode_hex(const char *text,size_t n,uint8_t (&out)[admission_token_bytes]){
    if(!text||n!=admission_hex_bytes)return false;
    for(size_t i=0;i<admission_token_bytes;++i){const int a=hex(text[2*i]),b=hex(text[2*i+1]);if(a<0||b<0)return false;out[i]=uint8_t(a*16+b);}
    return true;
}
bool read_exact(int fd,void *data,size_t bytes){
    auto *p=static_cast<uint8_t *>(data);size_t pos=0;
    while(pos<bytes){const auto n=read(fd,p+pos,bytes-pos);if(n<0&&errno==EINTR)continue;if(n<=0)return false;pos+=size_t(n);}
    uint8_t extra{};ssize_t n;do n=read(fd,&extra,1);while(n<0&&errno==EINTR);
    net::net_secure_clear(&extra,sizeof(extra));return n==0;
}
bool file_unchanged(int fd,const struct stat &initial){
    struct stat current{};return fstat(fd,&current)==0&&initial.st_size==current.st_size&&
        initial.st_mtim.tv_sec==current.st_mtim.tv_sec&&initial.st_mtim.tv_nsec==current.st_mtim.tv_nsec&&
        initial.st_ctim.tv_sec==current.st_ctim.tv_sec&&initial.st_ctim.tv_nsec==current.st_ctim.tv_nsec;
}
}
struct AdmissionTable {Entry *entries;uint32_t count,capacity;};
bool admission_request_valid(const void *opaque){
    if(!opaque)return false;
    const auto &r=*static_cast<const AdmissionRequest *>(opaque);
    const auto n=strnlen(r.principal,sizeof(r.principal));
    if(!principal_valid(r.principal,n)||r.ticket[admission_hex_bytes])return false;
    for(size_t i=0;i<admission_hex_bytes;++i)if(hex(r.ticket[i])<0)return false;
    return true;
}
void admission_request_clear(AdmissionRequest *r){if(r)net::net_secure_clear(r,sizeof(*r));}
bool admission_client_read(AdmissionClientFiles files,AdmissionRequest *out){
    if(!out)return false;
    admission_request_clear(out);
    if(!files.principal||!files.ticket_file||!net::net_tls_available())return false;
    const auto n=strnlen(files.principal,sizeof(out->principal));if(!principal_valid(files.principal,n))return false;
    const int fd=local_security_file_open(files.ticket_file,true);if(fd<0)return false;
    struct stat info{};char raw[admission_hex_bytes+1]{};
    bool ok=fstat(fd,&info)==0&&(info.st_size==off_t(admission_hex_bytes)||info.st_size==off_t(sizeof(raw)));
    if(ok)ok=read_exact(fd,raw,size_t(info.st_size))&&file_unchanged(fd,info)&&
        (info.st_size==off_t(admission_hex_bytes)||raw[admission_hex_bytes]=='\n');
    close(fd);AdmissionRequest candidate{};
    if(ok){memcpy(candidate.principal,files.principal,n);memcpy(candidate.ticket,raw,admission_hex_bytes);
        ok=admission_request_valid(&candidate);}
    if(ok)*out=candidate;
    admission_request_clear(&candidate);net::net_secure_clear(raw,sizeof(raw));return ok;
}
AdmissionTable *admission_read(const MatchRuntime &match,const char *path){
    if(!net::net_tls_available()||!match.player_count||size_t(match.player_count)>(SIZE_MAX-sizeof(header))/row_limit||
       size_t(match.player_count)>SIZE_MAX/sizeof(Entry))return nullptr;
    const int fd=local_security_file_open(path,true);if(fd<0)return nullptr;
    struct stat info{};const size_t limit=sizeof(header)-1+size_t(match.player_count)*row_limit;
    if(fstat(fd,&info)!=0||info.st_size<=off_t(sizeof(header)-1)||uint64_t(info.st_size)>limit){close(fd);return nullptr;}
    const size_t bytes=size_t(info.st_size);auto *text=static_cast<char *>(malloc(bytes));
    bool ok=text&&read_exact(fd,text,bytes)&&file_unchanged(fd,info)&&!memcmp(text,header,sizeof(header)-1);close(fd);
    uint32_t rows=0;
    if(ok){
        // Count actual rows before allocating persistent entries; a partial
        // roster must not retain an array sized to every authored player.
        for(size_t i=sizeof(header)-1;i<bytes;++i)if(text[i]=='\n'){
            if(rows==match.player_count){ok=false;break;}++rows;
        }
        ok=ok&&rows&&text[bytes-1]=='\n';
    }
    auto *table=ok?static_cast<AdmissionTable *>(calloc(1,sizeof(AdmissionTable))):nullptr;
    if(table){table->capacity=rows;table->entries=static_cast<Entry *>(calloc(rows,sizeof(Entry)));ok=table->entries!=nullptr;}else ok=false;
    for(size_t pos=sizeof(header)-1;ok&&pos<bytes;){
        const auto *line=text+pos,*end=static_cast<const char *>(memchr(line,'\n',bytes-pos));
        if(!end||size_t(end-line)>=row_limit||table->count>=table->capacity){ok=false;break;}
        const auto *a=static_cast<const char *>(memchr(line,'\t',size_t(end-line)));
        const auto *b=a?static_cast<const char *>(memchr(a+1,'\t',size_t(end-a-1))):nullptr;
        if(!a||!b||!principal_valid(line,size_t(a-line))||b==a+1){ok=false;break;}
        auto &e=table->entries[table->count];memcpy(e.principal,line,size_t(a-line));
        uint32_t player=0;const size_t seat_len=size_t(b-a-1);
        while(player<match.player_count&&(strlen(match.players[player].id)!=seat_len||memcmp(match.players[player].id,a+1,seat_len)))++player;
        if(player==match.player_count||!decode_hex(b+1,size_t(end-b-1),e.digest)){ok=false;break;}
        e.player=player;
        for(uint32_t j=0;j<table->count;++j){const auto &old=table->entries[j];
            if(old.player==player||!strcmp(old.principal,e.principal)||!memcmp(old.digest,e.digest,sizeof(e.digest))){ok=false;break;}}
        if(ok)++table->count;
        pos=size_t(end-text)+1;
    }
    net::net_secure_clear(text,bytes);free(text);
    if(!ok||!table->count){admission_destroy(table);return nullptr;}
    return table;
}
void admission_destroy(AdmissionTable *t){if(t){net::net_secure_clear(t->entries,size_t(t->capacity)*sizeof(Entry));free(t->entries);free(t);}}
uint32_t admission_count(const AdmissionTable *t){return t?t->count:0;}
uint32_t admission_player(const AdmissionTable *t,uint32_t seat){return t&&seat<t->count?t->entries[seat].player:UINT32_MAX;}
uint32_t admission_verify(const AdmissionTable *table,const AdmissionRequest &r){
#if VEINGINE_NET_TLS
    if(!table||!admission_request_valid(&r))return UINT32_MAX;
    uint8_t token[admission_token_bytes]{},digest[admission_token_bytes]{},dummy[admission_token_bytes]{};unsigned size{};
    const bool hashed=decode_hex(r.ticket,admission_hex_bytes,token)&&
        EVP_Digest(token,sizeof(token),digest,&size,EVP_sha256(),nullptr)==1&&size==sizeof(digest);
    uint32_t seat=UINT32_MAX;
    for(uint32_t i=0;i<table->count;++i)if(!strcmp(table->entries[i].principal,r.principal))seat=i;
    const auto *expected=seat==UINT32_MAX?dummy:table->entries[seat].digest;
    const bool match=CRYPTO_memcmp(expected,digest,sizeof(digest))==0;
    net::net_secure_clear(token,sizeof(token));net::net_secure_clear(digest,sizeof(digest));
    return hashed&&match?seat:UINT32_MAX;
#else
    (void)table;(void)r;return UINT32_MAX;
#endif
}
}
