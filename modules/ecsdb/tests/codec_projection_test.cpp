#include "veingine/ecsdb/snapshot.hpp"
#include "veingine/ecs/access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace d=veingine::ecsdb;
namespace {
void check(bool ok,const char *label){if(!ok){fprintf(stderr,"ECSDB codec projection: %s\n",label);exit(1);}}
bool valid(const void *p){return *static_cast<const uint32_t *>(p)!=UINT32_MAX;}
constexpr uint32_t schemas_count=256;
constexpr s::Property field{"value","Value",s::PropertyType::u32,0,0};
constexpr uint32_t reflected[]{0,5,11,19};
constexpr uint32_t runtime_count=3;
}
int main(){
    auto *w=e::ecs_create({8,schemas_count+runtime_count,8});
    check(w,"world");
    s::Schema schemas[schemas_count]{};
    char keys[schemas_count][24]{};
    d::Binding bindings[schemas_count]{};
    e::EcsAccess access[schemas_count]{};
    for(uint32_t i=0;i<schemas_count;++i){
        snprintf(keys[i],sizeof(keys[i]),"schema_%08u",schemas_count-1-i);
        const bool tagged=i==19;
        schemas[i]={keys[i],keys[i],tagged?nullptr:&field,nullptr,
                    {tagged?0u:sizeof(uint32_t),tagged?1u:alignof(uint32_t),i%2?e::ECS_SPARSE:e::ECS_ARCHETYPE},
                    tagged?0u:1u,false,tagged?nullptr:valid};
        e::EcsComponent id{};
        check(e::ecs_register(w,schemas[i].storage,&id)==e::ECS_OK&&id==i,"reverse native registration");
        bindings[i]={&schemas[i],id};access[i]={id,e::EcsAccessMode::Read};
    }
    e::EcsComponent local{},local_sparse{},foreign{};
    check(e::ecs_register(w,{0,1,e::ECS_ARCHETYPE},&local)==e::ECS_OK&&
          e::ecs_register(w,{0,1,e::ECS_SPARSE},&local_sparse)==e::ECS_OK&&
          e::ecs_register(w,{0,1,e::ECS_SPARSE},&foreign)==e::ECS_OK,"runtime tags");
    auto *db=d::database_create(w,bindings,schemas_count,schemas_count*sizeof(uint32_t));
    auto *draft=d::draft_create(db);
    check(db&&draft,"registry and oracle");
    e::EcsEntity subject{},other{},empty{},dense{};
    const e::EcsComponent ids[]{0,5,11,19,local,local_sparse};
    check(e::ecs_spawn(w,{ids,6},&subject)==e::ECS_OK&&e::ecs_spawn(w,{&foreign,1},&other)==e::ECS_OK&&
          e::ecs_spawn(w,{},&empty)==e::ECS_OK,"actual mixed and foreign membership");
    e::EcsComponent all[schemas_count]{};
    for(uint32_t i=0;i<schemas_count;++i)all[i]=i;
    for(uint32_t i:reflected){
        const uint32_t value=i+101;
        if(i!=19)check(e::ecs_set(w,subject,i,&value)==e::ECS_OK,"native payload");
        check(d::draft_set_native(draft,schemas_count-1-i,i==19?nullptr:&value),"canonical oracle field");
    }
    e::EcsComponent scratch[6]{};
    uint32_t count=123;
    check(e::ecs_entity_components(w,subject,scratch,6,schemas_count+runtime_count,&count)==e::ECS_OK&&count==6,"actual bounded projection");
    bool seen[6]{};
    for(uint32_t i=0;i<count;++i){
        uint32_t j=0;while(j<6&&ids[j]!=scratch[i])++j;
        check(j<6&&!seen[j],"exact unique projection");seen[j]=true;
    }
    check(e::ecs_entity_components(w,subject,scratch,5,schemas_count+runtime_count,&count)==e::ECS_LIMIT&&!count,
          "capacity without partial count");
    check(e::ecs_entity_components(w,subject,scratch,6,1,&count)==e::ECS_LIMIT&&!count,"candidate budget");
    check(e::ecs_entity_components(w,empty,nullptr,0,schemas_count+runtime_count,&count)==e::ECS_OK&&!count,"empty projection");
    uint8_t expected[4096]{},actual[4096]{};size_t n{},m{};
    check(d::draft_encode(draft,expected,sizeof(expected),&n)&&
          d::entity_encode(db,subject,actual,sizeof(actual),&m)&&m==n&&!memcmp(expected,actual,n),"canonical bytes match draft oracle");
    for(size_t limit=0;limit<n;++limit){
        m=123;check(!d::entity_encode(db,subject,actual,limit,&m)&&!m,"every short output rejected");
    }
    check(e::ecs_lock_read(w),"exclusive read phase");
    check(d::entity_encode(db,subject,actual,sizeof(actual),&m)&&m==n&&!memcmp(expected,actual,n),"read phase bytes");
    e::ecs_unlock_read(w);
    check(e::ecs_lock_structure(w),"checked scope barrier");
    e::EcsAccessScope scope{};
    check(e::ecs_access_begin(&scope,w,access,schemas_count),"all reflected reads declared");
    if(e::ecs_access_checks_enabled)
        check(e::ecs_entity_components(w,subject,scratch,6,schemas_count+runtime_count,&count)==e::ECS_LIMIT&&!count,
              "checked scope projection is unavailable without violation");
    check(d::entity_encode(db,subject,actual,sizeof(actual),&m)&&m==n&&!memcmp(expected,actual,n)&&e::ecs_access_end(&scope),
          "checked scan preserves exact bytes without requiring runtime-only type");
    if(e::ecs_access_checks_enabled){
        check(e::ecs_access_begin(&scope,w,access,1),"one declared read");
        check(d::entity_encode(db,subject,actual,sizeof(actual),&m)&&m<n&&!e::ecs_access_end(&scope),
              "checked scan still reports undeclared membership and omits unavailable rows");
    }
    e::ecs_unlock_structure(w);
    // The full envelope uses this same entity codec. The draft path remains
    // an independent canonical reference for both mixed and empty rows.
    const d::SnapshotEntity rows[]{{1,subject},{2,empty}};
    auto populate=[](d::Draft *out,const d::SnapshotEntity &row,void *){
        if(row.id==2)return true;
        for(uint32_t i:reflected){
            const uint32_t value=i+101;
            if(!d::draft_set_native(out,schemas_count-1-i,i==19?nullptr:&value))return false;
        }
        return true;
    };
    check(d::snapshot_encode_drafts(draft,7,9,rows,2,populate,nullptr,expected,sizeof(expected),&n)==d::SNAPSHOT_OK&&
          d::snapshot_encode(db,7,9,rows,2,actual,sizeof(actual),&m)==d::SNAPSHOT_OK&&
          m==n&&!memcmp(expected,actual,n),"mixed and empty snapshot matches draft envelope");
    check(d::snapshot_encode(db,7,9,rows,2,actual,n-1,&m)==d::SNAPSHOT_LIMIT&&!m,"snapshot capacity status");
    const uint32_t invalid=UINT32_MAX,restored=101;
    check(e::ecs_set(w,subject,0,&invalid)==e::ECS_OK&&!d::entity_encode(db,subject,actual,sizeof(actual),&m)&&!m&&
          e::ecs_set(w,subject,0,&restored)==e::ECS_OK,"native domain validation unchanged");
    check(e::ecs_spawn(w,{all,schemas_count},&dense)==e::ECS_OK,"large composition fallback");
    d::draft_reset(draft);
    for(uint32_t i=0;i<schemas_count;++i){
        const uint32_t zero=0;
        check(d::draft_set_native(draft,schemas_count-1-i,i==19?nullptr:&zero),"wide oracle");
    }
    check(d::draft_encode(draft,expected,sizeof(expected),&n)&&d::entity_encode(db,dense,actual,sizeof(actual),&m)&&
          m==n&&!memcmp(expected,actual,n),"oversized actual composition exact fallback");
    check(e::ecs_despawn(w,subject)==e::ECS_OK&&e::ecs_spawn(w,{ids,6},&other)==e::ECS_OK&&
          e::ecs_entity_components(w,subject,scratch,6,schemas_count+runtime_count,&count)==e::ECS_INVALID&&!count&&
          !d::entity_encode(db,subject,actual,sizeof(actual),&m)&&!m,"stale generation cannot project or encode");
    d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
    puts("ECSDB codec projection: canonical mixed/foreign/tag/wide, read phases, checked access and limits PASS");
}
