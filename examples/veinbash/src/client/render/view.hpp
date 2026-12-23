#pragma once
#include "client/app/state.hpp"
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
// Query the same authoritative transform + typed record for both visible
// entity families. No per-element allocation, copying or virtual dispatch.
template<typename T, typename F> void visit_spatial(Client &c,ecs::EcsComponent component,F f){
    const ecs::EcsComponent ids[]{c.world.scene.local,component};
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(c.world.ecs,{ids,2},{},&query)!=ecs::ECS_OK)return;
    while(ecs::ecs_query_next(&query,&batch)==ecs::ECS_OK){
        size_t st{},sv{};
        const auto *positions=static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch,ids[0],&st));
        const auto *values=static_cast<const T *>(ecs::ecs_batch_column(&batch,ids[1],&sv));
        if(!positions||!values||st!=sizeof(scene::Transform)||sv!=sizeof(T))return;
        for(uint32_t i=0;i<batch.count;++i)f(batch.entities[i],values[i],positions[i]);
    }
}
template<typename F> void visit_actors(Client &c,F f){ visit_spatial<Actor>(c,c.world.actor,f); }
template<typename F> void visit_buildings(Client &c,F f){ visit_spatial<Building>(c,c.world.building,f); }
} // namespace veingine::examples::veinbash::client
