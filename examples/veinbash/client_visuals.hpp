#pragma once
#include "veingine/assets/loader.hpp"

namespace veingine::examples::veinbash {
// Immutable authoring data, independent of engine/backend asset handles.
struct VisualMaterialDef {
    char id[128], albedo[256], orm[256], normal[256], emissive_map[256], team_mask[256];
    float metallic, roughness, ao, normal_scale, team_strength, emissive[3];
};
struct VisualBinding { char mesh[256]; uint32_t material; };
struct VisualDepositModel { char resource[128], mesh[256]; };
struct VisualConfig {
    const VisualDepositModel *deposit_models;
    uint32_t deposit_model_count;
    const VisualMaterialDef *materials;
    const VisualBinding *bindings;
    uint32_t material_count, binding_count, terrain_material;
};
assets::AssetLoader visual_config_loader();
const char *visual_find_deposit_model(const VisualConfig &, const char *resource);
bool visual_find_material(const VisualConfig &, const char *mesh, uint32_t *out);
} // namespace veingine::examples::veinbash
