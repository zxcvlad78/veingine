#pragma once
#include <stdint.h>

namespace veingine::renderer3d {
// Position is taken from the required scene GlobalTransform. Range and
// source radius remain world units independent of the transform's scale.
struct PointLight {
    float intensity[3]{},range{},source_radius{};
};
// Pure native domain invariant, shared by authored schema and GPU records.
bool point_light_valid(const PointLight &);
// Position, range and source radius are world units. Intensity is linear RGB
// radiant intensity in the engine's radiometric scale: incident light at
// distance d is intensity / max(d, source_radius)^2, with a smooth range fade.
// Sources are unshadowed and affect the PBR direct term only.
struct PointLightParams {
    float position[3]{},range{},intensity[3]{},source_radius{};
};
inline constexpr uint32_t point_light_floats=8;
// Contiguous float records produced by point_light_pack; borrowed for one pass.
// Caller provides count*point_light_floats readable floats (no retained data).
struct PointLightSpan {const float *data{};uint32_t count{};};
// Validates finite position, nonnegative intensity, positive normal source
// radius <= range and representability of peak incident light. Failure leaves
// the destination unchanged.
bool point_light_pack(float out[point_light_floats],const PointLightParams &);
// Explicit screen-space tile and index storage limits. All zero disables
// CPU tile storage; all positive enables it. Tile extent is square pixels.
struct PointTileBudget {uint32_t tile_pixels{},max_tiles{},max_indices{};};
} // namespace veingine::renderer3d
