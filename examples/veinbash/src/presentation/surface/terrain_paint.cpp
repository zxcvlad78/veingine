#include "presentation/surface/terrain_paint.hpp"
#include "veingine/assets/binary.hpp"
#include <math.h>
#include <stdlib.h>
namespace veingine::examples::veinbash {
namespace {
double lattice(uint32_t x,uint32_t z){
    // Unsigned deterministic integer mixer; no global RNG or frame noise.
    uint32_t v=x*0x9e3779b9u+z*0x85ebca6bu;
    v^=v>>16;v*=0x7feb352du;v^=v>>15;v*=0x846ca68bu;v^=v>>16;
    return double(v)/UINT32_MAX*2-1;
}
double road_noise(double x,double z){
    const double px=floor(x),pz=floor(z);const auto ix=uint32_t(int64_t(px)),iz=uint32_t(int64_t(pz));
    double u=x-px,v=z-pz;u=u*u*(3-2*u);v=v*v*(3-2*v);
    const double a=lattice(ix,iz),b=lattice(ix+1,iz),c=lattice(ix,iz+1),d=lattice(ix+1,iz+1);
    return (a+(b-a)*u)*(1-v)+(c+(d-c)*u)*v;
}
}
bool path_control_texture_grid(const Content &c,uint32_t w,uint32_t h,float fade,uint32_t layer,size_t budget,uint8_t **out,size_t *out_size,float variation,float frequency){
    if(!out||!out_size||layer>=4||!w||!h||!isfinite(fade)||fade<=0||
       !isfinite(c.map_width)||c.map_width<=0||!isfinite(c.map_depth)||c.map_depth<=0||
       !isfinite(variation)||variation<0||variation>fade*.5f||!isfinite(frequency)||
       (variation>0&&(frequency<=0||double(frequency)*fmax(c.map_width,c.map_depth)>double(INT64_MAX/4)))||
       (c.path_count&&!c.paths)||budget<8||size_t(w)>(budget-8)/4/h||size_t(w)>(SIZE_MAX-8)/4/h)return false;
    const double dw=w,dh=h;
    const size_t size=8+size_t(w)*h*4;
    if(size>budget)return false;
    auto *data=static_cast<uint8_t *>(calloc(1,size));if(!data)return false;
    assets::write_u32_le(data,w);assets::write_u32_le(data+4,h);
    const double dx=double(c.map_width)/w,dz=double(c.map_depth)/h,
                 left=-double(c.map_width)*.5,top=-double(c.map_depth)*.5;
    for(uint32_t i=0;i<c.path_count;++i){
        const auto &p=c.paths[i];
        const double vx=double(p.x1)-p.x0,vz=double(p.z1)-p.z0,length2=vx*vx+vz*vz;
        const double radius=double(p.width)*.5,edge=radius+fade*.5,extent=edge+variation;
        if(!isfinite(length2)||length2<=0||!isfinite(edge)||radius<=0){free(data);return false;}
        const uint32_t x0=uint32_t(fmax(0.,fmin(dw,floor((fmin(p.x0,p.x1)-extent-left)/dx)))),
                       x1=uint32_t(fmax(0.,fmin(dw,ceil((fmax(p.x0,p.x1)+extent-left)/dx)))),
                       z0=uint32_t(fmax(0.,fmin(dh,floor((fmin(p.z0,p.z1)-extent-top)/dz)))),
                       z1=uint32_t(fmax(0.,fmin(dh,ceil((fmax(p.z0,p.z1)+extent-top)/dz))));
        for(uint32_t z=z0;z<z1;++z)for(uint32_t x=x0;x<x1;++x){
            const double px=left+(double(x)+.5)*dx-p.x0,pz=top+(double(z)+.5)*dz-p.z0,
                         t=fmax(0.,fmin(1.,(px*vx+pz*vz)/length2));
            const double ax=px-t*vx,az=pz-t*vz,dist=sqrt(ax*ax+az*az);
            const double jitter=variation>0?variation*road_noise((px+p.x0)*frequency,(pz+p.z0)*frequency):0;
            const double u=fmax(0.,fmin(1.,(edge+jitter-dist)/fade));
            const uint8_t coverage=uint8_t(round(u*u*(3-2*u)*255));
            auto &dst=data[8+(size_t(z)*w+x)*4+layer];
            if(coverage>dst)dst=coverage;
        }
    }
    *out=data;*out_size=size;return true;
}
bool path_control_texture(const Content &c,float density,float fade,uint32_t layer,size_t budget,uint8_t **out,size_t *out_size,float variation,float frequency){
    if(!isfinite(density)||density<=0||!isfinite(c.map_width)||c.map_width<=0||!isfinite(c.map_depth)||c.map_depth<=0)return false;
    const double dw=ceil(double(c.map_width)*density),dh=ceil(double(c.map_depth)*density);
    if(dw<1||dh<1||dw>UINT32_MAX||dh>UINT32_MAX)return false;
    return path_control_texture_grid(c,uint32_t(dw),uint32_t(dh),fade,layer,budget,out,out_size,variation,frequency);
}

}
