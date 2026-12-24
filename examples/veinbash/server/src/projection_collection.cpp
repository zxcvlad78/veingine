#include "projection_collection.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/ecs/query.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::server::detail {
namespace {
constexpr uint32_t deposit_owner=UINT32_MAX, no_cell=UINT32_MAX;
using Visitor=bool (*)(void *,ecs::EcsEntity,uint32_t owner,uint32_t cell);
bool candidates(const MatchRuntime &m,Visitor visit,void *context){
    const auto &w=m.world;
    auto collect=[&](ecs::EcsComponent required,ecs::EcsTypes excluded,bool buildings){
        ecs::EcsQuery query{};ecs::EcsBatch batch{};
        if(ecs::ecs_query_begin(w.ecs,{&required,1},excluded,&query)!=ecs::ECS_OK)return false;
        ecs::EcsStatus status{};
        while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
            for(uint32_t i=0;i<batch.count;++i){
                const auto entity=batch.entities[i];ActorView actor{};BuildingView building{};uint32_t owner{};
                if(!(buildings?world_building_view(w,entity,&building)!=nullptr:world_actor_view(w,entity,&actor)!=nullptr)||
                   !world_alive(w,entity))continue;
                if(!match_player_index(m,buildings?building.owner:actor.owner,&owner))continue;
                const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,entity,w.scene.local));
                if(!pose)return false;
                uint32_t cell{};
                // An invalid centre is never visible to another player. The
                // owning player's encoder will reject its invalid pose as before.
                if(!map_world_to_cell(w.map,pose->translation.x,pose->translation.z,&cell))cell=no_cell;
                if(!visit(context,entity,owner,cell))return false;
            }
        }
        return status==ecs::ECS_END;
    };
    if(!collect(w.motion,{},false)||!collect(w.construction_state,{&w.motion,1},true))return false;
    for(uint32_t i=0;i<m.economy.deposit_count;++i){
        LogisticsAccess access{};uint32_t cell{};
        if(!logistics_deposit_access(m.logistics,i,&access)||!map_world_to_cell(w.map,access.x,access.z,&cell)||
           !visit(context,logistics_deposit_entity(m.logistics,i),deposit_owner,cell))return false;
    }
    return true;
}
struct Select {const MatchRuntime *match;uint32_t player;const uint8_t *fog;uint32_t cells;ProjectionRows *out;};
bool append(Select &s,ecs::EcsEntity entity,uint32_t owner){
    auto &out=*s.out;
    const auto id=world_identity(s.match->world,entity);
    if(!id)return false;
    if(owner==deposit_owner){if(out.deposit_count==projection_deposit_limit)return false;out.deposits[out.deposit_count++]={id,entity};}
    else {
        if(out.own+out.foreign==out.entity_limit)return false;
        if(owner==s.player)out.entities[out.own++]={id,entity};
        else out.entities[out.entity_limit-1-out.foreign++]={id,entity};
    }
    return true;
}
bool select_candidate(void *context,ecs::EcsEntity entity,uint32_t owner,uint32_t cell){
    auto &s=*static_cast<Select *>(context);
    return (owner!=s.player&&(cell>=s.cells||s.fog[cell]!=FOG_VISIBLE))||append(s,entity,owner);
}
bool selection(const MatchRuntime &m,uint32_t player,ProjectionRows *out,Select *s){
    if(!out||!out->entities||!out->entity_limit||!out->deposits||player>=m.player_count||!fog_revision(m.fog,player))return false;
    const auto *fog=fog_cells(m.fog,player);const uint32_t cells=map_cell_count(m.world.map);
    if(!fog||!cells)return false;
    out->own=out->foreign=out->deposit_count=0;*s={&m,player,fog,cells,out};return true;
}
}
// Lists contain one-based row indices; zero is empty. Handles are borrowed
// from native ECS for one immutable transport epoch, never serialized.
struct Row {ecs::EcsEntity entity;uint32_t owner,next_owner,next_cell;};
struct ProjectionIndex {
    const MatchRuntime *match;const ecs::EcsWorld *world;const TerrainMap *map;const Fog *fog;
    uint64_t tick,terrain_revision,builds;
    Row *rows;uint32_t *owner_heads,*cell_heads,*occupied;
    uint32_t count,capacity,occupied_count,occupied_capacity,cells,players,limit;
    bool valid;
};
namespace {
void release(ProjectionIndex &i){
    free(i.rows);free(i.owner_heads);free(i.cell_heads);free(i.occupied);
    const auto builds=i.builds;i={};i.builds=builds;
}
bool shape(ProjectionIndex &i,const MatchRuntime &m){
    const auto cells=map_cell_count(m.world.map),players=m.player_count;
    const uint64_t limit=uint64_t(m.world.max_entities)+m.economy.deposit_count;
    if(!cells||!players||!limit||limit>=UINT32_MAX||limit>SIZE_MAX/sizeof(Row)||size_t(cells)>SIZE_MAX/sizeof(uint32_t)||size_t(players)>SIZE_MAX/sizeof(uint32_t))return false;
    if(i.match==&m&&i.world==m.world.ecs&&i.map==m.world.map&&i.fog==m.fog&&i.cells==cells&&i.players==players&&i.limit==limit&&i.cell_heads&&i.owner_heads)return true;
    release(i);
    i.owner_heads=static_cast<uint32_t *>(calloc(players,sizeof(uint32_t)));
    i.cell_heads=static_cast<uint32_t *>(calloc(cells,sizeof(uint32_t)));
    if(!i.owner_heads||!i.cell_heads){release(i);return false;}
    i.match=&m;i.world=m.world.ecs;i.map=m.world.map;i.fog=m.fog;i.cells=cells;i.players=players;i.limit=uint32_t(limit);return true;
}
bool reserve(ProjectionIndex &i,uint32_t required){
    if(required>i.limit)return false;
    if(required>i.capacity){
        uint32_t capacity=i.capacity?i.capacity:(i.limit<projection_limit?i.limit:projection_limit);
        while(capacity<required)capacity=capacity>i.limit/2?i.limit:capacity*2;
        auto *rows=static_cast<Row *>(realloc(i.rows,size_t(capacity)*sizeof(Row)));
        if(!rows)return false;
        i.rows=rows;i.capacity=capacity;
    }
    const uint32_t occupied_capacity=i.capacity<i.cells?i.capacity:i.cells;
    if(occupied_capacity>i.occupied_capacity){
        auto *occupied=static_cast<uint32_t *>(realloc(i.occupied,size_t(occupied_capacity)*sizeof(uint32_t)));
        if(!occupied)return false;
        i.occupied=occupied;i.occupied_capacity=occupied_capacity;
    }
    return true;
}
bool index_candidate(void *context,ecs::EcsEntity entity,uint32_t owner,uint32_t cell){
    auto &i=*static_cast<ProjectionIndex *>(context);
    if((owner!=deposit_owner&&owner>=i.players)||(cell!=no_cell&&cell>=i.cells)||!reserve(i,i.count+1))return false;
    auto &row=i.rows[i.count++];row={entity,owner,0,0};
    if(owner!=deposit_owner){row.next_owner=i.owner_heads[owner];i.owner_heads[owner]=i.count;}
    if(cell!=no_cell){
        row.next_cell=i.cell_heads[cell];
        if(!row.next_cell){if(i.occupied_count==i.occupied_capacity)return false;i.occupied[i.occupied_count++]=cell;}
        i.cell_heads[cell]=i.count;
    }
    return true;
}
bool prepare(ProjectionIndex &i,const MatchRuntime &m){
    if(!shape(i,m))return false;
    const auto revision=map_revision(m.world.map);
    if(i.valid&&i.tick==m.tick&&i.terrain_revision==revision)return true;
    i.valid=false;i.count=i.occupied_count=0;
    memset(i.owner_heads,0,size_t(i.players)*sizeof(uint32_t));memset(i.cell_heads,0,size_t(i.cells)*sizeof(uint32_t));
    if(!candidates(m,index_candidate,&i))return false;
    i.tick=m.tick;i.terrain_revision=revision;i.valid=true;++i.builds;return true;
}
}
bool projection_collect(const MatchRuntime &m,uint32_t player,ProjectionRows *out){Select s{};return selection(m,player,out,&s)&&candidates(m,select_candidate,&s);}
ProjectionIndex *projection_index_create(){return static_cast<ProjectionIndex *>(calloc(1,sizeof(ProjectionIndex)));}
void projection_index_destroy(ProjectionIndex *i){if(i){release(*i);free(i);}}
void projection_index_invalidate(ProjectionIndex *i){if(i)i->valid=false;}
bool projection_collect_batch(ProjectionIndex *i,const MatchRuntime &m,uint32_t player,ProjectionRows *out){
    Select s{};if(!i||!selection(m,player,out,&s)||!prepare(*i,m))return false;
    for(uint32_t at=i->owner_heads[player];at;){const auto &row=i->rows[at-1];if(!append(s,row.entity,row.owner))return false;at=row.next_owner;}
    for(uint32_t j=0;j<i->occupied_count;++j){const auto cell=i->occupied[j];if(s.fog[cell]!=FOG_VISIBLE)continue;
        for(uint32_t at=i->cell_heads[cell];at;){const auto &row=i->rows[at-1];if(row.owner!=player&&!append(s,row.entity,row.owner))return false;at=row.next_cell;}}
    return true;
}
ProjectionIndexStats projection_index_stats(const ProjectionIndex *i){
    if(!i)return {};
    return {sizeof(ProjectionIndex)+size_t(i->capacity)*sizeof(Row)+size_t(i->occupied_capacity)*sizeof(uint32_t)+
        (size_t(i->players)+i->cells)*sizeof(uint32_t),i->builds,i->valid?i->count:0,i->valid?i->occupied_count:0};
}
}
