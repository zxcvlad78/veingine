#include "model.hpp"
#include "veingine/assets/server.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
namespace a=veingine::assets;namespace v=veingine::tools::viewer;
static void check(bool valid,const char *message){if(!valid){fprintf(stderr,"Viewer model: %s\n",message);exit(1);}}
int main(){
    char dir[]="/tmp/vein-viewer-model-XXXXXX";check(mkdtemp(dir),"temp");
    char path[512],pack[512];const char *keys[]{"Zulu.tex","alpha.lua","mid.tex"};
    for(auto *key:keys){snprintf(path,sizeof(path),"%s/%s",dir,key);FILE *f=fopen(path,"wb");check(f&&fputs(key,f)>=0&&fclose(f)==0,"file");}
    snprintf(pack,sizeof(pack),"%s.vngpck",dir);
    const a::PackLimits l{64,4096,128,4096,65536};
    check(a::asset_pack_write(dir,pack,keys,3,l).status==a::ASSET_OK,"build");
    a::AssetConfig cfg{nullptr,4,1,1,1,128,4096,65536,512};
    auto *server=a::asset_server_create_packed(cfg,pack,l);check(server,"mount");
    v::Browser b{};check(v::browser_create(&b,a::asset_server_pack(server)),"browser");
    check(b.count==3&&!strcmp(v::browser_item(b,0)->key,"Zulu.tex"),"canonical TOC order");
    v::browser_filter(b,"TEX");check(b.count==2&&!strcmp(v::browser_item(b,1)->key,"mid.tex"),"ASCII fold");
    check(v::browser_select(b,1),"select filtered logical item");
    auto *selected=v::browser_selected(b);check(selected&&!strcmp(selected->key,"mid.tex"),"selected");
    v::browser_filter(b,"missing");check(!b.count&&!v::browser_item(b,0)&&!v::browser_select(b,0)&&v::browser_selected(b)==selected,"empty result keeps inspector");
    v::browser_filter(b,"");check(b.count==3&&v::browser_selected(b)==selected,"selection independent of filter/window");
    v::browser_destroy(&b);a::asset_server_destroy(server);
    for(auto *key:keys){snprintf(path,sizeof(path),"%s/%s",dir,key);unlink(path);}unlink(pack);rmdir(dir);
}
