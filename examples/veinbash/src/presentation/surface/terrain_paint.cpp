#include "presentation/surface/terrain_paint.hpp"
#include "veingine/assets/binary.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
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

namespace {
uint32_t distance_step(uint32_t value,uint32_t step){return value<=UINT32_MAX-step?value+step:UINT32_MAX;}
void relax(uint32_t &value,uint32_t neighbor,uint32_t step){const auto candidate=distance_step(neighbor,step);if(candidate<value)value=candidate;}
double smooth01(double t){t=fmax(0.,fmin(1.,t));return t*t*(3.-2.*t);}
double field_distance(const uint32_t *field,uint32_t cols,uint32_t rows,double gx,double gz){
    gx=fmax(0.,fmin(double(cols-1),gx));gz=fmax(0.,fmin(double(rows-1),gz));
    const auto x=uint32_t(floor(gx)),z=uint32_t(floor(gz)),xp=x+1<cols?x+1:x,zp=z+1<rows?z+1:z;
    const double u=gx-x,v=gz-z;
    return ((field[x+z*cols]*(1.-u)+field[xp+z*cols]*u)*(1.-v)+(field[x+zp*cols]*(1.-u)+field[xp+zp*cols]*u)*v)/3.;
}
}
bool shore_control_apply(const Content &c,const ShoreControl &q,size_t budget,uint8_t *bytes,size_t size){
    if(!q.enabled||!c.terrain.water_enabled)return true;
    const auto &t=c.terrain;uint32_t count{};float width{},depth{};
    if(!bytes||size<8||size>budget||!terrain_dimensions(t.columns,t.rows,t.cell_size,&count,&width,&depth)||width!=c.map_width||depth!=c.map_depth||
       !t.heights||!isfinite(t.water_level)||q.soil_layer>=4||q.rock_layer>=4||q.soil_layer==q.rock_layer||
       !(isfinite(q.width)&&q.width>0&&isfinite(q.height_fade)&&q.height_fade>0&&isfinite(q.rock_slope_min)&&q.rock_slope_min>=0&&
       isfinite(q.rock_slope_max)&&q.rock_slope_max<=1&&q.rock_slope_max>q.rock_slope_min&&isfinite(q.edge_variation)&&
       q.edge_variation>=0&&q.edge_variation<=q.width*.5f&&isfinite(q.noise_frequency)&&
       q.noise_frequency>0&&double(q.noise_frequency)*fmax(c.map_width,c.map_depth)<double(INT64_MAX/4))||
       size_t(count)>(budget-size)/sizeof(uint32_t))return false;
    const uint32_t w=assets::read_u32_le(bytes),h=assets::read_u32_le(bytes+4);
    if(!w||!h||size_t(w)>(size-8)/4/h||size!=8+size_t(w)*h*4)return false;
    auto *field=static_cast<uint32_t *>(malloc(size_t(count)*sizeof(uint32_t)));if(!field)return false;
    bool water=false;
    for(uint32_t i=0;i<count;++i){const bool wet=terrain_cell_flooded(t,i);field[i]=wet?0:UINT32_MAX;water|=wet;}
    if(!water){free(field);return true;}
    // Two-pass 3/4 chamfer field, independent of authored shoreline width.
    // Flood sources are actual water cells, never renderer categories.
    for(uint32_t z=0;z<t.rows;++z)for(uint32_t x=0;x<t.columns;++x){
        const uint32_t i=x+z*t.columns;
        if(x)relax(field[i],field[i-1],3);
        if(z){relax(field[i],field[i-t.columns],3);if(x)relax(field[i],field[i-t.columns-1],4);if(x+1<t.columns)relax(field[i],field[i-t.columns+1],4);}
    }
    for(uint32_t z=t.rows;z--;)for(uint32_t x=t.columns;x--;){
        const uint32_t i=x+z*t.columns;
        if(x+1<t.columns)relax(field[i],field[i+1],3);
        if(z+1<t.rows){relax(field[i],field[i+t.columns],3);if(x)relax(field[i],field[i+t.columns-1],4);if(x+1<t.columns)relax(field[i],field[i+t.columns+1],4);}
    }
    const double dx=double(c.map_width)/w,dz=double(c.map_depth)/h;
    for(uint32_t z=0;z<h;++z)for(uint32_t x=0;x<w;++x){
        const double gx=(double(x)+.5)*t.columns/w-.5,gz=(double(z)+.5)*t.rows/h-.5;
        const double distance=field_distance(field,t.columns,t.rows,gx,gz)*t.cell_size;
        if(distance>double(q.width)+q.edge_variation)continue;
        const float wx=float((double(x)+.5)*dx-double(c.map_width)*.5),wz=float((double(z)+.5)*dz-double(c.map_depth)*.5);
        float elevation{},normal[3]{};
        if(!terrain_sample(t,wx,wz,&elevation,normal)){free(field);return false;}
        const double height=double(elevation)-t.water_level;
        if(height<0||height>=q.height_fade)continue;
        const double jitter=q.edge_variation?double(q.edge_variation)*road_noise(double(wx)*q.noise_frequency,double(wz)*q.noise_frequency):0.;
        const double weight=(1.-smooth01((distance+jitter)/q.width))*(1.-smooth01(height/q.height_fade));
        auto *pixel=bytes+8+(size_t(z)*w+x)*4;
        const unsigned sum=unsigned(pixel[0])+pixel[1]+pixel[2]+pixel[3];
        if(sum>=255)continue; // existing road/control painter has priority
        const unsigned shore=unsigned(lround(weight*(255-sum)));
        const double rock=smooth01((1.-normal[1]-q.rock_slope_min)/(q.rock_slope_max-q.rock_slope_min));
        const unsigned stone=unsigned(lround(shore*rock));
        pixel[q.soil_layer]=uint8_t(unsigned(pixel[q.soil_layer])+shore-stone);
        pixel[q.rock_layer]=uint8_t(unsigned(pixel[q.rock_layer])+stone);
    }
    free(field);return true;
}

bool biome_control_apply(const Content &c,uint8_t *bytes,size_t size){
    if(!c.biome_surface)return true;
    const auto &t=c.terrain;uint32_t count{};
    if(!bytes||size<8||!terrain_dimensions(t.columns,t.rows,t.cell_size,&count,nullptr,nullptr))return false;
    const uint32_t w=assets::read_u32_le(bytes),h=assets::read_u32_le(bytes+4);
    if(!w||!h||size_t(w)>(size-8)/4/h||size!=8+size_t(w)*h*4)return false;
    for(uint32_t z=0;z<h;++z)for(uint32_t x=0;x<w;++x){
        auto *pixel=bytes+8+(size_t(z)*w+x)*4;
        const unsigned sum=unsigned(pixel[0])+pixel[1]+pixel[2]+pixel[3];
        if(sum>=255)continue; // road and physically derived shoreline keep priority
        const double gx=fmax(0.,fmin(double(t.columns-1),(double(x)+.5)*t.columns/w-.5));
        const double gz=fmax(0.,fmin(double(t.rows-1),(double(z)+.5)*t.rows/h-.5));
        const auto ix=uint32_t(gx),iz=uint32_t(gz),nx=ix+1<t.columns?ix+1:ix,nz=iz+1<t.rows?iz+1:iz;
        const double u=gx-ix,v=gz-iz;const unsigned remaining=(unsigned(c.biome_strength)*(255-sum)+127)/255;
        uint32_t add[4]{},total=0;double rem[4]{};
        for(uint32_t k=0;k<4;++k){
            const auto sample=[&](uint32_t xx,uint32_t zz){return c.biome_surface[(size_t(zz)*t.columns+xx)*4+k];};
            const double value=((sample(ix,iz)*(1-u)+sample(nx,iz)*u)*(1-v)+(sample(ix,nz)*(1-u)+sample(nx,nz)*u)*v)*remaining/255.;
            add[k]=uint32_t(floor(value));rem[k]=value-add[k];total+=add[k];
        }
        if(total>remaining)return false;
        for(;total<remaining;++total){uint32_t best=0;for(uint32_t k=1;k<4;++k)if(rem[k]>rem[best])best=k;++add[best];rem[best]=0.;}
        for(uint32_t k=0;k<4;++k)pixel[k]=uint8_t(pixel[k]+add[k]);
    }
    return true;
}

}
