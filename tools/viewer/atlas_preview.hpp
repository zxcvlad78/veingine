#pragma once
#include "preview.hpp"
#include "veingine/animation/atlas_player.hpp"
namespace veingine::tools::viewer {
// One tool subject; Preview retains the clip, this adapter owns texture leases.
// The active/pending keys borrow the immutable mounted TOC.
struct AtlasPreview {
    assets::AssetServer *server{};
    assets::AssetTypeId atlas_type{},texture_type{};
    const char *texture_suffix{};
    animation::AtlasPlayer player{};
    assets::AssetHandle texture{},pending{};
    const char *texture_key{},*pending_key{};
    uint64_t texture_revision{};
    char message[128]{};
};
bool atlas_preview_register(AtlasPreview *,assets::AssetServer *,const PreviewType &texture,PreviewType *);
bool atlas_preview_attach(AtlasPreview &,Preview &,const char *key);
const animation::AtlasData *atlas_preview_data(const AtlasPreview &);
double atlas_preview_duration(const AtlasPreview &);
void atlas_preview_step(AtlasPreview &,Preview &,int direction);
void atlas_preview_seek(AtlasPreview &,Preview &,double fraction);
void atlas_preview_tick(AtlasPreview &,Preview &,double dt,bool visible);
} // namespace veingine::tools::viewer
