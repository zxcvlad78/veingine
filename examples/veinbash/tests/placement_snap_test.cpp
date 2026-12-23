#include "simulation/world/placement_snap.hpp"
#include "simulation/world/map.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
namespace v=veingine::examples::veinbash;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Placement snap: %s\n",label);exit(1);}}
struct Fixture{const v::TerrainMap *map;uint32_t calls;};
static v::PlacementStatus validate(void *ptr,float x,float z){
    auto &f=*static_cast<Fixture *>(ptr);++f.calls;
    return v::map_footprint_clear(f.map,x,z,2,2)?v::PLACEMENT_OK:v::PLACEMENT_BLOCKED;
}
int main(){
    uint16_t costs[100];for(auto &v:costs)v=1;
    auto *map=v::map_create({10,10,1,costs},1<<20);check(map,"map");
    check(v::map_block_footprint(map,.5f,.5f,1,1,true),"physical obstacle");
    Fixture f{map,0};const auto a=v::placement_snap(map,.51f,.49f,4,validate,&f);
    check(a.status==v::PLACEMENT_OK&&hypotf(a.x-.51f,a.z-.49f)<4&&v::map_footprint_clear(map,a.x,a.z,2,2),"snap around blocked pixel");
    const auto b=v::placement_snap(map,.49f,.51f,4,validate,&f);
    check(b.status==v::PLACEMENT_OK&&v::map_footprint_clear(map,b.x,b.z,2,2),"nearby mouse position");
    const auto again=v::placement_snap(map,.51f,.49f,4,validate,&f);
    check(again.x==a.x&&again.z==a.z,"deterministic preview/commit");
    check(v::placement_snap(map,.5f,.5f,.1f,validate,&f).status==v::PLACEMENT_BLOCKED,"no distant auto-placement");
    check(v::placement_snap(map,5,0,4,validate,&f).status==v::PLACEMENT_OUTSIDE_MAP,"outside handled");
    f.calls=0;const auto open=v::placement_snap(map,-3.49f,-3.49f,4,validate,&f);
    check(open.status==v::PLACEMENT_OK&&f.calls==1,"cheap nearest clear tile");
    v::map_destroy(map);puts("Placement snap radius, real footprint, deterministic confirmation PASS");
}
