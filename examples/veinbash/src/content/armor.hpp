#pragma once
#include "content/damage.hpp"
#include <stddef.h>
namespace veingine::examples::veinbash {
// Coverage and attachment are separate immutable author data. First version
// supports permanent anatomical anchors only. Numeric wear is durability units
// per absorbed damage-equivalent unit; no energy/real material simulation claim.
struct ArmorRegionDef {char field[128];double coverage;};
struct ArmorResponseDef {uint32_t type;double attenuation,wear;};
struct ArmorProfileDef {
    char key[128],component[128],slot[128],anchor[128];
    uint32_t layer,region_count,response_count;
    const ArmorRegionDef *regions;const ArmorResponseDef *responses;
};
struct ArmorConfig {const ArmorProfileDef *profiles{};uint32_t count{};size_t budget{};};
bool armor_config_valid(const ArmorConfig &,const DamageCatalog &);
bool armor_profile_find(const ArmorConfig &,const char *,uint32_t *);
void armor_config_read(lua_State *,int,assets::AssetArena *,const DamageCatalog &,ArmorConfig *);
}
