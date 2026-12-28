#pragma once
#include "veingine/renderer3d/components.hpp"

namespace veingine::renderer3d::detail {
struct PointTileStorage;
bool lit_points_bind(const LitProgram &,PointLightSpan,graphics::RenderError *,const PointTileStorage *tiles=nullptr);
// Collect actual sparse rows, once per world pass. Output records are valid
// for the current immutable scene. Counts are the attempted pass statistics;
// no rendering or scene mutation occurs, including on failure.
bool collect_point_lights(const ecs::EcsWorld *,const RenderComponents &,const Frustum &,
                          float *packed,uint32_t capacity,uint32_t *count,uint32_t *culled,
                          graphics::RenderError *);
}
