#include "veingine/ecsdb/snapshot.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace d=veingine::ecsdb;
namespace {
void check(bool ok,const char *label){if(!ok){fprintf(stderr,"ECSDB snapshot: %s\n",label);exit(1);}}
struct NativeA {uint64_t amount;bool active;};
struct NativeB {bool active;uint64_t amount;};
constexpr s::Property fields_a[]{
    {"amount","Amount",s::PropertyType::u64,offsetof(NativeA,amount),0},
    {"active","Active",s::PropertyType::boolean,offsetof(NativeA,active),0}};
constexpr s::Property fields_b[]{
    {"amount","Amount",s::PropertyType::u64,offsetof(NativeB,amount),0},
    {"active","Active",s::PropertyType::boolean,offsetof(NativeB,active),0}};
constexpr s::Schema state_a{"state","State",fields_a,nullptr,{sizeof(NativeA),alignof(NativeA),e::ECS_ARCHETYPE},2,false};
constexpr s::Schema state_b{"state","State",fields_b,nullptr,{sizeof(NativeB),alignof(NativeB),e::ECS_SPARSE},2,false};
constexpr s::Schema tag{"tag","Tag",nullptr,nullptr,{0,1,e::ECS_ARCHETYPE},0,false};
constexpr uint64_t content_signature=0x12345678, tick=123,first_id=9,second_id=83;
struct Candidate {d::SnapshotEntity rows[2];uint32_t count;bool reject;};
bool restore(uint64_t id,d::Draft *row,void *opaque){
    auto &c=*static_cast<Candidate *>(opaque);if(c.count>=2)return false;
    if(c.reject&&c.count==1)return false;
    const auto *state=static_cast<const NativeB *>(d::draft_value(row,"state"));
    const bool tagged=d::draft_value(row,"tag")!=nullptr;
    if(!state||!state->active||state->amount!=(id==first_id?UINT64_MAX:21)||tagged!=(id==first_id))return false;
    e::EcsEntity entity{};if(d::draft_spawn(row,&entity)!=e::ECS_OK)return false;
    c.rows[c.count++]={id,entity};return true;
}
}
int main(){
    auto *source=e::ecs_create({8,8,8});auto *destination=e::ecs_create({8,8,8});
    check(source&&destination,"worlds");
    // Deliberately different native component IDs, storage kind and field offsets.
    e::EcsComponent source_state{},source_tag{},dest_state{},dest_tag{},unreflected{};
    check(e::ecs_register(source,state_a.storage,&source_state)==e::ECS_OK&&
          e::ecs_register(source,tag.storage,&source_tag)==e::ECS_OK&&
          e::ecs_register(destination,tag.storage,&dest_tag)==e::ECS_OK&&
          e::ecs_register(destination,{sizeof(uint64_t),alignof(uint64_t),e::ECS_ARCHETYPE},&unreflected)==e::ECS_OK&&
          e::ecs_register(destination,state_b.storage,&dest_state)==e::ECS_OK,"different registrations");
    const d::Binding source_bindings[]{{&state_a,source_state},{&tag,source_tag}};
    const d::Binding dest_bindings[]{{&tag,dest_tag},{&state_b,dest_state}};
    auto *source_db=d::database_create(source,source_bindings,2,4096);auto *dest_db=d::database_create(destination,dest_bindings,2,4096);
    check(source_db&&dest_db&&d::database_signature(source_db)==d::database_signature(dest_db),"common portable schema");
    e::EcsEntity first{},second{},local_only{};
    const e::EcsComponent first_components[]{source_state,source_tag};
    check(e::ecs_spawn(source,{&source_state,1},&second)==e::ECS_OK&&
          e::ecs_spawn(source,{first_components,2},&first)==e::ECS_OK&&
          e::ecs_spawn(destination,{&unreflected,1},&local_only)==e::ECS_OK,"different local entity ordering");
    const NativeA a{UINT64_MAX,true},b{21,true};
    check(e::ecs_set(source,first,source_state,&a)==e::ECS_OK&&e::ecs_set(source,second,source_state,&b)==e::ECS_OK,"actual source data");
    const d::SnapshotEntity rows[]{{first_id,first},{second_id,second}};
    uint8_t bytes[1024]{},again[1024]{},bad[1024]{};size_t length{},length2{};
    check(d::snapshot_encode(source_db,content_signature,tick,rows,2,bytes,sizeof(bytes),&length)==d::SNAPSHOT_OK&&length,"encode");
    check(d::snapshot_encode(source_db,content_signature,tick,rows,2,again,sizeof(again),&length2)==d::SNAPSHOT_OK&&length2==length&&!memcmp(bytes,again,length),"deterministic bytes");
    check(d::snapshot_encode(source_db,content_signature,tick,rows,2,again,length-1,&length2)==d::SNAPSHOT_LIMIT&&!length2,"capacity failure");
    const s::Schema *projected_schemas[]{&state_b,&tag};
    auto *projected_db=d::database_catalog(projected_schemas,2,4096);auto *projected=d::draft_create(projected_db);
    check(projected_db&&projected,"catalog-only projected draft");
    auto populate=[](d::Draft *draft,const d::SnapshotEntity &row,void *opaque){
        const auto fail=*static_cast<bool *>(opaque);
        if(fail&&row.id==second_id)return false;
        const NativeB value{true,row.id==first_id?UINT64_MAX:uint64_t(21)};
        return d::draft_set_native(draft,0,&value)&&(row.id!=first_id||d::draft_set_native(draft,1,nullptr));
    };
    bool fail=false;
    check(d::snapshot_encode_drafts(projected,content_signature,tick,rows,2,populate,&fail,again,sizeof(again),&length2)==d::SNAPSHOT_OK&&
          length2==length&&!memcmp(bytes,again,length)&&!d::draft_value(projected,uint32_t(0))&&!d::draft_value(projected,uint32_t(1)),"catalog draft exactly matches ordinary snapshot, clears scratch");
    check(d::snapshot_encode_drafts(projected,content_signature,tick,rows,2,populate,&fail,again,length-1,&length2)==d::SNAPSHOT_LIMIT&&!length2,
          "projected short buffer fails closed");
    fail=true;
    check(d::snapshot_encode_drafts(projected,content_signature,tick,rows,2,populate,&fail,again,sizeof(again),&length2)==d::SNAPSHOT_INVALID&&!length2&&
          !d::draft_value(projected,uint32_t(0))&&!d::draft_value(projected,uint32_t(1)),"populate failure leaves no published bytes or stale scratch");
    d::draft_destroy(projected);d::database_destroy(projected_db);
    const d::SnapshotEntity reversed[]{{second_id,second},{first_id,first}},duplicate[]{{first_id,first},{first_id,second}};
    check(d::snapshot_encode(source_db,content_signature,tick,reversed,2,again,sizeof(again),&length2)==d::SNAPSHOT_INVALID&&!length2&&
          d::snapshot_encode(source_db,content_signature,tick,duplicate,2,again,sizeof(again),&length2)==d::SNAPSHOT_INVALID&&!length2,"noncanonical stable IDs rejected");
    auto *draft=d::draft_create(dest_db);check(draft,"bounded reusable draft");
    Candidate c{};d::SnapshotMetadata metadata{44,55,66};
    auto rejected=[&](const void *input,size_t n,uint64_t signature,uint32_t max,d::SnapshotStatus expected){
        check(d::snapshot_visit(draft,input,n,signature,max,restore,&c,&metadata)==expected&&c.count==0&&
              metadata.content_signature==44&&metadata.tick==55&&metadata.entity_count==66&&e::ecs_entity_count(destination)==1,
              "malformed input must not visit any row or mutate live world");
    };
    for(size_t n=0;n<length;++n)rejected(bytes,n,content_signature,2,d::SNAPSHOT_INVALID);
    rejected(bytes,length,content_signature+1,2,d::SNAPSHOT_INVALID);
    rejected(bytes,length,content_signature,1,d::SNAPSHOT_LIMIT);
    memcpy(bad,bytes,length);bad[length]=0;rejected(bad,length+1,content_signature,2,d::SNAPSHOT_INVALID);
    memcpy(bad,bytes,length);bad[0]^=1;rejected(bad,length,content_signature,2,d::SNAPSHOT_INVALID);
    memcpy(bad,bytes,length);bad[length-1]=2;rejected(bad,length,content_signature,2,d::SNAPSHOT_INVALID); // last row invalid boolean
    check(d::snapshot_visit(draft,bytes,length,content_signature,2,nullptr,nullptr,&metadata)==d::SNAPSHOT_OK&&
          metadata.content_signature==content_signature&&metadata.tick==tick&&metadata.entity_count==2&&e::ecs_entity_count(destination)==1,
          "validation-only does not mutate ECS");
    check(d::snapshot_visit(draft,bytes,length,content_signature,2,restore,&c,&metadata)==d::SNAPSHOT_OK&&c.count==2&&
          e::ecs_entity_count(destination)==3&&e::ecs_has(destination,c.rows[0].entity,dest_tag)&&!e::ecs_has(destination,c.rows[1].entity,dest_tag),
          "restored independent composition with caller-owned stable mapping");
    check(d::snapshot_encode(dest_db,content_signature,tick,c.rows,2,again,sizeof(again),&length2)==d::SNAPSHOT_OK&&
          length2==length&&!memcmp(bytes,again,length),"different world, layout and ECS identities roundtrip byte exact");
    check(d::snapshot_encode(source_db,content_signature,0,nullptr,0,again,sizeof(again),&length2)==d::SNAPSHOT_OK&&
          d::snapshot_visit(draft,again,length2,content_signature,0,nullptr,nullptr,&metadata)==d::SNAPSHOT_OK&&!metadata.entity_count&&!metadata.tick,
          "empty snapshot and tick zero");
    check(e::ecs_despawn(source,first)==e::ECS_OK&&d::snapshot_encode(source_db,content_signature,tick,rows,2,again,sizeof(again),&length2)==d::SNAPSHOT_INVALID&&!length2,
          "stale source generation cannot serialize");
    // Rejecting a trusted visitor can only leave an unpublished candidate partial.
    // The codec reports failure, the caller destroys that candidate (not rollback live data).
    Candidate failed{};failed.reject=true;
    check(d::snapshot_visit(draft,bytes,length,content_signature,2,restore,&failed,nullptr)==d::SNAPSHOT_VISITOR_REJECTED&&failed.count==1,
          "candidate visitor failure is explicit");
    d::draft_destroy(draft);d::database_destroy(dest_db);e::ecs_destroy(destination);d::database_destroy(source_db);e::ecs_destroy(source);
    puts("ECSDB snapshot: canonical composition, stable IDs, bounded and whole-envelope validation, cross-world exact roundtrip PASS");
}
