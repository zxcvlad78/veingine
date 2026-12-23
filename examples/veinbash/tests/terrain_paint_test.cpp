#include "presentation/surface/terrain_paint.hpp"
#include "veingine/assets/binary.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"terrain paint: %s\n",label);exit(1);}}
int main(){
    const v::MapPath paths[]={{-3,0,3,0,2,1},{0,-3,0,3,1,1}};
    v::Content c{};c.map_width=8;c.map_depth=8;c.paths=paths;c.path_count=2;
    uint8_t *bytes{};size_t size{};
    check(v::path_control_texture(c,4,1,1,1<<20,&bytes,&size)&&size==8+32*32*4,"native texture dimensions");
    auto at=[&](unsigned x,unsigned z,unsigned layer){return bytes[8+(z*32+x)*4+layer];};
    check(at(16,16,1)==255&&at(0,0,1)==0&&at(16,16,0)==0&&at(16,16,2)==0,"path center and absence separate channels");
    check(at(22,20,1)>0&&at(22,20,1)<255,"smooth edge coverage");
    uint8_t *rough{},*repeat{};size_t rough_size{},repeat_size{};
    check(v::path_control_texture(c,4,1,1,1<<20,&rough,&rough_size,.4f,.6f)&&rough_size==size&&
          v::path_control_texture(c,4,1,1,1<<20,&repeat,&repeat_size,.4f,.6f)&&repeat_size==size,"authored rough edge");
    check(memcmp(rough,repeat,size)==0&&memcmp(rough,bytes,size)!=0&&rough[8+(16*32+16)*4+1]==255,"stable organic edge, connected centre");
    free(rough);free(repeat);free(bytes);bytes=nullptr;
    check(!v::path_control_texture(c,4,1,1,500,&bytes,&size)&&!bytes,"budget rejection");
    puts("terrain paint: capsule, fade, channel and budget passed");
}
