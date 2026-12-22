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
    puts("Directional orthographic volume, depth order, cardinal basis, texel stabilization and invalid "
         "input passed.");
}
