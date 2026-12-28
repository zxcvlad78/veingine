#pragma once
#include "veingine/assets/loader.hpp"
#include "veingine/graphics/target.hpp"
#include "veingine/graphics/texture.hpp"
#include "veingine/graphics/texture_array.hpp"
#include "veingine/renderer3d/mesh.hpp"
#include "veingine/renderer3d/camera.hpp"
#include "veingine/renderer3d/skin.hpp"
#include "veingine/renderer3d/point_light.hpp"

namespace veingine::renderer3d {
// Explicit material modes. The legacy directional path is retained for existing
// clients; metallic-roughness PBR is selected by enabling PbrFactors.
struct PbrFactors {
    bool enabled{};
    bool encode_srgb{}; // Explicit LDR output only; do not enable framebuffer sRGB at the same time.
    float metallic{}, roughness{.5f}, ao{1}, normal_scale{1}, team_strength{1};
    float emissive[3]{}, team_color[3]{1, 1, 1};
    float alpha_cutoff{}; // 0=unmasked; otherwise discard if tint.a * albedo.a < cutoff.
    bool double_sided{};  // Render both faces, reverse back-face shading normal.
    bool alpha_blend{}; // Straight-alpha transparency, exclusive with cutout and LDR encoding.
    float environment_specular{}; // optional approximate hemispheric specular, [0,1]
};
// Four generic material layers; array index is the authored ordering.
// Height is world units along environment.up. Slope is 1-|N_geo dot up|,
// 0 horizontal and 1 vertical. Widths soften the edges of each interval.
// UV scale means repeats/world unit for world_uv (XZ projection), otherwise a
// multiplier of the mesh UV. Existing UV is preferred for steep surfaces.
struct PbrLayerRule {
    float height_min{}, height_max{}, height_width{};
    float slope_min{}, slope_max{1}, slope_width{};
    float uv_scale{1}, weight{1};
};
struct PbrLayerBlend {
    bool enabled{}, world_uv{true};
    uint32_t fallback_layer{}; // Explicit layer when no authored rule covers a fragment.
    float relief_width{.2f}, relief_strength{1}, noise_frequency{}, noise_strength{};
    float macro_frequency{}, macro_strength{};
    PbrLayerRule layers[4]{};
    // Optional linear RGBA normalized control weights in world XZ bounds.
    // Normalize the four weights; their clamped sum is coverage, multiplied by
    // control_strength. Outside map/all-zero texels retain procedural weights.
    float control_origin[2]{}, control_extent[2]{1, 1}, control_strength{};
    // Optional world-XZ aperiodic patch tiling. Selected layer bits share the
    // same seeded quarter-turn/UV offset. Overlap is one-sided metres, < half
    // patch size; interior samples once, edges twice, corners four times.
    uint32_t patch_mask{},patch_seed{};
    float patch_metres{},patch_overlap{};
};
bool pbr_layer_blend_valid(const PbrLayerBlend &);
// Optional periodic two-scale normal sampling; rates are texture cycles/sec.
// Both scales zero disable motion. Requires a seamless tangent-space normal map.
// Does not move the mesh, albedo/coverage or shadow geometry.
struct PbrNormalMotion {
    float scale_a{},scale_b{},rate_a[2]{},rate_b[2]{},mix{};
};
bool pbr_normal_motion_valid(const PbrNormalMotion &);
// Optional grounded horizontal vertex displacement in local mesh units.
// base_height and height span describe the rooted-to-flexible region in local Y.
// direction is world XZ, wave frequency cycles/world unit, rate cycles/second.
// Maximum local horizontal excursion is amplitude; zeroed parameters disable.
// The same deformation is applied in color and depth passes (rigid meshes only).
struct PbrBend {
    float amplitude{},base_height{},height{},frequency{},rate{},direction[2]{};
};
bool pbr_bend_valid(const PbrBend &);
// Optional scene wind overrides the authored material direction when nonzero.
// Strength scales maximum displacement [0,1], keeping authored bounds valid.
struct PbrWind {float strength{1};float direction[2]{};};
bool pbr_wind_valid(const PbrWind &);
bool pbr_bend_bounds(Bounds3D *, const Bounds3D &, const PbrBend &);
// Shared immutable runtime PBR resource. Referenced texture leases are
// owned by the caller and must outlive the material and referencing entities.
// Handles are process-local; this memory descriptor is not a durable file format.
struct PbrMaterialAsset {
    assets::AssetHandle albedo{}, orm{}, normal{}, emissive_map{}, team_mask{};
    bool encode_srgb{};
    float metallic{}, roughness{.5f}, ao{1}, normal_scale{1}, team_strength{1};
    float emissive[3]{};
    PbrLayerBlend layer_blend{};
    assets::AssetHandle layer_albedo{}, layer_orm{}, layer_normal{}, layer_control{};
    float alpha_cutoff{};
    bool double_sided{},alpha_blend{};
    PbrNormalMotion normal_motion{};
    float environment_specular{};
    PbrBend bend{};
};
const void *pbr_material_asset_type_tag();
assets::AssetLoader pbr_material_asset_loader();
size_t pbr_material_asset_size();
bool pbr_material_asset_encode(void *, size_t capacity, const PbrMaterialAsset &);
struct LitProgram {
    uint32_t id{};
    int view{}, model{}, frame_mix{}, instanced{}, texture{}, textured{}, tint{}, instance_appearance{};
    int light_direction{}, light_color{}, ambient{}, shadow_map{}, has_shadow{}, light_matrix{},
        shadow_bias{};
    int pbr_enabled{}, pbr_encode{}, eye{}, pbr_scalar{}, pbr_emissive{}, pbr_team{}, team_strength{},
        pbr_maps{}, orm{}, normal_map{}, emissive_map{}, team_mask{};
    int hemisphere{}, environment_up{}, sky{}, ground{}, rim_color{}, rim_settings{}, fog_color{},
        fog_settings{}, shadow_pcf_radius{};
    int layer_enabled{}, layer_mode{}, layer_height{}, layer_slope{}, layer_settings{}, layer_macro{},
        layer_albedo{}, layer_orm{}, layer_normal{};
    int layer_patch{},layer_patch_mask{},layer_patch_seed{};
    int skin_enabled{}, skin_palette{};
    int alpha_cutoff{}, double_sided{}, layer_control{}, control_bounds{}, control_strength{};
    int normal_motion{},normal_phase{},bend_params{},bend_wave{};
    int cascade_count{},cascade_matrices{},cascade_far{},cascade_eye{},cascade_forward{},cascade_near{},cascade_blend{};
    int shadow_receiver_plane{},shadow_receiver_params{};
    int ortho_to_eye{};
    uint32_t point_capacity{};
    int point_count{},point_data{};
    PointTileBudget point_tiles{}; // positive tile_pixels selects buffer-texture program
    uint32_t point_buffers[3]{},point_textures[3]{};
    int point_ranges{},point_indices{},point_viewport{},point_grid{};
};
struct Material3D {
    const graphics::Texture *albedo;
    float tint[4];
    PbrFactors pbr{};
    // PBR texture inputs: base color/emissive are sRGB color, other maps linear.
    // ORM R=occlusion/G=perceptual roughness/B=metallic; normal RGB tangent-space;
    // team_mask alpha (mask8 compatible). Missing maps use authored scalar factors.
    const graphics::Texture *orm{}, *normal{}, *emissive_map{}, *team_mask{};
    // Four equally-sized array layers. ORM alpha stores normalized relief
    // height, not opacity; array albedo alpha is unused in layered mode.
    PbrLayerBlend layer_blend{};
    const graphics::TextureArray *layer_albedo{}, *layer_orm{}, *layer_normal{};
    const graphics::Texture *layer_control{}; // Linear RGBA, channels are four layer weights.
    PbrNormalMotion normal_motion{};
    PbrBend bend{};
};
// Shared scene lighting, all RGB values linear. Hemisphere is diffuse sky/
// ground irradiance, not cubemap IBL. Rim is an explicit stylized additive term.
// Fog density has units 1/world-unit at fog_base_height, fog_height_falloff
// has units 1/world-unit along up. Zero density disables fog.
struct EnvironmentLight {
    bool hemisphere{};
    float up[3]{0, 1, 0};
    float sky[3]{}, ground[3]{}, rim_color[3]{};
    float rim_strength{}, rim_power{4};
    float fog_color[3]{}, fog_density{}, fog_height_falloff{}, fog_base_height{};
};
bool environment_light_valid(const EnvironmentLight &);
struct DirectionalLightParams {
    float direction[3]; // from surface towards light
    float color[3];
    float ambient[3];
    EnvironmentLight environment{};
};
// Explicit shader budget (GLSL 3.3); each cascade is one square tile in a
// horizontal depth atlas. Depths are camera-space world units, not NDC.
inline constexpr uint32_t max_shadow_cascades = 4;
struct ShadowCascades {
    uint32_t count{};
    Vec3 eye{}, forward{};
    float near_depth{}, far_depth[max_shadow_cascades]{};
    Matrix4 matrices[max_shadow_cascades]{};
    // Actual fitted camera-depth overlap [start,end] for each boundary.
    // {0,0} means no transition. Last tile has no following boundary.
    float blend_depths[max_shadow_cascades][2]{};
};
// Optional receiver-plane depth correction. Both distances are world metres
// along the light depth axis, not normalized depth. The signed correction
// is bounded per tap; a zero maximum disables only the plane adjustment.
struct ShadowReceiverPlane {
    float world_bias{},max_correction{};
    bool enabled{};
};
struct DirectionalShadow {
    const graphics::RenderTarget *target; // completed depth-only render
    float view_projection[16];
    float bias;
    uint32_t pcf_radius{}; // Depth texels, 0=hard, 1=3x3; maximum 4=9x9.
    const ShadowCascades *cascades{}; // optional borrowed camera-slice metadata
    ShadowReceiverPlane receiver_plane{}; // optional, legacy normalized bias otherwise
};
// Zero capacity preserves the original shader without a local-light branch.
// The caller chooses a budget; creation fails if the driver cannot link it.
bool lit_program_create(LitProgram *, graphics::RenderError *,uint32_t point_capacity=0);
// Optional tiled world lighting: actual GL buffer-texture limits, explicit
// source/tile/index budgets; GPU resources owned by LitProgram. No silent
// overflow; the ECS world pass requires matching tile extent/scratch.
bool lit_program_create_tiled(LitProgram *,graphics::RenderError *,uint32_t max_sources,PointTileBudget);
void lit_program_destroy(LitProgram *);
// The caller owns render target/state, mesh, textures, and program.
// view_projection and model are column-major. Non-instanced model is nonsingular affine.
// For instanced lit rendering every uploaded instance must be nonsingular affine;
// caller validates nonsingularity before upload (the CPU instance payload is not retained).
// PBR requires camera_position (world-space eye XYZ). Tint, vertex color,
// team color and lights are linear; emissive is linear radiance. PBR outputs
// linear RGB unless explicitly encoding sRGB for an LDR destination. Direct
// GGX/Smith/Schlick shading, no image-based lighting; roughness has a numeric
// minimum for the finite microfacet lobe. Normal maps need nondegenerate UVs.
// Optional hemisphere/rim/height fog affect the PBR path before output encoding.
// Normal motion is periodic and affects only shading; visual_seconds is caller
// provided monotonic simulation time. Optional hemisphere specular approximates
// reflected environment radiance; no geometric reflections or cubemap IBL.
// PCF depth comparisons apply to either shading mode. Masked alpha is PBR-only,
// uses the same cutout in the shadow pass, and writes depth only for surviving
// fragments. Surviving masked fragments are opaque (alpha=1).
// Blended alpha is a separate PBR-only mode: straight source-over on draw
// buffer zero, depth tested without depth writes. Direct lit_draw restores the
// original blend/depth state; ECS submission sorts blended objects and restores
// once after their contiguous run. Caller supplies a valid depth target/function.
// Cannot combine blended alpha with cutout, layered materials or manual sRGB.
// Standard averaged texture mip alpha does not preserve coverage.
bool pbr_factors_valid(const PbrFactors &);
bool pbr_layer_textures_valid(const Material3D &);
struct LitDrawRange {uint32_t first,count;};
// Nonempty direct point spans require the ordinary linear point program;
// tiled programs use ECS world submission (empty direct spans reset the list).
// Explicit orthographic mode uses parallel view direction and per-fragment
// camera-plane fog origin. Supply a camera VP with constant positive W.
bool lit_draw(const LitProgram &, const Mesh3D &, const Material3D &, const DirectionalLightParams &,
              const DirectionalShadow *, const float view_projection[16], const float model[16],
              float frame_mix, bool instanced, graphics::RenderError *,
              const float camera_position[3] = nullptr, const SkinPalette *palette = nullptr,
              double visual_seconds = 0,const PbrWind *wind=nullptr,const LitDrawRange *range=nullptr,
              bool orthographic=false,PointLightSpan points={});
} // namespace veingine::renderer3d
