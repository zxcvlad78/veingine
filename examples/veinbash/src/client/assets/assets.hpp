#pragma once
#include "content/client_config.hpp"
#include "content/session_catalog.hpp"
#include "content/session_schema.hpp"
#include "content/match_config.hpp"
#include "content/client_visuals.hpp"
#include "content/economy_content.hpp"
#include "content/content.hpp"
#include "simulation/environment.hpp"
#include "simulation/anatomy.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/renderer3d/asset.hpp"
#include "veingine/renderer3d/skin.hpp"
#include "veingine/renderer3d/lod.hpp"
#include "veingine/animation/asset.hpp"
#include "client/assets/console_assets.hpp"

namespace veingine::examples::veinbash {
struct CargoMeshAsset {uint32_t resource;assets::AssetHandle mesh,material;float corpse_ground_offset{};};
// An empty mesh is a validated section-only logical inventory binding.
struct WearableFitAsset {uint32_t resource;assets::AssetHandle mesh,material;};
struct WearableMeshAsset {uint32_t slot,resource;assets::AssetHandle mesh,material;uint32_t work_clip{UINT32_MAX};float work_contact{},work_clip_seconds{};
    uint32_t fit_slot{UINT32_MAX};WearableFitAsset *fits{};uint32_t fit_count{};};
struct GroundPickupAsset {uint32_t slot,tool,resource,clip,contact_frame;double contact,seconds;};
struct RegionSectionAsset {
    AnatomyRegionRef region{};
    assets::AssetHandle present,present_material,missing,missing_material;
    uint32_t slot{UINT32_MAX},resource{UINT32_MAX},cover_slot{UINT32_MAX},cover_resource{UINT32_MAX};
};
struct CosmeticChoiceAsset {assets::AssetHandle mesh,material;};
struct CosmeticGroupAsset {uint32_t hidden_by_slot,choice_count;CosmeticChoiceAsset *choices;};
struct ActorSkinAsset {
    assets::AssetHandle rig,palette;
    assets::SkeletonLayoutId skeleton{};
    renderer3d::Bounds3D bounds,cargo_bounds;
    uint32_t idle_clip,move_clip,construct_clip,handle_clip,attack_clip,cargo_count;
    uint32_t corpse_clip{UINT32_MAX};float corpse_time{},corpse_roll{},corpse_offset{};
    float move_speed,transition_seconds,forward_yaw,turn_speed,attack_clip_seconds,move_clip_seconds,handle_clip_seconds,pickup_contact,drop_contact;
    float *footfall_phases;
    uint32_t footfall_count;
    CargoMeshAsset *cargo;
    WearableMeshAsset *wearables;uint32_t wearable_count,wearable_core_slot_count;
    GroundPickupAsset *ground_pickups{};uint32_t ground_pickup_count{};
    RegionSectionAsset *sections;uint32_t section_count;
    CosmeticGroupAsset *cosmetics;uint32_t cosmetic_count;uint64_t cosmetic_combinations;
};
struct GroundModelAsset {uint32_t resource;assets::AssetHandle mesh,material;};
struct ClientAssets {
    assets::AssetServer *server{};
    ConsoleAssets console;
    SessionSchemas schemas;
    assets::AssetTypeId catalog_type{};assets::AssetHandle catalog{};
    assets::AssetTypeId content_type{}, config_type{}, mesh_type{}, texture_type{}, raw_type{}, economy_type{}, visual_type{}, srgb_type{}, material_type{}, array_linear_type{}, array_srgb_type{},rig_type{},skin_palette_type{}, hud_texture_type{},environment_type{},match_type{};
    assets::AssetHandle content{}, config{}, terrain{}, minimap{}, font{}, economy{}, visuals{}, terrain_material{}, water_mesh{}, water_material{}, hud_atlas{},menu_background{},environment{},match{};
    assets::AssetHandle cursors[CURSOR_COUNT]{};
    uint32_t *top_resources{};uint32_t top_resource_count{}; // resolved author pins, retained order
    assets::AssetHandle *actors{}, *buildings{}, *actor_materials{}, *building_materials{}, *materials{};
    assets::AssetHandle *deposit_meshes{}, *deposit_materials{}, *scenery_meshes{}, *scenery_materials{}, *binding_meshes{};
    assets::AssetHandle *bridge_meshes{}, *bridge_materials{},*site_meshes{},*site_materials{};
    uint32_t bridge_count{};
    GroundModelAsset *ground_models{};uint32_t ground_model_count{};
    ActorSkinAsset *skins{};
    renderer3d::MeshLodSet *lod_sets{};
    uint32_t lod_count{};
    size_t *lod_offsets{};
    uint64_t *lod_triangles{};
    size_t lod_triangle_capacity{};
    renderer3d::PreparedLodSets prepared_lods{};
    uint32_t actor_count{}, building_count{}, material_count{}, deposit_count{}, scenery_count{}, binding_count{};
    ContentLimits limits{4096, 16 * 1024 * 1024, 16 * 1024 * 1024, 1024 * 1024, 8000000};
    renderer3d::MeshAssetSettings mesh_settings{graphics::BufferUsage::immutable};
    graphics::TextureAssetSettings texture_settings{graphics::TextureFormat::rgba8,
                                                    graphics::TextureFilter::trilinear};
    graphics::TextureAssetSettings hud_settings{graphics::TextureFormat::rgba8,graphics::TextureFilter::linear};
    graphics::TextureAssetSettings srgb_settings{graphics::TextureFormat::srgb8_alpha8, graphics::TextureFilter::trilinear,0,true};
};
// Bootstrap the single registry and read the authored window configuration
// before creating a window. Preload GPU assets with its context current.
// The registry remains read-only throughout the World lifetime.
bool client_assets_open(ClientAssets *,const char *root,const char *view_config,const char *pack=nullptr);
bool client_assets_preload_ui(ClientAssets *);
// Menu backdrop is a short-lived texture lease on the existing UI loader.
bool client_assets_load_menu_background(ClientAssets &);
bool client_assets_release_menu_background(ClientAssets &);
bool client_assets_select_match(ClientAssets *,const char *match_config);
// Exact root source leases used by typed authority decoders. No reread of
// the source between fingerprint and decode. Caller releases all leases.
bool client_authority_sources(ClientAssets &,const SessionPaths &,uint64_t selection,assets::AssetHandle (&)[SESSION_ROLE_COUNT],uint64_t *fingerprint,const char *const *schema_keys=nullptr,uint32_t schema_count=0);
void client_authority_release(ClientAssets &,assets::AssetHandle (&)[SESSION_ROLE_COUNT]);
bool client_assets_preload(ClientAssets *, const char *scenario,const char *match_config,const char *economy_config,
                           const char *visual_config, const char *environment_config,
                           const assets::AssetHandle *authority=nullptr);
void client_assets_destroy(ClientAssets *);
const Content *client_content(const ClientAssets &);
const ClientConfig *client_config(const ClientAssets &);
const MatchConfig *client_match_config(const ClientAssets &);
const EconomyContent *client_economy(const ClientAssets &);
const VisualConfig *client_visuals(const ClientAssets &);
bool client_assets_load_catalog(ClientAssets &,const char *path);
const SessionCatalog *client_session_catalog(const ClientAssets &);
// Binds visual section references to the exact local authoritative world.
bool client_bind_regions(ClientAssets &,const World &);
bool client_prepare_lods(ClientAssets &);
bool client_mesh_lod(const ClientAssets &,assets::AssetHandle mesh,uint32_t *set);
inline const GroundModelAsset *client_ground_model(const ClientAssets &a,uint32_t resource){
    if(a.ground_model_count&&!a.ground_models)return nullptr;
    uint32_t lo=0,hi=a.ground_model_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(a.ground_models[mid].resource<resource)lo=mid+1;else hi=mid;}
    return lo<a.ground_model_count&&a.ground_models[lo].resource==resource?a.ground_models+lo:nullptr;
}
bool client_bound_mesh(const ClientAssets &,const char *name,assets::AssetHandle *mesh,assets::AssetHandle *material);
} // namespace veingine::examples::veinbash
