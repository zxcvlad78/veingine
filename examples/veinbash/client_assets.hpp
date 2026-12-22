#pragma once
#include "client_config.hpp"
#include "content.hpp"
#include "veingine/assets/server.hpp"
#include "veingine/graphics/asset.hpp"
#include "veingine/renderer3d/asset.hpp"

namespace veingine::examples::veinbash {
struct ClientAssets {
    assets::AssetServer *server{};
    assets::AssetTypeId content_type{}, config_type{}, mesh_type{}, texture_type{}, raw_type{};
    assets::AssetHandle content{}, config{}, terrain{}, ruin{}, minimap{}, font{};
    assets::AssetHandle *actors{}, *buildings{};
    uint32_t actor_count{}, building_count{};
    ContentLimits limits{4096, 16 * 1024 * 1024, 16 * 1024 * 1024, 1024 * 1024, 2000000};
    renderer3d::MeshAssetSettings mesh_settings{graphics::BufferUsage::immutable};
    graphics::TextureAssetSettings texture_settings{graphics::TextureFormat::rgba8,
                                                    graphics::TextureFilter::linear};
};
// Call with current GL context. Preloads all resources before caller borrows
// Content and config; server remains read-only throughout the World lifetime.
bool client_assets_create(ClientAssets *, const char *root, const char *scenario, const char *view_config);
void client_assets_destroy(ClientAssets *);
const Content *client_content(const ClientAssets &);
const ClientConfig *client_config(const ClientAssets &);
} // namespace veingine::examples::veinbash
