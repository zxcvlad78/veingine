#include "simulation/world/world_save_links.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/content.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <stddef.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
constexpr Property fields[]{
    {"id","Entity",PropertyType::u64,offsetof(WorldSaveLink,id),0},
    {"owner","Owner",PropertyType::u64,offsetof(WorldSaveLink,owner),0},
    {"headquarters","Headquarters",PropertyType::u64,offsetof(WorldSaveLink,headquarters),0},
    {"starting_building","Starting building",PropertyType::text,offsetof(WorldSaveLink,starting_building),sizeof(WorldSaveLink::starting_building)},
    {"headquarters_placed","Headquarters placed",PropertyType::boolean,offsetof(WorldSaveLink,headquarters_placed),0}};
bool valid(const void *p){
    const auto &r=*static_cast<const WorldSaveLink *>(p);
    if(!r.id)return false;
    if(r.owner)return r.owner!=r.id&&!r.headquarters&&!r.starting_building[0]&&!r.headquarters_placed;
    return r.starting_building[0]&&r.headquarters!=r.id&&(!r.headquarters||r.headquarters_placed);
}
const WorldSaveLink *find(const WorldSaveLink *rows,uint32_t count,uint64_t id){
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(rows[mid].id<id)lo=mid+1;else hi=mid;}
    return lo<count&&rows[lo].id==id?rows+lo:nullptr;
}
struct ResolvedLink {ecs::EcsEntity subject{},owner{},headquarters{};uint32_t building{};};
bool resolve(const World &w,const WorldSaveLink *rows,uint32_t count,const WorldSaveLink &r,ResolvedLink *out){
    if(!schema::schema_value_valid(world_save_link_schema,&r))return false;
    const auto subject=world_resolve_identity(w,r.id);
    if(!subject.generation)return false;
    const bool owner=ecs::ecs_has(w.ecs,subject,w.owner),player=ecs::ecs_has(w.ecs,subject,w.player);
    if(owner==player||owner!=bool(r.owner))return false;
    ResolvedLink next{};next.subject=subject;
    if(owner){
        next.owner=world_resolve_identity(w,r.owner);
        const auto *target=find(rows,count,r.owner);
        if(!next.owner.generation||!target||target->owner||!ecs::ecs_has(w.ecs,next.owner,w.player))return false;
    }else{
        if(!content_find_building(*w.content,r.starting_building,&next.building))return false;
        if(r.headquarters){
            next.headquarters=world_resolve_identity(w,r.headquarters);
            const auto *hq=find(rows,count,r.headquarters);BuildingView building{};
            // Candidate owner payload can still be unresolved at validation.
            // Compare the entire requested portable graph, not stale native links.
            if(!next.headquarters.generation||!hq||hq->owner!=r.id||
               !world_building_view(w,next.headquarters,&building)||building.definition!=next.building||
               !building.finished)return false;
        }
    }
    *out=next;return true;
}
bool covers(const World &w,const WorldSaveLink *rows,uint32_t count){
    uint32_t visited=0;const ecs::EcsComponent types[]{w.owner,w.player};
    for(const auto type:types){
        ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus status{};
        if(ecs::ecs_query_begin(w.ecs,{&type,1},{},&q)!=ecs::ECS_OK)return false;
        while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
            if(b.count>count-visited)return false;
            for(uint32_t i=0;i<b.count;++i){
                const auto e=b.entities[i];const auto id=world_identity(w,e);
                const auto *row=id?find(rows,count,id):nullptr;
                if(!row||bool(row->owner)!=(type==w.owner))return false;
            }
            visited+=b.count;
        }
        if(status!=ecs::ECS_END)return false;
    }
    return visited==count;
}
bool validate(const World &w,const WorldSaveLink *rows,uint32_t count){
    if(!w.content||!world_identity_enabled(w)||(count&&!rows)||count>w.max_entities)return false;
    for(uint32_t i=0;i<count;++i)if(!rows[i].id||(i&&rows[i-1].id>=rows[i].id))return false;
    for(uint32_t i=0;i<count;++i){ResolvedLink link{};if(!resolve(w,rows,count,rows[i],&link))return false;}
    return covers(w,rows,count);
}
}
const schema::Schema world_save_link_schema{"veinbash.save.world_link","World link",fields,nullptr,
    {sizeof(WorldSaveLink),alignof(WorldSaveLink),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid,1};
bool world_save_links_collect(const World &w,WorldSaveLink *rows,uint32_t capacity,uint32_t *count){
    if(count)*count=0;
    if(!count||!w.content||!world_identity_enabled(w)||(capacity&&!rows))return false;
    uint32_t n=0;const ecs::EcsComponent types[]{w.owner,w.player};
    for(const auto type:types){
        ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus status{};
        if(ecs::ecs_query_begin(w.ecs,{&type,1},{},&q)!=ecs::ECS_OK)return false;
        while((status=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
            if(b.count>capacity-n)return false;
            for(uint32_t i=0;i<b.count;++i){
                auto &r=rows[n++];r={};const auto e=b.entities[i];
                r.id=world_identity(w,e);if(!r.id)return false;
                if(type==w.owner){
                    r.owner=world_identity(w,world_owner(w,e));if(!r.owner)return false;
                }else{
                    const auto *p=static_cast<const Player *>(ecs::ecs_get_const(w.ecs,e,w.player));
                    if(!p||p->starting_building>=w.content->building_count)return false;
                    const char *key=w.content->buildings[p->starting_building]->id;
                    if(!key||strlen(key)>=sizeof(r.starting_building))return false;
                    strcpy(r.starting_building,key);r.headquarters_placed=p->headquarters_placed;
                    if(p->headquarters.generation){r.headquarters=world_identity(w,p->headquarters);if(!r.headquarters)return false;}
                }
            }
        }
        if(status!=ecs::ECS_END)return false;
    }
    algorithm::heap_sort(rows,n,[](const auto &a,const auto &b){return a.id<b.id;});
    if(!validate(w,rows,n))return false;
    *count=n;return true;
}
bool world_save_links_restore(World &w,const WorldSaveLink *rows,uint32_t count){
    if(w.placement_batch_active||!validate(w,rows,count))return false;
    // Preflight mutable access too: every destination already has its exact
    // component. Owner-thread execution cannot structurally alter this world
    // between validation and writes; no callbacks or allocations are invoked.
    for(uint32_t i=0;i<count;++i){
        const auto &r=rows[i];const auto e=world_resolve_identity(w,r.id);
        if(!ecs::ecs_get(w.ecs,e,r.owner?w.owner:w.player))return false;
    }
    for(uint32_t i=0;i<count;++i){
        ResolvedLink link{};const auto &r=rows[i];
        if(!resolve(w,rows,count,r,&link))return false;
        if(r.owner)*static_cast<Owner *>(ecs::ecs_get(w.ecs,link.subject,w.owner))={link.owner};
        else *static_cast<Player *>(ecs::ecs_get(w.ecs,link.subject,w.player))={link.building,link.headquarters,r.headquarters_placed};
    }
    return true;
}
} // namespace veingine::examples::veinbash
