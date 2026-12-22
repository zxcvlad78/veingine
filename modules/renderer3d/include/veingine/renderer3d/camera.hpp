#pragma once
namespace veingine::renderer3d {
struct Vec3 {
    float x, y, z;
};
struct Matrix4 {
    float values[16]; // OpenGL column-major
};
struct Camera3D {
    Vec3 eye, target, up;
    float vertical_fov, aspect, near_plane, far_plane; // radians
};
struct ScreenPoint3D {
    float x, y, depth;
};
struct Ray3D {
    Vec3 origin, direction;
};
bool view_look_at(Matrix4 *, Vec3 eye, Vec3 target, Vec3 up);
bool projection_perspective(Matrix4 *, float vertical_fov, float aspect, float near_plane, float far_plane);
bool projection_orthographic(Matrix4 *, float left, float right, float bottom, float top, float near_plane,
                             float far_plane);
Matrix4 matrix_multiply(const Matrix4 &, const Matrix4 &);
bool camera3d_matrix(Matrix4 *, const Camera3D &);
bool project3d(ScreenPoint3D *, const Matrix4 &, Vec3, float width, float height);
bool camera3d_ray(Ray3D *, const Camera3D &, float x, float y, float width, float height);
} // namespace veingine::renderer3d
