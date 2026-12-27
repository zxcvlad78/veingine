#pragma once
#include "veingine/assets/server.hpp"
#include "veingine/assets/pack.hpp"
#include "veingine/graphics/asset.hpp"

namespace veingine::tools::viewer {
enum PreviewState { PREVIEW_EMPTY, PREVIEW_METADATA, PREVIEW_LOADING, PREVIEW_READY, PREVIEW_FAILED };
struct PreviewImage {uint32_t texture;int width,height;bool flip_y{};char detail[96]{};float uv[4]{0,0,1,1};};
enum class PreviewResult : uint8_t { ready,waiting,failed };
using PreviewView=PreviewResult (*)(void *,assets::AssetHandle,const void *,PreviewImage *,assets::AssetError *);
struct PreviewType {
    const char *suffix;
    const char *label;
    assets::AssetTypeId asset_type;
    PreviewView image;
    void *context{};
    void (*reset)(void *){};
    bool (*orbit)(void *,float,float,float){};
    bool rig_controls{}; // typed preview capability, never inferred from asset name
    bool atlas_controls{};
};
struct Preview {
    assets::AssetServer *server{};
    const PreviewType *types{};
    uint32_t type_count{};
    const PreviewType *type{};
    assets::AssetHandle handle{};
    PreviewState state=PREVIEW_EMPTY;
    PreviewImage image{};
    assets::AssetError error{};
    bool redraw{};
};
// Caller owns type descriptors and immutable loader settings through server lifetime.
bool preview_register_texture(assets::AssetServer *,graphics::TextureAssetSettings *,PreviewType *);
void preview_clear(Preview &);
void preview_select(Preview &,const assets::PackEntry *);
bool preview_poll(Preview &);
bool preview_orbit(Preview &,float dx,float dy,float wheel);
}
