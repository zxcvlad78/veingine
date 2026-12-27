#include "veingine/level/document.hpp"
#include "veingine/ecs/access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace l=veingine::level;
namespace e=veingine::ecs;
namespace s=veingine::schema;
namespace {
constexpr uint32_t types=192,foreign_count=128,wide_count=80;
constexpr uint32_t default_value=17;
constexpr s::Property field{"value","Value",s::PropertyType::u32,0,0};
bool valid(const void *p){return *static_cast<const uint32_t *>(p)!=UINT32_MAX;}
bool tag(uint32_t i){return i%7==0&&i!=types-1;}
void check(bool ok,const char *label){if(!ok){fprintf(stderr,"level writer projection: %s\n",label);exit(1);}}
bool equal_files(const char *a,const char *b){
    FILE *left=fopen(a,"rb"),*right=fopen(b,"rb");
    if(!left||!right){if(left)fclose(left);if(right)fclose(right);return false;}
    unsigned char x[512],y[512];bool same=true;
    for(;;){
        const size_t n=fread(x,1,sizeof(x),left),m=fread(y,1,sizeof(y),right);
        if(n!=m||memcmp(x,y,n)){same=false;break;}
        if(n<sizeof(x)){same=!ferror(left)&&!ferror(right);break;}
    }
    const int lc=fclose(left),rc=fclose(right);return same&&!lc&&!rc;
}
int compare_access(const void *a,const void *b){
    const auto x=static_cast<const e::EcsAccess *>(a)->component,y=static_cast<const e::EcsAccess *>(b)->component;
    return x<y?-1:x>y?1:0;
}
}
int main(){
    s::Schema schemas[types]{},reordered[types]{};
    char keys[types][24]{};
    for(uint32_t i=0;i<types;++i){
        snprintf(keys[i],sizeof(keys[i]),"schema_%08u",types-1-i);
        schemas[i]={keys[i],keys[i],tag(i)?nullptr:&field,tag(i)?nullptr:&default_value,
                    {tag(i)?0u:sizeof(uint32_t),tag(i)?1u:alignof(uint32_t),i==1?e::ECS_ARCHETYPE:e::ECS_SPARSE},
                    tag(i)?0u:1u,i==types-1,tag(i)?nullptr:valid};
        reordered[types-1-i]=schemas[i];
    }
    auto *doc=l::document_create(4,0,1,foreign_count,1,schemas,types);
    auto *target=l::document_create(4,0,0,0,0,reordered,types);
    check(doc&&target,"documents");
    const uint32_t builtins=l::document_schema_count(doc)-types;
    l::Object root{},child{};
    strcpy(root.name,"Root");strcpy(root.mesh,"meshes/root.mesh");
    root.transform.translation.x=3;
    l::ObjectId first{},second{};
    check(l::document_add(doc,root,&first),"root");
    strcpy(child.name,"Child");child.parent=first;child.transform.translation.x=2;
    check(l::document_add(doc,child,&second),"child");
    constexpr uint32_t selected[]{1,63,126};
    for(uint32_t i:selected)check(l::document_component_add(doc,first,builtins+i),"sparse mixed composition");
    check(l::document_property_set(doc,first,builtins+1,0,"89"),"actual authored value");
    for(uint32_t i=0;i<wide_count;++i)check(l::document_component_add(doc,second,builtins+i),"wide composition");
    char dir[]="/tmp/veingine-writer-projection-XXXXXX";
    check(mkdtemp(dir),"temp directory");
    char baseline[128]{},again[128]{};
    snprintf(baseline,sizeof(baseline),"%s/baseline.vein",dir);
    snprintf(again,sizeof(again),"%s/again.vein",dir);
    check(l::document_save(doc,baseline),"mixed projection and wide fallback");
    auto *w=l::document_world(doc);
    e::EcsEntity first_entity{},foreign_entity{};
    check(l::document_entity(doc,first,&first_entity),"native root");
    e::EcsComponent foreign[foreign_count]{};
    for(auto &id:foreign)check(e::ecs_register(w,{0,1,e::ECS_SPARSE},&id)==e::ECS_OK,"runtime tags");
    check(e::ecs_spawn(w,{foreign,foreign_count},&foreign_entity)==e::ECS_OK&&
          e::ecs_add(w,first_entity,foreign[0],nullptr)==e::ECS_OK,"foreign active pools and native-only attachment");
    check(l::document_save(doc,again)&&equal_files(baseline,again),"foreign budget fallback preserves exact wire");
    check(e::ecs_despawn(w,foreign_entity)==e::ECS_OK&&l::document_save(doc,again)&&equal_files(baseline,again),
          "runtime-only actual tag ignored by bounded projection");
    e::EcsComponent required{},value{};
    check(l::document_component_id(doc,builtins+types-1,&required)&&l::document_component_id(doc,builtins+1,&value),
          "actual native IDs");
    check(e::ecs_remove(w,first_entity,required)==e::ECS_OK,"invalid required membership fixture");
    check(!l::document_save(doc,again)&&equal_files(baseline,again),"projection required rejection leaves existing file intact");
    check(e::ecs_add(w,first_entity,required,&default_value)==e::ECS_OK,"restore required");
    const uint32_t invalid=UINT32_MAX,restored=89;
    check(e::ecs_set(w,first_entity,value,&invalid)==e::ECS_OK&&!l::document_save(doc,again)&&equal_files(baseline,again),
          "native schema validation remains atomic on disk");
    check(e::ecs_set(w,first_entity,value,&restored)==e::ECS_OK,"restore value");
    check(e::ecs_lock_read(w),"exclusive read phase");
    check(l::document_save(doc,again)&&equal_files(baseline,again),"bounded projection read phase");
    e::ecs_unlock_read(w);
    e::EcsAccess access[types+4]{};
    check(builtins==4,"fixture builtin count");
    for(uint32_t i=0;i<types+builtins;++i){
        check(l::document_component_id(doc,i,&access[i].component),"declared native component");
        access[i].mode=e::EcsAccessMode::Read;
    }
    qsort(access,types+builtins,sizeof(*access),compare_access);
    check(e::ecs_lock_structure(w),"checked access barrier");
    e::EcsAccessScope scope{};
    check(e::ecs_access_begin(&scope,w,access,types+builtins),"declared authored schema scope");
    check(l::document_save(doc,again)&&equal_files(baseline,again)&&e::ecs_access_end(&scope),
          "scope fallback respects declared authored reads, no runtime-only read");
    if(e::ecs_access_checks_enabled){
        check(e::ecs_access_begin(&scope,w,access,types+builtins-1),"undeclared required member");
        check(!l::document_save(doc,again)&&!e::ecs_access_end(&scope)&&equal_files(baseline,again),
              "checked fallback does not bypass missing declaration");
    }
    e::ecs_unlock_structure(w);
    check(l::document_load(target,again)&&l::document_count(target)==2&&e::ecs_entity_count(l::document_world(target))==2,
          "roundtrip excludes runtime-only state");
    l::Object loaded{};
    check(l::document_get(target,second,&loaded)&&loaded.parent==first&&loaded.transform.translation.x==2,
          "stable parent adapter");
    for(uint32_t i=0;i<types;++i){
        const uint32_t index=builtins+types-1-i;
        bool expected_first=i==types-1;
        for(uint32_t j:selected)expected_first|=i==j;
        check(l::document_component_present(target,first,index)==expected_first&&
              l::document_component_present(target,second,index)==(i<wide_count||i==types-1),"reordered authored composition");
    }
    char text[24]{};
    check(l::document_property_text(target,first,builtins+types-2,0,text,sizeof(text))&&!strcmp(text,"89"),
          "reordered native value");
    l::document_destroy(doc);l::document_destroy(target);
    unlink(baseline);unlink(again);rmdir(dir);
    puts("Level V3 writer projection: mixed/wide/foreign/scoped, required and value atomic failure, exact wire PASS");
}
