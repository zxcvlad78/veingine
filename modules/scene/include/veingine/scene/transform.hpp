#pragma once
#include "veingine/ecs/types.hpp"
namespace veingine::scene {
struct Vec3 {
    float x, y, z;
};
struct Quaternion {
    float x, y, z, w;
};
struct Matrix4 {
    float values[16];
}; // column-major affine
struct Transform {
    Vec3 translation{};
    Quaternion rotation{0, 0, 0, 1};
    Vec3 scale{1, 1, 1};
};
struct GlobalTransform {
    Matrix4 matrix;
};
struct Parent {
    ecs::EcsEntity entity{};
}; // zero generation denotes root
struct SceneComponents {
    ecs::EcsComponent local, global, parent, visibility;
};
// ID-only mapping; the registration implementation statically checks that
// the descriptor table has exactly this many entries.
inline constexpr uint32_t scene_component_count=uint32_t(sizeof(SceneComponents)/sizeof(ecs::EcsComponent));
// Transform requires GlobalTransform and Parent. Register before spawning.
ecs::EcsStatus scene_register(ecs::EcsWorld *, SceneComponents *);
// Validate the complete typed ID mapping before using or requiring component bytes.
bool scene_components_valid(const ecs::EcsWorld *, const SceneComponents &);
bool transform_matrix(const Transform &, Matrix4 *);
bool matrix_affine(const Matrix4 &);
// Finite affine matrix with nonzero linear determinant (normal matrix/inverse).
bool matrix_invertible(const Matrix4 &);
bool matrix_compose(const Matrix4 &parent, const Matrix4 &local, Matrix4 *);
// Double intermediates; round only final coordinates. Unrepresentable finite
// outputs become signed infinity, rather than overflowing intermediate terms.
Vec3 transform_point(const Matrix4 &, Vec3);
Vec3 transform_vector(const Matrix4 &, Vec3);
// Project a local XY plane into the world XY coordinates. The two basis
// vectors have local lengths sx/sy. Validate a finite affine matrix and
// finite inputs once; final unrepresentable coordinates become infinity.
struct PlaneXY {float origin[2],axis_x[2],axis_y[2];};
bool transform_xy_plane(const Matrix4 &,float x,float y,float sx,float sy,PlaneXY *);
} // namespace veingine::scene
