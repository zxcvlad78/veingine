#include "production_input.hpp"
#include <string.h>
namespace veingine::examples::veinbash::remote {
namespace {
template<typename T> const char *choose(const T *defs,uint32_t count,const char *prefab,uint32_t &index,bool cycle){
    if(!defs||!count)return nullptr;
    if(cycle){
        const uint32_t first=index<count?uint32_t((uint64_t(index)+1)%count):0;
        for(uint32_t n=0;n<count;++n){const auto i=uint32_t((uint64_t(first)+n)%count);
            if(!strcmp(defs[i].building,prefab)){index=i;return defs[i].id;}
        }
        index=UINT32_MAX;return nullptr;
    }
    return index<count&&!strcmp(defs[index].building,prefab)?defs[index].id:nullptr;
}
}
ProductionStatus production_input(ProductionInput &input,const EconomyContent &economy,const server::Projection &p,uint64_t building,
                                  ProductionAction action,PortableProductionRequest *out,const char **choice){
    if(input.building!=building){input={};input.building=building;}
    const auto *row=server::projection_find(p,building);
    if(!out||!choice||!row||!row->owned||!row->building||!row->finished)return ProductionStatus::unavailable;
    const auto *prefab=row->render.prefab;
    const char *key{},*id{};
    switch(action){
    case ProductionAction::select_recipe:
    case ProductionAction::start_recipe:
        id=choose(economy.recipes,economy.recipe_count,prefab,input.recipe,action==ProductionAction::select_recipe);
        key=immediate_key(IMMEDIATE_RECIPE);break;
    case ProductionAction::select_recruitment:
    case ProductionAction::start_recruitment:
        id=choose(economy.recruitments,economy.recruitment_count,prefab,input.recruitment,action==ProductionAction::select_recruitment);
        key=immediate_key(IMMEDIATE_RECRUIT);break;
    case ProductionAction::cancel_recruitment:{
        uint32_t first=UINT32_MAX;
        if(!choose(economy.recruitments,economy.recruitment_count,prefab,first,true))return ProductionStatus::unavailable;
        key=immediate_key(IMMEDIATE_CANCEL_RECRUIT);id="";break;
    }}
    if(!id||strlen(id)>=sizeof(out->choice)||!key||strlen(key)>=sizeof(out->key))return ProductionStatus::unavailable;
    *choice=id;
    if(action==ProductionAction::select_recipe||action==ProductionAction::select_recruitment)return ProductionStatus::chosen;
    PortableProductionRequest request{};strcpy(request.key,key);strcpy(request.choice,id);request.building=building;*out=request;
    return ProductionStatus::ready;
}
}
