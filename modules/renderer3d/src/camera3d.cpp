#include "veingine/renderer3d/camera.hpp"
#include <float.h>
#include <math.h>
namespace veingine::renderer3d {

static double dot(Vec3 a, Vec3 b) { return double(a.x) * b.x + double(a.y) * b.y + double(a.z) * b.z; }
static bool finite(Vec3 p) { return isfinite(p.x) && isfinite(p.y) && isfinite(p.z); }
static bool unit(Vec3 *v, double x, double y, double z) {
    const double length = hypot(hypot(x, y), z);
    if (!(length > 0) || !isfinite(length))
        return false;
    *v = {float(x / length), float(y / length), float(z / length)};
    return true;
}
static bool cross_unit(Vec3 a, Vec3 b, Vec3 *out) {
    return unit(out, double(a.y) * b.z - double(a.z) * b.y, double(a.z) * b.x - double(a.x) * b.z,
                double(a.x) * b.y - double(a.y) * b.x);
}
static bool basis(Vec3 eye, Vec3 target, Vec3 up, Vec3 *f, Vec3 *r, Vec3 *u) {
    if (!finite(eye) || !finite(target) || !finite(up))
        return false;
    return unit(f, double(target.x) - eye.x, double(target.y) - eye.y, double(target.z) - eye.z) &&
           cross_unit(*f, up, r) && cross_unit(*r, *f, u);
}
bool view_look_at(Matrix4 *out, Vec3 eye, Vec3 target, Vec3 up) {
    Vec3 f{}, r{}, u{};
    if (!out || !basis(eye, target, up, &f, &r, &u))
        return false;
    const double tx = -dot(r, eye), ty = -dot(u, eye), tz = dot(f, eye);
    if (fabs(tx) > FLT_MAX || fabs(ty) > FLT_MAX || fabs(tz) > FLT_MAX)
        return false;
    Matrix4 m{{r.x, u.x, -f.x, 0, r.y, u.y, -f.y, 0, r.z, u.z, -f.z, 0, float(tx), float(ty), float(tz), 1}};
    *out = m;
    return true;
}
static bool perspective_valid(float fov, float aspect, float n, float f) {
    constexpr float pi = 3.14159265358979323846f;
    return isfinite(fov) && fov > 0 && fov < pi && isfinite(aspect) && aspect > 0 && isfinite(n) &&
           isfinite(f) && n > 0 && f > n;
}
static bool projection_values(Matrix4 *out, const double raw[16], unsigned depth_scale) {
    Matrix4 m{};
    for (unsigned i = 0; i < 16; ++i) {
        if (!isfinite(raw[i]) || fabs(raw[i]) > FLT_MAX)
            return false;
        m.values[i] = float(raw[i]);
    }
    if (!m.values[0] || !m.values[5] || !m.values[depth_scale])
        return false; // A representable, nonsingular projection is required.
    *out = m;
    return true;
}
bool projection_perspective(Matrix4 *out, float fov, float aspect, float n, float f) {
    if (!out || !perspective_valid(fov, aspect, n, f))
        return false;
    const double q = 1 / tan(double(fov) * .5), near = n, far = f, depth = near - far;
    const double raw[]{
        q / aspect, 0, 0, 0, 0, q, 0, 0, 0, 0, (far + near) / depth, -1, 0, 0, (2 * far * near) / depth, 0};
    return projection_values(out, raw, 14);
}
bool perspective_fit_begin(PerspectiveFit *out,Vec3 back,Vec3 up){
    PerspectiveFit fit{};Vec3 f{},r{},u{};
    if(!out||!basis(back,{0,0,0},up,&f,&r,&u))return false;
    fit.axes[0]=r;fit.axes[1]=u;fit.axes[2]={-f.x,-f.y,-f.z};fit.initialized=true;*out=fit;return true;
}
bool perspective_fit_add(PerspectiveFit *fit,Vec3 point){
    if(!fit||!fit->initialized||!finite(point))return false;
    double v[3]{};
    for(unsigned i=0;i<3;++i){v[i]=dot(fit->axes[i],point);if(!isfinite(v[i]))return false;}
    for(unsigned i=0;i<3;++i){
        fit->min[i]=fit->populated?fmin(fit->min[i],v[i]):v[i];
        fit->max[i]=fit->populated?fmax(fit->max[i],v[i]):v[i];
    }
    fit->populated=true;return true;
}
bool perspective_fit_view(const PerspectiveFit &fit,float fov,float aspect,float margin,View3D *out){
    if(!out||!fit.initialized||!fit.populated||!perspective_valid(fov,aspect,1,2)||!isfinite(margin)||margin<1)return false;
    double mid[3]{},half[3]{};
    for(unsigned i=0;i<3;++i){
        if(!finite(fit.axes[i])||!isfinite(fit.min[i])||!isfinite(fit.max[i])||fit.max[i]<fit.min[i])return false;
        for(unsigned j=0;j<=i;++j)if(fabs(dot(fit.axes[i],fit.axes[j])-double(i==j))>1.e-5)return false;
        half[i]=(fit.max[i]-fit.min[i])*.5;mid[i]=fit.min[i]+half[i];
    }
    const double t=tan(double(fov)*.5);
    // The projected bounding box is conservative even when separate points
    // define its depth and horizontal/vertical extrema.
    const double front_gap=fmax(half[1]/t,half[0]/(t*aspect))*margin;
    const double distance=half[2]+front_gap,near=front_gap*.5,far=distance+half[2]+front_gap*.5;
    if(!(front_gap>0)||!isfinite(distance)||!isfinite(far)||far>FLT_MAX||near<=0)return false;
    const auto &r=fit.axes[0],&u=fit.axes[1],&b=fit.axes[2];
    const double target[]{r.x*mid[0]+u.x*mid[1]+b.x*mid[2],r.y*mid[0]+u.y*mid[1]+b.y*mid[2],r.z*mid[0]+u.z*mid[1]+b.z*mid[2]};
    const double eye[]{target[0]+b.x*distance,target[1]+b.y*distance,target[2]+b.z*distance};
    for(unsigned i=0;i<3;++i)if(!isfinite(target[i])||!isfinite(eye[i])||fabs(target[i])>FLT_MAX||fabs(eye[i])>FLT_MAX)return false;
    const View3D view{{float(eye[0]),float(eye[1]),float(eye[2])},{float(target[0]),float(target[1]),float(target[2])},u,
        fov,aspect,float(near),float(far)};
    Matrix4 matrix{};if(!camera3d_matrix(&matrix,view))return false;
    *out=view;return true;
}
static bool orthographic_values(Matrix4 *out, double l, double r, double b, double t, double n, double f) {
    if (!out || !isfinite(l) || !isfinite(r) || !isfinite(b) || !isfinite(t) || !isfinite(n) ||
        !isfinite(f) || !(r > l) || !(t > b) || !(f > n))
        return false;
    const double width = r - l, height = t - b, depth = f - n;
    const double raw[]{2 / width,
                       0,
                       0,
                       0,
                       0,
                       2 / height,
                       0,
                       0,
                       0,
                       0,
                       -2 / depth,
                       0,
                       -(r + l) / width,
                       -(t + b) / height,
                       -(f + n) / depth,
                       1};
    return projection_values(out, raw, 10);
}
bool projection_orthographic(Matrix4 *out, float l, float r, float b, float t, float n, float f) {
    return orthographic_values(out,l,r,b,t,n,f);
}
Matrix4 matrix_multiply(const Matrix4 &a, const Matrix4 &b) {
    Matrix4 m{};
    for (unsigned col = 0; col < 4; ++col)
        for (unsigned row = 0; row < 4; ++row) {
            const float *x = b.values + col * 4;
            // Float products can overflow before cancelling to a small
            // representable result. Accumulate in double before narrowing.
            const double value = double(a.values[row]) * x[0] + double(a.values[4 + row]) * x[1] +
                                 double(a.values[8 + row]) * x[2] + double(a.values[12 + row]) * x[3];
            m.values[col * 4 + row] = value > FLT_MAX    ? INFINITY
                                      : value < -FLT_MAX ? -INFINITY
                                                         : float(value);
        }
    return m;
}
bool camera3d_projection(Matrix4 *out, const View3D &c) {
    if (!c.orthographic_height)
        return projection_perspective(out, c.vertical_fov, c.aspect, c.near_plane, c.far_plane);
    if (!out || !isfinite(c.orthographic_height) || c.orthographic_height <= 0 ||
        !isfinite(c.aspect) || c.aspect <= 0 || !isfinite(c.near_plane) || c.near_plane <= 0 ||
        !isfinite(c.far_plane) || c.far_plane <= c.near_plane)
        return false;
    const double half_height=double(c.orthographic_height)*.5,half_width=half_height*c.aspect;
    return orthographic_values(out,-half_width,half_width,-half_height,half_height,c.near_plane,c.far_plane);
}
bool camera3d_matrix(Matrix4 *out, const View3D &c) {
    Matrix4 view{}, projection{};
    if (!out || !view_look_at(&view, c.eye, c.target, c.up) || !camera3d_projection(&projection, c))
        return false;
    const Matrix4 m = matrix_multiply(projection, view);
    for (float x : m.values)
        if (!isfinite(x))
            return false;
    *out = m;
    return true;
}
bool project3d(ScreenPoint3D *out, const Matrix4 &m, Vec3 p, float w, float h) {
    if (!out || !finite(p) || !isfinite(w) || !isfinite(h) || w <= 0 || h <= 0)
        return false;
    double clip[4];
    for (unsigned i = 0; i < 4; ++i)
        clip[i] = double(m.values[i]) * p.x + double(m.values[4 + i]) * p.y + double(m.values[8 + i]) * p.z +
                  m.values[12 + i];
    if (!isfinite(clip[3]) || clip[3] <= 0)
        return false;
    const double x = (clip[0] / clip[3] + 1) * (double(w) * .5),
                 y = (1 - clip[1] / clip[3]) * (double(h) * .5), depth = clip[2] / clip[3];
    if (!isfinite(x) || !isfinite(y) || !isfinite(depth) || fabs(x) > FLT_MAX || fabs(y) > FLT_MAX ||
        fabs(depth) > FLT_MAX)
        return false;
    const ScreenPoint3D v{float(x), float(y), float(depth)};
    *out = v;
    return true;
}
bool camera3d_ray(Ray3D *out, const View3D &c, float x, float y, float w, float h) {
    if (!out || !isfinite(x) || !isfinite(y) || !isfinite(w) || !isfinite(h) || w <= 0 || h <= 0)
        return false;
    Matrix4 projection{};
    if (c.orthographic_height ? !camera3d_projection(&projection, c)
                              : !perspective_valid(c.vertical_fov, c.aspect, c.near_plane, c.far_plane))
        return false;
    Vec3 f{}, r{}, u{};
    if (!basis(c.eye, c.target, c.up, &f, &r, &u))
        return false;
    if (c.orthographic_height) {
        const double half = double(c.orthographic_height) * .5;
        const double dx = (2 * double(x) / w - 1) * half * c.aspect;
        const double dy = (1 - 2 * double(y) / h) * half;
        const double origin[]{double(c.eye.x) + f.x * double(c.near_plane) + r.x * dx + u.x * dy,
                              double(c.eye.y) + f.y * double(c.near_plane) + r.y * dx + u.y * dy,
                              double(c.eye.z) + f.z * double(c.near_plane) + r.z * dx + u.z * dy};
        for (double coordinate : origin)
            if (!isfinite(coordinate) || fabs(coordinate) > FLT_MAX)
                return false;
        *out = {{float(origin[0]), float(origin[1]), float(origin[2])}, f};
        return true;
    }
    const double half = tan(double(c.vertical_fov) * .5), dx = (2 * double(x) / w - 1) * half * c.aspect,
                 dy = (1 - 2 * double(y) / h) * half;
    Vec3 direction{};
    if (!unit(&direction, f.x + r.x * dx + u.x * dy, f.y + r.y * dx + u.y * dy, f.z + r.z * dx + u.z * dy))
        return false;
    *out = {c.eye, direction};
    return true;
}
} // namespace veingine::renderer3d
