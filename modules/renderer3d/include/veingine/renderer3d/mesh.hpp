#pragma once
#include "veingine/assets/skinned_mesh.hpp"
#include "veingine/graphics/types.hpp"
namespace veingine::renderer3d {
enum class Primitive { triangles, lines, points };
// Axis-aligned local bounds, containing every animation frame of a mesh.
struct Bounds3D {
    float min[3], max[3];
};
// Shared optional bind-space envelope of vertices influenced by one joint.
// Arena-owned by the native asset, never a per-entity vertex/pose copy.
struct SkinInfluenceBounds {Bounds3D bounds{};bool used{};};
struct Mesh3D {
    uint32_t vao{}, vertices{}, indices{}, instances{};
    int vertex_count{}, index_count{}, instance_count{};
    unsigned frames{1}, frame_a{}, frame_b{};
    bool layout_valid{}, textured{}, has_bounds{}, has_bind_bounds{};
    size_t capacity{}, index_capacity{}, instance_capacity{};
    // Native loaders publish validated bounds. has_bounds is conservative for rigid
    // frames; has_bind_bounds means skinned bind pose only, never animation culling.
    // Direct uploads invalidate cached bounds instead of rescanning streaming data.
    Bounds3D bounds{};
    uint32_t joint_count{}; // zero rigid; otherwise one bind-pose frame
    bool instance_layout_valid{}, instance_skin_layout{};
    // Optional appearance stream for this instance upload, released with mesh.
    uint32_t appearance_buffer{};
    size_t appearance_capacity{};
    bool instance_appearance{}, appearance_normalized{};
    assets::SkeletonLayoutId skeleton{};
    const SkinInfluenceBounds *influence_bounds{};float skin_weight_min{},skin_weight_max{};
};
struct Vertex3D {
    float position[3], color[3], normal[3];
};
struct TexturedVertex3D {
    Vertex3D vertex;
    float uv[2];
};
struct Instance3D {
    float transform[16]; // column-major affine matrix, shader locations 5..8
};
// Optional per-instance color factors (locations 14 and 15). Tint may be
// any finite legacy factor; PBR requires normalized tint. Team is normalized.
struct InstanceAppearance3D {
    float tint[4]{1,1,1,1};
    float team_color[3]{1,1,1};
};
struct SkinInstance3D {
    Instance3D instance;
    uint32_t frame_a, frame_b; // absolute palette RGBA texel offsets, not frame indices
    float mix;
};
bool mesh_create(Mesh3D *, graphics::RenderError *);
void mesh_destroy(Mesh3D *);
bool mesh_upload(Mesh3D *, const void *packed_vertices, size_t vertex_count_per_frame, unsigned frames,
                 const uint32_t *indices, size_t index_count, graphics::BufferUsage, graphics::RenderError *);
bool mesh_upload_textured(Mesh3D *, const TexturedVertex3D *, size_t vertex_count_per_frame, unsigned frames,
                          const uint32_t *indices, size_t index_count, graphics::BufferUsage,
                          graphics::RenderError *);
// One bind-pose frame. Joint indices and weights use integer location 10 and
// float location 11; animation palette provided separately by the draw pass.
// Direct upload validates every index/weight; skin deformation bounds must be
// authored independently of the bind pose, which is not a conservative AABB.
bool mesh_upload_skinned(Mesh3D *, const assets::SkinnedMeshVertex *, size_t count, const uint32_t *indices,
                         size_t index_count, uint32_t joint_count, graphics::BufferUsage,
                         graphics::RenderError *);
bool mesh_select_frames(Mesh3D *, unsigned first, unsigned next, graphics::RenderError *);
// Low-level draw requires a current GL context/program. Unready mesh or invalid primitive is a no-op.
void mesh_draw(const Mesh3D &, Primitive);
// Validated nonindexed subrange of a shared streaming triangle mesh.
bool mesh_draw_range(const Mesh3D &,uint32_t first,uint32_t count);
bool mesh_upload_instances(Mesh3D *, const Instance3D *, size_t count, graphics::BufferUsage,
                           graphics::RenderError *);
// Uploads a skin transform + two frame offsets and interpolation fraction per
// instance. Palette resource bounds must be validated by the draw pass.
bool mesh_upload_skin_instances(Mesh3D *, const SkinInstance3D *, size_t count, graphics::BufferUsage,
                                graphics::RenderError *);
// Optional second stream for the currently uploaded rigid or skin instances.
// Exact count match. For lit instanced draws it overrides material tint and
// team color; ordinary instance uploads disable it. No change to old layouts.
bool mesh_upload_instance_appearance(Mesh3D *,const InstanceAppearance3D *,size_t count,
                                     graphics::BufferUsage,graphics::RenderError *);
// Same contract; no-op without uploaded instances.
void mesh_draw_instances(const Mesh3D &, Primitive);
} // namespace veingine::renderer3d
