#include "veingine/renderer3d/lod.hpp"
#include "render_validation.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/renderer3d/asset.hpp"
#include <float.h>
#include <math.h>

namespace veingine::renderer3d {
namespace {
bool valid_bounds(const Bounds3D &b) {
    for (unsigned i = 0; i < 3; ++i)
        if (!isfinite(b.min[i]) || !isfinite(b.max[i]) || b.min[i] > b.max[i])
            return false;
    return true;
}
bool contains(const Bounds3D &outer, const Bounds3D &inner) {
    if (!valid_bounds(inner))
        return false;
    for (unsigned i = 0; i < 3; ++i)
        if (inner.min[i] < outer.min[i] || inner.max[i] > outer.max[i])
            return false;
    return true;
}
bool same(assets::AssetHandle a, assets::AssetHandle b) {
    return a.owner == b.owner && a.slot == b.slot && a.generation == b.generation;
}
const Mesh3D *mesh(const assets::AssetServer *server, assets::AssetTypeId type,
                   assets::AssetHandle h) {
    return static_cast<const Mesh3D *>(assets::asset_get(server, h, type));
}
bool valid_mesh(const Mesh3D &m) {
    return m.vao && m.layout_valid && m.frames && m.vertex_count > 0 && m.index_count >= 0;
}
bool validate_set(const assets::AssetServer *server, assets::AssetTypeId type, const MeshLodSet &set, uint64_t *triangles_out = nullptr) {
    if (!set.levels || !set.count || size_t(set.count) > size_t(PTRDIFF_MAX) / sizeof(MeshLodLevel) ||
        !valid_bounds(set.bounds)||!isfinite(set.hysteresis)||set.hysteresis<0||set.hysteresis>=1)
        return false;
    const Mesh3D *base{};
    uint64_t previous_triangles = UINT64_MAX;
    for (uint32_t i = 0; i < set.count; ++i) {
        const auto &level = set.levels[i];
        if (!isfinite(level.min_pixels) || level.min_pixels < 0 ||
            (i && level.min_pixels >= set.levels[i-1].min_pixels) ||
            (i + 1 == set.count ? level.min_pixels != 0 : level.min_pixels <= 0))
            return false;
        const auto *m = mesh(server, type, level.mesh);
        if (!m || !valid_mesh(*m) ||
            (m->joint_count?!assets::skeleton_layout_known(m->skeleton):
                            (!m->has_bounds||!contains(set.bounds,m->bounds))))
            return false;
        const auto triangles = detail::mesh_triangle_count(*m);
        if (!triangles || triangles > previous_triangles)
            return false;
        previous_triangles = triangles;
        if (triangles_out) triangles_out[i] = triangles;
        if (!base)
            base = m;
        else if (m->joint_count != base->joint_count || m->frames != base->frames ||
                 m->textured != base->textured ||
                 (m->joint_count&&!assets::skeleton_layout_matches(m->skeleton,base->skeleton)))
            return false;
    }
    return true;
}
// One local-to-clip origin at the minimum corner and three increment vectors
// for the other seven corners. Only X, Y and W are needed; Z clipping is not
// involved in the sizing metric. Accumulate binary32 products in binary64.
bool perspective_pixels(const Matrix4 &vp, const scene::Matrix4 &m, const Bounds3D &b, double width,
                      double height, double near, double *out) {
    if (!scene::matrix_affine(m))
        return false;
    double origin[3]{}, delta[3][3]{};
    const unsigned rows[]{0, 1, 3};
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned r = rows[i];
        origin[i] = vp.values[12+r];
        for (unsigned k = 0; k < 3; ++k)
            origin[i] += double(vp.values[4*k+r]) * m.values[12+k];
        for (unsigned a = 0; a < 3; ++a) {
            double coefficient = 0;
            for (unsigned k = 0; k < 3; ++k)
                coefficient += double(vp.values[4*k+r]) * m.values[4*a+k];
            origin[i] += coefficient * b.min[a];
            delta[i][a] = coefficient * (double(b.max[a]) - b.min[a]);
        }
    }
    double xmin = INFINITY, ymin = INFINITY, xmax = -INFINITY, ymax = -INFINITY;
    for (unsigned corner = 0; corner < 8; ++corner) {
        double x = origin[0], y = origin[1], w = origin[2];
        for (unsigned axis = 0; axis < 3; ++axis)
            if (corner & (1u << axis)) {
                x += delta[0][axis];
                y += delta[1][axis];
                w += delta[2][axis];
            }
        if (w <= near) {
            *out = INFINITY;
            return true;
        }
        const double inv = 1 / w;
        x *= inv; y *= inv;
        if (x < xmin) xmin = x;
        if (x > xmax) xmax = x;
        if (y < ymin) ymin = y;
        if (y > ymax) ymax = y;
    }
    const double pixels = fmax((xmax - xmin) * width * .5, (ymax - ymin) * height * .5);
    if (!isfinite(pixels))
        return false;
    *out = pixels;
    return true;
}
// Constant positive clip W: the extrema of each affine coordinate occur
// at independently selected local interval endpoints. No corner divisions
// or subtraction of potentially large translated X/Y coordinates.
bool orthographic_pixels(const Matrix4 &vp,const scene::Matrix4 &m,const Bounds3D &b,
                         double width,double height,double *out) {
    const double w=vp.values[15];
    if (!(w>0)||!scene::matrix_affine(m)) return false;
    double span[2]{},zmin=vp.values[14],magnitude=fabs(zmin);
    for (unsigned k=0;k<3;++k) {
        const double term=double(vp.values[4*k+2])*m.values[12+k];
        zmin+=term;magnitude+=fabs(term);
    }
    for (unsigned axis=0;axis<3;++axis) {
        double coeff[3]{},zabs=0;
        for (unsigned k=0;k<3;++k) {
            for(unsigned row=0;row<3;++row)
                coeff[row]+=double(vp.values[4*k+row])*m.values[4*axis+k];
            zabs+=fabs(double(vp.values[4*k+2])*m.values[4*axis+k]);
        }
        magnitude+=zabs*fmax(fabs(b.min[axis]),fabs(b.max[axis]));
        const double size=double(b.max[axis])-b.min[axis];
        span[0]+=fabs(coeff[0])*size;
        span[1]+=fabs(coeff[1])*size;
        zmin+=coeff[2]*(coeff[2]<0?b.max[axis]:b.min[axis]);
    }
    if (!isfinite(zmin)) return false;
    if (zmin<=-w+8*FLT_EPSILON*(magnitude+w)) {
        *out=INFINITY;
        return true;
    }
    const double pixels=fmax(span[0]*width*.5/w,span[1]*height*.5/w);
    if(!isfinite(pixels)) return false;
    *out=pixels;
    return true;
}
bool projected_pixels(const Matrix4 &vp,const scene::Matrix4 &m,const Bounds3D &b,
                      double width,double height,double near,double *out) {
    if (!vp.values[3]&&!vp.values[7]&&!vp.values[11])
        return orthographic_pixels(vp,m,b,width,height,out);
    return perspective_pixels(vp,m,b,width,height,near,out);
}
uint32_t select(const MeshLodSet &set, double pixels) {
    // At least the final, zero-threshold level must match.
    uint32_t first = 0, last = set.count - 1;
    while (first < last) {
        const uint32_t mid = first + (last - first) / 2;
        if (pixels >= set.levels[mid].min_pixels)
            last = mid;
        else
            first = mid + 1;
    }
    return first;
}
// The common zero-policy path is exactly the existing binary selection.
// Only a potential change with a nonzero policy searches the immutable
// descriptors for the retained handle. Duplicate mesh handles are legal:
// choose the matching level nearest the stateless target, ties finer.
uint32_t select_retained(const MeshLodSet &set,double pixels,assets::AssetHandle current){
    const uint32_t target=select(set,pixels);
    if(!set.hysteresis||same(current,set.levels[target].mesh))return target;
    uint32_t previous=UINT32_MAX,distance=UINT32_MAX;
    for(uint32_t i=0;i<set.count;++i){
        if(!same(current,set.levels[i].mesh))continue;
        const uint32_t d=i>target?i-target:target-i;
        if(d<distance){previous=i;distance=d;}
    }
    if(previous==UINT32_MAX)return target;
    if(target>previous){
        const auto level=select(set,pixels/(1-double(set.hysteresis)));
        return level>previous?level:previous;
    }
    const auto level=select(set,pixels/(1+double(set.hysteresis)));
    return level<previous?level:previous;
}
} // namespace
ecs::EcsStatus lod_register(ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsComponent *id) {
    if (!w || !id || !detail::render_components_valid(w, ids))
        return ecs::ECS_INVALID;
    const ecs::EcsComponentDesc desc{sizeof(MeshLod),alignof(MeshLod),ecs::ECS_ARCHETYPE};
    const MeshRenderer renderer{};
    const ecs::EcsBundleRequirement req{0,ids.mesh,false,&renderer};
    return ecs::ecs_register_bundle(w,&desc,1,&req,1,id);
}
bool lod_validate(const assets::AssetServer *server, assets::AssetTypeId type, const MeshLodSet &set) {
    return assets::asset_type_matches(server, type, mesh_asset_type_tag()) && validate_set(server, type, set);
}
bool lod_projected_pixels(const Matrix4 &vp, const scene::Matrix4 &m, const Bounds3D &b,
                          float width, float height, float near, double *out) {
    if (!out || !valid_bounds(b) || !isfinite(width) || !isfinite(height) || !isfinite(near) ||
        width <= 0 || height <= 0 || near <= 0)
        return false;
    for (float v : vp.values)
        if (!isfinite(v))
            return false;
    return projected_pixels(vp, m, b, width, height, near, out);
}
static bool update(ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsComponent lod,
                const MeshLodSet *sets, uint32_t set_count, const assets::AssetServer *server,
                assets::AssetTypeId type, ecs::EcsEntity camera, float height, LodStats *stats,
                const PreparedLodSets *prepared) {
    if (!w || !detail::render_components_valid(w, ids) ||
        !ecs::ecs_component_matches(w, lod, {sizeof(MeshLod), alignof(MeshLod), ecs::ECS_ARCHETYPE}) ||
        !assets::asset_type_matches(server, type, mesh_asset_type_tag()) ||
        (set_count && !sets) || size_t(set_count) > size_t(PTRDIFF_MAX) / sizeof(MeshLodSet) ||
        !isfinite(height) || height <= 0)
        return false;
    const ecs::EcsComponent existing[]{ids.scene.local, ids.scene.global, ids.scene.parent,
        ids.scene.visibility, ids.camera, ids.mesh, ids.light, ids.skin};
    for (const auto id : existing)
        if (lod == id)
            return false;
    View3D view{};
    if (!render_camera_resolve(w,ids,camera,&view))
        return false;
    Matrix4 vp{};
    const double width = double(height) * view.aspect;
    if (!camera3d_matrix(&vp, view) || !isfinite(width) || width <= 0)
        return false;
    const bool orthographic=view.orthographic_height>0;
    if (!prepared)
        for (uint32_t i = 0; i < set_count; ++i)
            if (!validate_set(server, type, sets[i]))
                return false;
    ecs::EcsQuery query{};
    if (ecs::ecs_query_begin(w, {&lod, 1}, {}, &query) != ecs::ECS_OK)
        return false;
    LodStats result{};
    ecs::EcsBatch rows{};
    ecs::EcsStatus status{};
    while ((status = ecs::ecs_query_next(&query, &rows)) == ecs::ECS_OK) {
        size_t ls{}, ms{}, gs{};
        const auto *links = static_cast<const MeshLod *>(ecs::ecs_batch_column_const(&rows, lod, &ls));
        auto *renderers = static_cast<MeshRenderer *>(ecs::ecs_batch_column(&rows, ids.mesh, &ms));
        const auto *transforms = static_cast<const scene::GlobalTransform *>(
            ecs::ecs_batch_column_const(&rows, ids.scene.global, &gs));
        if (!links || !renderers || !transforms || ls != sizeof(MeshLod) || ms != sizeof(MeshRenderer) ||
            gs != sizeof(scene::GlobalTransform))
            return false;
        for (uint32_t i = 0; i < rows.count; ++i) {
            if (links[i].set >= set_count)
                return false;
            const auto &set = sets[links[i].set];
            double pixels{};
            if (!(orthographic?orthographic_pixels(vp,transforms[i].matrix,set.bounds,width,height,&pixels):
                  perspective_pixels(vp,transforms[i].matrix,set.bounds,width,height,view.near_plane,&pixels)))
                return false;
            auto &renderer = renderers[i];
            const uint32_t level = select_retained(set,pixels,renderer.mesh);
            const auto h = set.levels[level].mesh;
            const bool changed = !same(renderer.mesh, h);
            if (stats) {
                ++result.entities;
                result.reduced += level != 0;
                result.changed += changed;
                if (prepared) {
                    const auto *counts = prepared->triangles + prepared->offsets[links[i].set];
                    result.base_triangles += counts[0];
                    result.selected_triangles += counts[level];
                } else {
                    result.base_triangles += detail::mesh_triangle_count(*mesh(server, type, set.levels[0].mesh));
                    result.selected_triangles += detail::mesh_triangle_count(*mesh(server, type, h));
                }
            }
            if (changed)
                renderer.mesh = h;
            renderer.has_bounds = true;
            renderer.bounds = set.bounds;
        }
    }
    if (status != ecs::ECS_END)
        return false;
    if (stats)
        *stats = result;
    return true;
}
bool lod_update(ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsComponent lod,
                const MeshLodSet *sets, uint32_t count, const assets::AssetServer *server,
                assets::AssetTypeId type, ecs::EcsEntity camera, float height, LodStats *stats) {
    return update(w, ids, lod, sets, count, server, type, camera, height, stats, nullptr);
}
bool lod_prepare(const assets::AssetServer *server, assets::AssetTypeId type, const MeshLodSet *sets,
                 uint32_t count, size_t *offsets, uint64_t *triangles, size_t capacity,
                 PreparedLodSets *out) {
    if (!out) return false;
    *out = {};
    const uint64_t revision = assets::asset_ready_revision(server);
    if (!revision || !assets::asset_type_matches(server, type, mesh_asset_type_tag()) ||
        (count && (!sets || !offsets || !triangles)) ||
        size_t(count) > size_t(PTRDIFF_MAX) / sizeof(MeshLodSet) ||
        capacity > size_t(PTRDIFF_MAX) / sizeof(*triangles))
        return false;
    size_t cursor = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (sets[i].count > capacity - cursor ||
            !validate_set(server, type, sets[i], triangles + cursor))
            return false;
        offsets[i] = cursor;
        cursor += sets[i].count;
    }
    *out = {sets, offsets, triangles, count, type, revision};
    return true;
}
bool lod_update_prepared(ecs::EcsWorld *w, const RenderComponents &ids, ecs::EcsComponent lod,
                         const PreparedLodSets &prepared, const assets::AssetServer *server,
                         ecs::EcsEntity camera, float height, LodStats *stats) {
    if (!prepared.revision || assets::asset_ready_revision(server) != prepared.revision ||
        (prepared.count && (!prepared.offsets || !prepared.triangles)))
        return false;
    return update(w, ids, lod, prepared.sets, prepared.count, server, prepared.type,
                  camera, height, stats, &prepared);
}
} // namespace veingine::renderer3d
