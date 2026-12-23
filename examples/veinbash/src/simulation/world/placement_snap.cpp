#include "simulation/world/placement_snap.hpp"
#include "simulation/world/map.hpp"
#include <math.h>
namespace veingine::examples::veinbash {
PlacementChoice placement_snap(const TerrainMap *map,float x,float z,float radius,PlacementCheck check,void *ctx){
    if(!map||!check||!isfinite(x)||!isfinite(z)||!isfinite(radius)||radius<0)return {x,z,PLACEMENT_INVALID};
    uint32_t center{};if(!map_world_to_cell(map,x,z,&center))return {x,z,PLACEMENT_OUTSIDE_MAP};
    const uint32_t cols=map_columns(map),rows=map_rows(map);
    const int64_t cx=center%cols,cz=center/cols;
    const double cell=map_cell_size(map),radius2=double(radius)*radius;
    const int64_t max_ring=int64_t(fmin(fmax(double(cols),double(rows)),ceil(double(radius)/cell)+1));
    float result_x=x,result_z=z;double best=INFINITY;
    uint32_t best_key=UINT32_MAX;
    PlacementStatus center_status=PLACEMENT_INVALID;
    auto candidate=[&](int64_t dx,int64_t dz){
        const int64_t ix=cx+dx,iz=cz+dz;
        if(ix<0||iz<0||ix>=cols||iz>=rows)return;
        const uint32_t key=uint32_t(iz)*cols+uint32_t(ix);
        float px{},pz{};if(!map_cell_center(map,key,&px,&pz))return;
        const double a=double(px)-x,b=double(pz)-z,d=a*a+b*b;
        if(d>radius2||d>best||(d==best&&key>=best_key))return;
        const auto status=check(ctx,px,pz);
        if(!dx&&!dz)center_status=status;
        if(status!=PLACEMENT_OK)return;
        best=d;best_key=key;result_x=px;result_z=pz;
    };
    candidate(0,0);
    for(int64_t r=1;r<=max_ring;++r){
        // A cell outside the prior Chebyshev ring is at least this far from
        // the cursor, which lies inside the center cell.
        const double lower=(double(r)-.5)*cell;
        if(lower*lower>best||lower>radius)break;
        for(int64_t dx=-r;dx<=r;++dx){candidate(dx,-r);candidate(dx,r);}
        for(int64_t dz=-r+1;dz<r;++dz){candidate(-r,dz);candidate(r,dz);}
    }
    if(isfinite(best))return {result_x,result_z,PLACEMENT_OK};
    // At a click outside the snap candidates, allow the actual exact point
    // only if the same authoritative preflight validates it. Never fake green.
    const auto exact=check(ctx,x,z);
    return {x,z,exact==PLACEMENT_OK?PLACEMENT_OK:center_status==PLACEMENT_INVALID?exact:center_status};
}
}
