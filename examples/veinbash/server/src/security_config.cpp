#include "security_config.hpp"
#include "veingine/assets/file.hpp"
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
namespace veingine::examples::veinbash::server {
int local_security_file_open(const char *path,bool secret){
    if(!path||!*path)return -1;
    const int fd=assets::open_regular_readonly(path);if(fd<0)return -1;
    struct stat status{};
    if(fstat(fd,&status)!=0||(secret&&(status.st_uid!=geteuid()||(status.st_mode&(S_IRWXG|S_IRWXO))))){close(fd);return -1;}
    return fd;
}
namespace {
int pin(const char *path,bool secret,char (&proc)[64]){
    const int fd=local_security_file_open(path,secret);if(fd<0)return -1;
    const int length=snprintf(proc,sizeof(proc),"/proc/self/fd/%d",fd);
    if(length<=0||size_t(length)>=sizeof(proc)){close(fd);return -1;}
    return fd;
}
}
net::NetTlsContext *local_tls_server_context(const char *chain,const char *key){
    if(!net::net_tls_available())return nullptr;
    char cert_path[64]{},key_path[64]{};
    const int cert=pin(chain,false,cert_path);if(cert<0)return nullptr;
    const int private_key=pin(key,true,key_path);
    auto *context=private_key>=0?net::net_tls_server_context(cert_path,key_path):nullptr;
    if(private_key>=0)close(private_key);
    close(cert);return context;
}
net::NetTlsContext *local_tls_client_context(const char *trust,const char *expected_name){
    if(!net::net_tls_available()||!expected_name||!*expected_name)return nullptr;
    char path[64]{};const int fd=pin(trust,false,path);if(fd<0)return nullptr;
    auto *context=net::net_tls_client_context(path,expected_name);close(fd);return context;
}
}
