#include "client/assets/lod.hpp"
#include "client/assets/assets.hpp"
#include "veingine/ecs/component.hpp"

namespace veingine::examples::veinbash {
bool client_prepare_lods(ClientAssets &a){
    const auto revision=assets::asset_ready_revision(a.server);
    if(revision&&a.prepared_lods.revision==revision)return true;
    return renderer3d::lod_prepare(a.server,a.mesh_type,a.lod_sets,a.lod_count,
                                   a.lod_offsets,a.lod_triangles,a.lod_triangle_capacity,&a.prepared_lods);
}
bool client_mesh_lod(const ClientAssets &a,assets::AssetHandle mesh,uint32_t *set){
    if(!set||!mesh.generation)return false;
    for(uint32_t i=0;i<a.lod_count;++i){
        const auto base=a.lod_sets[i].levels[0].mesh;
        if(mesh.owner==base.owner&&mesh.slot==base.slot&&mesh.generation==base.generation){*set=i;return true;}
    }
    return false;
}
bool client_replace_lod_mesh(const ClientAssets &a,ecs::EcsWorld *w,ecs::EcsEntity entity,
                             ecs::EcsComponent mesh_id,ecs::EcsComponent lod_id,
                             assets::AssetHandle mesh,assets::AssetHandle material){
    const auto *old=static_cast<const renderer3d::MeshRenderer *>(ecs::ecs_get_const(w,entity,mesh_id));
    if(!mesh.generation&&material.generation)return false;
    if(!old)return !mesh.generation;
    auto next=*old;next.mesh=mesh;next.material=material;next.has_bounds=false;next.bounds={};
    const bool had_lod=ecs::ecs_has(w,entity,lod_id);
    renderer3d::MeshLod lod{};
    if(client_mesh_lod(a,mesh,&lod.set)){
        if((had_lod?ecs::ecs_set(w,entity,lod_id,&lod):ecs::ecs_add(w,entity,lod_id,&lod))!=ecs::ECS_OK)return false;
    }else if(had_lod&&ecs::ecs_remove(w,entity,lod_id)!=ecs::ECS_OK)return false;
    if(!mesh.generation)return ecs::ecs_remove(w,entity,mesh_id)==ecs::ECS_OK;
    return ecs::ecs_set(w,entity,mesh_id,&next)==ecs::ECS_OK;
}
} // namespace veingine::examples::veinbash
