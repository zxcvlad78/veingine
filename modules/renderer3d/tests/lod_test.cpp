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
    check(s::transform_matrix(position,&world) && r::projection_orthographic(&vp,-2,2,-2,2,.1f,10) &&
          !r::lod_projected_pixels(vp,world,box,800,400,.1f,&pixels),
          "orthographic sizing must not use a perspective contract");
    puts("LOD: perspective size, camera distance, viewport, affine transform and edge cases passed.");
}
