#include "simulation/match/match_world_checkpoint.hpp"
#include "simulation/anatomy.hpp"
#include "simulation/actors/mobility.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/economy/logistics_checkpoint.hpp"
#include "simulation/economy/construction_checkpoint.hpp"
#include "simulation/economy/recruitment_checkpoint.hpp"
#include "simulation/combat_checkpoint.hpp"
#include "simulation/order_checkpoint.hpp"
#include "veingine/scene/schema.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include "content/content.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
bool match_world_physical_authoring(const World &w,ecs::EcsEntity e){
    const auto *p=world_prefab(w,e);if(!p||ecs::ecs_has(w.ecs,e,w.map_object))return true;
    const auto *cap=world_inventory_capacity(w,e),*expected= prefab_inventory_capacity(*p);
    const auto *lift=world_body_lift(w,e),*expected_lift=prefab_body_lift(*p);
    const auto *mass=static_cast<const ItemMass *>(ecs::ecs_get_const(w.ecs,e,w.item_mass)),*expected_mass=prefab_item_mass(*p);
    const auto *durability=static_cast<const Durability *>(ecs::ecs_get_const(w.ecs,e,w.durability)),*expected_durability=prefab_durability(*p);
    if(w.content->storage_grid_profile){
        const auto *grid=static_cast<const StorageGrid *>(ecs::ecs_get_const(w.ecs,e,w.storage_grid)),*auth_grid=prefab_storage_grid(*p);
        const auto *binding=ecsdb::database_find(w.prefab_database,storage_footprint_schema.key);
        const auto *shape=binding?static_cast<const StorageFootprint *>(ecs::ecs_get_const(w.ecs,e,binding->component)):nullptr;
        const auto *auth_shape=prefab_storage_footprint(*p);
        if(bool(grid)!=bool(auth_grid)||(grid&&(grid->width!=auth_grid->width||grid->height!=auth_grid->height))||
           bool(shape)!=bool(auth_shape)||(shape&&(shape->width!=auth_shape->width||shape->height!=auth_shape->height||
              shape->max_stack!=auth_shape->max_stack||shape->rotatable!=auth_shape->rotatable)))return false;
    }
    return world_physical_inventory(w,e)==prefab_physical_inventory(*p)&&
        ecs::ecs_has(w.ecs,e,w.instance_item)==prefab_instance_item(*p)&&
        bool(cap)==bool(expected)&&(!cap||(cap->units==expected->units&&cap->mass_kg==expected->mass_kg))&&
        bool(lift)==bool(expected_lift)&&(!lift||lift->max_kg==expected_lift->max_kg)&&
        bool(mass)==bool(expected_mass)&&(!mass||mass->unit_mass==expected_mass->unit_mass)&&
        bool(durability)==bool(expected_durability)&&(!durability||(durability->maximum==expected_durability->maximum&&durability->current<=durability->maximum));
}
namespace {
using schema::Property;using schema::PropertyType;
constexpr uint32_t none=UINT32_MAX;
#define FIELD(T,n,t) {#n,#n,PropertyType::t,offsetof(T,n),0}
constexpr Property fields[]{FIELD(MatchWorldEntityRow,id,u64),{"prefab","Prefab",PropertyType::text,offsetof(MatchWorldEntityRow,prefab),sizeof(MatchWorldEntityRow::prefab)},
    FIELD(MatchWorldEntityRow,map_object,u32),FIELD(MatchWorldEntityRow,deposit,u32),FIELD(MatchWorldEntityRow,stamp,boolean),FIELD(MatchWorldEntityRow,occupied,boolean)};
constexpr Property appearance_fields[]{FIELD(IndividualAppearance,appearance_seed,u64),FIELD(IndividualAppearance,appearance_code,u64)};
constexpr Property site_fields[]{FIELD(ConstructionState,finished,boolean)};
constexpr Property corpse_fields[]{FIELD(Corpse,death_tick,u64),FIELD(Corpse,retirement_pending,boolean)};
#undef FIELD
bool entity_valid(const void *p){const auto &r=*static_cast<const MatchWorldEntityRow *>(p);return r.id&&(!r.occupied||r.stamp);}
bool corpse_valid(const void *p){return static_cast<const Corpse *>(p)->death_tick!=0;}
constexpr schema::Schema individual_schema{"veinbash.runtime.appearance","Individual appearance",appearance_fields,nullptr,{sizeof(IndividualAppearance),alignof(IndividualAppearance),ecs::ECS_ARCHETYPE},2,false};
constexpr schema::Schema site_schema{"veinbash.runtime.construction","Construction state",site_fields,nullptr,{sizeof(ConstructionState),alignof(ConstructionState),ecs::ECS_ARCHETYPE},1,false};
constexpr schema::Schema corpse_schema{"veinbash.runtime.corpse","Corpse",corpse_fields,nullptr,{sizeof(Corpse),alignof(Corpse),ecs::ECS_SPARSE},2,false,corpse_valid};
ecsdb::Database *database(const World &w,size_t budget){
    const uint32_t n=ecsdb::database_count(w.prefab_database);
    constexpr uint32_t extras=4;
    if(n>UINT32_MAX-extras||size_t(n+extras)>budget/sizeof(ecsdb::Binding))return nullptr;
    auto *bindings=static_cast<ecsdb::Binding *>(calloc(n+extras,sizeof(ecsdb::Binding)));
    if(!bindings)return nullptr;
    for(uint32_t i=0;i<n;++i)bindings[i]=*ecsdb::database_binding(w.prefab_database,i);
    bindings[n]={&scene::transform_schema(),w.scene.local};bindings[n+1]={&individual_schema,w.appearance};
    bindings[n+2]={&site_schema,w.construction_state};bindings[n+3]={&corpse_schema,w.corpse};
    auto *result=ecsdb::database_create(w.ecs,bindings,n+extras,budget-size_t(n+extras)*sizeof(*bindings));
    free(bindings);return result;
}
bool claim(const MatchRuntime &m,const ecsdb::Database *db,CheckpointComponents mask){
    const auto &w=m.world;
    for(uint32_t i=0;i<ecsdb::database_count(db);++i)if(!checkpoint_claim(mask,ecsdb::database_binding(db,i)->component))return false;
    const ecs::EcsComponent native[]{w.player,w.owner,w.prefab,w.movement,w.map_object,w.occupancy,w.network_identity,w.scene.global,w.scene.parent};
    for(auto c:native)if(!checkpoint_claim(mask,c))return false;
    if(w.mobility&&!checkpoint_claim(mask,w.effective_motion))return false; // derived, never encoded
    return logistics_checkpoint_claim(m.logistics,mask)&&construction_checkpoint_claim(m.construction,mask)&&
        recruitment_checkpoint_claim(m.recruitment,mask)&&combat_checkpoint_claim(m.combat,mask)&&order_checkpoint_claim(m.orders,mask);
}
const WorldSaveLink *find_link(const WorldSaveLink *rows,uint32_t count,uint64_t id){
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(rows[mid].id<id)lo=mid+1;else hi=mid;}
    return lo<count&&rows[lo].id==id?rows+lo:nullptr;
}
uint32_t find_id(const MatchWorldEntityRow *rows,uint32_t count,uint64_t id){
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(rows[mid].id<id)lo=mid+1;else hi=mid;}
    return lo<count&&rows[lo].id==id?lo:none;
}
bool same_rect(TerrainCellRect a,TerrainCellRect b){return a.x0==b.x0&&a.x1==b.x1&&a.z0==b.z0&&a.z1==b.z1;}
bool geometry(const World &w,ecs::EcsEntity e,TerrainCellRect *rect){
    const auto *tr=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,e,w.scene.local));
    const auto *f=static_cast<const Footprint *>(ecs::ecs_get_const(w.ecs,e,w.footprint));
    return tr&&f&&map_footprint_cells(w.map,tr->translation.x,tr->translation.z,f->width,f->depth,rect);
}
bool validate_body(const World &w,ecs::EcsEntity e,uint64_t tick){
    const auto *parent=static_cast<const scene::Parent *>(ecs::ecs_get_const(w.ecs,e,w.scene.parent));
    const bool local=ecs::ecs_has(w.ecs,e,w.scene.local),motion=ecs::ecs_has(w.ecs,e,w.motion),move=ecs::ecs_has(w.ecs,e,w.movement);
    if((parent&&parent->entity.generation)||local!=bool(parent)||local!=ecs::ecs_has(w.ecs,e,w.scene.global)||motion!=move)return false;
    if(const auto *corpse=world_corpse(w,e)){
        const auto *health=static_cast<const Health *>(ecs::ecs_get_const(w.ecs,e,w.health));
        if(!health||health->hp!=0||!corpse->death_tick||corpse->death_tick>tick||corpse->retirement_pending||motion)return false;
    }else if(motion&&!world_alive(w,e))return false;
    const auto *prefab=world_prefab(w,e);
    const bool profiled=motion&&prefab&&mobility_component_for(w,*prefab)!=UINT32_MAX;
    if(w.mobility&&ecs::ecs_has(w.ecs,e,w.effective_motion)!=profiled)return false;
    return anatomy_entity_valid(w,e);
}
bool capture_meta(const MatchRuntime &m,const ecsdb::SnapshotEntity *ids,MatchWorldEntityRow *rows,uint32_t count,
                  CheckpointComponents mask,uint16_t *counts,uint32_t cells){
    const auto &w=m.world;
    for(uint32_t i=0;i<count;++i){
        const auto e=ids[i].entity;auto &r=rows[i];r={};r.id=ids[i].id;
        for(uint32_t c=0;c<mask.count;++c)if(!mask.present[c]&&ecs::ecs_has(w.ecs,e,c))return false;
        if(!validate_body(w,e,m.tick)||(w.content->physical_inventory_profile&&!match_world_physical_authoring(w,e)))return false;
        if(const auto *p=world_prefab(w,e)){if(!p->id||strlen(p->id)>=sizeof(r.prefab))return false;strcpy(r.prefab,p->id);}
        if(const auto *map=static_cast<const MapObjectRef *>(ecs::ecs_get_const(w.ecs,e,w.map_object))){
            if(map->index>=w.content->object_count||world_map_object(w,map->index)!=e)return false;
            r.map_object=map->index;
        }
        if(const auto *stamp=world_placed_footprint(w,e)){
            TerrainCellRect rect{};if(!geometry(w,e,&rect)||!same_rect(rect,stamp->cells))return false;
            r.stamp=true;r.occupied=stamp->active;
            if(r.occupied)for(uint32_t z=rect.z0;z<rect.z1;++z)for(uint32_t x=rect.x0;x<rect.x1;++x){
                const uint32_t at=x+z*map_columns(w.map);
                if(at>=cells||counts[at]==UINT16_MAX)return false;
                ++counts[at];
            }
        }
        if(!schema::schema_value_valid(match_world_entity_schema,&r))return false;
    }
    for(uint32_t i=0;i<m.economy.deposit_count;++i){
        const auto e=logistics_deposit_entity(m.logistics,i);const uint32_t row=find_id(rows,count,world_identity(w,e));
        if(row==none||rows[row].deposit!=none)return false;
        rows[row].deposit=i;
    }
    for(uint32_t i=0;i<w.content->object_count;++i){const uint32_t row=find_id(rows,count,world_identity(w,world_map_object(w,i)));
        if(row==none||rows[row].map_object!=i)return false;}
    for(uint32_t cell=0;cell<cells;++cell){uint16_t actual{};if(!map_occupancy_count(w.map,cell,&actual)||actual!=counts[cell])return false;}
    return true;
}
struct Restore {
    MatchRuntime &m;const ecsdb::Database *db;const MatchWorldEntityRow *rows;uint32_t count,at;
    const WorldSaveLink *links;uint32_t link_count;
    const MatchCheckpointPlayer *players;uint32_t player_count;ecsdb::SnapshotEntity *mapping;
    uint64_t *seen;uint64_t tick;
};
bool mark(Restore &r,ecs::EcsEntity e){
    if(!e.generation||e.index>=r.m.world.max_entities)return false;
    const uint64_t bit=UINT64_C(1)<<(e.index%64);
    if(r.seen[e.index/64]&bit)return false;
    r.seen[e.index/64]|=bit;return true;
}
bool apply_reflected(const ecsdb::Database *db,ecsdb::Draft *draft,const World &w,ecs::EcsEntity e,bool write){
    for(uint32_t i=0;i<ecsdb::database_count(db);++i){
        const auto &b=*ecsdb::database_binding(db,i);const auto *v=ecsdb::draft_value(draft,i);
        if(bool(v)!=ecs::ecs_has(w.ecs,e,b.component))return false;
        if(write&&v&&b.schema->storage.size&&ecs::ecs_set(w.ecs,e,b.component,v)!=ecs::ECS_OK)return false;
    }
    return true;
}
bool spawn_row(uint64_t id,ecsdb::Draft *draft,void *opaque){
    auto &r=*static_cast<Restore *>(opaque);auto &w=r.m.world;
    if(r.at>=r.count||r.rows[r.at].id!=id)return false;
    const auto &row=r.rows[r.at];const auto *link=find_link(r.links,r.link_count,id);
    const PrefabDefinition *prefab=nullptr;
    if(row.prefab[0]){uint32_t i{};if(!content_find_prefab(*w.content,row.prefab,&i))return false;prefab=w.content->prefabs+i;}
    ecs::EcsEntity existing{};
    if(row.map_object!=none){existing=world_map_object(w,row.map_object);if(!existing.generation)return false;}
    if(row.deposit!=none){
        const auto e=logistics_deposit_entity(r.m.logistics,row.deposit);
        if(!e.generation||(existing.generation&&e!=existing))return false;
        existing=e;
    }
    if(link&&!link->owner){
        if(existing.generation||prefab||row.stamp)return false;
        for(uint32_t i=0;i<r.player_count;++i)if(r.players[i].entity==id){
            if(existing.generation)return false;
            existing=r.m.players[i].entity;
        }
        if(!existing.generation||!ecs::ecs_has(w.ecs,existing,w.player))return false;
    }
    ecs::EcsEntity e=existing;
    if(existing.generation){
        if(world_prefab(w,e)!=prefab||ecs::ecs_has(w.ecs,e,w.owner)!=bool(link&&link->owner)||
           ecs::ecs_has(w.ecs,e,w.occupancy)!=row.stamp||!apply_reflected(r.db,draft,w,e,false)||
           !apply_reflected(r.db,draft,w,e,true))return false;
    }else{
        // Actual native extras are only those required by stable links/origin
        // and placement; all reflected values/presence come from the draft.
        ecs::EcsComponent extras[5]{w.network_identity};uint32_t n=1;
        if(prefab)extras[n++]=w.prefab;
        if(link&&link->owner)extras[n++]=w.owner;
        if(row.stamp)extras[n++]=w.occupancy;
        if(prefab&&ecsdb::draft_value(draft,motion_schema.key)){const auto effective=mobility_component_for(w,*prefab);if(effective!=UINT32_MAX)extras[n++]=effective;}
        for(uint32_t i=1;i<n;++i){const auto key=extras[i];uint32_t j=i;while(j&&extras[j-1]>key){extras[j]=extras[j-1];--j;}extras[j]=key;}
        if(ecsdb::draft_spawn_many_with(draft,{extras,n},1,&e)!=ecs::ECS_OK||!apply_reflected(r.db,draft,w,e,false))return false;
        if(prefab){const PrefabRef ref{prefab};if(ecs::ecs_set(w.ecs,e,w.prefab,&ref)!=ecs::ECS_OK)return false;}
    }
    if(!mark(r,e)||!validate_body(w,e,r.tick))return false;
    mobility_mark_dirty(w,e);
    r.mapping[r.at++]={id,e};return true;
}
bool restore_map(Restore &r,const uint16_t *costs,uint32_t cells){
    auto &w=r.m.world;ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus s{};
    if(ecs::ecs_query_begin(w.ecs,{&w.occupancy,1},{},&q)!=ecs::ECS_OK)return false;
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};auto *stamps=static_cast<PlacedFootprint *>(ecs::ecs_batch_column(&b,w.occupancy,&stride));
        if(!stamps||stride!=sizeof(*stamps))return false;
        for(uint32_t i=0;i<b.count;++i)if(stamps[i].active){if(!map_replace_occupancy(w.map,&stamps[i].cells,nullptr))return false;stamps[i].active=false;}
    }
    if(s!=ecs::ECS_END)return false;
    for(uint32_t i=0;i<cells;++i)if(!map_set_cost(w.map,i,costs[i]))return false;
    for(uint32_t pass=0;pass<2;++pass)for(uint32_t i=0;i<r.count;++i){
        const auto &row=r.rows[i];if(!row.stamp||(row.map_object==none)!=(pass==1))continue;
        const auto e=r.mapping[i].entity;TerrainCellRect rect{};
        if(!geometry(w,e,&rect))return false;
        if(row.occupied){
            if(pass==1)for(uint32_t z=rect.z0;z<rect.z1;++z)for(uint32_t x=rect.x0;x<rect.x1;++x){
                uint16_t n{};if(!map_occupancy_count(w.map,x+z*map_columns(w.map),&n)||n)return false;
            }
            if(!map_replace_occupancy(w.map,nullptr,&rect))return false;
        }
        const PlacedFootprint stamp{rect,row.occupied};if(ecs::ecs_set(w.ecs,e,w.occupancy,&stamp)!=ecs::ECS_OK)return false;
    }
    return true;
}
}
const schema::Schema match_world_entity_schema{"veinbash.save.world_entity","World entity origin",fields,nullptr,
    {sizeof(MatchWorldEntityRow),alignof(MatchWorldEntityRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,entity_valid,1};
bool match_world_checkpoint_capture(const MatchRuntime &m,uint64_t fingerprint,MatchWorldEntityRow *rows,ecsdb::SnapshotEntity *ids,
                                   uint32_t capacity,uint32_t *count,uint64_t *issued,uint16_t *base_costs,uint32_t cells,
                                   void *wire,size_t wire_capacity,size_t *written,size_t budget){
    if(count)*count=0;
    if(written)*written=0;
    if(!count||!issued||!written||!rows||!ids||!base_costs||!wire||m.failed||m.restoring||!fingerprint||
       cells!=map_cell_count(m.world.map)||!world_identity_enabled(m.world))return false;
    const auto &w=m.world;uint32_t n{};uint64_t watermark{};
    if(!world_identity_collect(w,ids,capacity,&n,&watermark)||n==UINT32_MAX||ecs::ecs_entity_count(w.ecs)!=n+1||
       !ecs::ecs_alive(w.ecs,m.environment.entity)||world_identity(w,m.environment.entity))return false;
    const uint32_t components=ecs::ecs_stats(w.ecs).components;
    // The sole unaddressed entity is the native environment singleton. Do not
    // silently discard any additional mod-defined or native components on it.
    for(uint32_t i=0;i<components;++i)
        if(ecs::ecs_has(w.ecs,m.environment.entity,i)!=(i==m.environment.component))return false;
    if(components>budget||cells>(budget-components)/sizeof(uint16_t))return false;
    auto *mask=static_cast<uint8_t *>(calloc(components,1));auto *counts=static_cast<uint16_t *>(calloc(cells,sizeof(uint16_t)));
    auto *db=database(w,budget-components-size_t(cells)*sizeof(uint16_t));bool ok=mask&&counts&&db;
    if(ok)ok=claim(m,db,{mask,components})&&capture_meta(m,ids,rows,n,{mask,components},counts,cells);
    for(uint32_t i=0;i<cells&&ok;++i)ok=map_base_cost(w.map,i,base_costs+i);
    if(ok)ok=ecsdb::snapshot_encode(db,fingerprint,m.tick,ids,n,wire,wire_capacity,written)==ecsdb::SNAPSHOT_OK;
    ecsdb::database_destroy(db);free(counts);free(mask);
    if(ok){*count=n;*issued=watermark;}return ok;
}
bool match_world_checkpoint_restore(MatchRuntime &m,uint64_t fingerprint,uint64_t tick,const MatchWorldEntityRow *rows,uint32_t count,uint64_t issued,
                                   const WorldSaveLink *links,uint32_t link_count,const MatchCheckpointPlayer *players,uint32_t player_count,
                                   const uint16_t *base_costs,uint32_t cells,const void *wire,size_t wire_size,size_t budget){
    if(!m.restoring||m.failed||m.fog||logistics_bootstrap_finished(m.logistics)||!fingerprint||!rows||!count||!issued||!players||
       player_count!=m.player_count||(link_count&&!links)||!base_costs||!wire||cells!=map_cell_count(m.world.map)||count>m.world.max_entities)return false;
    auto &w=m.world;
    for(uint32_t i=0;i<count;++i)if(!schema::schema_value_valid(match_world_entity_schema,rows+i)||rows[i].id>issued||
       (i&&rows[i-1].id>=rows[i].id)||(rows[i].map_object!=none&&rows[i].map_object>=w.content->object_count)||
       (rows[i].deposit!=none&&rows[i].deposit>=m.economy.deposit_count))return false;
    for(uint32_t i=0;i<link_count;++i)if(!schema::schema_value_valid(world_save_link_schema,links+i)||(i&&links[i-1].id>=links[i].id)||find_id(rows,count,links[i].id)==none)return false;
    for(uint32_t i=0;i<player_count;++i)if(!schema::schema_value_valid(match_checkpoint_player_schema,players+i)||find_id(rows,count,players[i].entity)==none)return false;
    const size_t words=size_t(w.max_entities)/64+(w.max_entities%64!=0);
    if(words>budget/sizeof(uint64_t)||count>(budget-words*sizeof(uint64_t))/sizeof(ecsdb::SnapshotEntity))return false;
    auto *seen=static_cast<uint64_t *>(calloc(words,sizeof(uint64_t)));
    auto *mapping=static_cast<ecsdb::SnapshotEntity *>(calloc(count,sizeof(ecsdb::SnapshotEntity)));
    auto *db=database(w,budget-words*sizeof(uint64_t)-size_t(count)*sizeof(ecsdb::SnapshotEntity));auto *draft=db?ecsdb::draft_create(db):nullptr;
    Restore r{m,db,rows,count,0,links,link_count,players,player_count,mapping,seen,tick};ecsdb::SnapshotMetadata meta{};bool ok=seen&&mapping&&draft;
    if(ok)ok=ecsdb::snapshot_visit(draft,wire,wire_size,fingerprint,count,spawn_row,&r,&meta)==ecsdb::SNAPSHOT_OK&&r.at==count&&meta.tick==tick&&meta.entity_count==count;
    if(ok)ok=count!=UINT32_MAX&&ecs::ecs_entity_count(w.ecs)==count+1&&world_identity_restore(w,mapping,count,issued,seen,words)&&
        world_save_links_restore(w,links,link_count)&&restore_map(r,base_costs,cells)&&actors_refresh_population(m.actors);
    ecsdb::draft_destroy(draft);ecsdb::database_destroy(db);free(mapping);free(seen);return ok;
}
}
