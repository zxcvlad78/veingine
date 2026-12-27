#include "veingine/renderer3d/camera.hpp"
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace veingine::renderer3d;
static void check(bool valid,const char *label) {
    if(!valid){fprintf(stderr,"orthographic camera: %s\n",label);exit(1);}
}
static bool near(double a,double b,double tolerance=1.e-4){return fabs(a-b)<=tolerance;}
static uint32_t state=0x5ca1e123u;
static float random_unit() {
    state=state*1664525u+1013904223u;
    return float(state>>8)*(1.f/16777216);
}
int main(){
    const View3D view{{1,2,3},{1,2,2},{0,1,0},0,2,1,10,4};
    Matrix4 vp{};
    check(camera3d_matrix(&vp,view),"valid orthographic VP without perspective FOV");
    ScreenPoint3D point{};
    check(project3d(&point,vp,{5,4,2},800,400)&&near(point.x,800)&&near(point.y,0)&&
          near(point.depth,-1),"known upper-right near corner");
    check(project3d(&point,vp,{-3,0,-7},800,400)&&near(point.x,0)&&near(point.y,400)&&
          near(point.depth,1),"known lower-left far corner");
    Ray3D corner{},center{};
    check(camera3d_ray(&corner,view,800,0,800,400)&&camera3d_ray(&center,view,400,200,800,400),
          "parallel screen rays");
    check(near(corner.origin.x,5)&&near(corner.origin.y,4)&&near(corner.origin.z,2)&&
          near(center.origin.x,1)&&near(center.origin.y,2)&&near(center.origin.z,2)&&
          near(corner.direction.z,-1)&&!memcmp(&corner.direction,&center.direction,sizeof(Vec3)),
          "origin on near plane, direction independent of pixel");
    auto zoom=view;zoom.orthographic_height=8;
    check(camera3d_matrix(&vp,zoom)&&project3d(&point,vp,{5,4,2},800,400)&&
          near(point.x,600)&&near(point.y,100),"doubling span halves screen displacement");
    const auto held_matrix=vp;const auto held_ray=corner;
    const float bad_spans[]{-1,NAN,INFINITY,-INFINITY,FLT_TRUE_MIN};
    for(float span:bad_spans){
        auto bad=view;bad.orthographic_height=span;
        check(!camera3d_matrix(&vp,bad)&&!memcmp(&vp,&held_matrix,sizeof(vp))&&
              !camera3d_ray(&corner,bad,800,0,800,400)&&!memcmp(&corner,&held_ray,sizeof(corner)),
              "invalid span preserves matrix and ray");
    }
    auto bad=view;bad.aspect=0;
    check(!camera3d_projection(&vp,bad)&&!memcmp(&vp,&held_matrix,sizeof(vp)),
          "invalid aspect preserves projection");
    bad=view;bad.near_plane=bad.far_plane;
    check(!camera3d_matrix(&vp,bad),"invalid interval rejected");
    bad=view;bad.orthographic_height=FLT_MAX;bad.aspect=FLT_MAX;
    check(!camera3d_projection(&vp,bad),"unrepresentable matrix scale rejected");
    bad=view;bad.target=bad.eye;
    check(!camera3d_ray(&corner,bad,400,200,800,400),"invalid orientation rejected");
    check(!camera3d_ray(&corner,view,FLT_MAX,0,FLT_TRUE_MIN,400)&&
          !memcmp(&corner,&held_ray,sizeof(corner)),"unrepresentable ray origin rejected");
    // Arbitrary orientations, sizes and depth ranges. The actual generated
    // near-plane ray is projected at near, mid and far; position stays fixed.
    for(unsigned i=0;i<2048;++i){
        const float yaw=random_unit()*6.2831853f,pitch=(random_unit()-.5f)*2.8f;
        const Vec3 eye{(random_unit()-.5f)*20,(random_unit()-.5f)*20,(random_unit()-.5f)*20};
        const Vec3 target{eye.x+cosf(pitch)*cosf(yaw),eye.y+sinf(pitch),eye.z+cosf(pitch)*sinf(yaw)};
        const View3D varied{eye,target,{0,1,0},0,.5f+2.5f*random_unit(),.1f,50,3+40*random_unit()};
        check(camera3d_matrix(&vp,varied),"varied VP");
        const float w=varied.aspect*600,h=600,x=random_unit()*w,y=random_unit()*h;
        Ray3D ray{},other{};
        check(camera3d_ray(&ray,varied,x,y,w,h)&&camera3d_ray(&other,varied,w-x,h-y,w,h)&&
              !memcmp(&ray.direction,&other.direction,sizeof(Vec3)),"varied parallel rays");
        const float distances[]{0,(varied.far_plane-varied.near_plane)*.5f,varied.far_plane-varied.near_plane};
        const float depths[]{-1,0,1};
        for(unsigned j=0;j<3;++j){
            const auto o=ray.origin,d=ray.direction;const auto t=distances[j];
            check(project3d(&point,vp,{o.x+t*d.x,o.y+t*d.y,o.z+t*d.z},w,h)&&
                  near(point.x,x,.006)&&near(point.y,y,.006)&&near(point.depth,depths[j],.00001),
                  "projected ray retains pixel and correct NDC depth");
        }
    }
    puts("Orthographic camera: known corners/zoom, rejection, 2048 orientations and 6144 ray projections passed.");
}
