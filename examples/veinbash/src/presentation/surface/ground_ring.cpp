#include "presentation/surface/ground_ring.hpp"
#include <math.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
struct Point {double x,z;};
constexpr double tau=6.2831853071795864769;
double cross(Point a,Point b,Point p){return (b.x-a.x)*(p.z-a.z)-(b.z-a.z)*(p.x-a.x);}
bool bridge(const TerrainDefinition &t,uint32_t col,uint32_t row,float *h){
    for(uint32_t i=0;i<t.bridge_count;++i){const auto &b=t.bridges[i];if(col>=b.x0&&col<b.x1&&row>=b.z0&&row<b.z1){*h=b.height;return true;}}
    return false;
}
// Convex quad clipped against a triangle yields at most 7 points; the
// spare entry also tolerates repeated vertices exactly on a boundary.
uint32_t clip(const Point *input,uint32_t count,Point a,Point b,Point (&out)[8]){
    if(!count)return 0;
    uint32_t n=0;Point previous=input[count-1];double before=cross(a,b,previous);
    for(uint32_t i=0;i<count;++i){const Point current=input[i];const double after=cross(a,b,current);const bool old_in=before<=0,new_in=after<=0;
        if(old_in!=new_in){const double fraction=before/(before-after);if(n==8)return UINT32_MAX;
            out[n++]={previous.x+(current.x-previous.x)*fraction,previous.z+(current.z-previous.z)*fraction};}
        if(new_in){if(n==8)return UINT32_MAX;out[n++]=current;}
        previous=current;before=after;
    }
    return n;
}
bool triangle_height(const Point (&tri)[3],const float (&height)[3],Point p,float *out){
    const double area=cross(tri[0],tri[1],tri[2]);if(!area)return false;
    const double b=cross(tri[0],p,tri[2])/area,c=cross(tri[0],tri[1],p)/area;
    *out=float(height[0]+b*(double(height[1])-height[0])+c*(double(height[2])-height[0]));return isfinite(*out);
}
GroundRingResult emit(const TerrainDefinition &t,const Point (&quad)[4],const float color[3],assets::MeshVertex *vertices,uint32_t capacity,uint32_t &count,uint32_t &budget){
    const double size=t.cell_size,half_x=double(t.columns)*size*.5,half_z=double(t.rows)*size*.5;
    double min_x=quad[0].x,max_x=min_x,min_z=quad[0].z,max_z=min_z;for(const auto &p:quad){min_x=fmin(min_x,p.x);max_x=fmax(max_x,p.x);min_z=fmin(min_z,p.z);max_z=fmax(max_z,p.z);}
    if(max_x<-half_x||min_x>half_x||max_z<-half_z||min_z>half_z)return GroundRingResult::ok;
    const auto bound=[](double p,double half,double cell,uint32_t n){return uint32_t(fmin(n-1,fmax(0,floor((p+half)/cell))));};
    const uint32_t first_x=bound(min_x,half_x,size,t.columns),last_x=bound(max_x,half_x,size,t.columns),first_z=bound(min_z,half_z,size,t.rows),last_z=bound(max_z,half_z,size,t.rows);
    const uint64_t tests=uint64_t(last_x-first_x+1)*uint64_t(last_z-first_z+1);if(tests>budget)return GroundRingResult::limit;budget-=uint32_t(tests);
    for(uint32_t row=first_z;;++row){for(uint32_t col=first_x;;++col){
        const double x=double(col)*size-half_x,z=double(row)*size-half_z;const Point corners[]{{x,z},{x,z+size},{x+size,z+size},{x+size,z}};
        float hs[4]{},deck_height{};const bool deck=bridge(t,col,row,&deck_height);
        if(deck){for(float &h:hs)h=deck_height;}
        else if(!terrain_vertex_height(t,col,row,&hs[0])||!terrain_vertex_height(t,col,row+1,&hs[1])||!terrain_vertex_height(t,col+1,row+1,&hs[2])||!terrain_vertex_height(t,col+1,row,&hs[3]))return GroundRingResult::invalid;
        constexpr uint32_t indices[2][3]{{0,1,2},{0,2,3}};
        for(uint32_t side=0;side<2;++side){const auto &ix=indices[side];const Point tri[]{corners[ix[0]],corners[ix[1]],corners[ix[2]]};const float heights[]{hs[ix[0]],hs[ix[1]],hs[ix[2]]};
            Point a[8]{},b[8]{};memcpy(a,quad,sizeof(quad));uint32_t n=4;
            for(uint32_t edge=0;edge<3&&n;++edge){n=clip(a,n,tri[edge],tri[(edge+1)%3],b);if(n==UINT32_MAX)return GroundRingResult::invalid;memcpy(a,b,size_t(n)*sizeof(Point));}
            if(n<3)continue;
            float normal[3]{0,1,0};if(!deck&&!terrain_triangle_normal(t,col+row*t.columns,side==0,normal))return GroundRingResult::invalid;
            for(uint32_t i=1;i+1<n;++i){const double area=cross(a[0],a[i],a[i+1]);if(!area)continue;
                if(capacity-count<3)return GroundRingResult::limit;
                const Point points[]{a[0],area<0?a[i]:a[i+1],area<0?a[i+1]:a[i]};
                for(auto p:points){float h{};if(!triangle_height(tri,heights,p,&h))return GroundRingResult::invalid;
                    vertices[count++]={{float(p.x),h,float(p.z)},{color[0],color[1],color[2]},{normal[0],normal[1],normal[2]}};}
            }
        }
        if(col==last_x)break;
    }if(row==last_z)break;}
    return GroundRingResult::ok;
}
}
bool ground_ring_height(const TerrainDefinition &t,float x,float z,float *height){
    if(!height||!isfinite(x)||!isfinite(z)||!terrain_dimensions(t.columns,t.rows,t.cell_size,nullptr,nullptr,nullptr)||(t.bridge_count&&!t.bridges))return false;
    const double size=t.cell_size,ix=(double(x)+double(t.columns)*size*.5)/size,iz=(double(z)+double(t.rows)*size*.5)/size;
    if(ix<0||iz<0||ix>t.columns||iz>t.rows)return false;
    const uint32_t col=uint32_t(fmin(t.columns-1,floor(ix))),row=uint32_t(fmin(t.rows-1,floor(iz)));
    return bridge(t,col,row,height)||terrain_sample(t,x,z,height);
}
GroundRingResult ground_ring_append(const TerrainDefinition &t,float x,float z,float radius,const GroundRingWidth *widths,uint32_t samples,const float color[3],const float outline[3],assets::MeshVertex *vertices,uint32_t capacity,uint32_t *count,uint32_t *cell_budget){
    if(!count||!cell_budget||*count>capacity||!vertices||!widths||!samples||samples<3||!isfinite(x)||!isfinite(z)||!isfinite(radius)||radius<=0||!color||!outline||!terrain_dimensions(t.columns,t.rows,t.cell_size,nullptr,nullptr,nullptr)||(t.bridge_count&&!t.bridges))return GroundRingResult::invalid;
    for(uint32_t i=0;i<samples;++i){const auto w=widths[i];if(!isfinite(w.fill)||!isfinite(w.border)||w.fill<=0||w.border<=w.fill||w.border>=radius)return GroundRingResult::invalid;}
    uint32_t n=*count,budget=*cell_budget;
    for(uint32_t i=0;i<samples;++i){const uint32_t j=(i+1)%samples;const double a=double(i)*tau/samples,b=double(j)*tau/samples;
        const Point direction[]{ {cos(a),sin(a)},{cos(b),sin(b)}};
        const auto position=[&](uint32_t end,double r){return Point{x+direction[end].x*r,z+direction[end].z*r};};
        const auto w=widths[i],next=widths[j];const double inner[]{radius-w.border,radius-w.fill,radius+w.fill},outer[]{radius-w.fill,radius+w.fill,radius+w.border};
        const double inner_next[]{radius-next.border,radius-next.fill,radius+next.fill},outer_next[]{radius-next.fill,radius+next.fill,radius+next.border};
        for(uint32_t band=0;band<3;++band){const Point quad[]{position(0,outer[band]),position(1,outer_next[band]),position(1,inner_next[band]),position(0,inner[band])};
            const auto result=emit(t,quad,band==1?color:outline,vertices,capacity,n,budget);if(result!=GroundRingResult::ok)return result;}
    }
    *count=n;*cell_budget=budget;return GroundRingResult::ok;
}
}
