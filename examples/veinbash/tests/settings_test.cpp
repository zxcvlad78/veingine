#include "client/app/settings.hpp"
#include "veingine/assets/file.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace c=veingine::examples::veinbash::client;
namespace a=veingine::assets;
static void check(bool ok,const char *message){if(!ok){fprintf(stderr,"Settings: %s\n",message);exit(1);}}
int main(){
    constexpr uint64_t step=16666667;constexpr uint32_t catchup=4;
    char dir[]="/tmp/vein-settings-XXXXXX";check(mkdtemp(dir),"temp directory");
    char path[256]{},link[256]{};snprintf(path,sizeof(path),"%s/settings.vbs",dir);snprintf(link,sizeof(link),"%s/link.vbs",dir);
    c::UserSettings out{41,21,67,true};
    check(c::settings_read(path,catchup,step,&out)==c::SettingsRead::missing&&out.foreground==41,"missing leaves output untouched");
    const c::UserSettings original{60,20,80,false},edited{45,20,25,true};
    check(c::settings_save(path,original,catchup,step)&&c::settings_read(path,catchup,step,&out)==c::SettingsRead::ready&&out.foreground==60&&out.master_percent==80&&!out.fullscreen,"save/reload exact");
    check(!c::settings_save(path,{61,20,80,false},catchup,step)&&!c::settings_save(path,{45,10,80,false},catchup,step)&&
          !c::settings_save(path,{45,46,80,false},catchup,step)&&!c::settings_save(path,{45,20,101,false},catchup,step),"cap, catch-up, relation and volume rejection");
    check(!a::write_file_atomic(path,false,[](FILE *f,void *){fputs("partial",f);return false;},nullptr),"failed write leaves old file");
    check(c::settings_read(path,catchup,step,&out)==c::SettingsRead::ready&&out.foreground==60,"old bytes unchanged");
    check(symlink(path,link)==0&&!c::settings_save(link,edited,catchup,step),"refuse symlink replacement");
    check(c::settings_save(path,edited,catchup,step)&&c::settings_read(path,catchup,step,&out)==c::SettingsRead::ready&&out.foreground==45&&out.master_percent==25&&out.fullscreen,"replacement reload");
    FILE *f=fopen(path,"ab");check(f&&fputc(0,f)!=EOF&&fclose(f)==0,"malformed fixture");
    check(c::settings_read(path,catchup,step,&out)==c::SettingsRead::invalid&&out.foreground==45,"trailing bytes rejected transactionally");
    check(unlink(link)==0&&unlink(path)==0&&rmdir(dir)==0,"clean fixture");
    puts("Settings: exact cap/catch-up, persistence, invalid bytes, old-file and symlink protection PASS");
}
