#pragma once
#include "viewport.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/level/preview.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/system.hpp"
#include "veingine/renderer3d/visibility.hpp"
#include <GL/glew.h>

namespace veingine::editor {
namespace viewport_detail {
// Only settings needed by more than one implementation unit.
constexpr float pi = 3.14159265358979323846f;
constexpr float initial_radius = 8.f;
constexpr float fov = pi / 3.f;
constexpr unsigned gizmo_ring_segments = 48;
constexpr unsigned gizmo_max_segments = 3 * gizmo_ring_segments;
struct GizmoSegment {
    float ax, ay, bx, by, from, to;
    unsigned axis;
};
struct GizmoDrag {
    veingine::level::Object original{}, preview{};
    scene::Matrix4 parent{};
    uint64_t revision{};
    float start_x{}, start_y{}, dx{}, dy{}, factor{};
    unsigned axis{};
    bool active{}, changed{};
};
struct Binding {
    veingine::level::ObjectId id;
    ecs::EcsEntity entity;
    char path[sizeof(veingine::level::Object::mesh)];
    assets::AssetHandle asset;
    assets::AssetStatus request;
    bool transform_valid;
};
// Picking uses the exact same native bounds and ray intersection as the game.
struct PickBounds {
    veingine::level::ObjectId id;
    renderer3d::Bounds3D box;
};
struct ViewColors {
    ui::UiColor background, grid, x, y, z, mesh_marker, empty_marker, selected;
};
struct Marker {
    veingine::level::ObjectId id;
    float x, y, depth;
};
bool fail(graphics::RenderError *, const char *);
scene::Vec3 corner(const renderer3d::Bounds3D &, unsigned);
scene::Vec3 rgb(ui::UiColor);
renderer3d::Vec3 vector(scene::Vec3);
void line(renderer3d::Vertex3D *, size_t *, scene::Vec3, scene::Vec3, scene::Vec3);
scene::Quaternion orbit_rotation(float yaw,float elevation);
bool set_root_transform(ecs::EcsWorld *,const scene::SceneComponents &,ecs::EcsEntity,const scene::Transform &);
bool refresh_scene(Viewport *,level::Document *,graphics::RenderError *);
bool update_camera(Viewport *,graphics::RenderError *);
bool view_matrix(Viewport *,renderer3d::Matrix4 *);
bool update_markers(Viewport *,const renderer3d::Matrix4 &,level::ObjectId,graphics::RenderError *);
bool update_gizmo(Viewport *,const level::Document *,level::ObjectId,const renderer3d::Matrix4 &,graphics::RenderError *);
} // namespace viewport_detail

struct Viewport {
    uint32_t max{}, count{}, marker_count{}, bounds_count{};
    viewport_detail::Binding *bindings{}, *next{};
    viewport_detail::Marker *markers{};
    viewport_detail::PickBounds *bounds{};
    renderer3d::View3D view{};
    renderer3d::Vertex3D *marker_vertices{};
    assets::AssetServer *assets{};
    assets::AssetKindCatalog *asset_kinds{};
    assets::AssetHandle *reloads{};
    uint32_t reload_head{}, reload_count{}, reload_submit_failed{};
    bool asset_pumped_elsewhere{};
    assets::AssetTypeId mesh_type{}, texture_type{};
    renderer3d::MeshAssetSettings mesh_settings{graphics::BufferUsage::immutable};
    graphics::TextureAssetSettings texture_settings{graphics::TextureFormat::rgba8,
                                                    graphics::TextureFilter::linear};
    renderer3d::RenderScratch *render{};
    ecs::EcsWorld *world{};
    veingine::level::Document *document{};
    ViewportRuntime *runtime{};
    uint64_t world_generation{};
    renderer3d::RenderComponents ids{};
    ecs::EcsEntity camera{}, light{};
    graphics::RenderTarget target{};
    renderer3d::LitProgram lit{};
    renderer3d::Mesh3D grid{}, marker_mesh{}, outline{}, gizmo_mesh{}, preview_mesh{};
    GizmoMode gizmo_mode{GizmoMode::translate};
    viewport_detail::GizmoSegment gizmo_segments[viewport_detail::gizmo_max_segments]{};
    unsigned gizmo_count{};
    viewport_detail::GizmoDrag drag{};
    veingine::level::Preview *preview{};
    bool gizmo_dirty{true};
    uint32_t line_program{};
    GLint line_view{-1};
    uint64_t revision{};
    veingine::level::ObjectId last_selected{};
    scene::Vec3 pivot{};
    float yaw{.65f}, elevation{.45f}, radius{viewport_detail::initial_radius};
    bool synced{}, camera_dirty{true}, markers_dirty{true}, pick_valid{};
    ViewportStats stats{};
    viewport_detail::ViewColors colors{};
    bool theme_set{}, grid_dirty{true};
};

} // namespace veingine::editor
