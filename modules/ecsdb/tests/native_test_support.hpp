#pragma once
#include "veingine/ecsdb/native.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/schedule/schedule.hpp"
#include <stdio.h>
#include <stdlib.h>

namespace veingine::ecsdb::test {
struct alignas(128) Score {uint32_t value,unreflected;};
inline constexpr Score initial{3,42};
inline constexpr schema::Property fields[]{{"value","Value",schema::PropertyType::u32,offsetof(Score,value),0}};
inline bool valid(const void *p){return p&&uintptr_t(p)%alignof(Score)==0&&static_cast<const Score *>(p)->value<=100;}
inline constexpr schema::Schema score{"score","Score",fields,&initial,{sizeof(Score),alignof(Score),ecs::ECS_ARCHETYPE},1,false,valid};
inline constexpr schema::Schema tag{"tag","Tag",nullptr,nullptr,{0,1,ecs::ECS_SPARSE},0,false};
inline void check(bool yes,const char *label){if(!yes){fprintf(stderr,"Native ECSDB: %s\n",label);exit(1);}}
struct Fixture {ecs::EcsWorld *ecs{};Database *db{};ecs::EcsComponent score{},tag{};};
inline Fixture create(){
    Fixture f{};f.ecs=ecs::ecs_create({4,8,16});
    check(f.ecs&&ecs::ecs_register(f.ecs,score.storage,&f.score)==ecs::ECS_OK&&
          ecs::ecs_register(f.ecs,tag.storage,&f.tag)==ecs::ECS_OK&&ecs::ecs_require(f.ecs,f.score,f.tag)==ecs::ECS_OK,"register score/tag requirement");
    const Binding bindings[]{{&score,f.score},{&tag,f.tag}};
    f.db=database_create(f.ecs,bindings,2,4096);check(f.db,"registry");return f;
}
inline void destroy(Fixture &f){database_destroy(f.db);ecs::ecs_destroy(f.ecs);}
inline const Score *get(const Fixture &f,vng_entity entity){
    return static_cast<const Score *>(ecs::ecs_get_const(f.ecs,{entity.index,entity.generation},f.score));
}
inline bool fixed(ecs::EcsWorld *,const schedule::SystemFrame &frame,void *user){
    return frame.phase==schedule::Phase::Fixed&&frame.tick&&
        native_session_tick(static_cast<NativeSession *>(user),frame.tick->step_ns)==VNG_OK;
}
} // namespace veingine::ecsdb::test
