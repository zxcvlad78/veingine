#pragma once
namespace veingine::renderer3d {
struct Vec3 {
    float x, y, z;
};
struct Matrix4 {
    float values[16]; // OpenGL column-major
};
struct View3D {
    Vec3 eye, target, up;
    float vertical_fov, aspect, near_plane, far_plane; // FOV in radians
    // Zero selects perspective. Positive full vertical span in world units
    // selects orthographic projection; negative/nonfinite spans are invalid.
    float orthographic_height{};
};
// Streaming camera-space bounds for fitting an arbitrary collection of
// visible geometry. The caller supplies corners; no entity or heap ownership.
struct PerspectiveFit {
    Vec3 axes[3]{}; // right, up, camera-back; orthonormal
    double min[3]{},max[3]{};
    bool initialized{},populated{};
};
bool perspective_fit_begin(PerspectiveFit *,Vec3 camera_back,Vec3 up);
bool perspective_fit_add(PerspectiveFit *,Vec3 point);
bool perspective_fit_view(const PerspectiveFit &,float vertical_fov,float aspect,float margin,View3D *);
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
bool camera3d_projection(Matrix4 *, const View3D &);
bool camera3d_matrix(Matrix4 *, const View3D &);
bool project3d(ScreenPoint3D *, const Matrix4 &, Vec3, float width, float height);
// Perspective rays begin at the eye; orthographic rays begin on the near
// plane, with parallel forward directions. Invalid inputs preserve output.
bool camera3d_ray(Ray3D *, const View3D &, float x, float y, float width, float height);
} // namespace veingine::renderer3d
