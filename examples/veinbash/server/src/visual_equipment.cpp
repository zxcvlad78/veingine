#include "visual_equipment.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <stdlib.h>
namespace veingine::examples::veinbash::server {
namespace {
#define ACTION_FIELD(n,t) {#n,#n,schema::PropertyType::t,offsetof(ActorVisualKey,action)+offsetof(ActorActionSample,n),0}
constexpr schema::Property appearance_fields[]{
    {"appearance","Actual authored appearance choice",schema::PropertyType::u64,offsetof(ActorVisualKey,appearance_code),0},
    ACTION_FIELD(kind,u32),ACTION_FIELD(tool,u32),ACTION_FIELD(cargo,u32),ACTION_FIELD(flags,u32),
    ACTION_FIELD(phase,f32),ACTION_FIELD(face_x,f32),ACTION_FIELD(face_z,f32)};
#undef ACTION_FIELD
bool valid_appearance(const void *p){
    const auto &v=*static_cast<const ActorVisualKey *>(p);
    return v.appearance_code!=UINT64_MAX&&v.action.kind<=ACTOR_ACTION_STRIKE&&actor_action_sample_valid(v.action);
}
constexpr schema::Schema appearance{"veinbash.view.actor_visual","Visible actor appearance and action",appearance_fields,nullptr,
    {sizeof(ActorVisualKey),alignof(ActorVisualKey),ecs::ECS_ARCHETYPE},uint32_t(sizeof(appearance_fields)/sizeof(*appearance_fields)),false,valid_appearance};
constexpr schema::Property equipment_fields[]{
    {"actor","Projected actor stable identity",schema::PropertyType::u64,offsetof(VisualEquipmentRow,actor),0},
    {"slot","Authored equipment slot ordinal",schema::PropertyType::u32,offsetof(VisualEquipmentRow,slot),0},
    {"resource","Authored resource ordinal",schema::PropertyType::u32,offsetof(VisualEquipmentRow,resource),0}};
bool valid_equipment(const void *p){const auto &r=*static_cast<const VisualEquipmentRow *>(p);return r.actor&&r.slot!=UINT32_MAX&&r.resource!=UINT32_MAX;}
constexpr schema::Schema equipment{"veinbash.view.equipped","Visible occupied equipment",equipment_fields,nullptr,
    {sizeof(VisualEquipmentRow),alignof(VisualEquipmentRow),ecs::ECS_ARCHETYPE},3,false,valid_equipment};
template<class T>bool reserve(T **rows,uint32_t *capacity,uint32_t required,uint32_t limit){
    if(required>limit)return false;
    if(required<=*capacity)return true;
    uint32_t n=*capacity?*capacity:1;
    while(n<required)n=n>limit/2?limit:n*2;
    if(size_t(n)>SIZE_MAX/sizeof(T))return false;
    auto *next=static_cast<T *>(realloc(*rows,size_t(n)*sizeof(T)));if(!next)return false;
    *rows=next;*capacity=n;return true;
}
bool append(VisualEquipmentList &list,uint32_t limit,VisualEquipmentRow row){
    if(list.count>=limit||!reserve(&list.rows,&list.capacity,list.count+1,limit))return false;
    list.rows[list.count++]=row;return true;
}
struct Gather {VisualEquipmentList *list;uint32_t limit,resources;uint64_t actor;};
bool collect_slot(void *opaque,uint32_t slot,uint32_t resource){
    auto &g=*static_cast<Gather *>(opaque);
    return resource<g.resources&&append(*g.list,g.limit,{g.actor,slot,resource});
}
bool populate(ecsdb::Draft *draft,const ecsdb::SnapshotEntity &row,void *opaque){
    const auto &list=*static_cast<const VisualEquipmentList *>(opaque);
    return row.id&&row.id<=list.count&&ecsdb::draft_set_native(draft,0,list.rows+row.id-1);
}
struct Decode {VisualEquipmentList *list;uint32_t limit;};
bool visit(uint64_t id,ecsdb::Draft *draft,void *opaque){
    auto &d=*static_cast<Decode *>(opaque);const auto *row=static_cast<const VisualEquipmentRow *>(ecsdb::draft_value(draft,equipment.key));
    if(!row||id!=uint64_t(d.list->count)+1)return false;
    if(d.list->count){const auto &previous=d.list->rows[d.list->count-1];
        if(row->actor<previous.actor||(row->actor==previous.actor&&row->slot<=previous.slot))return false;}
    return append(*d.list,d.limit,*row);
}
}
const schema::Schema &actor_visual_key_schema(){return appearance;}
const schema::Schema &visual_equipment_schema(){return equipment;}
void visual_equipment_list_destroy(VisualEquipmentList *list){if(list){free(list->rows);*list={};}}
ecsdb::Database *visual_equipment_catalog(){const schema::Schema *schemas[]{&equipment};return ecsdb::database_catalog(schemas,1,sizeof(VisualEquipmentRow)+alignof(VisualEquipmentRow));}
struct VisualEquipmentWriter {ecsdb::Database *db;ecsdb::Draft *draft;VisualEquipmentList values;ecsdb::SnapshotEntity *rows;uint32_t row_capacity,limit;};
VisualEquipmentWriter *visual_equipment_writer_create(uint32_t limit){
    if(!limit)return nullptr;
    auto *w=static_cast<VisualEquipmentWriter *>(calloc(1,sizeof(VisualEquipmentWriter)));if(!w)return nullptr;
    w->limit=limit;w->db=visual_equipment_catalog();if(w->db)w->draft=ecsdb::draft_create(w->db);
    if(!w->draft){visual_equipment_writer_destroy(w);return nullptr;}return w;
}
void visual_equipment_writer_destroy(VisualEquipmentWriter *w){
    if(w){ecsdb::draft_destroy(w->draft);ecsdb::database_destroy(w->db);visual_equipment_list_destroy(&w->values);free(w->rows);free(w);}
}
bool visual_equipment_encode(VisualEquipmentWriter *w,const MatchRuntime &m,uint64_t signature,
                             const ecsdb::SnapshotEntity *owned,uint32_t own_count,const ecsdb::SnapshotEntity *foreign,uint32_t foreign_count,
                             void *wire,size_t capacity,size_t *written){
    if(!w||(own_count&&!owned)||(foreign_count&&!foreign)||!written)return false;
    *written=0;w->values.count=0;const auto *ledger=logistics_inventory(m.logistics);
    uint32_t a=0,b=0;
    while(a<own_count||b<foreign_count){
        const auto &row=b==foreign_count||(a<own_count&&owned[a].id<foreign[b].id)?owned[a++]:foreign[b++];
        if(!world_motion(m.world,row.entity)||!inventory_has_container(ledger,row.entity))continue;
        Gather g{&w->values,w->limit,m.world.content->resource_count,row.id};const auto first=w->values.count;
        if(!inventory_visit_equipped(ledger,row.entity,collect_slot,&g))return false;
        const auto n=w->values.count-first;if(!n)continue;
        auto *items=w->values.rows+first;
        algorithm::heap_sort(items,n,[](const auto &x,const auto &y){return x.slot<y.slot;});
        for(uint32_t i=1;i<n;++i)if(items[i-1].slot==items[i].slot)return false;
    }
    if(!reserve(&w->rows,&w->row_capacity,w->values.count,w->limit))return false;
    for(uint32_t i=0;i<w->values.count;++i)w->rows[i]={uint64_t(i)+1,{}};
    return ecsdb::snapshot_encode_drafts(w->draft,signature,m.tick,w->rows,w->values.count,populate,&w->values,wire,capacity,written)==ecsdb::SNAPSHOT_OK;
}
bool visual_equipment_decode(ecsdb::Draft *draft,const void *wire,size_t size,uint64_t signature,uint64_t tick,uint32_t limit,VisualEquipmentList *candidate){
    if(!draft||!candidate)return false;
    candidate->count=0;Decode d{candidate,limit};ecsdb::SnapshotMetadata meta{};
    return ecsdb::snapshot_visit(draft,wire,size,signature,limit,visit,&d,&meta)==ecsdb::SNAPSHOT_OK&&meta.tick==tick&&meta.entity_count==candidate->count;
}
}
