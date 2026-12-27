#include "veingine/renderer3d/lod.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

namespace r = veingine::renderer3d;
namespace s = veingine::scene;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "LOD: %s\n", label);
        exit(1);
    }
}
static double brute(const r::Matrix4 &vp, const s::Matrix4 &m, const r::Bounds3D &b, float w, float h) {
    double xmin = INFINITY, ymin = INFINITY, xmax = -INFINITY, ymax = -INFINITY;
    for (unsigned i=0; i<8; ++i) {
        const s::Vec3 p{(i&1)?b.max[0]:b.min[0], (i&2)?b.max[1]:b.min[1], (i&4)?b.max[2]:b.min[2]};
        const auto world = s::transform_point(m, p);
        r::ScreenPoint3D screen{};
        check(r::project3d(&screen, vp, {world.x,world.y,world.z}, w,h), "reference project");
        xmin=fmin(xmin,screen.x); ymin=fmin(ymin,screen.y);
        xmax=fmax(xmax,screen.x); ymax=fmax(ymax,screen.y);
    }
    return fmax(xmax-xmin,ymax-ymin);
}
int main() {
    r::Matrix4 vp{};
    constexpr float right_angle=1.57079632679f;
    check(r::camera3d_matrix(&vp, {{0,0,0},{0,0,-1},{0,1,0},right_angle,2,.1f,100}),
          "perspective VP");
    s::Transform position{};
    position.translation={0,0,-4};
    s::Matrix4 world{};
    const r::Bounds3D rect{{-1,-2,0},{1,2,0}};
    double pixels{};
    check(s::transform_matrix(position,&world) &&
          r::lod_projected_pixels(vp,world,rect,800,400,.1f,&pixels) &&
          fabs(pixels-200)<.001, "known rectangle projection");
    position.translation.z=-8;
    check(s::transform_matrix(position,&world) &&
          r::lod_projected_pixels(vp,world,rect,800,400,.1f,&pixels) &&
          fabs(pixels-100)<.001, "distance halves detail");
    check(r::lod_projected_pixels(vp,world,rect,1600,800,.1f,&pixels) &&
          fabs(pixels-200)<.001,"viewport resolution changes pixel size");
    position.scale={5,1,2};
    position.translation={5,2,-10};
    position.rotation={0,.5f,0,.8660254f};
    const r::Bounds3D box{{-1,-2,-1},{1,2,1}};
    check(s::transform_matrix(position,&world) &&
          r::lod_projected_pixels(vp,world,box,800,400,.1f,&pixels) &&
          fabs(pixels-brute(vp,world,box,800,400))<.002,
          "rotated/nonuniform/off-axis perspective matches independent eight-corner projection");
    position={};
    position.translation.z=-.1f;
    check(s::transform_matrix(position,&world) &&
          r::lod_projected_pixels(vp,world,box,800,400,.1f,&pixels) && isinf(pixels),
          "near-plane crossing selects finest");
    const double held=pixels;
    check(!r::lod_projected_pixels(vp,world,box,-1,400,.1f,&pixels) && pixels==held,
          "invalid dimensions preserve output");
    check(!r::lod_projected_pixels(vp,world,{{1,0,0},{0,1,1}},800,400,.1f,&pixels),
          "invalid bounds rejected");
    world.values[3]=1;
    check(!r::lod_projected_pixels(vp,world,box,800,400,.1f,&pixels),"nonaffine transform rejected");
    check(s::transform_matrix(position,&world) && r::projection_orthographic(&vp,-4,4,-2,2,.1f,100) &&
          r::lod_projected_pixels(vp,world,box,800,400,.1f,&pixels)&&isinf(pixels),
          "orthographic near plane conservatively selects finest");
    position.translation={0,0,-8};
    check(s::transform_matrix(position,&world)&&r::lod_projected_pixels(vp,world,box,800,400,.1f,&pixels)&&
          fabs(pixels-400)<.001,"orthographic rectangle has known projected size");
    position.translation.z=-32;
    check(s::transform_matrix(position,&world)&&r::lod_projected_pixels(vp,world,box,800,400,.1f,&pixels)&&
          fabs(pixels-400)<.001,"orthographic distance does not change size");
    position.rotation={0,.5f,0,.8660254f};position.scale={5,1,2};
    check(s::transform_matrix(position,&world)&&r::lod_projected_pixels(vp,world,box,800,400,.1f,&pixels)&&
          fabs(pixels-brute(vp,world,box,800,400))<.002,"ortho affine extent matches eight corners");
    uint32_t random_state=0x5ca1e123u;
    const auto random_unit=[&](){random_state=random_state*1664525u+1013904223u;return float(random_state>>8)*(1.f/16777216);};
    for(unsigned i=0;i<2048;++i){
        s::Matrix4 model{{1,0,0,0,0,1,0,0,0,0,1,0,0,0,-40,1}};
        for(unsigned col=0;col<3;++col)for(unsigned row=0;row<3;++row)
            model.values[col*4+row]=2*random_unit()-1;
        model.values[12]=3*random_unit();model.values[13]=3*random_unit();
        check(r::lod_projected_pixels(vp,model,box,800,400,.1f,&pixels)&&
              fabs(pixels-brute(vp,model,box,800,400))<.003,"2048 arbitrary affine projections match eight corners");
    }
    const r::Bounds3D point{{0,0,0},{0,0,0}};
    position={};position.translation.z=-.1f;
    check(s::transform_matrix(position,&world)&&r::lod_projected_pixels(vp,world,point,800,400,.1f,&pixels)&&
          isinf(pixels),"exact near-plane point conservatively retains finest despite matrix rounding");
    const double previous=pixels;
    vp.values[15]=0;
    check(!r::lod_projected_pixels(vp,world,box,800,400,.1f,&pixels)&&pixels==previous,
          "zero constant W rejects without mutation");
    puts("LOD: perspective and orthographic size, camera distance, viewport, affine transform and edge cases passed.");
}
