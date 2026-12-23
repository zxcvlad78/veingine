#pragma once
#include "client_state.hpp"
#include "veingine/ecs/query.hpp"

namespace veingine::examples::veinbash::client {
float current_sight(const Client &);
bool surveyed(const Client &,float x,float z);
bool combat_visible(void *,ecs::EcsEntity owner,ecs::EcsEntity target);
bool fog_present(Client &);
bool camera_view(Client &);
bool camera_pose(Client &);
bool camera_hierarchy(Client &);
bool camera(Client &);
bool project(Client &,scene::Vec3,r3::ScreenPoint3D *);
bool project_ground(Client &,float x,float z,r3::ScreenPoint3D *,float offset=0);
bool ground(Client &,float x,float y,float *gx,float *gz);
const r3::Bounds3D *actor_bounds(Client &,const Actor &);
scene::Vec3 actor_center(Client &,const Actor &,const scene::Transform &);
ecs::EcsEntity pick(Client &,float x,float y,double *hit_depth=nullptr,bool hostile=false);
const Building *owned_building(Client &,ecs::EcsEntity);
ecs::EcsEntity pick_building(Client &,float x,float y,double *hit_depth=nullptr);
bool deposit_available(Client &,uint32_t);
uint32_t pick_deposit(Client &,float x,float y,double *hit_depth=nullptr);
template <typename F> void visit_actors(Client &c, F f) {
    const ecs::EcsComponent ids[]{c.world.scene.local, c.world.actor};
    ecs::EcsQuery q{};
    ecs::EcsBatch b{};
    if (ecs::ecs_query_begin(c.world.ecs, {ids, 2}, {}, &q) != ecs::ECS_OK)
        return;
    while (ecs::ecs_query_next(&q, &b) == ecs::ECS_OK) {
        size_t sa{}, st{};
        auto *values = static_cast<const Actor *>(ecs::ecs_batch_column(&b, c.world.actor, &sa));
        auto *positions =
            static_cast<const scene::Transform *>(ecs::ecs_batch_column(&b, c.world.scene.local, &st));
        if (!values || !positions || sa != sizeof(Actor) || st != sizeof(scene::Transform))
            return;
        for (uint32_t i = 0; i < b.count; ++i)
            f(b.entities[i], values[i], positions[i]);
    }
}
template<typename F> void visit_buildings(Client &c,F f){
    const ecs::EcsComponent ids[]{c.world.scene.local,c.world.building};
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(c.world.ecs,{ids,2},{},&query)!=ecs::ECS_OK)return;
    while(ecs::ecs_query_next(&query,&batch)==ecs::ECS_OK){
        size_t st{},sb{};
        const auto *t=static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch,ids[0],&st));
        const auto *b=static_cast<const Building *>(ecs::ecs_batch_column(&batch,ids[1],&sb));
        if(!t||!b||st!=sizeof(scene::Transform)||sb!=sizeof(Building))return;
        for(uint32_t i=0;i<batch.count;++i)f(batch.entities[i],b[i],t[i]);
    }
}
} // namespace veingine::examples::veinbash::client
