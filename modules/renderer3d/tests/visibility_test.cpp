#include "veingine/renderer3d/visibility.hpp"
#include "veingine/renderer3d/material.hpp"
#include "veingine/renderer3d/components.hpp"
#include "veingine/ecs/world.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
using namespace veingine::renderer3d;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x);                                          \
            return 1;                                                                                        \
        }                                                                                                    \
    } while (0)
int main() {
    namespace ecs=veingine::ecs;namespace scene=veingine::scene;
    auto *small=ecs::ecs_create({2,scene::scene_component_count+runtime_component_count-1,4});scene::SceneComponents scene_ids{};
    CHECK(small&&scene::scene_register(small,&scene_ids)==ecs::ECS_OK);
    const auto before=ecs::ecs_stats(small);RenderComponents unchanged{};unchanged.skin=77;
    CHECK(render_register(small,scene_ids,&unchanged)==ecs::ECS_LIMIT&&unchanged.skin==77&&
          ecs::ecs_stats(small).components==before.components&&ecs::ecs_stats(small).allocated_bytes==before.allocated_bytes);
    ecs::ecs_destroy(small);
    const Vertex3D vertices[] = {{{-1, -2, -3}, {}, {}}, {{4, 5, 6}, {}, {}}};
    Bounds3D bounds{};
    CHECK(bounds_create(&bounds, vertices, 2));
    CHECK(bounds.min[0] == -1 && bounds.min[1] == -2 && bounds.min[2] == -3);
    CHECK(bounds.max[0] == 4 && bounds.max[1] == 5 && bounds.max[2] == 6);
    CHECK(!bounds_create(&bounds, nullptr, 0));
    const float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    Bounds3D transformed{};
    CHECK(bounds_transform(&transformed, bounds, identity));
    CHECK(transformed.min[0] == -1 && transformed.max[2] == 6);
    const float affine[]{0, 2, 0, 0, -3, 0, 0, 0, 0, 0, .5f, 0, 10, 20, 30, 1};
    CHECK(bounds_transform(&transformed, bounds, affine));
    CHECK(transformed.min[0] == -5 && transformed.max[0] == 16 && transformed.min[1] == 18 &&
          transformed.max[1] == 28 && transformed.min[2] == 28.5f && transformed.max[2] == 33);
    const Bounds3D point{{1, 0, 0}, {1, 0, 0}};
    const float fractional[]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1e-8f, 0, 0, 1};
    CHECK(bounds_transform(&transformed, point, fractional));
    CHECK(transformed.min[0] == 1 && transformed.max[0] == nextafterf(1, INFINITY));
    const float invalid_affine[]{1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    CHECK(!bounds_transform(&transformed, point, invalid_affine));
    CHECK(transformed.max[0] == nextafterf(1, INFINITY));
    const float overflow[]{FLT_MAX, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, FLT_MAX, 0, 0, 1};
    CHECK(!bounds_transform(&transformed, point, overflow));
    CHECK(transformed.max[0] == nextafterf(1, INFINITY));
    Frustum f{};
    CHECK(frustum_create(&f, identity));
    const Bounds3D unit{{-.1f, -.2f, -.3f}, {.1f, .2f, .3f}};
    CHECK(frustum_visible(f, unit, nullptr));
    float transform[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 2, 0, 0, 1};
    CHECK(!frustum_visible(f, unit, transform));
    PbrLayerBlend patch{};
    CHECK(pbr_layer_blend_valid(patch));
    patch.enabled=true;patch.patch_mask=5;patch.patch_seed=17;patch.patch_metres=4;patch.patch_overlap=.5f;
    CHECK(pbr_layer_blend_valid(patch));
    patch.patch_overlap=2;CHECK(!pbr_layer_blend_valid(patch));
    patch.patch_overlap=.5f;patch.patch_mask=16;CHECK(!pbr_layer_blend_valid(patch));
    patch.patch_mask=5;patch.world_uv=false;CHECK(!pbr_layer_blend_valid(patch));
    patch.world_uv=true;patch.patch_mask=0;CHECK(!pbr_layer_blend_valid(patch));
    PbrBend bend{1.1f,0,1,.1f,.3f,{1,0}};
    Bounds3D bent{};
    CHECK(pbr_bend_valid(bend)&&pbr_bend_bounds(&bent,unit,bend));
    CHECK(bent.min[0]<=-1.2f&&bent.max[2]>=1.4f&&bent.min[1]==unit.min[1]&&bent.max[1]==unit.max[1]);
    CHECK(frustum_visible(f,bent,transform));
    CHECK(pbr_bend_bounds(&bent,unit,{})&&bent.min[0]==unit.min[0]);
    bend.height=0;CHECK(!pbr_bend_bounds(&bent,unit,bend)&&bent.min[0]==unit.min[0]);
    bend.height=1;bend.direction[0]=0;CHECK(!pbr_bend_valid(bend));
    bend.direction[0]=1;bend.amplitude=NAN;CHECK(!pbr_bend_valid(bend));
    transform[12] = 1.05f;
    CHECK(frustum_visible(f, unit, transform));
    transform[0] = 0;
    transform[1] = 1;
    transform[4] = -1;
    transform[5] = 0;
    transform[12] = 1.19f;
    CHECK(frustum_visible(f, unit, transform));
    transform[12] = 1.21f;
    CHECK(!frustum_visible(f, unit, transform));
    // Perspective matrix with near=1, far=10, aspect=1, 90-degree vertical FOV.
    const float perspective[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -11.f / 9, -1, 0, 0, -20.f / 9, 0};
    CHECK(frustum_create(&f, perspective));
    transform[12] = 0;
    transform[14] = -3;
    CHECK(frustum_visible(f, unit, transform));
    transform[14] = 3;
    CHECK(!frustum_visible(f, unit, transform));
    transform[14] = -11;
    CHECK(!frustum_visible(f, unit, transform));
    transform[14] = -.9f;
    CHECK(frustum_visible(f, unit, transform));
    // Exact right-plane distance is positive (~3.7e-8), but float accumulation
    // used to underflow it to a negative distance and cull the visible corner.
    CHECK(frustum_create(&f, identity));
    const Bounds3D box{{-1, -1, -1}, {1, 1, 1}};
    float boundary[]{.1f, 0, 0, 0, .3f, .1f, 0, 0, 1.9f, 0, .1f, 0, 3.3f, 0, 0, 1};
    CHECK(frustum_visible(f, box, boundary));
    boundary[12] = nextafterf(boundary[12], INFINITY);
    CHECK(!frustum_visible(f, box, boundary));
    const float huge[]{FLT_MAX, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, FLT_MAX, 0, 0, 1};
    CHECK(frustum_visible(f, box, huge));
    double hit=123;
    CHECK(ray_bounds_intersect({{0,0,3},{0,0,-1}},box,0,INFINITY,&hit)&&hit==2);
    CHECK(ray_bounds_intersect({{0,0,3},{0,0,-2}},box,0,INFINITY,&hit)&&hit==1);
    CHECK(ray_bounds_intersect({{0,0,3},{0,0,-1}},box,2.5,4,&hit)&&hit==2.5);
    CHECK(ray_bounds_intersect({{0,0,3},{0,0,-1}},box,2,2,&hit)&&hit==2);
    CHECK(ray_bounds_intersect({{1,1,3},{0,0,-1}},box,0,INFINITY,&hit)&&hit==2);
    CHECK(ray_bounds_intersect({{0,0,0},{1,0,0}},box,0,INFINITY,&hit)&&hit==0);
    CHECK(ray_bounds_intersect({{0,0,0},{1,0,0}},box,.5,1,&hit)&&hit==.5);
    hit=123;
    CHECK(!ray_bounds_intersect({{1.01f,0,3},{0,0,-1}},box,0,INFINITY,&hit)&&hit==123);
    CHECK(!ray_bounds_intersect({{0,0,3},{0,0,-1}},box,0,1.99,&hit)&&hit==123);
    CHECK(!ray_bounds_intersect({{0,0,3},{0,0,-1}},box,4.01,INFINITY,&hit)&&hit==123);
    CHECK(!ray_bounds_intersect({{0,0,0},{0,0,0}},box,0,INFINITY,&hit)&&hit==123);
    CHECK(!ray_bounds_intersect({{NAN,0,3},{0,0,-1}},box,0,INFINITY,&hit)&&hit==123);
    CHECK(!ray_bounds_intersect({{0,0,3},{0,0,NAN}},box,0,INFINITY,&hit)&&hit==123);
    CHECK(!ray_bounds_intersect({{0,0,3},{0,0,-1}},{{1,0,0},{-1,1,1}},0,INFINITY,&hit)&&hit==123);
    CHECK(!ray_bounds_intersect({{0,0,3},{0,0,-1}},box,0,NAN,&hit)&&hit==123);
    CHECK(!ray_bounds_intersect({{0,0,3},{0,0,-1}},box,-1,INFINITY,&hit)&&hit==123);
    CHECK(!ray_bounds_intersect({{0,0,3},{0,0,-1}},box,INFINITY,INFINITY,&hit)&&hit==123);
    CHECK(ray_bounds_intersect({{-FLT_MAX,0,0},{nextafterf(0,1),0,0}},{{FLT_MAX,0,0},{FLT_MAX,0,0}},0,INFINITY,&hit)&&isfinite(hit)&&hit>FLT_MAX);
    puts("AABB bounds and affine frustum visibility passed");
}
