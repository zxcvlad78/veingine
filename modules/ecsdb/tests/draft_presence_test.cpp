#include "veingine/ecsdb/database.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace d=veingine::ecsdb;
namespace {
constexpr uint32_t types=193;
constexpr uint32_t chosen[]{0,62,63,64,65,127,128,129,192};
constexpr s::Property field{"value","Value",s::PropertyType::u32,0,0};
bool valid(const void *p){return *static_cast<const uint32_t *>(p)!=UINT32_MAX;}
bool tag(uint32_t i){return i==63||i==128;}
bool selected(uint32_t i){for(uint32_t id:chosen)if(i==id)return true;return false;}
void check(bool ok,const char *label){if(!ok){fprintf(stderr,"ECSDB draft presence: %s\n",label);exit(1);}}
bool set(d::Draft *draft,uint32_t i,uint32_t value){return d::draft_set_native(draft,i,tag(i)?nullptr:&value);}
}
int main(){
    auto *w=e::ecs_create({8,types,8});
    check(w,"world");
    s::Schema schemas[types]{};
    char keys[types][24]{};
    d::Binding bindings[types]{};
    const s::Schema *catalog[types]{};
    for(uint32_t i=0;i<types;++i){
        snprintf(keys[i],sizeof(keys[i]),"schema_%08u",i);
        schemas[i]={keys[i],keys[i],tag(i)?nullptr:&field,nullptr,
                    {tag(i)?0u:sizeof(uint32_t),tag(i)?1u:alignof(uint32_t),i%2?e::ECS_SPARSE:e::ECS_ARCHETYPE},
                    tag(i)?0u:1u,false,tag(i)?nullptr:valid};
        catalog[i]=&schemas[i];
    }
    for(uint32_t id=0;id<types;++id){
        const uint32_t i=types-1-id; e::EcsComponent native{};
        check(e::ecs_register(w,schemas[i].storage,&native)==e::ECS_OK&&native==id,"reverse native IDs");
        bindings[id]={&schemas[i],id};
    }
    auto *db=d::database_create(w,bindings,types,types*sizeof(uint32_t));
    auto *unbound=d::database_catalog(catalog,types,types*sizeof(uint32_t));
    auto *draft=d::draft_create(db);auto *portable=d::draft_create(unbound);
    check(db&&unbound&&draft&&portable&&d::database_signature(db)==d::database_signature(unbound),"same canonical schema");
    check(d::database_catalog(catalog,0,0)==nullptr,"zero schema registry remains unsupported");
    // Write in descending ordinal order, including both sides of word boundaries.
    for(uint32_t n=sizeof(chosen)/sizeof(chosen[0]);n;--n)
        check(set(draft,chosen[n-1],chosen[n-1]+10),"selected bit");
    check(set(draft,64,999),"idempotent overwrite");
    const uint32_t rejected=UINT32_MAX;
    check(!d::draft_set_native(draft,64,&rejected)&&!d::draft_add(draft,keys[64])&&
          *static_cast<const uint32_t *>(d::draft_value(draft,uint32_t(64)))==999,"failed overwrite and duplicate preserve value");
    check(!d::draft_property(draft,keys[66],"value","12")&&!d::draft_value(draft,uint32_t(66)),"absent neighboring bit");
    uint8_t expected[4096]{},actual[4096]{};size_t n{},m{};
    check(d::draft_encode(draft,expected,sizeof(expected),&n)&&d::draft_reserve_with(draft,{},4)==e::ECS_OK&&
          e::ecs_entity_count(w)==0,"reserve actual sparse composition");
    e::EcsEntity subject{};
    check(d::draft_spawn(draft,&subject)==e::ECS_OK&&d::entity_encode(db,subject,actual,sizeof(actual),&m)&&
          m==n&&!memcmp(expected,actual,n),"draft and live canonical bytes");
    for(uint32_t i=0;i<types;++i){
        check(e::ecs_has(w,subject,types-1-i)==selected(i),"precise neighboring membership");
        if(selected(i)&&!tag(i)){
            const auto *v=static_cast<const uint32_t *>(e::ecs_get_const(w,subject,types-1-i));
            check(v&&*v==(i==64?999:i+10),"native payload");
        }
    }
    check(d::draft_decode(portable,expected,n)&&d::draft_encode(portable,actual,sizeof(actual),&m)&&
          m==n&&!memcmp(expected,actual,n),"unbound catalog exact roundtrip");
    for(uint32_t i=0;i<types;++i)check(bool(d::draft_value(portable,i))==selected(i),"catalog membership");
    e::EcsEntity absent{};
    check(d::draft_spawn(portable,&absent)==e::ECS_INVALID,"catalog does not own world");
    // Invalid output capacity leaves source intact; invalid input clears all bits.
    for(size_t limit=0;limit<n;++limit){
        check(!d::draft_encode(draft,actual,limit,&m)&&!m,"short output");
        check(!d::draft_decode(portable,expected,limit),"short input");
        for(uint32_t i=0;i<types;++i)check(!d::draft_value(portable,i),"failed decode clears complete bitmap");
    }
    check(d::draft_encode(draft,actual,sizeof(actual),&m)&&m==n&&!memcmp(expected,actual,n),"original draft survives output failure");
    d::draft_reset(draft);
    for(uint32_t i=0;i<types;++i)check(!d::draft_value(draft,i),"reset all words");
    check(d::draft_encode(draft,actual,sizeof(actual),&m)&&m==16,"empty wire still canonical");
    for(uint32_t i=0;i<types;++i)check(set(draft,i,i+20),"dense bitmap including final partial word");
    check(d::draft_encode(draft,expected,sizeof(expected),&n)&&d::draft_decode(portable,expected,n)&&
          d::draft_encode(portable,actual,sizeof(actual),&m)&&m==n&&!memcmp(expected,actual,n),"wide dense wire");
    check(d::draft_spawn(draft,&subject)==e::ECS_OK&&d::entity_encode(db,subject,actual,sizeof(actual),&m)&&
          m==n&&!memcmp(expected,actual,n),"wide spawn matches portable wire");
    d::draft_reset(draft);
    check(set(draft,192,42)&&d::draft_encode(draft,expected,sizeof(expected),&n)&&
          d::draft_decode(portable,expected,n),"reuse last partial word after dense state");
    for(uint32_t i=0;i<types;++i)check(bool(d::draft_value(portable,i))==(i==192),"no stale carry from dense state");
    d::draft_destroy(portable);d::database_destroy(unbound);
    d::draft_destroy(draft);d::database_destroy(db);e::ecs_destroy(w);
    puts("ECSDB draft presence: sparse/dense, word boundaries, reset/reuse, native and catalog exact bytes PASS");
}
