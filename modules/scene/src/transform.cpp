#include "veingine/scene/transform.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/scene/visibility.hpp"
#include <float.h>
#include <math.h>
namespace veingine::scene {
ecs::EcsStatus scene_register(ecs::EcsWorld *w, SceneComponents *out) {
    if (!w || !out)
        return ecs::ECS_INVALID;
    SceneComponents ids{};
    auto status =
        ecs::ecs_register(w, {sizeof(Transform), alignof(Transform), ecs::ECS_ARCHETYPE}, &ids.local);
    if (status == ecs::ECS_OK)
        status = ecs::ecs_register(w, {sizeof(GlobalTransform), alignof(GlobalTransform), ecs::ECS_ARCHETYPE},
                                   &ids.global);
    if (status == ecs::ECS_OK)
        status = ecs::ecs_register(w, {sizeof(Parent), alignof(Parent), ecs::ECS_ARCHETYPE}, &ids.parent);
    if (status == ecs::ECS_OK)
        status =
            ecs::ecs_register(w, {sizeof(Visibility), alignof(Visibility), ecs::ECS_SPARSE}, &ids.visibility);
    if (status == ecs::ECS_OK)
        status = ecs::ecs_require(w, ids.local, ids.global);
    if (status == ecs::ECS_OK)
        status = ecs::ecs_require(w, ids.local, ids.parent);
    if (status == ecs::ECS_OK)
        *out = ids;
    return status;
}
bool scene_components_valid(const ecs::EcsWorld *w, const SceneComponents &ids) {
    return ecs::ecs_component_matches(w, ids.local,
                                      {sizeof(Transform), alignof(Transform), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(
               w, ids.global, {sizeof(GlobalTransform), alignof(GlobalTransform), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.parent, {sizeof(Parent), alignof(Parent), ecs::ECS_ARCHETYPE}) &&
           ecs::ecs_component_matches(w, ids.visibility,
                                      {sizeof(Visibility), alignof(Visibility), ecs::ECS_SPARSE});
}
bool scene_visible(const ecs::EcsWorld *w, ecs::EcsEntity e, const SceneComponents &ids) {
    if (!ecs::ecs_component_matches(w, ids.visibility,
                                    {sizeof(Visibility), alignof(Visibility), ecs::ECS_SPARSE}) ||
        !ecs::ecs_component_matches(w, ids.parent,{sizeof(Parent),alignof(Parent),ecs::ECS_ARCHETYPE}))
        return false;
    // Inherit visibility along the actual ECS hierarchy. Brent cycle
    // detection fails closed for malformed hierarchies without scratch.
    auto checkpoint=e; uint64_t power=1, distance=0;
    for(;;){
        if(!ecs::ecs_alive(w,e))return false;
        const auto *v=static_cast<const Visibility *>(ecs::ecs_get_const(w,e,ids.visibility));
        if(v&&!v->visible)return false;
        const auto *parent=static_cast<const Parent *>(ecs::ecs_get_const(w,e,ids.parent));
        if(!parent||!parent->entity.generation)return true;
        e=parent->entity;
        if(e.index==checkpoint.index&&e.generation==checkpoint.generation)return false;
        if(++distance==power){checkpoint=e;power*=2;distance=0;}
    }
}
static bool finite(Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
bool transform_matrix(const Transform &t, Matrix4 *out) {
    if (!out || !finite(t.translation) || !finite(t.scale))
        return false;
    const auto q = t.rotation;
    // A real quaternion with no vector part represents identity regardless
    // of the finite nonzero scalar magnitude. Keep exact TRS validation while
    // avoiding normalization and nine rotation products for unrotated roots.
    if (q.x == 0 && q.y == 0 && q.z == 0 && isfinite(q.w) && q.w != 0) {
        *out = {{t.scale.x, 0, 0, 0, 0, t.scale.y, 0, 0, 0, 0, t.scale.z, 0, t.translation.x, t.translation.y,
                 t.translation.z, 1}};
        return true;
    }
    const double n = double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w;
    if (!isfinite(n) || n <= 0)
        return false;
    const double inv = 1 / sqrt(n), x = q.x * inv, y = q.y * inv, z = q.z * inv, w = q.w * inv;
    const double raw[] = {(1 - 2 * (y * y + z * z)) * t.scale.x,
                          2 * (x * y + z * w) * t.scale.x,
                          2 * (x * z - y * w) * t.scale.x,
                          0,
                          2 * (x * y - z * w) * t.scale.y,
                          (1 - 2 * (x * x + z * z)) * t.scale.y,
                          2 * (y * z + x * w) * t.scale.y,
                          0,
                          2 * (x * z + y * w) * t.scale.z,
                          2 * (y * z - x * w) * t.scale.z,
                          (1 - 2 * (x * x + y * y)) * t.scale.z,
                          0,
                          t.translation.x,
                          t.translation.y,
                          t.translation.z,
                          1};
    Matrix4 m{};
    for (unsigned i = 0; i < 16; ++i) {
        if (!isfinite(raw[i]) || fabs(raw[i]) > FLT_MAX)
            return false;
        m.values[i] = float(raw[i]);
    }
    *out = m;
    return true;
}
bool matrix_affine(const Matrix4 &m) {
    for (float v : m.values)
        if (!isfinite(v))
            return false;
    return m.values[3] == 0 && m.values[7] == 0 && m.values[11] == 0 && m.values[15] == 1;
}
bool matrix_invertible(const Matrix4 &m) {
    if (!matrix_affine(m))
        return false;
    const auto *v = m.values;
    const double det = double(v[0]) * (double(v[5]) * v[10] - double(v[6]) * v[9]) -
                       double(v[4]) * (double(v[1]) * v[10] - double(v[2]) * v[9]) +
                       double(v[8]) * (double(v[1]) * v[6] - double(v[2]) * v[5]);
    return isfinite(det) && det != 0;
}
bool matrix_compose(const Matrix4 &p, const Matrix4 &l, Matrix4 *out) {
    if (!out)
        return false;
    Matrix4 m{};
    for (unsigned c = 0; c < 4; ++c)
        for (unsigned r = 0; r < 4; ++r) {
            double v = 0;
            for (unsigned k = 0; k < 4; ++k)
                v += double(p.values[k * 4 + r]) * l.values[c * 4 + k];
            if (!isfinite(v) || fabs(v) > FLT_MAX)
                return false;
            m.values[c * 4 + r] = float(v);
        }
    *out = m;
    return true;
}
Vec3 transform_vector(const Matrix4 &m, Vec3 v) {
    return {m.values[0] * v.x + m.values[4] * v.y + m.values[8] * v.z,
            m.values[1] * v.x + m.values[5] * v.y + m.values[9] * v.z,
            m.values[2] * v.x + m.values[6] * v.y + m.values[10] * v.z};
}
Vec3 transform_point(const Matrix4 &m, Vec3 v) {
    const auto p = transform_vector(m, v);
    return {p.x + m.values[12], p.y + m.values[13], p.z + m.values[14]};
}
} // namespace veingine::scene
