#include "simulation/match/portable_production.hpp"
#include "simulation/world/world_identity.hpp"
#include <stddef.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
constexpr Property fields[]{
    {"key","Production command",PropertyType::text,offsetof(PortableProductionRequest,key),sizeof(PortableProductionRequest::key)},
    {"building","Stable building identity",PropertyType::u64,offsetof(PortableProductionRequest,building),0},
    {"choice","Authored production choice",PropertyType::text,offsetof(PortableProductionRequest,choice),sizeof(PortableProductionRequest::choice)}};
bool valid(const void *p){const auto &r=*static_cast<const PortableProductionRequest *>(p);return r.key[0]&&r.building;}
}
const schema::Schema portable_production_schema{"veinbash.command.production","Production intent",fields,nullptr,
    {sizeof(PortableProductionRequest),alignof(PortableProductionRequest),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid};
bool match_production_portable(MatchRuntime *m,ecs::EcsEntity owner,const PortableProductionRequest &r){
    uint32_t player{},index{};
    if(!m||m->failed||m->restoring||!world_identity_enabled(m->world)||!schema::schema_value_valid(portable_production_schema,&r)||
       !match_player_index(*m,owner,&player))return false;
    const auto building=world_resolve_identity(m->world,r.building);
    if(!building.generation||world_owner(m->world,building)!=owner)return false;
    ImmediateKind kind{};
    if(!strcmp(r.key,immediate_key(IMMEDIATE_RECIPE))){
        kind=IMMEDIATE_RECIPE;if(!economy_recipe_index(m->economy,r.choice,&index))return false;
    }else if(!strcmp(r.key,immediate_key(IMMEDIATE_RECRUIT))){
        kind=IMMEDIATE_RECRUIT;if(!economy_recruitment_index(m->economy,r.choice,&index))return false;
    }else if(!strcmp(r.key,immediate_key(IMMEDIATE_CANCEL_RECRUIT))){
        kind=IMMEDIATE_CANCEL_RECRUIT;if(r.choice[0])return false;
    }else return false;
    return match_execute_immediate(m,owner,kind,{building,{},index}).accepted;
}
}
