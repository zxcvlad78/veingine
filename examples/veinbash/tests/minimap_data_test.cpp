#include "client/ui/minimap_data.hpp"
#include "veingine/assets/binary.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Minimap data: %s\n",label);exit(1);}}
int main(){
    // Rectangular fractional-metre cells catch off-by-one density rounding; the
    // minimap always shares the authoritative cell dimensions and exact roads.
    v::Content c{};uint16_t costs[12]{};for(auto &cost:costs)cost=1;
    float heights[20]{};for(unsigned z=0;z<4;++z)for(unsigned x=0;x<5;++x)heights[z*5+x]=float(x)*.125f;
    c.terrain={4,3,.7f,costs,heights,2,false,0,nullptr,0};
    check(v::terrain_dimensions(4,3,.7f,nullptr,&c.map_width,&c.map_depth),"geometry");
    v::ClientPalette p{};const float ground[]{.4f,.5f,.3f},rough[]{.5f,.4f,.3f},blocked[]{.1f,.1f,.1f},road[]{.8f,.6f,.2f},obstacle[]{.05f,.15f,.05f},water[]{.1f,.3f,.8f};
    memcpy(p.ground,ground,12);memcpy(p.rough,rough,12);memcpy(p.blocked,blocked,12);memcpy(p.map_path,road,12);memcpy(p.map_obstacle,obstacle,12);
    uint8_t *base{};size_t bytes{};
    check(v::minimap_base_data(c,p,water,56,&base,&bytes)&&bytes==56&&a::read_u32_le(base)==4&&a::read_u32_le(base+4)==3,"native exact dimensions under byte budget");
    check(base[8]<base[8+3*4],"actual heightfield elevation relief differs across equal-cost ground");
    const uint8_t old_height=base[8+3*4];free(base);base=nullptr;
    c.terrain.heights=nullptr;
    check(v::minimap_base_data(c,p,water,56,&base,&bytes)&&base[8]==base[8+3*4]&&old_height!=base[8+3*4],"flat ground removes height contrast");free(base);base=nullptr;
    // Same exact path geometry as terrain control map; objects use the actual
    // simulation footprint bounds. Finite resource excluded from static base.
    const v::MapPath path{-.9f,0,.9f,0,.7f,1};c.paths=&path;c.path_count=1;
    const v::MapObject objects[]{{"stone",-.95f,-.7f,0,1,.25f,.25f},
                                 {"tree",.95f,-.7f,0,1,.25f,.25f,"timber"}};
    c.objects=objects;c.object_count=2;
    check(v::minimap_base_data(c,p,water,56,&base,&bytes),"paths and object footprint");
    const auto *pixels=base+8;
    check(pixels[4*4]>pixels[3*4],"real capsule appears in row along road");
    check(pixels[0]==13&&pixels[1]==38,"static footprint visible");
    check(pixels[3*4]>20,"finite resource footprint excluded from immutable base");free(base);base=nullptr;
    // Real bridge cell raster supersedes flooded water.
    float flooded[20]{};for(auto &h:flooded)h=-1;
    c.objects=nullptr;c.object_count=0;c.paths=nullptr;c.path_count=0;
    c.terrain.heights=flooded;c.terrain.water_enabled=true;c.terrain.water_level=0;
    for(auto &cost:costs)cost=0;
    const v::BridgeDef bridge{1,1,3,2,.5f,1,true};c.terrain.bridges=&bridge;c.terrain.bridge_count=1;costs[5]=costs[6]=1;
    check(v::minimap_base_data(c,p,water,56,&base,&bytes),"water/deck");
    check(base[8+2]>base[8]&&base[8+5*4]>base[8+5*4+2],"water blue and deck actual path color");free(base);
    // Fog-aware live marker helper respects unknown/explored/visible and priority.
    uint8_t marks[48]{},fog[12]{};fog[1]=v::FOG_EXPLORED;fog[2]=v::FOG_VISIBLE;
    const float resource[]{1,.5f,0};v::TerrainCellRect region{0,0,3,1};
    check(v::minimap_stamp(c.terrain,marks,sizeof(marks),region,resource,160,fog,.5f)&&
          marks[3]==0&&marks[4]==128&&marks[7]==160&&marks[8]==255&&marks[11]==160,"unknown omitted; explored muted; visible exact marker");
    check(v::minimap_stamp(c.terrain,marks,sizeof(marks),region,water,100,fog,.5f)&&marks[8]==255,"lower priority never overwrites");
    check(v::minimap_stamp(c.terrain,marks,sizeof(marks),region,water,240,nullptr,.5f)&&marks[3]==240&&marks[2]==204,"owned full footprint always known");
    check(!v::minimap_stamp(c.terrain,marks,sizeof(marks)-1,region,water,240,nullptr,.5f),"reject undersized marker storage");
    puts("Minimap: real heightfield, exact path/deck/footprint, fog-aware marker priority PASS");
}
