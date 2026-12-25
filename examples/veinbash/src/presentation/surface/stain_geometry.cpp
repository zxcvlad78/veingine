#include "presentation/surface/stain_geometry.hpp"
#include "simulation/surface/stain_runtime.hpp"
#include <math.h>
#include <string.h>
namespace veingine::examples::veinbash {
bool stain_geometry(const TerrainDefinition &t,const StainContent &c,const surface::StainRecord &r,uint32_t capacity,assets::TexturedMeshVertex (&out)[6]){
    const auto key=r.key;const uint32_t n=c.subcells;
    if(!n||key.cell>=uint64_t(t.columns)*t.rows||key.subcell>=uint64_t(n)*n||!capacity||!r.volume_ul||r.volume_ul>capacity||!isfinite(t.cell_size)||t.cell_size<=0)return false;
    const uint32_t sx=key.subcell%n,sz=key.subcell/n;
    const double half=double(t.cell_size)/n*.5*sqrt(double(r.volume_ul)/capacity);
    StainSurfaceLocation location{};if(!stain_surface_location(t,c,key.cell,key.subcell,&location)||location.surface!=r.surface)return false;
    const double cx=location.x,cz=location.z;
    // UV quarter turns are a stable visual choice; physical square never
    // leaves its native subcell and shares the terrain diagonal.
    uint32_t turn=(key.cell*UINT32_C(2654435761)^key.subcell*UINT32_C(2246822519)^key.fluid)&3;
    constexpr float u[]{0,0,1,0,1,1},v[]{0,1,1,0,1,0};
    assets::TexturedMeshVertex next[6]{};
    for(uint32_t i=0;i<6;++i){const float x=float(cx+(u[i]*2-1)*half),z=float(cz+(v[i]*2-1)*half);float h=location.plane_y,normal[3]{0,1,0};
        const bool upper=sz>sx||(sz==sx&&i<3);
        if(!location.flat&&(!terrain_sample(t,x,z,&h)||!terrain_triangle_normal(t,key.cell,upper,normal)))return false;
        float a=u[i],b=v[i];for(uint32_t q=0;q<turn;++q){const float old=a;a=1-b;b=old;}
        next[i]={{{x,h,z},{1,1,1},{normal[0],normal[1],normal[2]}},{a,b}};
    }
    memcpy(out,next,sizeof(next));return true;
}
}
