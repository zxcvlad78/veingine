#include "presentation/surface/terrain.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
namespace v=veingine::examples::veinbash;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"terrain raycast: %s\n",label);exit(1);}}
int main(){
    constexpr uint16_t costs[]{1,1,1,1};
    // Noncoplanar height field; actual diagonal is u=v, so coarse bilinear
    // interpolation would give a different result.
    constexpr float heights[]{0,0,0, 0,2,1, 0,1,0};
    v::TerrainDefinition t{2,2,2,costs,heights,10};
    const float down[]{0,-1,0};double hit{};
    const float upper[]{-1.5f,10,-.5f}, lower[]{-.5f,10,-1.5f};
    check(v::terrain_raycast(t,upper,down,&hit)&&fabs(hit-9.5)<1e-6,"upper triangle");
    check(v::terrain_raycast(t,lower,down,&hit)&&fabs(hit-9.5)<1e-6,"lower triangle");
    const float center[]{0,10,0};check(v::terrain_raycast(t,center,down,&hit)&&fabs(hit-8)<1e-6,"exact grid vertex");
    const float outside[]{-3,10,0};check(!v::terrain_raycast(t,outside,down,&hit),"vertical outside");
    const float across[]{-5,3,-1},d[]{1,-.4f,0};
    check(v::terrain_raycast(t,across,d,&hit),"slanted ray crossing cells");
    const float x=across[0]+float(hit)*d[0],z=across[2]+float(hit)*d[2];float h{};
    check(v::terrain_sample(t,x,z,&h)&&fabs(h-(across[1]+hit*d[1]))<1e-5,"ray height agrees with authoritative sample");
    const float upward[]{0,1,0};check(!v::terrain_raycast(t,center,upward,&hit),"ray away");
    v::TerrainDefinition flat{2,2,2,costs};
    check(v::terrain_raycast(flat,center,down,&hit)&&fabs(hit-10)<1e-6,"legacy flat");
    puts("terrain raycast: exact triangles, crossing, bounds and flat compatibility passed");
}
