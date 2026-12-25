#include "projection.hpp"
#include "projection_collection.hpp"
#include "simulation/world/world_identity.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/scene/schema.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <stdlib.h>
#include <math.h>
#include "simulation/actors/mobility.hpp"
#include <string.h>
namespace veingine::examples::veinbash::server {
struct ProjectionWriter {
    detail::ProjectionIndex *index;
    ecsdb::Database *db,*deposit_db;ecsdb::Draft *draft,*deposit_draft;VisualEquipmentWriter *equipment;
    uint32_t transform_index,health_index,render_index,motion_index,appearance_index,construction_index,stock_index,deposit_transform_index,deposit_render_index;
    ecsdb::SnapshotEntity *rows,deposits[projection_deposit_limit];
    uint8_t *wire;ProjectionLimits limits;
};
namespace {
constexpr schema::Property render_fields[]{
    {"prefab","Authored prefab key",schema::PropertyType::text,offsetof(EntityRenderKey,prefab),sizeof(EntityRenderKey::prefab)},
    {"player","Authored player ordinal",schema::PropertyType::u32,offsetof(EntityRenderKey,player),0},
    {"visibility_cell","Authoritative target-center cell",schema::PropertyType::u32,offsetof(EntityRenderKey,visibility_cell),0}};
constexpr schema::Schema render_key{"veinbash.view.entity","Entity render key",render_fields,nullptr,{sizeof(EntityRenderKey),alignof(EntityRenderKey),ecs::ECS_ARCHETYPE},uint32_t(sizeof(render_fields)/sizeof(*render_fields)),false,nullptr,2};
struct ProjectedMotion {float effective_speed;};
constexpr schema::Property motion_fields[]{{"effective_speed","Authoritative effective speed (m/s)",schema::PropertyType::f32,offsetof(ProjectedMotion,effective_speed),0}};
bool valid_motion(const void *p){const float speed=static_cast<const ProjectedMotion *>(p)->effective_speed;return isfinite(speed)&&speed>=0;}
constexpr schema::Schema mover{"veinbash.view.mover","Movable capability and effective speed",motion_fields,nullptr,{sizeof(ProjectedMotion),alignof(ProjectedMotion),ecs::ECS_ARCHETYPE},1,false,valid_motion,2};
constexpr schema::Property construction_fields[]{{"finished","Finished",schema::PropertyType::boolean,offsetof(ConstructionState,finished),0}};
constexpr schema::Schema construction{"veinbash.view.construction","Construction state",construction_fields,nullptr,{sizeof(ConstructionState),alignof(ConstructionState),ecs::ECS_ARCHETYPE},1,false};
constexpr schema::Property deposit_fields[]{
    {"deposit","Authored deposit ordinal",schema::PropertyType::u32,offsetof(DepositRenderData,deposit),0},
    {"resource","Authored resource ordinal",schema::PropertyType::u32,offsetof(DepositRenderData,resource),0},
    {"access_cell","Authoritative harvest access cell",schema::PropertyType::u32,offsetof(DepositRenderData,access_cell),0},
    {"remaining","Actual remaining resource units",schema::PropertyType::u64,offsetof(DepositRenderData,remaining),0}};
constexpr schema::Schema deposit_key{"veinbash.view.deposit","Visible finite deposit",deposit_fields,nullptr,{sizeof(DepositRenderData),alignof(DepositRenderData),ecs::ECS_ARCHETYPE},uint32_t(sizeof(deposit_fields)/sizeof(*deposit_fields)),false};
constexpr size_t deposit_native_budget=sizeof(scene::Transform)+sizeof(DepositRenderData)+alignof(scene::Transform)+alignof(DepositRenderData);
constexpr size_t native_budget=sizeof(scene::Transform)+sizeof(Health)+sizeof(EntityRenderKey)+sizeof(ConstructionState)+sizeof(StockSummary)+sizeof(ActorVisualKey)+sizeof(ProjectedMotion)+
    alignof(scene::Transform)+alignof(Health)+alignof(EntityRenderKey)+alignof(ConstructionState)+alignof(StockSummary)+alignof(ActorVisualKey)+alignof(ProjectedMotion);
ecsdb::Database *create_catalog(){
    const schema::Schema *descriptors[]{&scene::transform_schema(),&health_schema,&render_key,&mover,&construction,&stock_summary_schema(),&actor_visual_key_schema()};
    return ecsdb::database_catalog(descriptors,sizeof(descriptors)/sizeof(*descriptors),native_budget);
}
ecsdb::Database *create_deposit_catalog(){
    const schema::Schema *descriptors[]{&scene::transform_schema(),&deposit_key};
    return ecsdb::database_catalog(descriptors,sizeof(descriptors)/sizeof(*descriptors),deposit_native_budget);
}
struct EncodeContext {const MatchRuntime *match;const ProjectionWriter *writer;ecs::EcsEntity owner;uint32_t player;bool owned_section;};
bool populate(ecsdb::Draft *draft,const ecsdb::SnapshotEntity &row,void *opaque){
    const auto &ctx=*static_cast<EncodeContext *>(opaque);const auto &w=ctx.match->world;const auto &writer=*ctx.writer;
    const auto *pose=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,row.entity,w.scene.local));
    const auto *health=ecs::ecs_get_const(w.ecs,row.entity,w.health);
    const auto *prefab=world_prefab(w,row.entity);EntityRenderKey meta{};
    if(!pose||!prefab||!prefab->id||strlen(prefab->id)>=sizeof(meta.prefab)||
       !match_player_index(*ctx.match,world_owner(w,row.entity),&meta.player)||
       !map_world_to_cell(w.map,pose->translation.x,pose->translation.z,&meta.visibility_cell)||
       (meta.player==ctx.player)!=ctx.owned_section||
       (!ctx.owned_section&&fog_at(ctx.match->fog,ctx.player,meta.visibility_cell)!=FOG_VISIBLE)||
       (health&&static_cast<const Health *>(health)->hp<=0))return false;
    strcpy(meta.prefab,prefab->id);
    const bool mobile=world_motion(w,row.entity)!=nullptr;
    const auto *building=static_cast<const ConstructionState *>(ecs::ecs_get_const(w.ecs,row.entity,w.construction_state));
    if(!mobile&&!building)return false;
    ActorVisualKey appearance{};ActorView actor{};ProjectedMotion motion{};
    if(mobile){
        if(!world_actor_view(w,row.entity,&actor)||actor.appearance_code==UINT64_MAX)return false;
        appearance.appearance_code=actor.appearance_code;
        motion.effective_speed=world_effective_speed(w,row.entity);
        // The visibility/owner gate above precedes all task/ledger reads.
        // No extra dedicated match observation or all-actor work scan.
        const auto &match=*ctx.match;ActorActionObservation observation{};
        const auto site=actor_action_construction(match.orders,match.construction,row.entity);
        if(!actor_action_observe(w,row.entity,site,match.logistics,&match.economy,match.combat,nullptr,&observation))return false;
        auto *ledger=logistics_inventory(match.logistics);
        if(inventory_has_container(ledger,row.entity)&&!inventory_visual_cargo(ledger,row.entity,&observation.sample.cargo))return false;
        appearance.action=observation.sample;
    }
    StockSummary stock{};const bool private_stock=building&&world_owner(w,row.entity)==ctx.owner&&
        inventory_has_container(logistics_inventory(ctx.match->logistics),row.entity);
    if(private_stock&&!stock_summary(*ctx.match,ctx.owner,row.entity,&stock))return false;
    return (!mobile||(ecsdb::draft_set_native(draft,writer.motion_index,&motion)&&ecsdb::draft_set_native(draft,writer.appearance_index,&appearance)))&&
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
bool reserve_candidate(Projection &p,uint32_t required){
    if(required>p.limits.entity_rows)return false;
    if(required<=p.candidate_capacity)return true;
    uint32_t capacity=p.candidate_capacity?p.candidate_capacity:(p.limits.entity_rows<projection_limit?p.limits.entity_rows:projection_limit);
    while(capacity<required)capacity=capacity>p.limits.entity_rows/2?p.limits.entity_rows:capacity*2;
    auto *rows=static_cast<ProjectedEntity *>(realloc(p.candidate,size_t(capacity)*sizeof(ProjectedEntity)));
    if(!rows)return false;
    p.candidate=rows;p.candidate_capacity=capacity;return true;
}
bool visit(uint64_t id,ecsdb::Draft *row,void *opaque){
    auto &c=*static_cast<Candidate *>(opaque);
    if(c.count>=c.p->limits.entity_rows)return false;
    const auto *transform=static_cast<const scene::Transform *>(ecsdb::draft_value(row,scene::transform_schema().key));
    const auto *health=static_cast<const Health *>(ecsdb::draft_value(row,health_schema.key));
    const auto *render=static_cast<const EntityRenderKey *>(ecsdb::draft_value(row,render_key.key));
    const auto *motion=static_cast<const ProjectedMotion *>(ecsdb::draft_value(row,mover.key));
    const bool mobile=motion!=nullptr;
    const auto *appearance=static_cast<const ActorVisualKey *>(ecsdb::draft_value(row,actor_visual_key_schema().key));
    const auto *building=static_cast<const ConstructionState *>(ecsdb::draft_value(row,construction.key));
    const auto *stock=static_cast<const StockSummary *>(ecsdb::draft_value(row,stock_summary_schema().key));
    if(!transform||!render||!render->prefab[0]||render->visibility_cell>=c.cells||(!mobile&&!building)||mobile!=bool(appearance)||(health&&health->hp<=0)||
       (stock&&(!building||!c.owned))||(!c.owned&&fog_projection_at(c.fog,c.cells,render->visibility_cell)!=FOG_VISIBLE))return false;
    if(!reserve_candidate(*c.p,c.count+1))return false;
    auto &v=c.p->candidate[c.count++];v={id,*transform,health?*health:Health{},health!=nullptr,c.owned,mobile,building!=nullptr,building&&building->finished,stock!=nullptr,*render,stock?*stock:StockSummary{},appearance?appearance->appearance_code:0,0,0,appearance?appearance->action:ActorActionSample{},motion?motion->effective_speed:0};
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
bool projection_limits_valid(ProjectionLimits limits){
    // Canonical snapshot rows contain at least stable u64 ID and u32 payload size.
    return limits.entity_rows&&limits.logical_bytes>=projection_wire_limit&&
        limits.entity_rows<=limits.logical_bytes/(sizeof(uint64_t)+sizeof(uint32_t))&&
        limits.entity_rows<=SIZE_MAX/(2*sizeof(ProjectedEntity))&&limits.entity_rows<=SIZE_MAX/sizeof(ecsdb::SnapshotEntity);
}
ProjectionLimits projection_limits_min(ProjectionLimits a,ProjectionLimits b){return {a.entity_rows<b.entity_rows?a.entity_rows:b.entity_rows,a.logical_bytes<b.logical_bytes?a.logical_bytes:b.logical_bytes};}
uint32_t projection_equipment_rows_limit(ProjectionLimits limits){return uint32_t(limits.logical_bytes/(sizeof(uint64_t)+sizeof(VisualEquipmentRow)));}
ProjectionWriter *projection_writer_create(const MatchRuntime *m,ProjectionLimits limits){
    if(!m||!projection_limits_valid(limits))return nullptr;
    auto *w=static_cast<ProjectionWriter *>(calloc(1,sizeof(ProjectionWriter)));if(!w)return nullptr;
    w->limits=limits;w->rows=static_cast<ecsdb::SnapshotEntity *>(malloc(size_t(limits.entity_rows)*sizeof(ecsdb::SnapshotEntity)));
    w->wire=static_cast<uint8_t *>(malloc(limits.logical_bytes));
    w->db=create_catalog();w->deposit_db=create_deposit_catalog();w->equipment=visual_equipment_writer_create(projection_equipment_rows_limit(limits));
    if(w->db)w->draft=ecsdb::draft_create(w->db);
    if(w->deposit_db)w->deposit_draft=ecsdb::draft_create(w->deposit_db);
    if(!w->rows||!w->wire||!w->draft||!w->deposit_draft||!w->equipment){projection_writer_destroy(w);return nullptr;}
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
void projection_writer_destroy(ProjectionWriter *w){if(w){detail::projection_index_destroy(w->index);ecsdb::draft_destroy(w->draft);ecsdb::database_destroy(w->db);ecsdb::draft_destroy(w->deposit_draft);ecsdb::database_destroy(w->deposit_db);visual_equipment_writer_destroy(w->equipment);free(w->rows);free(w->wire);free(w);}}
static bool encode(ProjectionWriter *w,const MatchRuntime &m,ecs::EcsEntity owner,uint64_t signature,
                       const uint8_t **bytes,size_t *size,bool batch,ProjectionLimits limits){
    if(!w||!bytes||!size)return false;
    *bytes=nullptr;*size=0;uint32_t player{};
    if(!projection_limits_valid(limits)||!match_player_index(m,owner,&player))return false;
    limits=projection_limits_min(limits,w->limits);
    ProjectionEnvelope header{};header.columns=map_columns(m.world.map);header.rows=map_rows(m.world.map);header.fog_revision=fog_revision(m.fog,player);
    size_t cells{},fog_size{},prefix{},environment_size{};
    if(!header.fog_revision||!fog_projection_size(header.columns,header.rows,&cells,&fog_size)||cells!=map_cell_count(m.world.map)||
       !schema::schema_wire_size(projection_envelope_schema(),&prefix)||prefix>size_t(limits.logical_bytes)||fog_size>size_t(limits.logical_bytes)-prefix||
       !schema::schema_wire_size(environment_sample_schema,&environment_size)||environment_size>size_t(limits.logical_bytes)-prefix-fog_size)return false;
    const auto *environment=environment_sample(m.environment);
    if(!environment||!environment_sample_valid(*environment))return false;
    const auto *fog=fog_cells(m.fog,player);
    const size_t body_capacity=size_t(limits.logical_bytes)-prefix-fog_size-environment_size;
    detail::ProjectionRows selected{w->rows,w->deposits,limits.entity_rows};
    if(batch&&!w->index)w->index=detail::projection_index_create();
    if(!(batch?detail::projection_collect_batch(w->index,m,player,&selected):detail::projection_collect(m,player,&selected)))return false;
    const auto count=selected.own,foreign=selected.foreign,deposit_count=selected.deposit_count;
    const auto by_id=[](const auto &a,const auto &b){return a.id<b.id;};
    algorithm::heap_sort(w->rows,count,by_id);
    auto *foreign_rows=w->rows+limits.entity_rows-foreign;algorithm::heap_sort(foreign_rows,foreign,by_id);
    algorithm::heap_sort(w->deposits,deposit_count,by_id);
    size_t own_bytes{},other_bytes{},deposit_bytes{},equipment_bytes{};EncodeContext context{&m,w,owner,player,true};
    if(ecsdb::snapshot_encode_drafts(w->draft,signature,m.tick,w->rows,count,populate,&context,w->wire+prefix,body_capacity,&own_bytes)!=ecsdb::SNAPSHOT_OK)return false;
    context.owned_section=false;
    if(ecsdb::snapshot_encode_drafts(w->draft,signature,m.tick,foreign_rows,foreign,populate,&context,w->wire+prefix+own_bytes,body_capacity-own_bytes,&other_bytes)!=ecsdb::SNAPSHOT_OK||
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
bool projection_encode(ProjectionWriter *w,const MatchRuntime &m,ecs::EcsEntity owner,uint64_t signature,const uint8_t **bytes,size_t *size,ProjectionLimits limits){return encode(w,m,owner,signature,bytes,size,false,limits);}
bool projection_encode_batch(ProjectionWriter *w,const MatchRuntime &m,ecs::EcsEntity owner,uint64_t signature,const uint8_t **bytes,size_t *size,ProjectionLimits limits){return encode(w,m,owner,signature,bytes,size,true,limits);}
void projection_writer_invalidate(ProjectionWriter *w){if(w)detail::projection_index_invalidate(w->index);}
ProjectionIndexStats projection_writer_index_stats(const ProjectionWriter *w){return w?detail::projection_index_stats(w->index):ProjectionIndexStats{};}
bool projection_init(Projection *p,uint64_t signature,ProjectionLimits limits){
    if(!p||p->catalog||!signature||!projection_limits_valid(limits))return false;
    p->limits=limits;
    p->catalog=create_catalog();p->deposit_catalog=create_deposit_catalog();p->equipment_catalog=visual_equipment_catalog();
    if(p->catalog)p->draft=ecsdb::draft_create(p->catalog);
    if(p->deposit_catalog)p->deposit_draft=ecsdb::draft_create(p->deposit_catalog);
    if(p->equipment_catalog)p->equipment_draft=ecsdb::draft_create(p->equipment_catalog);
    p->deposits=static_cast<ProjectedDeposit *>(calloc(projection_deposit_limit,sizeof(ProjectedDeposit)));
    p->deposit_candidate=static_cast<ProjectedDeposit *>(calloc(projection_deposit_limit,sizeof(ProjectedDeposit)));
    p->fog_wire=static_cast<uint8_t *>(calloc(fog_wire_limit,1));p->fog_candidate=static_cast<uint8_t *>(calloc(fog_wire_limit,1));
    if(!p->draft||!p->deposit_draft||!p->equipment_draft||!p->deposits||!p->deposit_candidate||!p->fog_wire||!p->fog_candidate){projection_destroy(p);return false;}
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
    if(!p||!p->draft||!ordinal||ordinal<=p->ordinal||tick<p->tick||processed<p->processed_order||size>p->limits.logical_bytes)return false;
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
    if(ecsdb::snapshot_visit(p->draft,owned,h.own_bytes,p->content_signature,p->limits.entity_rows,visit,&c,&metadata)!=ecsdb::SNAPSHOT_OK||
       metadata.tick!=tick||metadata.entity_count!=c.count)return false;
    const auto own_count=c.count;c.owned=false;
    if(ecsdb::snapshot_visit(p->draft,foreign,h.foreign_bytes,p->content_signature,p->limits.entity_rows-own_count,visit,&c,&metadata)!=ecsdb::SNAPSHOT_OK||
       metadata.tick!=tick||metadata.entity_count!=c.count-own_count||
       ecsdb::snapshot_visit(p->deposit_draft,deposits,h.deposit_bytes,p->content_signature,projection_deposit_limit,visit_deposit,&c,&metadata)!=ecsdb::SNAPSHOT_OK||
       metadata.tick!=tick||metadata.entity_count!=c.deposit_count||
       !visual_equipment_decode(p->equipment_draft,equipment,h.equipment_bytes,p->content_signature,tick,projection_equipment_rows_limit(p->limits),&p->equipment_candidate))return false;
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
    const auto old_capacity=p->entity_capacity;p->entity_capacity=p->candidate_capacity;p->candidate_capacity=old_capacity;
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
