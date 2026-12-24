#include "presentation/surface/terrain_paint.hpp"
#include "veingine/assets/binary.hpp"
#include <stdio.h>
#include <math.h>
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
    // Physical shoreline fixture with a central flooded strip. Land height
    // rises continuously away from the water; no named biome/mesh heuristics.
    float heights[81]{};uint16_t costs[64]{};
    for(uint32_t z=0;z<=8;++z)for(uint32_t x=0;x<=8;++x){const float d=fabsf(float(x)-4);heights[x+z*9]=d<1?-.5f:(d-1)*.3f;}
    for(auto &cost:costs)cost=1;
    c.terrain={8,8,1,costs,heights,.9f,true,0};
    const v::ShoreControl shore{true,1,3,2,1.3f,.01f,.22f,.3f,.7f};
    check(v::path_control_texture(c,4,1,1,1<<20,&bytes,&size),"shore base");
    uint8_t *copy=static_cast<uint8_t *>(malloc(size));check(copy,"copy");memcpy(copy,bytes,size);
    check(!v::shore_control_apply(c,shore,size,bytes,size)&&memcmp(copy,bytes,size)==0,"scratch budget rejects atomically");
    check(v::shore_control_apply(c,shore,1<<20,bytes,size),"physical shore pass");
    check(at(16,16,1)==255&&at(0,0,1)==0,"existing road priority and distant ground unchanged");
    check(at(21,29,1)>0&&at(21,29,3)>0,"near physical dry bank mixed soil and rock");
    check(at(16,29,1)==copy[8+(29*32+16)*4+1]&&at(16,29,3)==copy[8+(29*32+16)*4+3],"submerged pixels retain only previous path coverage");
    for(size_t i=8;i<size;i+=4)check(unsigned(bytes[i])+bytes[i+1]+bytes[i+2]+bytes[i+3]<=255,"normalized shared control budget");
    check(v::shore_control_apply(c,shore,1<<20,copy,size)&&memcmp(copy,bytes,size)==0,"deterministic shore, identical dimensions/bytes");
    c.terrain.water_enabled=false;
    check(v::path_control_texture(c,4,1,1,1<<20,&repeat,&rough_size),"dry control");
    check(v::shore_control_apply(c,shore,1<<20,repeat,rough_size)&&repeat[8+(29*32+21)*4+3]==0,"dry map has no new shoreline paint");
    // Normalized native biome control preserves fully covered road pixels,
    // blends only unused budget and leaves authored residual for slopes.
    uint8_t biome[64*4]{};
    for(uint32_t z=0;z<8;++z)for(uint32_t x=0;x<8;++x){auto *p=biome+(z*8+x)*4;
        p[0]=x<4?255:0;p[2]=x<4?0:255;}
    c.biome_surface=biome;c.biome_strength=192;
    const auto road_before=at(16,16,1);
    check(v::biome_control_apply(c,bytes,size)&&at(16,16,1)==road_before&&at(0,0,0)==192&&at(31,0,2)==192,"biome control shares road/shore budget");
    for(size_t i=8;i<size;i+=4)check(unsigned(bytes[i])+bytes[i+1]+bytes[i+2]+bytes[i+3]<=255,"biome shared normalized budget");
    check(v::biome_control_apply(c,copy,size)&&memcmp(copy,bytes,size)==0,"deterministic biome blend same dimensions");
    check(!v::biome_control_apply(c,copy,size-1),"invalid biome texture size rejected");
    free(bytes);free(copy);free(repeat);
    puts("terrain paint: capsule, fade, road priority, physical shore/biome blend, deterministic control and bounded scratch passed");
}
