#include "presentation/surface/terrain.hpp"
#include <float.h>
#include <math.h>

namespace veingine::examples::veinbash {
namespace {
bool clip(double origin,double direction,double low,double high,double &first,double &last) {
    if(direction==0)return origin>=low&&origin<=high;
    const double a=(low-origin)/direction,b=(high-origin)/direction;
    first=fmax(first,fmin(a,b));last=fmin(last,fmax(a,b));
    return first<=last;
}
int64_t start_cell(double coordinate,double origin,double size,uint32_t count,double direction) {
    const double local=(coordinate-origin)/size;
    const double base=floor(local);
    int64_t index=int64_t(base);
    // The boundary shared by two cells belongs to the cell being entered.
    if(direction<0&&local==base)--index;
    if(index<0)index=0;
    if(index>=int64_t(count))index=int64_t(count)-1;
    return index;
}
bool triangle(const float o[3],const float d[3],double x,double z,double size,
              double h00,double h10,double h01,double h11,bool upper,double first,double last,double *out) {
    // Surface plane h(u,v)=h00+du*u+dv*v. The render diagonal is u=v.
    const double du=upper?h11-h01:h10-h00;
    const double dv=upper?h01-h00:h11-h10;
    const double numerator=h00+du*(double(o[0])-x)/size+dv*(double(o[2])-z)/size-o[1];
    const double denominator=double(d[1])-du*d[0]/size-dv*d[2]/size;
    if(denominator==0)return false; // coplanar rays have no unique hit
    const double t=numerator/denominator;
    const double tol=64*DBL_EPSILON*fmax(1.,fabs(t));
    if(!isfinite(t)||t<0||t<first-tol||t>last+tol)return false;
    const double u=(double(o[0])+t*d[0]-x)/size,v=(double(o[2])+t*d[2]-z)/size;
    const double edge_tol=64*DBL_EPSILON*fmax(1.,fmax(fabs(x),fabs(z))/size);
    if(u<-edge_tol||v<-edge_tol||u>1+edge_tol||v>1+edge_tol||
        (upper?v+edge_tol<u:u+edge_tol<v))return false;
    *out=t;return true;
}
} // namespace
bool terrain_raycast(const TerrainDefinition &map,const float origin[3],const float direction[3],double *parameter) {
    if(!origin||!direction||!parameter)return false;
    for(unsigned i=0;i<3;++i)if(!isfinite(origin[i])||!isfinite(direction[i]))return false;
    if(direction[0]==0&&direction[1]==0&&direction[2]==0)return false;
    if(!terrain_dimensions(map.columns,map.rows,map.cell_size,nullptr,nullptr,nullptr))return false;
    const double size=map.cell_size,width=double(map.columns)*size,depth=double(map.rows)*size;
    const double left=-width*.5,top=-depth*.5;
    double enter=0,exit=INFINITY;
    if(!clip(origin[0],direction[0],left,left+width,enter,exit)||
        !clip(origin[2],direction[2],top,top+depth,enter,exit)||!isfinite(enter))return false;
    int64_t cx=start_cell(double(origin[0])+enter*direction[0],left,size,map.columns,direction[0]);
    int64_t cz=start_cell(double(origin[2])+enter*direction[2],top,size,map.rows,direction[2]);
    const int sx=(direction[0]>0)-(direction[0]<0),sz=(direction[2]>0)-(direction[2]<0);
    // Each iteration crosses at least one cell boundary. No traversal of cells
    // unrelated to the ray, including vertical-ray constant one-cell cost.
    while(cx>=0&&cz>=0&&cx<int64_t(map.columns)&&cz<int64_t(map.rows)&&enter<=exit){
        const double x=left+double(cx)*size,z=top+double(cz)*size;
        const double tx=sx?(x+(sx>0?size:0)-origin[0])/direction[0]:INFINITY;
        const double tz=sz?(z+(sz>0?size:0)-origin[2])/direction[2]:INFINITY;
        const double end=fmin(exit,fmin(tx,tz));
        float a{},b{},c{},d{};
        if(!terrain_vertex_height(map,uint32_t(cx),uint32_t(cz),&a)||
           !terrain_vertex_height(map,uint32_t(cx+1),uint32_t(cz),&b)||
           !terrain_vertex_height(map,uint32_t(cx),uint32_t(cz+1),&c)||
           !terrain_vertex_height(map,uint32_t(cx+1),uint32_t(cz+1),&d))return false;
        double t0{},t1{};
        const bool hit0=triangle(origin,direction,x,z,size,a,b,c,d,true,enter,end,&t0);
        const bool hit1=triangle(origin,direction,x,z,size,a,b,c,d,false,enter,end,&t1);
        if(hit0||hit1){*parameter=hit0&&hit1?fmin(t0,t1):hit0?t0:t1;return true;}
        if(end>=exit||(!sx&&!sz))break;
        if(tx<=tz)cx+=sx;
        if(tz<=tx)cz+=sz;
        enter=fmax(enter,end);
    }
    return false;
}
}
