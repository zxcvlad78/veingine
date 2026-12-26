#include "veingine/assets/binary.hpp"
#include <stdio.h>
#include <string.h>
namespace {
namespace a=veingine::assets;
bool write(const char *root,const char *name,const void *bytes,size_t size){
    char path[4096]{};const int n=snprintf(path,sizeof(path),"%s/%s",root,name);
    if(n<0||size_t(n)>=sizeof(path))return false;
    FILE *f=fopen(path,"wbx");if(!f)return false;
    const bool ok=fwrite(bytes,1,size,f)==size;return !fclose(f)&&ok;
}
}
int main(int argc,char **argv){
    if(argc!=2)return 2;
    constexpr uint32_t side=16,half=side/2;
    uint8_t rgba[8+side*side*4]{};a::write_u32_le(rgba,side);a::write_u32_le(rgba+4,side);
    // Four nonuniform, distinct diagnostic cells. Colors vary by local
    // texel so actual image readback cannot pass by returning one flat pixel.
    const uint8_t bases[][3]{{205,20,20},{20,205,20},{20,20,205},{205,145,20}};
    for(uint32_t y=0;y<side;++y)for(uint32_t x=0;x<side;++x){
        const auto &base=bases[(y/half)*2+x/half];
        const uint8_t variation=uint8_t((x%half+y%half)*3);
        auto *p=rgba+8+(size_t(y)*side+x)*4;
        for(uint32_t c=0;c<3;++c)p[c]=uint8_t(base[c]+variation);
        p[3]=255;
    }
    uint8_t atlas[12+2*4+5*20]{};memcpy(atlas,"VATL",4);a::write_u32_le(atlas+4,1);a::write_u32_le(atlas+8,2);
    a::write_u32_le(atlas+12,3);
    const float frames[][5]{{.125f,0,0,.5f,.5f},{.375f,.5f,0,1,.5f},{.5f,0,.5f,.5f,1},
                            {.5f,0,.5f,1,1},{.5f,.5f,.5f,1,1}};
    uint8_t *p=atlas+16;
    for(uint32_t i=0;i<5;++i){
        if(i==3){a::write_u32_le(p,2);p+=4;}
        for(float value:frames[i]){a::write_f32_le(p,value);p+=4;}
    }
    const uint8_t broken[]{16,0,0,0,16,0,0,0,255,255,255,255};
    return write(argv[1],"animation.vatl",atlas,sizeof(atlas))&&write(argv[1],"atlas.tex",rgba,sizeof(rgba))&&
           write(argv[1],"plain.tex",rgba,sizeof(rgba))&&write(argv[1],"broken.tex",broken,sizeof(broken))&&
           write(argv[1],"broken.vatl",atlas,12)?0:1;
}
