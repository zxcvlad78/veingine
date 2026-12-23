#pragma once
#include <stdint.h>
#include <string.h>
namespace veingine::examples::veinbash {
struct MatchAppearanceChoice {char group[128],choice[128];};
struct AppearanceOption {char id[128];};
struct AppearanceGroup {char id[128];const AppearanceOption *choices;uint32_t count;};
struct AppearanceLayout {char race[128];const AppearanceGroup *groups;uint32_t count;uint64_t combinations;};
inline const AppearanceLayout *appearance_layout_find(const AppearanceLayout *layouts,uint32_t count,const char *race){
    if(!race||!layouts)return nullptr;
    for(uint32_t i=0;i<count;++i)if(!strcmp(layouts[i].race,race))return layouts+i;
    return nullptr;
}
}
