#include "model.hpp"
#include <stdlib.h>
#include <string.h>

namespace veingine::tools::viewer {
namespace {
uint8_t fold(uint8_t c){return c>='A'&&c<='Z'?uint8_t(c+('a'-'A')):c;}
bool contains(const char *text,const char *pattern){
    if(!*pattern)return true;
    for(const char *p=text;*p;++p){
        const char *x=p,*y=pattern;
        while(*x&&*y&&fold(uint8_t(*x))==fold(uint8_t(*y))){++x;++y;}
        if(!*y)return true;
    }
    return false;
}
}
bool browser_create(Browser *out,const assets::AssetPack *pack){
    if(!out||out->pack||!pack)return false;
    const uint32_t n=assets::asset_pack_count(pack);
    auto *matches=static_cast<uint32_t *>(calloc(n?n:1,sizeof(uint32_t)));
    if(!matches)return false;
    *out={pack,matches,0,UINT32_MAX};
    browser_filter(*out,"");
    return true;
}
void browser_destroy(Browser *b){if(b){free(b->matches);*b={};}}
void browser_filter(Browser &b,const char *query){
    b.count=0;
    for(uint32_t i=0;i<assets::asset_pack_count(b.pack);++i){
        if(contains(assets::asset_pack_entry(b.pack,i)->key,query?query:""))b.matches[b.count++]=i;
    }
}
const assets::PackEntry *browser_item(const Browser &b,uint32_t item){
    return item<b.count?assets::asset_pack_entry(b.pack,b.matches[item]):nullptr;
}
const assets::PackEntry *browser_selected(const Browser &b){return assets::asset_pack_entry(b.pack,b.selected);}
bool browser_select(Browser &b,uint32_t item){
    if(!browser_item(b,item))return false;
    b.selected=b.matches[item];return true;
}
}
