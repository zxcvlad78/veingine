#include "veingine/renderer3d/shadow.hpp"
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
    puts("Directional orthographic volume, depth order, cardinal basis, texel stabilization and invalid "
         "input, camera-fitted extent and conservative receiver bounds passed.");
}
