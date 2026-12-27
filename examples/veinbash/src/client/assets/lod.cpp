#include "client/assets/lod.hpp"
#include "client/assets/assets.hpp"
#include "veingine/ecs/component.hpp"

namespace veingine::examples::veinbash {
namespace {
bool same_handle(assets::AssetHandle a,assets::AssetHandle b){
    return a.owner==b.owner&&a.slot==b.slot&&a.generation==b.generation;
}
const renderer3d::MeshLodSet *find_base(const ClientAssets &a,uint32_t set,assets::AssetHandle base){
    if(!a.lod_sets||set>=a.lod_count||!base.generation)return nullptr;
    const auto &s=a.lod_sets[set];
    return s.levels&&s.count&&same_handle(s.levels[0].mesh,base)?&s:nullptr;
}
bool contains_level(const renderer3d::MeshLodSet &set,assets::AssetHandle selected){
    if(!selected.generation)return false;
    for(uint32_t i=0;i<set.count;++i)if(same_handle(set.levels[i].mesh,selected))return true;
    return false;
}
}
bool client_prepare_lods(ClientAssets &a){
    const auto revision=assets::asset_ready_revision(a.server);
    if(revision&&a.prepared_lods.revision==revision)return true;
    return renderer3d::lod_prepare(a.server,a.mesh_type,a.lod_sets,a.lod_count,
                                   a.lod_offsets,a.lod_triangles,a.lod_triangle_capacity,&a.prepared_lods);
}
bool client_mesh_lod(const ClientAssets &a,assets::AssetHandle mesh,uint32_t *set){
    if(!set||!mesh.generation||!a.lod_sets)return false;
    for(uint32_t i=0;i<a.lod_count;++i){
        if(find_base(a,i,mesh)){*set=i;return true;}
    }
    return false;
}
bool client_lod_matches(const ClientAssets &a,const renderer3d::MeshLod *lod,assets::AssetHandle base,assets::AssetHandle selected){
    if(!lod)return same_handle(base,selected);
    const auto *set=find_base(a,lod->set,base);
    return set&&contains_level(*set,selected);
}
bool client_retain_lod_mesh(const ClientAssets &a,assets::AssetHandle base,renderer3d::MeshLod *lod,assets::AssetHandle *selected){
    if(!lod||!selected)return false;
    if(const auto *current=find_base(a,lod->set,base)){
        if(!contains_level(*current,*selected))*selected=base;
        return true;
    }
    uint32_t set{};
    if(!client_mesh_lod(a,base,&set))return false;
    *selected=base;lod->set=set;
    return true;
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
