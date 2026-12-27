#include "veingine/renderer3d/shadow.hpp"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace veingine::renderer3d;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "shadow projection: %s\n", label);
        exit(1);
    }
}
static void ground_extent_test() {
    constexpr float w = 1280, h = 800, top = 36, bottom = 664, margin = 4;
    const Vec3 center{0, 0, 0};
    View3D view{{0, 10, 5}, center, {0, 1, 0}, .85f, w / h, .1f, 256};
    float close = -1;
    check(shadow_ground_extent(&close, view, w, h, top, bottom, 0, center, margin, 256) &&
              close > 2 * margin && close < 48,
          "close camera tightens full extent");
    View3D distant = view;
    distant.eye = {0, 30, 15};
    float far = -1;
    check(shadow_ground_extent(&far, distant, w, h, top, bottom, 0, center, margin, 256) &&
          far > close && fabsf((far - 2 * margin) - 3 * (close - 2 * margin)) < .001f,
          "fitted extent scales with zoom, fixed radial margin");
    View3D translated = view;
    const Vec3 offset{512, 16, -1024};
    translated.eye = {view.eye.x + offset.x, view.eye.y + offset.y, view.eye.z + offset.z};
    translated.target = offset;
    float panned{};
    check(shadow_ground_extent(&panned, translated, w, h, top, bottom, offset.y, offset, margin, 256) &&
              panned == close,
          "pan and plane translation preserve extent");
    const Vec3 lights[]{{0, 1, 0}, {1, 1, 1}, {-1, .2f, .8f}};
    const float columns[]{0, w * .5f, w}, rows[]{top, (top + bottom) * .5f, bottom};
    const Vec3 displaced_center{.5f, 2, -.25f};
    float fitted{};
    check(shadow_ground_extent(&fitted, view, w, h, top, bottom, 0, displaced_center, margin, 256),
          "fit with receiver plane different from center height");
    for (Vec3 light : lights) {
        Matrix4 projection{};
        const ShadowView shadow{displaced_center, fitted, fitted, 256, .001f, true};
        check(shadow_view_projection(&projection, light, shadow, 2048), "project fitted volume");
        for (float y : rows)
            for (float x : columns) {
                Ray3D ray{};
                check(camera3d_ray(&ray, view, x, y, w, h), "ground screen ray");
                const float t = -ray.origin.y / ray.direction.y;
                const Vec3 point{ray.origin.x + t * ray.direction.x, 0, ray.origin.z + t * ray.direction.z};
                ScreenPoint3D shadow_screen{};
                check(project3d(&shadow_screen, projection, point, 2048, 2048) &&
                          shadow_screen.x >= 0 && shadow_screen.x <= 2048 &&
                          shadow_screen.y >= 0 && shadow_screen.y <= 2048,
                      "conservative projection covers visible receivers");
                const float dx = point.x - displaced_center.x, dy = point.y - displaced_center.y,
                            dz = point.z - displaced_center.z;
                check(hypotf(hypotf(dx, dy), dz) + margin <= fitted * .5f + .00001f,
                      "visible receivers and caster margin contained in world sphere");
            }
    }
    auto orthographic=view;orthographic.orthographic_height=12;
    float ortho_extent{};
    check(shadow_ground_extent(&ortho_extent,orthographic,w,h,top,bottom,0,center,margin,256),
          "orthographic ground receiver fit");
    for(float y:rows)for(float x:columns) {
        Ray3D ray{};
        check(camera3d_ray(&ray,orthographic,x,y,w,h),"orthographic ground ray");
        const double t=-double(ray.origin.y)/ray.direction.y;
        const double px=ray.origin.x+t*ray.direction.x,pz=ray.origin.z+t*ray.direction.z;
        check(t>0&&hypot(px,pz)+margin<=ortho_extent*.5+1.e-5,
              "actual translated ray origin on receiver plane contained");
    }
    const float saved = fitted;
    check(!shadow_ground_extent(&fitted, view, w, h, bottom, top, 0, center, margin, 256) &&
              fitted == saved,
          "invalid playable region keeps previous extent");
    check(!shadow_ground_extent(&fitted, view, 0, h, top, bottom, 0, center, margin, 256) &&
              fitted == saved,
          "invalid dimensions keep previous extent");
    check(!shadow_ground_extent(&fitted, view, w, h, top, bottom, 0, center, margin, close * .5f) &&
              fitted == saved,
          "reject cap too small for conservative coverage");
    check(!shadow_ground_extent(&fitted, view, w, h, top, bottom, 0, center, NAN, 256) &&
              fitted == saved,
          "invalid margin keeps previous extent");
    View3D horizontal = view;
    horizontal.target = {0, view.eye.y, 0};
    check(!shadow_ground_extent(&fitted, horizontal, w, h, top, bottom, 0, center, margin, 256) &&
              fitted == saved,
          "horizon-crossing camera cannot fit finite receiver quadrilateral");
    check(!shadow_ground_extent(&fitted, view, w, h, top, bottom, view.eye.y, center, margin, 256) &&
              fitted == saved,
          "camera on receiver plane rejected");
}

static void check_slice_geometry(const ShadowCascades &fit,const View3D &camera,
                                 const CascadeShadowView &cfg,Vec3 light) {
    float near=camera.near_plane;
    const double norm=hypot(hypot(double(light.x),light.y),light.z);
    for(unsigned i=0;i<fit.count;++i) {
        const float start=i&&cfg.transition_fraction>0?fit.blend_depths[i-1][0]:near;
        const float end=i+1<fit.count&&cfg.transition_fraction>0?fit.blend_depths[i][1]:cfg.far_depth[i];
        const float depths[]{start,end}, edges[]{0,512,1024};
        for(float depth:depths) for(float x:edges) for(float y:edges) {
            Ray3D ray{};
            check(camera3d_ray(&ray,camera,x,y,1024,1024),"independent camera ray");
            const float along=ray.direction.x*fit.forward.x+ray.direction.y*fit.forward.y+ray.direction.z*fit.forward.z;
            const float origin_depth=(ray.origin.x-camera.eye.x)*fit.forward.x+
                (ray.origin.y-camera.eye.y)*fit.forward.y+(ray.origin.z-camera.eye.z)*fit.forward.z;
            const float distance=(depth-origin_depth)/along;
            Vec3 point{ray.origin.x+distance*ray.direction.x,ray.origin.y+distance*ray.direction.y,
                       ray.origin.z+distance*ray.direction.z};
            const unsigned endpoints[]{0,1};
            for(unsigned endpoint:endpoints) {
                ScreenPoint3D projected{};
                check(project3d(&projected,fit.matrices[i],point,1024,1024)&&projected.x>=0&&projected.x<=1024&&
                    projected.y>=0&&projected.y<=1024&&fabsf(projected.depth)<=1,
                    "actual receiver and extruded caster in fitted slice");
                if(!endpoint) point={point.x+float(light.x/norm*cfg.caster_extension),
                    point.y+float(light.y/norm*cfg.caster_extension),point.z+float(light.z/norm*cfg.caster_extension)};
            }
        }
        near=fit.far_depth[i];
    }
}

static uint32_t random_state=0x5ca1e123u;
static float random_unit() {
    random_state=random_state*1664525u+1013904223u;
    return float(random_state>>8)*(1.f/16777216);
}
static void cascades_test() {
    const View3D camera{{13,22,32},{-4,2,0},{0,1,0},.92f,1.6f,.2f,150};
    CascadeShadowView cfg{4,{7,19,53,120},25,.5f,.001f,true};
    const Vec3 lights[]{{0,1,0},{1,1,1},{-.7f,.15f,1}};
    for(Vec3 light:lights) {
        ShadowCascades fit{};
        check(shadow_cascade_fit(&fit,camera,light,cfg,1024),"four camera slices");
        check(fit.count==4&&fit.near_depth==camera.near_plane,"slice metadata");
        for(const auto &range:fit.blend_depths)check(range[0]==0&&range[1]==0,"legacy zero overlap");
        check_slice_geometry(fit,camera,cfg,light);
        check(fabsf(fit.matrices[0].values[0])>=fabsf(fit.matrices[3].values[0]),"near fitting resolution");
        const auto saved=fit;
        auto invalid=cfg;invalid.far_depth[1]=invalid.far_depth[0];
        check(!shadow_cascade_fit(&fit,camera,light,invalid,1024)&&!memcmp(&fit,&saved,sizeof(fit)),"duplicate split atomic rejection");
        invalid=cfg;invalid.far_depth[3]=151;
        check(!shadow_cascade_fit(&fit,camera,light,invalid,1024)&&!memcmp(&fit,&saved,sizeof(fit)),"split exceeds far");
        check(!shadow_cascade_fit(&fit,camera,light,cfg,1)&&!memcmp(&fit,&saved,sizeof(fit)),"invalid stabilized tile size");
        auto overlap=cfg;overlap.transition_fraction=.25f;
        check(shadow_cascade_fit(&fit,camera,light,overlap,1024),"four actual overlapping slices");
        check_slice_geometry(fit,camera,overlap,light);
        float previous_end=fit.near_depth;
        for(unsigned i=0;i+1<fit.count;++i){
            const auto *range=fit.blend_depths[i];
            const float previous=i?fit.far_depth[i-1]:fit.near_depth;
            const double half=fmin(double(fit.far_depth[i])-previous,
                                   double(fit.far_depth[i+1])-fit.far_depth[i])*.25;
            check(range[0]==float(double(fit.far_depth[i])-half)&&range[1]==float(double(fit.far_depth[i])+half)&&
                  range[0]>previous_end&&range[0]<fit.far_depth[i]&&range[1]>fit.far_depth[i],
                  "exact actual overlap, no triple membership");
            previous_end=range[1];
        }
        check(fit.blend_depths[3][0]==0&&fit.blend_depths[3][1]==0,"no terminal blend");
        fit=saved;
        const float invalid_fractions[]{-.1f,.5f,1.f,NAN,INFINITY,FLT_MIN};
        for(float fraction:invalid_fractions){
            overlap.transition_fraction=fraction;
            check(!shadow_cascade_fit(&fit,camera,light,overlap,1024)&&
                  !memcmp(&fit,&saved,sizeof(fit)),"invalid or unrepresentable transition atomic rejection");
        }
    }
    auto ortho=camera;ortho.orthographic_height=28;
    auto ortho_cfg=cfg;ortho_cfg.transition_fraction=.25f;
    for(Vec3 light:lights) {
        ShadowCascades fit{};
        check(shadow_cascade_fit(&fit,ortho,light,ortho_cfg,1024),"orthographic overlapping slices");
        check_slice_geometry(fit,ortho,ortho_cfg,light);
        const auto saved=fit;
        auto invalid=ortho;invalid.orthographic_height=-1;
        check(!shadow_cascade_fit(&fit,invalid,light,ortho_cfg,1024)&&
              !memcmp(&fit,&saved,sizeof(fit)),"invalid orthographic span is atomic");
    }
    const View3D centered{{0,0,8},{0,0,0},{0,1,0},.8f,1,.1f,30};
    cfg={2,{4,12},2,.1f,.001f,true};
    ShadowCascades origin{},shifted{};
    check(shadow_cascade_fit(&origin,centered,{0,1,0},cfg,128),"centered stabilized slices");
    auto panned=centered;panned.eye.x=.00001f;panned.target.x=.00001f;
    check(shadow_cascade_fit(&shifted,panned,{0,1,0},cfg,128)&&
        !memcmp(origin.matrices,shifted.matrices,sizeof(origin.matrices)),"subtexel pan stable matrices");
    const auto saved=shifted;
    const View3D unrepresentable{{1.e30f,0,10},{1.e30f,0,0},{0,1,0},.8f,1,.1f,30};
    check(!shadow_cascade_fit(&shifted,unrepresentable,{0,1,0},cfg,128)&&
        !memcmp(&saved,&shifted,sizeof(saved)),"huge finite translation fails closed without changing output");
    check(!shadow_cascade_fit(&shifted,centered,{0,0,0},cfg,128)&&
        !memcmp(&saved,&shifted,sizeof(saved)),"zero light direction atomic rejection");
    for(unsigned i=0;i<512;++i) {
        const float yaw=random_unit()*6.2831853f;
        const float pitch=(random_unit()-.5f)*2.8f;
        const Vec3 eye{(random_unit()-.5f)*2500,(random_unit()-.5f)*2500,(random_unit()-.5f)*2500};
        const Vec3 target{eye.x+10*cosf(pitch)*cosf(yaw),eye.y+10*sinf(pitch),
                          eye.z+10*cosf(pitch)*sinf(yaw)};
        const View3D varied{eye,target,{0,1,0},.25f+1.85f*random_unit(),.5f+2.3f*random_unit(),.15f,300};
        const Vec3 sun{random_unit()*2-1,.05f+random_unit(),random_unit()*2-1};
        CascadeShadowView slices{4,{3,13,51,275},random_unit()*80,.5f,.001f,bool(i&1)};
        // Both actual legacy and expanded volumes, varied camera/light geometry.
        if(i&2)slices.transition_fraction=.01f+.48f*random_unit();
        ShadowCascades result{};
        check(shadow_cascade_fit(&result,varied,sun,slices,256+int(i%769)),"varied finite camera/light/extents");
        check_slice_geometry(result,varied,slices,sun);
        auto parallel=varied;parallel.orthographic_height=3+60*random_unit();
        check(shadow_cascade_fit(&result,parallel,sun,slices,256+int(i%769)),"varied orthographic finite camera/light/extents");
        check_slice_geometry(result,parallel,slices,sun);
    }
}
int main() {
    ShadowView view{{0, 0, 0}, 8, 4, 10, .001f, false};
    Matrix4 m{};
    check(shadow_view_projection(&m, {0, 1, 0}, view, 128), "vertical light basis");
    ScreenPoint3D center{}, near{}, far{};
    check(project3d(&center, m, {0, 0, 0}, 128, 128) && center.x == 64 && center.y == 64 &&
              fabsf(center.depth) < 1e-6f,
          "volume centered");
    check(project3d(&near, m, {0, 5, 0}, 128, 128) && project3d(&far, m, {0, -5, 0}, 128, 128) &&
              fabsf(near.depth + 1) < 1e-6f && fabsf(far.depth - 1) < 1e-6f,
          "light-facing depth order");
    check(shadow_view_projection(&m, {0, -1, 0}, view, 128), "opposite vertical light");
    check(shadow_view_projection(&m, {1, 0, 0}, view, 128), "horizontal light");
    check(shadow_view_projection(&m, {0, 0, 1}, view, 128), "third cardinal light");
    view.stabilize = true;
    Matrix4 still{}, sub_texel{}, crossed{};
    check(shadow_view_projection(&still, {0, 1, 0}, view, 128), "stabilized center");
    view.center.x = .01f;
    check(shadow_view_projection(&sub_texel, {0, 1, 0}, view, 128) &&
              memcmp(still.values, sub_texel.values, sizeof(still.values)) == 0,
          "subtexel translation leaves light projection stable");
    view.center.x = .1f;
    check(shadow_view_projection(&crossed, {0, 1, 0}, view, 128) &&
              memcmp(still.values, crossed.values, sizeof(still.values)),
          "crossing texel updates light projection");
    Matrix4 before = crossed;
    check(!shadow_view_projection(&crossed, {0, 0, 0}, view, 128) &&
              !memcmp(before.values, crossed.values, sizeof(before.values)),
          "zero direction rejected without publishing");
    view.width = 0;
    check(!shadow_view_projection(&crossed, {0, 1, 0}, view, 128), "zero width rejected");
    view.width = 8;
    view.bias = NAN;
    check(!shadow_view_projection(&crossed, {0, 1, 0}, view, 128), "nonfinite bias rejected");
    ground_extent_test();
    cascades_test();
    puts("Directional orthographic volume, depth order, cardinal basis, texel stabilization and invalid "
         "input, camera-fitted extent, 512 varied perspective+512 orthographic discrete/overlap cascaded frusta and conservative receiver/caster bounds passed.");
}
