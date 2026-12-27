#pragma once
#include "veingine/assets/loader.hpp"
#include "presentation/surface/water.hpp"
#include "content/shore_control.hpp"

namespace veingine::examples::veinbash {
// Immutable authoring data, independent of engine/backend asset handles.
struct VisualLayerRule {
    float height_min,height_max,height_width,slope_min,slope_max,slope_width,uv_scale,weight;
};
struct VisualLayerBlend {
    bool enabled,world_uv;
    uint32_t fallback_layer;
    bool path_control; uint32_t path_layer;
    ShoreControl shore;
    float control_density,path_fade,control_strength,path_edge_variation,path_noise_frequency;
    float relief_width,relief_strength,noise_frequency,noise_strength,macro_frequency,macro_strength;
    float patch_metres,patch_overlap;uint32_t patch_mask,patch_seed;
    char albedo[256],orm[256],normal[256];
    VisualLayerRule rules[4]; // renderer layer contract; order corresponds to authored arrays
};
struct VisualMaterialDef {
    VisualLayerBlend layered;
    char id[128], albedo[256], orm[256], normal[256], emissive_map[256], team_mask[256];
    float metallic, roughness, ao, normal_scale, team_strength, emissive[3],alpha_cutoff;
    bool double_sided,alpha_blend;
    float normal_scale_a,normal_scale_b,normal_rate_a[2],normal_rate_b[2],normal_mix,environment_specular;
    float bend_amplitude,bend_base,bend_height,bend_frequency,bend_rate,bend_direction[2];
};
struct VisualLodLevel { char mesh[256]; float min_pixels; };
struct VisualBinding { char mesh[256]; uint32_t material, lod_count; const VisualLodLevel *lods; float lod_hysteresis{}; };
struct VisualResourceModel { char resource[128], mesh[256]; };
struct VisualScenery {char mesh[256];float x,z,scale,yaw;};
struct VisualCargoDef {char resource[128],mesh[256];float corpse_ground_offset{};};
// Omit mesh only when the complete item geometry is authored as sections.
struct VisualWearableFitDef {char resource[128],mesh[256];};
// A core wearable may select authored fitted geometry from another actual
// equipment slot. Its identity, mass and native equipment remain independent.
struct VisualWearableDef {char slot[128],resource[128],mesh[256];uint32_t work_clip{UINT32_MAX};float work_contact{};
    char fit_slot[128]{};const VisualWearableFitDef *fits{};uint32_t fit_count{};};
struct VisualGroundPickupDef {char slot[128],tool[128],resource[128];uint32_t clip,contact_frame;};
// A section is original geometry partitioned from its body/wardrobe core.
// Missing geometry is optional; cover is an explicitly bound replacement.
struct VisualRegionSectionDef {
    char component[128],field[128],present[256],missing[256];
    char slot[128],resource[128],cover_slot[128],cover_resource[128];
};
struct AppearanceLayout;
struct VisualCosmeticChoiceDef {char id[128],mesh[256];};
struct VisualCosmeticDef {char id[128],hidden_by_slot[128];const VisualCosmeticChoiceDef *choices;uint32_t choice_count;};
struct VisualActorRig {
    char id[128],mesh[256],rig[256];
    uint32_t idle_clip,move_clip,construct_clip,handle_clip,attack_clip,cargo_count;
    uint32_t corpse_clip{UINT32_MAX};float corpse_time{},corpse_roll{},corpse_offset{};
    float move_speed,transition_seconds,forward_yaw,turn_speed,pickup_contact,drop_contact;
    const float *footfall_phases;
    uint32_t footfall_count;
    float bounds_min[3],bounds_max[3],cargo_bounds_min[3],cargo_bounds_max[3];
    const VisualCargoDef *cargo;
    const VisualWearableDef *wearables;uint32_t wearable_count;
    const VisualGroundPickupDef *ground_pickups{};uint32_t ground_pickup_count{};
    const VisualRegionSectionDef *sections;uint32_t section_count;
    const VisualCosmeticDef *cosmetics;uint32_t cosmetic_count;
    uint64_t cosmetic_combinations;
};
struct VisualProfileRef {char prefab[128];uint32_t profile;};
struct VisualWater { WaterSurfaceStyle style; float minimap[3]; uint32_t material; bool enabled; };
struct VisualConstructionSite {char building[128],mesh[256];};
struct VisualBridge { char mesh[256]; float span, lane; };
struct VisualStainStyle {char fluid[128],surface[128];uint32_t material;float dry[3],wet[3],dry_roughness,wet_roughness;};
// Separate visual-only budgets; no authoritative stain allocation or rule.
struct VisualStains {const VisualStainStyle *styles{};uint32_t count{},visible_limit{},dirty_limit{},wet_steps{};size_t bytes{};};
struct VisualConfig {
    VisualWater water;
    const VisualConstructionSite *sites;
    uint32_t site_count;
    const VisualBridge *bridges;
    uint32_t bridge_count;
    const VisualActorRig *actor_rigs;
    uint32_t actor_rig_count;
    const VisualProfileRef *actor_profile_refs;
    uint32_t actor_profile_ref_count;
    const VisualScenery *scenery;
    uint32_t scenery_count;
    const VisualResourceModel *deposit_models;
    uint32_t deposit_model_count;
    const VisualResourceModel *ground_models{};uint32_t ground_model_count{};
    const VisualMaterialDef *materials;
    const VisualBinding *bindings;
    uint32_t material_count, binding_count, terrain_material;
    VisualStains stains{};
};
assets::AssetLoader visual_config_loader();
const VisualActorRig *visual_find_profile(const VisualConfig &,const char *profile);
// Resolve the explicit client-only prefab reference, never a mesh path.
const VisualActorRig *visual_find_actor_rig(const VisualConfig &,const char *prefab);
// Named authored choices must cover all groups; no explicit list uses random seeded appearance.
bool visual_appearance_matches(const VisualActorRig &,const AppearanceLayout *);
const char *visual_find_deposit_model(const VisualConfig &, const char *resource);
bool visual_find_binding(const VisualConfig &, const char *mesh,uint32_t *out);
bool visual_find_material(const VisualConfig &, const char *mesh, uint32_t *out);
} // namespace veingine::examples::veinbash
