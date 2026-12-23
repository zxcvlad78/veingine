#include "client/app/settings.hpp"
#include "content/client_config.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/assets/binary.hpp"
#include <errno.h>
#include <unistd.h>
namespace veingine::examples::veinbash::client {
namespace {
constexpr uint8_t magic[]{'V','B','S','E','T',1,0,0};
constexpr size_t encoded_size=sizeof(magic)+4*4;
}
bool settings_valid(const UserSettings &s,uint32_t max_catchup,uint64_t step_ns){
    return s.foreground>=minimum_foreground_fps&&s.foreground<=maximum_foreground_fps&&s.master_percent<=100&&
           client_pacing_valid(s.foreground,s.background,max_catchup,step_ns);
}
SettingsRead settings_read(const char *path,uint32_t max_catchup,uint64_t step_ns,UserSettings *out){
    if(!path||!*path||!out)return SettingsRead::invalid;
    const int fd=assets::open_regular_readonly(path);
    if(fd<0)return errno==ENOENT?SettingsRead::missing:SettingsRead::invalid;
    FILE *f=fdopen(fd,"rb");if(!f){close(fd);return SettingsRead::invalid;}
    uint8_t bytes[encoded_size]{};
    bool ok=fread(bytes,1,sizeof(bytes),f)==sizeof(bytes)&&fgetc(f)==EOF&&!ferror(f);
    ok=fclose(f)==0&&ok;
    if(!ok||memcmp(bytes,magic,sizeof(magic)))return SettingsRead::invalid;
    const auto *p=bytes+sizeof(magic);
    const uint32_t mode=assets::read_u32_le(p+12);
    const UserSettings s{assets::read_u32_le(p),assets::read_u32_le(p+4),assets::read_u32_le(p+8),mode==1};
    if(mode>1||!settings_valid(s,max_catchup,step_ns))return SettingsRead::invalid;
    *out=s;return SettingsRead::ready;
}
bool settings_save(const char *path,const UserSettings &s,uint32_t max_catchup,uint64_t step_ns){
    if(!settings_valid(s,max_catchup,step_ns))return false;
    uint8_t bytes[encoded_size]{};
    memcpy(bytes,magic,sizeof(magic));auto *p=bytes+sizeof(magic);
    assets::write_u32_le(p,s.foreground);assets::write_u32_le(p+4,s.background);
    assets::write_u32_le(p+8,s.master_percent);assets::write_u32_le(p+12,s.fullscreen?1u:0u);
    return assets::write_file_atomic(path,false,[](FILE *file,void *data){return fwrite(data,1,encoded_size,file)==encoded_size;},bytes);
}
}
