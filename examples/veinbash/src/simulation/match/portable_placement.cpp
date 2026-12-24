#include "simulation/match/portable_placement.hpp"
#include "content/content.hpp"
#include "simulation/world/world_identity.hpp"
#include <stddef.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
constexpr Property fields[]{
    {"key","Placement command",PropertyType::text,offsetof(PortablePlacementRequest,key),sizeof(PortablePlacementRequest::key)},
    {"prefab","Authored building prefab",PropertyType::text,offsetof(PortablePlacementRequest,prefab),sizeof(PortablePlacementRequest::prefab)},
    {"x","World X",PropertyType::f32,offsetof(PortablePlacementRequest,x),0},
    {"z","World Z",PropertyType::f32,offsetof(PortablePlacementRequest,z),0}};
bool valid(const void *p){const auto &r=*static_cast<const PortablePlacementRequest *>(p);return r.key[0]&&r.prefab[0];}
}
const schema::Schema portable_placement_schema{"veinbash.command.placement","Placement intent",fields,nullptr,
    {sizeof(PortablePlacementRequest),alignof(PortablePlacementRequest),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid};
bool match_place_portable(MatchRuntime *m,ecs::EcsEntity owner,const PortablePlacementRequest &r){
    uint32_t player{},definition{};
    if(!m||m->failed||m->restoring||!world_identity_enabled(m->world)||!schema::schema_value_valid(portable_placement_schema,&r)||
       !match_player_index(*m,owner,&player)||!content_find_building(*m->world.content,r.prefab,&definition))return false;
    ImmediateKind kind{};
    if(!strcmp(r.key,immediate_key(IMMEDIATE_FOUND))){
        if(definition!=m->players[player].start->building)return false;
        kind=IMMEDIATE_FOUND;
    }else if(!strcmp(r.key,immediate_key(IMMEDIATE_PLACE_SITE)))kind=IMMEDIATE_PLACE_SITE;
    else return false; // this narrow capability never invokes arbitrary immediate commands
    return match_execute_immediate(m,owner,kind,{{},{},definition,0,r.x,r.z}).accepted;
}
}
