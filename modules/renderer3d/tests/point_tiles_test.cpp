#include "../src/point_tiles.hpp"
#include "veingine/renderer3d/camera.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace r=veingine::renderer3d;namespace d=r::detail;namespace g=veingine::graphics;
static g::RenderError error{};
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Point tiles CPU: %s (%s)\n",label,error.message);exit(1);}}
static uint32_t random_state=0x9e3779b9u;
static float random_signed(){random_state^=random_state<<13;random_state^=random_state>>17;random_state^=random_state<<5;return float(random_state>>8)*(2.f/16777215.f)-1.f;}
static bool has_source(const d::PointTileStorage &s,uint32_t x,uint32_t y,uint32_t source){
    const auto &range=s.ranges[y*s.frame.columns+x];
    if(s.frame.source_count&&range.count==s.frame.source_count)return source<s.frame.source_count;
    for(uint32_t i=0;i<range.count;++i)if(s.indices[range.offset+i]==source)return true;
    return false;
}
static void stable(const d::PointTileStorage &s,uint32_t source_count){
    uint32_t offset=0;
    for(uint32_t i=0;i<s.frame.tile_count;++i){
        const auto &r=s.ranges[i];
        if(source_count&&r.count==source_count){check(!r.offset,"implicit full tile");continue;}
        check(r.offset==offset,"contiguous tile ranges");
        for(uint32_t j=0;j<r.count;++j){
            const auto v=s.indices[r.offset+j];
            check(v<source_count&&(!j||s.indices[r.offset+j-1]<v),"stable unique source order");
        }
        offset+=r.count;
    }
    check(offset==s.frame.index_count,"exact index count");
}
int main(){
    const r::PointTileBudget budget{13,128,128*512};
    size_t bytes=0;auto *s=d::point_tile_storage_create(budget,&bytes);
    check(s&&bytes==sizeof(*s)+budget.max_tiles*sizeof(d::PointTileRange)+budget.max_indices*sizeof(uint32_t),"one bounded allocation");
    const int viewport[]{-7,5,111,85};
    constexpr unsigned count=512;float packed[count*r::point_light_floats]{};
    for(unsigned i=0;i<count;++i){
        r::PointLightParams p{{random_signed()*4,random_signed()*3,random_signed()*3},.02f+(random_signed()+1)*.8f,{1,.5f,.2f},.01f};
        check(r::point_light_pack(packed+i*r::point_light_floats,p),"valid randomized sphere");
    }
    // A real eye-plane crossing and an extreme finite offscreen sphere.
    check(r::point_light_pack(packed,{{0,0,3},.5f,{1,0,0},.2f})&&
          r::point_light_pack(packed+r::point_light_floats,{{FLT_MAX,0,0},1,{0,0,0},.2f}),"edge spheres");
    const r::View3D views[]{
        {{0,0,3},{0,0,0},{0,1,0},1.0f,float(viewport[2])/viewport[3],.1f,20},
        {{0,0,3},{0,0,0},{0,1,0},1.0f,float(viewport[2])/viewport[3],.1f,20,2.4f},
        {{2,1,4},{0,0,0},{0,1,0},.8f,float(viewport[2])/viewport[3],.2f,40}
    };
    uint64_t checked_samples=0;
    for(const auto &view:views){
        r::Matrix4 vp{};check(r::camera3d_matrix(&vp,view)&&d::point_tile_prepare(s,budget,vp,viewport,{packed,count},&error),"actual camera tile list");
        check(s->frame.columns==9&&s->frame.rows==7&&s->frame.tile_count==63&&s->frame.source_count==count,"partial tile grid");
        stable(*s,count);
        if(&view==&views[0])for(uint32_t y=0;y<s->frame.rows;++y)for(uint32_t x=0;x<s->frame.columns;++x)
            check(has_source(*s,x,y,0),"eye crossing conservative full grid");
        // Independent clip projection of sampled interior points in each
        // actual world sphere. Every visible sample's tile must contain it.
        for(unsigned i=0;i<count;++i){
            const auto *p=packed+i*r::point_light_floats;
            for(unsigned j=0;j<96;++j){
                float x=random_signed(),y=random_signed(),z=random_signed();const float norm=x*x+y*y+z*z;
                if(norm>=1)continue;
                const double world[]{double(p[0])+p[3]*x,double(p[1])+p[3]*y,double(p[2])+p[3]*z,1};
                double clip[4]{};
                for(unsigned r=0;r<4;++r)for(unsigned k=0;k<4;++k)clip[r]+=vp.values[k*4+r]*world[k];
                if(clip[3]<=0||fabs(clip[0])>clip[3]||fabs(clip[1])>clip[3]||fabs(clip[2])>clip[3])continue;
                const double px=(clip[0]/clip[3]*.5+.5)*viewport[2],py=(clip[1]/clip[3]*.5+.5)*viewport[3];
                const uint32_t tx=uint32_t(px)/budget.tile_pixels,ty=uint32_t(py)/budget.tile_pixels;
                if(tx>=s->frame.columns||ty>=s->frame.rows)continue;
                check(has_source(*s,tx,ty,i),"no false-negative visible sphere sample");++checked_samples;
            }
        }
        auto small=budget;small.max_indices=1;
        check(!d::point_tile_prepare(s,small,vp,viewport,{packed,count},&error)&&!s->frame.tile_count,"reject index overflow before publication");
        small=budget;small.max_tiles=62;
        check(!d::point_tile_prepare(s,small,vp,viewport,{packed,count},&error)&&!s->frame.tile_count,"reject tile overflow");
        check(d::point_tile_prepare(s,budget,vp,viewport,{},&error)&&!s->frame.index_count,"empty reuse no stale range");
        stable(*s,0);
    }
    check(checked_samples>1000,"actual differential samples");
    r::Matrix4 vp{};check(r::camera3d_matrix(&vp,views[0]),"full overlap camera");
    for(unsigned i=0;i<count;++i)check(r::point_light_pack(packed+i*r::point_light_floats,{{0,0,3},.5f,{1,0,0},.2f}),"full overlap points");
    auto tiny=budget;tiny.max_indices=1;
    check(d::point_tile_prepare(s,tiny,vp,viewport,{packed,count},&error)&&s->frame.index_count==0,"all-full tiles need no index payload");
    stable(*s,count);
    for(uint32_t i=0;i<s->frame.tile_count;++i)check(s->ranges[i].count==count,"all full tiles implicit");
    printf("conservative sample checks %llu, exact reserved bytes %zu\n",(unsigned long long)checked_samples,bytes);
    d::point_tile_storage_destroy(s);
}
