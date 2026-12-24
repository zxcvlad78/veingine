#include "projection.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/scene/schema.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash::server {
struct ProjectionWriter {
    ecsdb::Database *db,*deposit_db;ecsdb::Draft *draft,*deposit_draft;VisualEquipmentWriter *equipment;
    uint32_t transform_index,health_index,render_index,motion_index,appearance_index,construction_index,stock_index,deposit_transform_index,deposit_render_index;
    ecsdb::SnapshotEntity rows[projection_limit],deposits[projection_deposit_limit];
    uint8_t wire[projection_wire_limit];
};
namespace {
constexpr schema::Property render_fields[]{
    {"prefab","Authored prefab key",schema::PropertyType::text,offsetof(EntityRenderKey,prefab),sizeof(EntityRenderKey::prefab)},
    {"player","Authored player ordinal",schema::PropertyType::u32,offsetof(EntityRenderKey,player),0},
    {"visibility_cell","Authoritative target-center cell",schema::PropertyType::u32,offsetof(EntityRenderKey,visibility_cell),0}};
constexpr schema::Schema render_key{"veinbash.view.entity","Entity render key",render_fields,nullptr,{sizeof(EntityRenderKey),alignof(EntityRenderKey),ecs::ECS_ARCHETYPE},uint32_t(sizeof(render_fields)/sizeof(*render_fields)),false,nullptr,2};
constexpr schema::Schema mover{"veinbash.view.mover","Movable capability",nullptr,nullptr,{0,1,ecs::ECS_ARCHETYPE},0,false};
constexpr schema::Property construction_fields[]{{"finished","Finished",schema::PropertyType::boolean,offsetof(ConstructionState,finished),0}};
constexpr schema::Schema construction{"veinbash.view.construction","Construction state",construction_fields,nullptr,{sizeof(ConstructionState),alignof(ConstructionState),ecs::ECS_ARCHETYPE},1,false};
constexpr schema::Property deposit_fields[]{
    {"deposit","Authored deposit ordinal",schema::PropertyType::u32,offsetof(DepositRenderData,deposit),0},
    {"resource","Authored resource ordinal",schema::PropertyType::u32,offsetof(DepositRenderData,resource),0},
    {"access_cell","Authoritative harvest access cell",schema::PropertyType::u32,offsetof(DepositRenderData,access_cell),0},
    {"remaining","Actual remaining resource units",schema::PropertyType::u64,offsetof(DepositRenderData,remaining),0}};
constexpr schema::Schema deposit_key{"veinbash.view.deposit","Visible finite deposit",deposit_fields,nullptr,{sizeof(DepositRenderData),alignof(DepositRenderData),ecs::ECS_ARCHETYPE},uint32_t(sizeof(deposit_fields)/sizeof(*deposit_fields)),false};
constexpr size_t deposit_native_budget=sizeof(scene::Transform)+sizeof(DepositRenderData)+alignof(scene::Transform)+alignof(DepositRenderData);
constexpr size_t native_budget=sizeof(scene::Transform)+sizeof(Health)+sizeof(EntityRenderKey)+sizeof(ConstructionState)+sizeof(StockSummary)+sizeof(ActorVisualKey)+
    alignof(scene::Transform)+alignof(Health)+alignof(EntityRenderKey)+alignof(ConstructionState)+alignof(StockSummary)+alignof(ActorVisualKey);
ecsdb::Database *create_catalog(){
    const schema::Schema *descriptors[]{&scene::transform_schema(),&health_schema,&render_key,&mover,&construction,&stock_summary_schema(),&actor_visual_key_schema()};
    return ecsdb::database_catalog(descriptors,sizeof(descriptors)/sizeof(*descriptors),native_budget);
}
ecsdb::Database *create_deposit_catalog(){
    const schema::Schema *descriptors[]{&scene::transform_schema(),&deposit_key};
    return ecsdb::database_catalog(descriptors,sizeof(descriptors)/sizeof(*descriptors),deposit_native_budget);
}
struct EncodeContext {const MatchRuntime *match;const ProjectionWriter *writer;ecs::EcsEntity owner;uint32_t player;};
bool populate(ecsdb::Draft *draft,const ecsdb::SnapshotEntity &row,void *opaque){
    const auto &ctx=*static_cast<EncodeContext *>(opaque);const auto &w=ctx.match->world;const auto &writer=*ctx.writer;
    const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,row.entity,w.scene.local));
    const auto *health=ecs::ecs_get_const(w.ecs,row.entity,w.health);
    const auto *prefab=world_prefab(w,row.entity);EntityRenderKey meta{};
    if(!pose||!prefab||!prefab->id||strlen(prefab->id)>=sizeof(meta.prefab)||
       !match_player_index(*ctx.match,world_owner(w,row.entity),&meta.player)||
       !map_world_to_cell(w.map,pose->translation.x,pose->translation.z,&meta.visibility_cell))return false;
    strcpy(meta.prefab,prefab->id);
    const bool mobile=world_motion(w,row.entity)!=nullptr;
    const auto *building=static_cast<const ConstructionState *>(ecs::ecs_get_const(w.ecs,row.entity,w.construction_state));
    if(!mobile&&!building)return false;
    ActorVisualKey appearance{};ActorView actor{};
    if(mobile){
        if(!world_actor_view(w,row.entity,&actor)||actor.appearance_code==UINT64_MAX)return false;
        appearance.appearance_code=actor.appearance_code;
    }
    StockSummary stock{};const bool private_stock=building&&world_owner(w,row.entity)==ctx.owner&&
        inventory_has_container(logistics_inventory(ctx.match->logistics),row.entity);
    if(private_stock&&!stock_summary(*ctx.match,ctx.owner,row.entity,&stock))return false;
    return (!mobile||(ecsdb::draft_set_native(draft,writer.motion_index,nullptr)&&ecsdb::draft_set_native(draft,writer.appearance_index,&appearance)))&&
        (!building||ecsdb::draft_set_native(draft,writer.construction_index,building))&&
        (!private_stock||ecsdb::draft_set_native(draft,writer.stock_index,&stock))&&ecsdb::draft_set_native(draft,writer.transform_index,pose)&&
        (!health||ecsdb::draft_set_native(draft,writer.health_index,health))&&
        ecsdb::draft_set_native(draft,writer.render_index,&meta);
}
bool populate_deposit(ecsdb::Draft *draft,const ecsdb::SnapshotEntity &row,void *opaque){
    const auto &ctx=*static_cast<EncodeContext *>(opaque);const auto &m=*ctx.match;
    DepositRenderData data{};LogisticsAccess access{};
    const auto *pose=ecs::ecs_get_const(m.world.ecs,row.entity,m.world.scene.local);
    if(!pose||!logistics_deposit_index(m.logistics,row.entity,&data.deposit)||data.deposit>=m.economy.deposit_count||
       !logistics_deposit_access(m.logistics,data.deposit,&access)||
       !map_world_to_cell(m.world.map,access.x,access.z,&data.access_cell)||
       fog_at(m.fog,ctx.player,data.access_cell)!=FOG_VISIBLE)return false;
    data.resource=m.economy.deposits[data.deposit].resource;
    // The visibility gate precedes the only read of actual finite quantity.
    return inventory_deposit_remaining(logistics_inventory(m.logistics),row.entity,&data.remaining)&&
        ecsdb::draft_set_native(draft,ctx.writer->deposit_transform_index,pose)&&
        ecsdb::draft_set_native(draft,ctx.writer->deposit_render_index,&data);
}
struct Candidate {Projection *p;const uint8_t *fog;size_t cells;uint32_t count,deposit_count;bool owned;};
bool visit(uint64_t id,ecsdb::Draft *row,void *opaque){
    auto &c=*static_cast<Candidate *>(opaque);
    if(c.count==projection_limit)return false;
    const auto *transform=static_cast<const scene::Transform *>(ecsdb::draft_value(row,scene::transform_schema().key));
    const auto *health=static_cast<const Health *>(ecsdb::draft_value(row,health_schema.key));
    const auto *render=static_cast<const EntityRenderKey *>(ecsdb::draft_value(row,render_key.key));
    const bool mobile=ecsdb::draft_value(row,mover.key)!=nullptr;
    const auto *appearance=static_cast<const ActorVisualKey *>(ecsdb::draft_value(row,actor_visual_key_schema().key));
    const auto *building=static_cast<const ConstructionState *>(ecsdb::draft_value(row,construction.key));
    const auto *stock=static_cast<const StockSummary *>(ecsdb::draft_value(row,stock_summary_schema().key));
    if(!transform||!render||!render->prefab[0]||render->visibility_cell>=c.cells||(!mobile&&!building)||mobile!=bool(appearance)||(health&&health->hp<=0)||
       (stock&&(!building||!c.owned))||(!c.owned&&fog_projection_at(c.fog,c.cells,render->visibility_cell)!=FOG_VISIBLE))return false;
    auto &v=c.p->candidate[c.count++];v={id,*transform,health?*health:Health{},health!=nullptr,c.owned,mobile,building!=nullptr,building&&building->finished,stock!=nullptr,*render,stock?*stock:StockSummary{},appearance?appearance->appearance_code:0,0,0};
    return true;
}
bool visit_deposit(uint64_t id,ecsdb::Draft *row,void *opaque){
    auto &c=*static_cast<Candidate *>(opaque);
    if(c.deposit_count==projection_deposit_limit)return false;
    const auto *pose=static_cast<const scene::Transform *>(ecsdb::draft_value(row,scene::transform_schema().key));
    const auto *data=static_cast<const DepositRenderData *>(ecsdb::draft_value(row,deposit_key.key));
    if(!pose||!data||data->deposit==UINT32_MAX||data->resource==UINT32_MAX||data->access_cell>=c.cells||
       fog_projection_at(c.fog,c.cells,data->access_cell)!=FOG_VISIBLE)return false;
    c.p->deposit_candidate[c.deposit_count++]={id,*pose,*data};return true;
}
}
const schema::Schema &entity_render_key_schema(){return render_key;}
ProjectionWriter *projection_writer_create(const MatchRuntime *m){
    if(!m)return nullptr;
    auto *w=static_cast<ProjectionWriter *>(calloc(1,sizeof(ProjectionWriter)));if(!w)return nullptr;
    w->db=create_catalog();w->deposit_db=create_deposit_catalog();w->equipment=visual_equipment_writer_create(projection_equipment_limit);
    if(w->db)w->draft=ecsdb::draft_create(w->db);
    if(w->deposit_db)w->deposit_draft=ecsdb::draft_create(w->deposit_db);
    if(!w->draft||!w->deposit_draft||!w->equipment){projection_writer_destroy(w);return nullptr;}
    for(uint32_t i=0;i<ecsdb::database_count(w->db);++i){
        const auto *schema=ecsdb::database_binding(w->db,i)->schema;
        if(schema==&scene::transform_schema())w->transform_index=i;
        else if(schema==&health_schema)w->health_index=i;
        else if(schema==&render_key)w->render_index=i;
        else if(schema==&mover)w->motion_index=i;
        else if(schema==&actor_visual_key_schema())w->appearance_index=i;
        else if(schema==&construction)w->construction_index=i;
        else if(schema==&stock_summary_schema())w->stock_index=i;
    }
    for(uint32_t i=0;i<ecsdb::database_count(w->deposit_db);++i){
        const auto *schema=ecsdb::database_binding(w->deposit_db,i)->schema;
        if(schema==&scene::transform_schema())w->deposit_transform_index=i;
        else if(schema==&deposit_key)w->deposit_render_index=i;
    }
    return w;
}
void projection_writer_destroy(ProjectionWriter *w){if(w){ecsdb::draft_destroy(w->draft);ecsdb::database_destroy(w->db);ecsdb::draft_destroy(w->deposit_draft);ecsdb::database_destroy(w->deposit_db);visual_equipment_writer_destroy(w->equipment);free(w);}}
bool projection_encode(ProjectionWriter *w,const MatchRuntime &m,ecs::EcsEntity owner,uint64_t signature,
                       const uint8_t **bytes,size_t *size){
    if(!w||!bytes||!size)return false;
    *bytes=nullptr;*size=0;uint32_t player{};
    if(!match_player_index(m,owner,&player))return false;
    ProjectionEnvelope header{};header.columns=map_columns(m.world.map);header.rows=map_rows(m.world.map);header.fog_revision=fog_revision(m.fog,player);
    size_t cells{},fog_size{},prefix{},environment_size{};
    if(!header.fog_revision||!fog_projection_size(header.columns,header.rows,&cells,&fog_size)||cells!=map_cell_count(m.world.map)||
       !schema::schema_wire_size(projection_envelope_schema(),&prefix)||prefix>sizeof(w->wire)||fog_size>sizeof(w->wire)-prefix||
       !schema::schema_wire_size(environment_sample_schema,&environment_size)||environment_size>sizeof(w->wire)-prefix-fog_size)return false;
    const auto *environment=environment_sample(m.environment);
    if(!environment||!environment_sample_valid(*environment))return false;
    const auto *fog=fog_cells(m.fog,player);
    const size_t body_capacity=sizeof(w->wire)-prefix-fog_size-environment_size;
    uint32_t count=0,foreign=0,deposit_count=0;
    auto collect=[&](ecs::EcsComponent required,ecs::EcsTypes excluded,bool buildings){
        ecs::EcsQuery query{};ecs::EcsBatch batch{};
        if(ecs::ecs_query_begin(m.world.ecs,{&required,1},excluded,&query)!=ecs::ECS_OK)return false;
        ecs::EcsStatus status{};
        while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
            for(uint32_t i=0;i<batch.count;++i){
                const auto entity=batch.entities[i];ActorView actor{};BuildingView building{};uint32_t owner_player{};
                if(!(buildings?world_building_view(m.world,entity,&building)!=nullptr:world_actor_view(m.world,entity,&actor)!=nullptr)||
                   !world_alive(m.world,entity))continue;
                const auto entity_owner=world_owner(m.world,entity);
                if(!match_player_index(m,entity_owner,&owner_player))continue;
                const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(m.world.ecs,entity,m.world.scene.local));
                if(!pose)return false;
                if(entity_owner!=owner&&!match_visible(m,owner,pose->translation.x,pose->translation.z))continue;
                const auto id=world_identity(m.world,entity);
                if(!id||count+foreign==projection_limit)return false;
                if(entity_owner==owner)w->rows[count++]={id,entity};
                else w->rows[projection_limit-1-foreign++]={id,entity};
            }
        }
        return status==ecs::ECS_END;
    };
    if(!collect(m.world.motion,{},false)||!collect(m.world.construction_state,{&m.world.motion,1},true))return false;
    for(uint32_t i=0;i<m.economy.deposit_count;++i){
        LogisticsAccess access{};uint32_t cell{};
        if(!logistics_deposit_access(m.logistics,i,&access)||!map_world_to_cell(m.world.map,access.x,access.z,&cell))return false;
        if(fog_at(m.fog,player,cell)!=FOG_VISIBLE)continue;
        const auto entity=logistics_deposit_entity(m.logistics,i);const auto id=world_identity(m.world,entity);
        if(!id||deposit_count==projection_deposit_limit)return false;
        w->deposits[deposit_count++]={id,entity};
    }
    const auto by_id=[](const auto &a,const auto &b){return a.id<b.id;};
    algorithm::heap_sort(w->rows,count,by_id);
    auto *foreign_rows=w->rows+projection_limit-foreign;algorithm::heap_sort(foreign_rows,foreign,by_id);
    algorithm::heap_sort(w->deposits,deposit_count,by_id);
    size_t own_bytes{},other_bytes{},deposit_bytes{},equipment_bytes{};EncodeContext context{&m,w,owner,player};
    if(ecsdb::snapshot_encode_drafts(w->draft,signature,m.tick,w->rows,count,populate,&context,w->wire+prefix,body_capacity,&own_bytes)!=ecsdb::SNAPSHOT_OK||
       ecsdb::snapshot_encode_drafts(w->draft,signature,m.tick,foreign_rows,foreign,populate,&context,w->wire+prefix+own_bytes,body_capacity-own_bytes,&other_bytes)!=ecsdb::SNAPSHOT_OK||
       ecsdb::snapshot_encode_drafts(w->deposit_draft,signature,m.tick,w->deposits,deposit_count,populate_deposit,&context,w->wire+prefix+own_bytes+other_bytes,body_capacity-own_bytes-other_bytes,&deposit_bytes)!=ecsdb::SNAPSHOT_OK||
       !visual_equipment_encode(w->equipment,m,signature,w->rows,count,foreign_rows,foreign,w->wire+prefix+own_bytes+other_bytes+deposit_bytes,
                                body_capacity-own_bytes-other_bytes-deposit_bytes,&equipment_bytes))return false;
    header.own_bytes=uint32_t(own_bytes);header.foreign_bytes=uint32_t(other_bytes);header.deposit_bytes=uint32_t(deposit_bytes);
    header.equipment_bytes=uint32_t(equipment_bytes);header.environment_bytes=uint32_t(environment_size);
    const size_t end=prefix+own_bytes+other_bytes+deposit_bytes+equipment_bytes;
    if(!schema::schema_wire_encode(environment_sample_schema,environment,w->wire+end,environment_size)||
       !fog_projection_encode(fog,cells,w->wire+end+environment_size,fog_size)||
       !schema::schema_wire_encode(projection_envelope_schema(),&header,w->wire,prefix))return false;
    *size=end+environment_size+fog_size;*bytes=w->wire;return true;
}
bool projection_init(Projection *p,uint64_t signature){
    if(!p||p->catalog||!signature)return false;
    p->catalog=create_catalog();p->deposit_catalog=create_deposit_catalog();p->equipment_catalog=visual_equipment_catalog();
    if(p->catalog)p->draft=ecsdb::draft_create(p->catalog);
    if(p->deposit_catalog)p->deposit_draft=ecsdb::draft_create(p->deposit_catalog);
    if(p->equipment_catalog)p->equipment_draft=ecsdb::draft_create(p->equipment_catalog);
    p->current=static_cast<ProjectedEntity *>(calloc(projection_limit,sizeof(ProjectedEntity)));
    p->candidate=static_cast<ProjectedEntity *>(calloc(projection_limit,sizeof(ProjectedEntity)));
    p->deposits=static_cast<ProjectedDeposit *>(calloc(projection_deposit_limit,sizeof(ProjectedDeposit)));
    p->deposit_candidate=static_cast<ProjectedDeposit *>(calloc(projection_deposit_limit,sizeof(ProjectedDeposit)));
    p->fog_wire=static_cast<uint8_t *>(calloc(fog_wire_limit,1));p->fog_candidate=static_cast<uint8_t *>(calloc(fog_wire_limit,1));
    if(!p->draft||!p->current||!p->candidate||!p->deposit_draft||!p->equipment_draft||!p->deposits||!p->deposit_candidate||!p->fog_wire||!p->fog_candidate){projection_destroy(p);return false;}
    p->content_signature=signature;return true;
}
void projection_destroy(Projection *p){
    if(!p)return;
    ecsdb::draft_destroy(p->draft);ecsdb::database_destroy(p->catalog);
    ecsdb::draft_destroy(p->deposit_draft);ecsdb::database_destroy(p->deposit_catalog);
    ecsdb::draft_destroy(p->equipment_draft);ecsdb::database_destroy(p->equipment_catalog);
    visual_equipment_list_destroy(&p->equipment);visual_equipment_list_destroy(&p->equipment_candidate);
    free(p->current);free(p->candidate);free(p->deposits);free(p->deposit_candidate);free(p->fog_wire);free(p->fog_candidate);*p={};
}
bool projection_apply(Projection *p,const void *wire,size_t size,uint64_t tick,uint64_t ordinal,uint64_t processed){
    if(!p||!p->draft||!ordinal||ordinal<=p->ordinal||tick<p->tick||processed<p->processed_order||size>projection_wire_limit)return false;
    size_t prefix{},cells{},fog_size{},environment_size{};ProjectionEnvelope h{};
    if(!wire||!schema::schema_wire_size(projection_envelope_schema(),&prefix)||size<prefix||
       !schema::schema_wire_decode(projection_envelope_schema(),wire,prefix,&h)||
       !schema::schema_value_valid(projection_envelope_schema(),&h)||!fog_projection_size(h.columns,h.rows,&cells,&fog_size)||
       h.fog_revision<p->fog.revision||!schema::schema_wire_size(environment_sample_schema,&environment_size)||
       h.environment_bytes!=environment_size)return false;
    if(p->fog.revision&&(h.columns!=p->fog.columns||h.rows!=p->fog.rows))return false;
    auto *bytes=static_cast<const uint8_t *>(wire);size_t pos=prefix;
    if(h.own_bytes>size-pos)return false;
    const auto *owned=bytes+pos;pos+=h.own_bytes;if(h.foreign_bytes>size-pos)return false;
    const auto *foreign=bytes+pos;pos+=h.foreign_bytes;if(h.deposit_bytes>size-pos)return false;
    const auto *deposits=bytes+pos;pos+=h.deposit_bytes;if(h.equipment_bytes>size-pos)return false;
    const auto *equipment=bytes+pos;pos+=h.equipment_bytes;
    if(environment_size>size-pos)return false;
    const auto *sample=bytes+pos;pos+=environment_size;EnvironmentSample environment{};
    if(!schema::schema_wire_decode(environment_sample_schema,sample,environment_size,&environment)||
       !environment_sample_valid(environment))return false;
    if(p->ordinal&&tick==p->tick){
        uint8_t previous[sizeof(EnvironmentSample)]{};
        if(environment_size>sizeof(previous)||!schema::schema_wire_encode(environment_sample_schema,&p->environment,previous,environment_size)||
           memcmp(sample,previous,environment_size))return false;
    }
    if(fog_size!=size-pos)return false;
    const auto *fog=bytes+pos;
    if(!fog_projection_validate(fog,fog_size,cells)||
       (h.fog_revision==p->fog.revision&&memcmp(fog,p->fog_wire,fog_size)))return false;
    Candidate c{p,fog,cells,0,0,true};ecsdb::SnapshotMetadata metadata{};
    if(ecsdb::snapshot_visit(p->draft,owned,h.own_bytes,p->content_signature,projection_limit,visit,&c,&metadata)!=ecsdb::SNAPSHOT_OK||
       metadata.tick!=tick||metadata.entity_count!=c.count)return false;
    const auto own_count=c.count;c.owned=false;
    if(ecsdb::snapshot_visit(p->draft,foreign,h.foreign_bytes,p->content_signature,projection_limit-own_count,visit,&c,&metadata)!=ecsdb::SNAPSHOT_OK||
       metadata.tick!=tick||metadata.entity_count!=c.count-own_count||
       ecsdb::snapshot_visit(p->deposit_draft,deposits,h.deposit_bytes,p->content_signature,projection_deposit_limit,visit_deposit,&c,&metadata)!=ecsdb::SNAPSHOT_OK||
       metadata.tick!=tick||metadata.entity_count!=c.deposit_count||
       !visual_equipment_decode(p->equipment_draft,equipment,h.equipment_bytes,p->content_signature,tick,projection_equipment_limit,&p->equipment_candidate))return false;
    algorithm::heap_sort(p->candidate,c.count,[](const auto &a,const auto &b){return a.id<b.id;});
    for(uint32_t i=1;i<c.count;++i)if(p->candidate[i-1].id==p->candidate[i].id)return false;
    uint32_t entity=0;for(uint32_t i=0;i<c.deposit_count;++i){
        const auto id=p->deposit_candidate[i].id;
        while(entity<c.count&&p->candidate[entity].id<id)++entity;
        if(entity<c.count&&p->candidate[entity].id==id)return false;
    }
    // Every visible equipment row must belong to exactly one candidate live
    // actor. Hidden/dead/foreign-unobserved IDs and duplicate slots cannot
    // publish any part of the frame.
    uint32_t eq=0;
    for(uint32_t i=0;i<c.count;++i){
        auto &row=p->candidate[i];row.equipment_offset=eq;
        while(eq<p->equipment_candidate.count&&p->equipment_candidate.rows[eq].actor==row.id){
            if(!row.movable)return false;
            ++eq;
        }
        row.equipment_count=eq-row.equipment_offset;
        if(eq<p->equipment_candidate.count&&p->equipment_candidate.rows[eq].actor<row.id)return false;
    }
    if(eq!=p->equipment_candidate.count)return false;
    memcpy(p->fog_candidate,fog,fog_size);
    const auto old_equipment=p->equipment;p->equipment=p->equipment_candidate;p->equipment_candidate=old_equipment;
    auto *old=p->current;p->current=p->candidate;p->candidate=old;p->count=c.count;
    auto *old_deposits=p->deposits;p->deposits=p->deposit_candidate;p->deposit_candidate=old_deposits;p->deposit_count=c.deposit_count;
    auto *old_fog=p->fog_wire;p->fog_wire=p->fog_candidate;p->fog_candidate=old_fog;p->fog={h.columns,h.rows,h.fog_revision,fog_size};
    p->environment=environment;p->tick=tick;p->ordinal=ordinal;p->processed_order=processed;return true;
}
FogCell projection_fog_at(const Projection &p,uint32_t index){
    return fog_projection_at(p.fog_wire,size_t(p.fog.columns)*p.fog.rows,index);
}
template<typename Row> const Row *find_row(const Row *rows,uint32_t count,uint64_t id){
    uint32_t lo=0,hi=count;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(rows[mid].id<id)lo=mid+1;else hi=mid;}
    return lo<count&&rows[lo].id==id?rows+lo:nullptr;
}
const ProjectedEntity *projection_find(const Projection &p,uint64_t id){return find_row(p.current,p.count,id);}
const ProjectedDeposit *projection_find_deposit(const Projection &p,uint64_t id){return find_row(p.deposits,p.deposit_count,id);}
const VisualEquipmentRow *projection_equipment_rows(const Projection &p,const ProjectedEntity &row,uint32_t *count){
    if(!count||!row.movable||row.equipment_offset>p.equipment.count||row.equipment_count>p.equipment.count-row.equipment_offset)return nullptr;
    *count=row.equipment_count;return row.equipment_count?p.equipment.rows+row.equipment_offset:nullptr;
}
bool projection_equipped_resource(const Projection &p,const ProjectedEntity &row,uint32_t slot,uint32_t *resource){
    if(!resource||!row.movable||row.equipment_offset>p.equipment.count||row.equipment_count>p.equipment.count-row.equipment_offset)return false;
    uint32_t count{};const auto *rows=projection_equipment_rows(p,row,&count);
    uint32_t lo=0,hi=count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(rows[mid].slot<slot)lo=mid+1;else hi=mid;}
    *resource=lo<count&&rows[lo].slot==slot?rows[lo].resource:inventory_no_item;return true;
}
}
