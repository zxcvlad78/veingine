#include "client_terrain_paint.hpp"
#include "veingine/assets/binary.hpp"
#include <math.h>
#include <stdlib.h>
namespace veingine::examples::veinbash {
bool path_control_texture(const Content &c,float density,float fade,uint32_t layer,size_t budget,uint8_t **out,size_t *out_size){
    if(!out||!out_size||layer>=4||!isfinite(density)||density<=0||!isfinite(fade)||fade<=0||
       !isfinite(c.map_width)||c.map_width<=0||!isfinite(c.map_depth)||c.map_depth<=0||
       (c.path_count&&!c.paths))return false;
    const double dw=ceil(double(c.map_width)*density),dh=ceil(double(c.map_depth)*density);
    if(dw<1||dh<1||dw>UINT32_MAX||dh>UINT32_MAX||budget<8||dw>(budget-8)/4/dh)return false;
    const uint32_t w=uint32_t(dw),h=uint32_t(dh);
    if(size_t(w)>(SIZE_MAX-8)/4/h)return false;
    const size_t size=8+size_t(w)*h*4;
    if(size>budget)return false;
    auto *data=static_cast<uint8_t *>(calloc(1,size));if(!data)return false;
    assets::write_u32_le(data,w);assets::write_u32_le(data+4,h);
    const double dx=double(c.map_width)/w,dz=double(c.map_depth)/h,
                 left=-double(c.map_width)*.5,top=-double(c.map_depth)*.5;
    for(uint32_t i=0;i<c.path_count;++i){
        const auto &p=c.paths[i];
        const double vx=double(p.x1)-p.x0,vz=double(p.z1)-p.z0,length2=vx*vx+vz*vz;
        const double radius=double(p.width)*.5,edge=radius+fade*.5;
        if(!isfinite(length2)||length2<=0||!isfinite(edge)||radius<=0){free(data);return false;}
        const uint32_t x0=uint32_t(fmax(0.,fmin(dw,floor((fmin(p.x0,p.x1)-edge-left)/dx)))),
                       x1=uint32_t(fmax(0.,fmin(dw,ceil((fmax(p.x0,p.x1)+edge-left)/dx)))),
                       z0=uint32_t(fmax(0.,fmin(dh,floor((fmin(p.z0,p.z1)-edge-top)/dz)))),
                       z1=uint32_t(fmax(0.,fmin(dh,ceil((fmax(p.z0,p.z1)+edge-top)/dz))));
        for(uint32_t z=z0;z<z1;++z)for(uint32_t x=x0;x<x1;++x){
            const double px=left+(double(x)+.5)*dx-p.x0,pz=top+(double(z)+.5)*dz-p.z0,
                         t=fmax(0.,fmin(1.,(px*vx+pz*vz)/length2));
            const double ax=px-t*vx,az=pz-t*vz,dist=sqrt(ax*ax+az*az);
            const double u=fmax(0.,fmin(1.,(edge-dist)/fade));
            const uint8_t coverage=uint8_t(round(u*u*(3-2*u)*255));
            auto &dst=data[8+(size_t(z)*w+x)*4+layer];
            if(coverage>dst)dst=coverage;
        }
    }
    *out=data;*out_size=size;return true;
}
}
