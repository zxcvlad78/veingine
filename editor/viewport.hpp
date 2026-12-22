#pragma once
#include "document.hpp"
#include "theme.hpp"
#include "veingine/graphics/types.hpp"
#include <stdint.h>

namespace veingine::editor {
struct Viewport;
struct ViewportStats {
    uint32_t meshes, loading, failed, markers;
};
// GL owner thread. Asset root is borrowed only during creation; the AssetServer
// captures it. The editor loads Veingine native mesh assets relative to that root.
Viewport *viewport_create(const char *asset_root, uint32_t max_objects, graphics::RenderError *);
void viewport_destroy(Viewport *);
// Required before first draw; changes palette only, GPU upload occurs on draw.
bool viewport_set_theme(Viewport *, const ThemePalette &);
// Rebind after load/undo/redo replaces the ECS world. No authored objects are made.
bool viewport_bind(Viewport *, Document *, graphics::RenderError *);
bool viewport_draw(Viewport *, Document *, int width, int height, ObjectId selected, graphics::RenderError *);
// Borrowed OpenGL RGBA texture. Retain neither across resize nor destroy.
// OpenGL texture V is flipped compared to the editor's top-left UI coordinates.
uint32_t viewport_texture(const Viewport *);
ViewportStats viewport_stats(const Viewport *);
// Pick visible origin markers first, then nearest ray hit of actual mesh world AABBs
// (coarse, not triangles), in local top-left pixels of the last successful draw.
ObjectId viewport_pick(const Viewport *, float local_x, float local_y);
void viewport_orbit(Viewport *, float dx, float dy);
void viewport_pan(Viewport *, float dx, float dy);
void viewport_zoom(Viewport *, float wheel);
// False for missing entity or position outside the float orbit-camera precision range.
bool viewport_focus(Viewport *, Document *, ObjectId);
} // namespace veingine::editor
