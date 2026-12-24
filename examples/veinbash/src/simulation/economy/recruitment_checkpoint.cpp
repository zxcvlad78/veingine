#include "simulation/economy/recruitment_checkpoint.hpp"
#include "simulation/economy/recruitment_detail.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/query.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using namespace recruitment_detail;
using schema::Property;using schema::PropertyType;
#define FIELD(n,t) {#n,#n,PropertyType::t,offsetof(RecruitmentCheckpointRow,n),0}
constexpr Property fields[]{FIELD(building,u64),FIELD(owner,u64),FIELD(spawned,u64),FIELD(elapsed_ns,u64),
    FIELD(sequence,u32),FIELD(phase,u32),FIELD(status,u32),
    {"recruitment","Recruitment",PropertyType::text,offsetof(RecruitmentCheckpointRow,recruitment),sizeof(RecruitmentCheckpointRow::recruitment)}};
#undef FIELD
bool valid(const void *p){
    const auto &r=*static_cast<const RecruitmentCheckpointRow *>(p);
    return r.building&&r.owner&&r.recruitment[0]&&r.spawned!=r.building&&r.phase<=RECRUITMENT_COMPLETE&&r.status<=RECRUITMENT_CAPACITY&&
        (r.phase==RECRUITMENT_COMPLETE||!r.spawned)&&(r.phase!=RECRUITMENT_COMPLETE||r.status==RECRUITMENT_OK);
}
struct Native {ecs::EcsEntity building;RecruitmentTask task;};
bool decode(const Recruitment *r,const RecruitmentCheckpointRow &row,Native *out){
    const auto &w=*r->world;Native n{};auto &t=n.task;
    if(!schema::schema_value_valid(recruitment_checkpoint_schema,&row)||!economy_recruitment_index(*r->defs,row.recruitment,&t.recruitment))return false;
    n.building=world_resolve_identity(w,row.building);t.owner=world_resolve_identity(w,row.owner);
    const auto &def=r->defs->recruitments[t.recruitment];BuildingView b{};
    if(!world_building_view(w,n.building,&b)||!ecs::ecs_has(w.ecs,t.owner,w.player)||!world_alive(w,n.building)||
       !b.finished||b.definition!=def.building||!inventory_has_container(logistics_inventory(r->logistics),n.building)||
       !def.duration_ns||def.actor>=w.content->actor_count||row.elapsed_ns>def.duration_ns||
       (row.phase==RECRUITMENT_TRAINING&&!owned(r,t.owner,n.building,&b))||
       (row.phase==RECRUITMENT_COMPLETE&&row.elapsed_ns!=def.duration_ns))return false;
    if(row.spawned){
        t.spawned=world_resolve_identity(w,row.spawned);
        if(!t.spawned.generation||world_prefab(w,t.spawned)!=w.content->actors[def.actor])return false;
    }
    t.elapsed_ns=row.elapsed_ns;t.phase=RecruitmentPhase(row.phase);t.status=RecruitmentStatus(row.status);
    *out=n;return true;
}
}
const schema::Schema recruitment_checkpoint_schema{"veinbash.save.recruitment","Recruitment checkpoint",fields,nullptr,
    {sizeof(RecruitmentCheckpointRow),alignof(RecruitmentCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid,1};
bool recruitment_checkpoint_collect(const Recruitment *r,RecruitmentCheckpointRow *rows,uint32_t capacity,uint32_t *count){
    if(count)*count=0;
    if(!r||!count||(capacity&&!rows)||!world_identity_enabled(*r->world))return false;
    const auto &w=*r->world;ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus s{};uint32_t n=0;
    if(ecs::ecs_query_begin(w.ecs,{&r->task,1},{},&q)!=ecs::ECS_OK)return false;
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *tasks=static_cast<const RecruitmentTask *>(ecs::ecs_batch_column_const(&b,r->task,&stride));
        if(!tasks||stride!=sizeof(*tasks)||b.count>capacity-n)return false;
        for(uint32_t i=0;i<b.count;++i,++n){
            const auto &t=tasks[i];auto &row=rows[n];row={};row.sequence=n;
            row.building=world_identity(w,b.entities[i]);row.owner=world_identity(w,t.owner);
            if(t.spawned.generation){row.spawned=world_identity(w,t.spawned);if(!row.spawned&&ecs::ecs_alive(w.ecs,t.spawned))return false;}
            const auto *id=economy_recruitment_key(*r->defs,t.recruitment);if(!id||strlen(id)>=sizeof(row.recruitment))return false;
            strcpy(row.recruitment,id);row.elapsed_ns=t.elapsed_ns;row.phase=t.phase;row.status=t.status;
            if(!schema::schema_value_valid(recruitment_checkpoint_schema,&row))return false;
        }
    }
    if(s!=ecs::ECS_END)return false;
    *count=n;return true;
}
bool recruitment_checkpoint_restore(Recruitment *r,const RecruitmentCheckpointRow *rows,uint32_t count,size_t budget){
    if(!r||(count&&!rows)||count>r->world->max_entities||!world_identity_enabled(*r->world)||!logistics_bootstrap_finished(r->logistics))return false;
    auto &w=*r->world;ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&r->task,1},{},&q)!=ecs::ECS_OK||ecs::ecs_query_next(&q,&b)!=ecs::ECS_END)return false;
    const size_t words=size_t(w.max_entities)/64+(w.max_entities%64!=0);
    if(words>budget/sizeof(uint64_t)||count>(budget-words*sizeof(uint64_t))/sizeof(Native))return false;
    auto *seen=static_cast<uint64_t *>(calloc(words,sizeof(uint64_t)));
    auto *native=count?static_cast<Native *>(calloc(count,sizeof(Native))):nullptr;
    bool ok=seen&&(!count||native);
    for(uint32_t i=0;i<count&&ok;++i){
        ok=rows[i].sequence==i&&decode(r,rows[i],native+i);
        if(ok){const uint32_t idx=native[i].building.index;const uint64_t bit=UINT64_C(1)<<(idx%64);
            if(idx>=w.max_entities||(seen[idx/64]&bit))ok=false;else seen[idx/64]|=bit;}
    }
    if(ok)ok=reserve_capacity(r,count);
    for(uint32_t i=0;i<count&&ok;++i)ok=ecs::ecs_add(w.ecs,native[i].building,r->task,&native[i].task)==ecs::ECS_OK;
    free(native);free(seen);return ok;
}
bool recruitment_checkpoint_claim(const Recruitment *r,CheckpointComponents m){return r&&checkpoint_claim(m,r->task);}
}
