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
const r3::Bounds3D *actor_bounds(Client &,const ActorView &);
scene::Vec3 actor_center(Client &,const ActorView &,const scene::Transform &);
ecs::EcsEntity pick(Client &,float x,float y,double *hit_depth=nullptr,bool hostile=false);
const BuildingView *owned_building(Client &,ecs::EcsEntity,BuildingView *);
bool owned_building(Client &,ecs::EcsEntity);
ecs::EcsEntity pick_building(Client &,float x,float y,double *hit_depth=nullptr);
bool deposit_available(Client &,uint32_t);
uint32_t pick_deposit(Client &,float x,float y,double *hit_depth=nullptr);
// Iterate native capability membership; temporary catalog views are never ECS storage.
template<typename T,typename F> void visit_spatial(Client &c,ecs::EcsComponent component,F f){
    const ecs::EcsComponent ids[]{c.world.scene.local,component};ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(c.world.ecs,{ids,2},{},&query)!=ecs::ECS_OK)return;
    while(ecs::ecs_query_next(&query,&batch)==ecs::ECS_OK){
        size_t stride{};const auto *positions=static_cast<const scene::Transform *>(ecs::ecs_batch_column(&batch,c.world.scene.local,&stride));
        if(!positions||stride!=sizeof(scene::Transform))return;
        for(uint32_t i=0;i<batch.count;++i){T value{};
            if constexpr (__is_same(T,ActorView)){if(!world_actor_view(c.world,batch.entities[i],&value))continue;}
            else {if(!world_building_view(c.world,batch.entities[i],&value))continue;}
            f(batch.entities[i],value,positions[i]);
        }
    }
}
template<typename F> void visit_actors(Client &c,F f){visit_spatial<ActorView>(c,c.world.motion,f);}
template<typename F> void visit_buildings(Client &c,F f){visit_spatial<BuildingView>(c,c.world.footprint,f);}
} // namespace veingine::examples::veinbash::client
