#include "client/render/actor_sections.hpp"
#include "client/render/actor_attachment.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"

namespace veingine::examples::veinbash {
namespace {
namespace r3=renderer3d;
template<typename T>T *get(ecs::EcsWorld *world,ecs::EcsEntity e,ecs::EcsComponent id){return static_cast<T *>(ecs::ecs_get(world,e,id));}
struct Choice {assets::AssetHandle mesh{},material{};};
bool choose(const RegionSectionAsset &section,const ActorVisualRead &read,Choice *out){
    if(!read.region||!read.slot||!out)return false;
    *out={};uint32_t item{};
    if(section.slot!=UINT32_MAX){
        if(!read.slot(read.context,section.slot,&item))return false;
        if(item!=section.resource)return true;
    }
    AnatomyRegionState state{};if(!read.region(read.context,section.region,&state))return false;
    if(state==ANATOMY_PRESENT){*out={section.present,section.present_material};return true;}
    if(state==ANATOMY_ANCESTOR_MISSING)return true; // no phantom cap on a disconnected parent
    if(state!=ANATOMY_CUT_BOUNDARY)return false;
    if(section.cover_slot!=UINT32_MAX){
        if(!read.slot(read.context,section.cover_slot,&item))return false;
        if(item==section.cover_resource)return true;
    }
    *out={section.missing,section.missing_material};return true;
}
bool child_update(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                  const ClientAssets &assets,ecs::EcsEntity child,const ActorRegionChild &layer,
                  const Choice &choice,const r3::SkinRenderer &pose){
    if(!choice.mesh.generation||!actor_attachment_update(world,ids,child,choice.mesh,choice.material,pose))return false;
    if(layer.lod){
        auto *lod=get<r3::MeshLod>(world,child,visual.lod);uint32_t set{};
        if(!lod||!client_mesh_lod(assets,choice.mesh,&set))return false;
        lod->set=set;
    }
    return true;
}
bool child_spawn(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                 const ClientAssets &assets,const ActorSkinAsset &skin,ecs::EcsEntity body,
                 const r3::MeshRenderer &body_mesh,const r3::SkinRenderer &pose,uint32_t index,
                 const Choice &choice,ecs::EcsEntity next,ecs::EcsEntity *out){
    const auto &section=skin.sections[index];
    uint32_t set{},dummy{};
    const bool lod=visual.lod!=UINT32_MAX&&client_mesh_lod(assets,section.present,&dummy)&&
        (!section.missing.generation||client_mesh_lod(assets,section.missing,&dummy))&&client_mesh_lod(assets,choice.mesh,&set);
    if(!actor_attachment_spawn(world,ids,body,body_mesh,pose,choice.mesh,choice.material,skin.bounds,out))return false;
    const ActorRegionChild layer{next,index,lod};const r3::MeshLod lod_value{set};
    if(ecs::ecs_add(world,*out,visual.region_child,&layer)!=ecs::ECS_OK||
       (lod&&ecs::ecs_add(world,*out,visual.lod,&lod_value)!=ecs::ECS_OK)||
       !child_update(world,ids,visual,assets,*out,layer,choice,pose)){
        ecs::ecs_despawn(world,*out);*out={};return false;
    }
    return true;
}
// Links are reacquired after every structural operation. No borrowed component
// pointer crosses an entity spawn/despawn, and every completed change leaves a
// valid list even if a later resource allocation fails.
bool relink(ecs::EcsWorld *world,const ActorVisualComponents &visual,ecs::EcsEntity proxy,
            ecs::EcsEntity previous,ecs::EcsEntity next,bool added){
    auto *parts=get<ActorRegionParts>(world,proxy,visual.regions);if(!parts)return false;
    if(added){if(parts->count==UINT32_MAX)return false;}
    else if(!parts->count)return false;
    if(previous.generation){
        auto *layer=get<ActorRegionChild>(world,previous,visual.region_child);if(!layer)return false;
        layer->next=next;
    }else parts->head=next;
    if(added)++parts->count;else --parts->count;
    return true;
}
}
bool actor_regions_parts(const ecs::EcsWorld *world,const ActorVisualComponents &visual,ecs::EcsEntity proxy,
                         ecs::EcsEntity *out,uint32_t capacity,uint32_t *count){
    if(!count||(capacity&&!out))return false;
    const auto *parts=static_cast<const ActorRegionParts *>(ecs::ecs_get_const(world,proxy,visual.regions));
    if(!parts){*count=0;return true;}
    if(out&&capacity<parts->count)return false;
    auto child=parts->head;
    for(uint32_t i=0;i<parts->count;++i){
        const auto *entry=static_cast<const ActorRegionChild *>(ecs::ecs_get_const(world,child,visual.region_child));if(!entry)return false;
        if(out)out[i]=child;
        child=entry->next;
    }
    if(child.generation)return false;
    *count=parts->count;return true;
}
bool actor_regions_detach(ecs::EcsWorld *world,const ActorVisualComponents &visual,ecs::EcsEntity proxy){
    for(;;){
        const auto *parts=get<ActorRegionParts>(world,proxy,visual.regions);if(!parts)return true;
        if(!parts->head.generation)return !parts->count&&ecs::ecs_remove(world,proxy,visual.regions)==ecs::ECS_OK;
        const auto child=parts->head;
        const auto *layer=get<ActorRegionChild>(world,child,visual.region_child);
        if(!layer||!parts->count)return false;
        const auto next=layer->next;
        if(ecs::ecs_despawn(world,child)!=ecs::ECS_OK||!relink(world,visual,proxy,{},next,false))return false;
    }
}
bool actor_regions_attach(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                          const ClientAssets &assets,const ActorSkinAsset &skin,ecs::EcsEntity proxy,ecs::EcsEntity body,const ActorVisualRead &read){
    if(!skin.section_count)return true;
    if(!read.region||!skin.sections)return false;
    const ActorRegionParts initial{};
    if(ecs::ecs_add(world,proxy,visual.regions,&initial)!=ecs::ECS_OK)return false;
    if(actor_regions_reconcile(world,ids,visual,assets,skin,proxy,body,read))return true;
    actor_regions_detach(world,visual,proxy);return false;
}
bool actor_regions_update(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                          const ClientAssets &assets,const ActorSkinAsset &skin,ecs::EcsEntity proxy,const r3::SkinRenderer &pose,const ActorVisualRead &read,bool *dirty){
    if(!dirty)return false;
    *dirty=false;if(!skin.section_count)return true;
    const auto *parts=get<ActorRegionParts>(world,proxy,visual.regions);
    if(!parts||!skin.sections||parts->count>skin.section_count)return false;
    auto child=parts->head;uint32_t visited=0;
    for(uint32_t i=0;i<skin.section_count;++i){
        Choice choice{};if(!choose(skin.sections[i],read,&choice))return false;
        const auto *layer=child.generation?get<ActorRegionChild>(world,child,visual.region_child):nullptr;
        if(child.generation&&(!layer||layer->section<i))return false;
        if(layer&&layer->section==i){
            if(choice.mesh.generation){if(!child_update(world,ids,visual,assets,child,*layer,choice,pose))return false;}
            else *dirty=true;
            child=layer->next;++visited;
        }else if(choice.mesh.generation)*dirty=true;
    }
    return !child.generation&&visited==parts->count;
}
bool actor_regions_reconcile(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                             const ClientAssets &assets,const ActorSkinAsset &skin,ecs::EcsEntity proxy,ecs::EcsEntity body,const ActorVisualRead &read){
    if(!skin.section_count)return true;
    const auto *parts=get<ActorRegionParts>(world,proxy,visual.regions);
    const auto *body_mesh=get<r3::MeshRenderer>(world,body,ids.mesh);const auto *body_pose=get<r3::SkinRenderer>(world,body,ids.skin);
    if(!parts||!body_mesh||!body_pose||!skin.sections||parts->count>skin.section_count)return false;
    const auto mesh=*body_mesh;const auto pose=*body_pose;auto child=parts->head;ecs::EcsEntity previous{};
    for(uint32_t i=0;i<skin.section_count;++i){
        Choice choice{};if(!choose(skin.sections[i],read,&choice))return false;
        const auto *layer=child.generation?get<ActorRegionChild>(world,child,visual.region_child):nullptr;
        if(child.generation&&(!layer||layer->section<i))return false;
        if(layer&&layer->section==i){
            const auto next=layer->next;
            if(choice.mesh.generation){
                if(!child_update(world,ids,visual,assets,child,*layer,choice,pose))return false;
                previous=child;
            }else if(ecs::ecs_despawn(world,child)!=ecs::ECS_OK||!relink(world,visual,proxy,previous,next,false))return false;
            child=next;
        }else if(choice.mesh.generation){
            ecs::EcsEntity created{};
            if(!child_spawn(world,ids,visual,assets,skin,body,mesh,pose,i,choice,child,&created))return false;
            if(!relink(world,visual,proxy,previous,created,true)){ecs::ecs_despawn(world,created);return false;}
            previous=created;
        }
    }
    return !child.generation;
}
}
