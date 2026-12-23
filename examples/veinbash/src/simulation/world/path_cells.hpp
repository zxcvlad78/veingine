#pragma once
#include "content/content.hpp"
#include "simulation/world/map.hpp"
#include <math.h>

namespace veingine::examples::veinbash {
// Shared exact authored road capsule membership on terrain cell centers.
// The caller owns its operation (navigation cost or surface classification).
// Visiting a path never implies that its cells are currently traversable.
template<typename Visitor> bool visit_path_cells(const TerrainMap *map,const MapPath &path,Visitor visit){
    uint32_t endpoint{};
    if(!map||!path.cost||!isfinite(path.width)||path.width<=0||
       !map_world_to_cell(map,path.x0,path.z0,&endpoint)||!map_world_to_cell(map,path.x1,path.z1,&endpoint))return false;
    const uint32_t columns=map_columns(map),rows=map_rows(map);
    const double size=map_cell_size(map),half_w=columns*size*.5,half_d=rows*size*.5;
    const double dx=double(path.x1)-path.x0,dz=double(path.z1)-path.z0,
        length2=dx*dx+dz*dz,radius=double(path.width)*.5;
    if(!(length2>0))return false;
    const uint32_t x0=uint32_t(fmax(0.,floor((fmin(path.x0,path.x1)-radius+half_w)/size))),
        x1=uint32_t(fmin(columns,ceil((fmax(path.x0,path.x1)+radius+half_w)/size))),
        z0=uint32_t(fmax(0.,floor((fmin(path.z0,path.z1)-radius+half_d)/size))),
        z1=uint32_t(fmin(rows,ceil((fmax(path.z0,path.z1)+radius+half_d)/size)));
    for(uint32_t z=z0;z<z1;++z)for(uint32_t x=x0;x<x1;++x){
        const uint32_t cell=x+z*columns;float px{},pz{};
        if(!map_cell_center(map,cell,&px,&pz))return false;
        const double cx=double(px)-path.x0,cz=double(pz)-path.z0;
        const double t=fmax(0.,fmin(1.,(cx*dx+cz*dz)/length2));
        const double ex=cx-t*dx,ez=cz-t*dz;
        if(ex*ex+ez*ez<=radius*radius&&!visit(cell))return false;
    }
    return true;
}
}
