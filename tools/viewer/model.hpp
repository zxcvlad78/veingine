#pragma once
#include "veingine/assets/pack.hpp"

namespace veingine::tools::viewer {
// Derived filtered indices; immutable TOC owns all keys. No copies of path strings.
struct Browser {
    const assets::AssetPack *pack{};
    uint32_t *matches{};
    uint32_t count{},selected=UINT32_MAX;
};
bool browser_create(Browser *,const assets::AssetPack *);
void browser_destroy(Browser *);
void browser_filter(Browser &,const char *query);
const assets::PackEntry *browser_item(const Browser &,uint32_t item);
const assets::PackEntry *browser_selected(const Browser &);
bool browser_select(Browser &,uint32_t item);
}
