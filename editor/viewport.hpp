#pragma once
#include "veingine/level/document.hpp"
#include "veingine/schema/asset_reference.hpp"
#include "theme.hpp"
#include "veingine/graphics/types.hpp"
#include "veingine/renderer3d/components.hpp"
#include <stdint.h>

namespace veingine::editor {
struct Viewport;
// One zero-initialized companion per document, kept for the whole document
// lifetime (including viewport recreation). Never copy while bound. The
// companion and document must outlive the viewport attachment. A load
// replaces the world token and the next bind acquires fresh runtime IDs.
struct ViewportRuntime {
    uint64_t world_generation{};
    renderer3d::RenderComponents ids{};
    Viewport *attached{};
    bool registered{};
};
struct ViewportStats {
    uint32_t meshes, loading, failed, markers;
    uint32_t reloading, reload_failed; // old ready meshes remain visible during/after reload failure
};
// GL owner thread. Asset root is borrowed only during creation; the AssetServer
// captures it. The editor loads Veingine native mesh assets relative to that root.
Viewport *viewport_create(const char *asset_root, uint32_t max_objects, graphics::RenderError *);
// False means detach was rejected; the caller retains ownership and can retry.
bool viewport_destroy(Viewport *);
// Required before first draw; changes palette only, GPU upload occurs on draw.
bool viewport_set_theme(Viewport *, const ThemePalette &);
// Explicitly bind a live document companion; at most one viewport may own
// its runtime components (asset handles are specific to its AssetServer).
// Unbind/destroy before destroying the Document; ECS must be unlocked.
bool viewport_bind(Viewport *, veingine::level::Document *, ViewportRuntime *, graphics::RenderError *);
bool viewport_unbind(Viewport *);
bool viewport_draw(Viewport *, veingine::level::Document *, int width, int height, veingine::level::ObjectId selected, graphics::RenderError *);
// Borrowed OpenGL RGBA texture. Retain neither across resize nor destroy.
// OpenGL texture V is flipped compared to the editor's top-left UI coordinates.
uint32_t viewport_texture(const Viewport *);
ViewportStats viewport_stats(const Viewport *);
// Explicitly re-read currently bound mesh paths, including failed loads.
// Same shared handle is queued once, while bounded owner-thread draw pumps it.
// No document mutation; failed reload preserves the last ready mesh.
bool viewport_reload_assets(Viewport *);
// Asset chooser uses the viewport's registered loader (not filename guesses).
// A ready validation lease is retained by the caller until assignment/draw.
bool viewport_asset_kind_supported(const Viewport *,const char *kind);
schema::AssetReferenceResult viewport_asset_request(Viewport *,const schema::Property &,const char *path,
                                                    schema::AssetReferenceLease *);
schema::AssetReferenceResult viewport_asset_poll(Viewport *,const schema::Property &,const char *path,
                                                 const schema::AssetReferenceLease &);
void viewport_asset_release(Viewport *,schema::AssetReferenceLease *);
// Pick visible origin markers first, then nearest ray hit of actual mesh world AABBs
// (coarse, not triangles), in local top-left pixels of the last successful draw.
veingine::level::ObjectId viewport_pick(const Viewport *, float local_x, float local_y);
enum class GizmoMode { translate, rotate, scale };
// All pointer coordinates are local physical viewport pixels. A drag retains
// its original transform and revision; only a successful release edits veingine::level::Document.
void viewport_gizmo_mode(Viewport *, GizmoMode);
GizmoMode viewport_gizmo_current_mode(const Viewport *);
bool viewport_gizmo_begin(Viewport *, const veingine::level::Document *, veingine::level::ObjectId, float x, float y);
bool viewport_gizmo_move(Viewport *, const veingine::level::Document *, float x, float y);
// commit=false cancels. No-op gestures do not create an undo step.
bool viewport_gizmo_end(Viewport *, veingine::level::Document *, bool commit);
bool viewport_gizmo_active(const Viewport *);
void viewport_orbit(Viewport *, float dx, float dy);
void viewport_pan(Viewport *, float dx, float dy);
void viewport_zoom(Viewport *, float wheel);
// False for missing entity or position outside the float orbit-camera precision range.
bool viewport_focus(Viewport *, veingine::level::Document *, veingine::level::ObjectId);
} // namespace veingine::editor
