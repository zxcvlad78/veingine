#include "client/render/actor_attachment.hpp"
#include "client/assets/assets.hpp"
#include "client/assets/lod.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/scene/visibility.hpp"
namespace veingine::examples::veinbash {
namespace r3=renderer3d;
namespace {
template<typename T>T *get(ecs::EcsWorld *world,ecs::EcsEntity e,ecs::EcsComponent id){return static_cast<T *>(ecs::ecs_get(world,e,id));}
}
bool actor_attachment_update(ecs::EcsWorld *world,const r3::RenderComponents &ids,ecs::EcsEntity child,
                       assets::AssetHandle choice,assets::AssetHandle material,const r3::SkinRenderer &pose,
                       const ClientAssets &assets,ecs::EcsComponent lod_id){
    if(!child.generation)return !choice.generation;
    auto *visibility=get<scene::Visibility>(world,child,ids.scene.visibility);
    if(!visibility)return false;
    if(!choice.generation){visibility->visible=false;return true;} // retain hidden choice, skip pose writes
    auto *mesh=get<r3::MeshRenderer>(world,child,ids.mesh);
    auto *render_pose=get<r3::SkinRenderer>(world,child,ids.skin);
    if(!mesh||!render_pose)return false;
    if(lod_id!=UINT32_MAX){
        auto *lod=get<r3::MeshLod>(world,child,lod_id);
        if(!lod)return false;
        const uint32_t previous=lod->set;
        if(!client_retain_lod_mesh(assets,choice,lod,&mesh->mesh))return false;
        if(previous!=lod->set){mesh->bounds=assets.lod_sets[lod->set].bounds;mesh->has_bounds=true;}
    }else mesh->mesh=choice;
    *render_pose=pose;
    mesh->material=material;
    visibility->visible=true;
    return true;
}
bool actor_attachment_spawn(ecs::EcsWorld *world,const r3::RenderComponents &ids,ecs::EcsEntity actor,
                      const r3::MeshRenderer &body,const r3::SkinRenderer &pose,assets::AssetHandle mesh,assets::AssetHandle material,
                      const r3::Bounds3D &bounds,ecs::EcsEntity *out){
    const ecs::EcsComponent types[]{ids.mesh,ids.skin};
    if(ecs::ecs_spawn(world,{types,2},out)!=ecs::ECS_OK)return false;
    r3::MeshRenderer draw=body;draw.mesh=mesh;draw.material=material;draw.bounds=bounds;
    scene::Parent parent{actor};scene::Visibility visible{false};
    if(ecs::ecs_set(world,*out,ids.mesh,&draw)==ecs::ECS_OK&&
       ecs::ecs_set(world,*out,ids.skin,&pose)==ecs::ECS_OK&&
       ecs::ecs_set(world,*out,ids.scene.parent,&parent)==ecs::ECS_OK&&
       ecs::ecs_add(world,*out,ids.scene.visibility,&visible)==ecs::ECS_OK)return true;
    ecs::ecs_despawn(world,*out);*out={};return false;
}
}
