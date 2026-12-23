#include "simulation/match/match.hpp"
#include "client/render/actor_visuals.hpp"
#include "simulation/actors/actor_timing.hpp"
#include "veingine/animation/player.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/scene/visibility.hpp"
#include <math.h>
#include <stdio.h>

namespace veingine::examples::veinbash {
namespace {
namespace r3=renderer3d;
struct VisualMotion {
    ecs::EcsEntity tool{},cargo{},wearables{},work_site{},extraction_source{};
    uint32_t wearable_count{};
    float x{},z{},yaw{},fade_elapsed{};
    uint32_t previous_frame{},fade_from{},footfalls{};
    bool blending{},extraction_continues{};
};
struct WearableVisual {ecs::EcsEntity next;uint32_t slot;bool has_lod;bool cosmetic{};uint32_t choice{};};
template<typename T>T *get(World &w,ecs::EcsEntity e,ecs::EcsComponent id){
    return static_cast<T *>(ecs::ecs_get(w.ecs,e,id));
}
bool attachment_visual(World &w,const r3::RenderComponents &ids,ecs::EcsEntity child,
                       assets::AssetHandle choice,assets::AssetHandle material,const r3::SkinRenderer &pose){
    if(!child.generation)return !choice.generation;
    auto *visibility=get<scene::Visibility>(w,child,w.scene.visibility);
    if(!visibility)return false;
    visibility->visible=choice.generation!=0;
    if(!choice.generation)return true; // do not touch hidden mesh or palette each tick
    auto *mesh=get<r3::MeshRenderer>(w,child,ids.mesh);
    auto *render_pose=get<r3::SkinRenderer>(w,child,ids.skin);
    if(!mesh||!render_pose)return false;
    *render_pose=pose;
    mesh->mesh=choice;mesh->material=material;
    return true;
}
bool selected_attachment(const World &w,InventoryLedger *ledger,const ActorSkinAsset &skin,ecs::EcsEntity actor,
                         const EquipmentMeshAsset **tool,const EquipmentMeshAsset **cargo){
    *tool=nullptr;*cargo=nullptr;
    if(!skin.equipment_count&&!skin.cargo_count)return true;
    InventoryTotals stock{};
    if(!inventory_totals(ledger,actor,&stock))return false;
    for(uint32_t i=0;i<skin.equipment_count;++i){
        const auto &e=skin.equipment[i];
        if(e.resource!=stock.equipped)continue;
        uint64_t count{};
        if(!inventory_quantity(ledger,actor,e.resource,&count))return false;
        if(count)*tool=&e;
        break;
    }
    // A representative bundle depicts the dominant carried material. The
    // ledger, not the current order, determines whether cargo appears.
    double mass=0;
    const bool possible_cargo=stock.units>stock.equipped_slots;
    for(uint32_t i=0;possible_cargo&&i<skin.cargo_count;++i){
        const auto &e=skin.cargo[i];uint64_t count{};
        if(!inventory_quantity(ledger,actor,e.resource,&count))return false;
        uint64_t reserved{};if(!inventory_equipped_quantity(ledger,actor,e.resource,&reserved)||reserved>count)return false;
        count-=reserved;
        const double weight=double(count)*prefab_unit_mass(*w.content->resources[e.resource]);
        if(weight>mass){mass=weight;*cargo=&e;}
    }
    return true;
}
const WearableMeshAsset *find_wearable(const ActorSkinAsset &skin,uint32_t slot,uint32_t resource){
    uint32_t lo=0,hi=skin.wearable_count;
    while(lo<hi){
        const uint32_t mid=lo+(hi-lo)/2;const auto &w=skin.wearables[mid];
        if(w.slot<slot||(w.slot==slot&&w.resource<resource))lo=mid+1;else hi=mid;
    }
    return lo<skin.wearable_count&&skin.wearables[lo].slot==slot&&skin.wearables[lo].resource==resource?skin.wearables+lo:nullptr;
}
bool update_attachments(World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                        const ClientAssets &assets,InventoryLedger *ledger,const ActorSkinAsset &skin,
                        ecs::EcsEntity actor,const VisualMotion &state,const r3::SkinRenderer &pose){
    const EquipmentMeshAsset *tool{},*cargo{};
    if(!selected_attachment(w,ledger,skin,actor,&tool,&cargo)||
       !attachment_visual(w,ids,state.tool,tool?tool->mesh:assets::AssetHandle{},tool?tool->material:assets::AssetHandle{},pose)||
       !attachment_visual(w,ids,state.cargo,cargo?cargo->mesh:assets::AssetHandle{},cargo?cargo->material:assets::AssetHandle{},pose))return false;
    auto child=state.wearables;uint32_t n=0;
    while(child.generation){
        if(n++>=state.wearable_count)return false;
        const auto *layer=get<WearableVisual>(w,child,visual.wearable);
        if(!layer)return false;
        assets::AssetHandle chosen_mesh{},chosen_material{};
        if(layer->cosmetic){
            if(layer->slot>=skin.cosmetic_count)return false;
            const auto &group=skin.cosmetics[layer->slot];
            if(layer->choice>=group.choice_count)return false;
            uint32_t covered=inventory_no_item;
            if(group.hidden_by_slot!=UINT32_MAX&&!inventory_slot_resource(ledger,actor,group.hidden_by_slot,&covered))return false;
            if(covered==inventory_no_item){
                chosen_mesh=group.choices[layer->choice].mesh;chosen_material=group.choices[layer->choice].material;
            }
        }else{
            uint32_t resource{};
            if(!inventory_slot_resource(ledger,actor,layer->slot,&resource))return false;
            const auto *choice=find_wearable(skin,layer->slot,resource);
            if(choice){chosen_mesh=choice->mesh;chosen_material=choice->material;}
        }
        if(!attachment_visual(w,ids,child,chosen_mesh,chosen_material,pose))return false;
        if(chosen_mesh.generation&&layer->has_lod){
            uint32_t set{};auto *lod=get<r3::MeshLod>(w,child,visual.lod);
            if(!lod||!client_mesh_lod(assets,chosen_mesh,&set))return false;
            lod->set=set;
        }
        child=layer->next;
    }
    return n==state.wearable_count;
}
bool spawn_attachment(World &w,const r3::RenderComponents &ids,ecs::EcsEntity actor,
                      const r3::MeshRenderer &body,const r3::SkinRenderer &pose,assets::AssetHandle mesh,assets::AssetHandle material,
                      const r3::Bounds3D &bounds,ecs::EcsEntity *out){
    const ecs::EcsComponent types[]{ids.mesh,ids.skin};
    if(ecs::ecs_spawn(w.ecs,{types,2},out)!=ecs::ECS_OK)return false;
    r3::MeshRenderer draw=body;draw.mesh=mesh;draw.material=material;draw.bounds=bounds;
    scene::Parent parent{actor};scene::Visibility visible{false};
    if(ecs::ecs_set(w.ecs,*out,ids.mesh,&draw)==ecs::ECS_OK&&
       ecs::ecs_set(w.ecs,*out,ids.skin,&pose)==ecs::ECS_OK&&
       ecs::ecs_set(w.ecs,*out,w.scene.parent,&parent)==ecs::ECS_OK&&
       ecs::ecs_add(w.ecs,*out,w.scene.visibility,&visible)==ecs::ECS_OK)return true;
    ecs::ecs_despawn(w.ecs,*out);*out={};return false;
}
bool spawn_wearables(World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,const ClientAssets &assets,
                     const ActorSkinAsset &skin,ecs::EcsEntity actor,const r3::MeshRenderer &body,
                     const r3::SkinRenderer &pose,VisualMotion &state){
    for(uint32_t begin=0;begin<skin.wearable_count;){
        uint32_t end=begin+1;const auto &first=skin.wearables[begin];
        while(end<skin.wearable_count&&skin.wearables[end].slot==first.slot)++end;
        ecs::EcsEntity child{};
        if(!spawn_attachment(w,ids,actor,body,pose,first.mesh,first.material,skin.bounds,&child))return false;
        uint32_t first_set{};bool lod=visual.lod!=UINT32_MAX&&client_mesh_lod(assets,first.mesh,&first_set);
        for(uint32_t j=begin+1;lod&&j<end;++j){uint32_t set{};lod=client_mesh_lod(assets,skin.wearables[j].mesh,&set);}
        WearableVisual layer{state.wearables,first.slot,lod};
        if(ecs::ecs_add(w.ecs,child,visual.wearable,&layer)!=ecs::ECS_OK||
           (lod&&ecs::ecs_add(w.ecs,child,visual.lod,&first_set)!=ecs::ECS_OK)){
            ecs::ecs_despawn(w.ecs,child);return false;
        }
        state.wearables=child;++state.wearable_count;begin=end;
    }
    return state.wearable_count==skin.wearable_slot_count;
}
bool spawn_cosmetics(World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,const ClientAssets &assets,
                    const ActorSkinAsset &skin,ecs::EcsEntity actor,const r3::MeshRenderer &body,
                    const r3::SkinRenderer &pose,uint64_t code,uint64_t seed,VisualMotion &state){
    if(!skin.cosmetic_count)return code==UINT64_MAX||code==0;
    if(!skin.cosmetics||!skin.cosmetic_combinations)return false;
    if(code==UINT64_MAX)code=seed%skin.cosmetic_combinations;
    if(code>=skin.cosmetic_combinations)return false;
    for(uint32_t group_id=0;group_id<skin.cosmetic_count;++group_id){
        const auto &group=skin.cosmetics[group_id];if(!group.choice_count||!group.choices)return false;
        const uint32_t choice_id=uint32_t(code%group.choice_count);code/=group.choice_count;
        const auto &choice=group.choices[choice_id];if(!choice.mesh.generation)continue;
        ecs::EcsEntity child{};
        if(!spawn_attachment(w,ids,actor,body,pose,choice.mesh,choice.material,skin.bounds,&child))return false;
        uint32_t set{};const bool lod=visual.lod!=UINT32_MAX&&client_mesh_lod(assets,choice.mesh,&set);
        WearableVisual layer{state.wearables,group_id,lod,true,choice_id};r3::MeshLod lod_choice{set};
        if(ecs::ecs_add(w.ecs,child,visual.wearable,&layer)!=ecs::ECS_OK||
           (lod&&ecs::ecs_add(w.ecs,child,visual.lod,&lod_choice)!=ecs::ECS_OK)){
            ecs::ecs_despawn(w.ecs,child);return false;
        }
        state.wearables=child;++state.wearable_count;
    }
    return code==0;
}
void discard_parts(World &w,const ActorVisualComponents &visual,const VisualMotion &state){
    if(state.tool.generation)ecs::ecs_despawn(w.ecs,state.tool);
    if(state.cargo.generation)ecs::ecs_despawn(w.ecs,state.cargo);
    auto child=state.wearables;
    for(uint32_t i=0;child.generation&&i<state.wearable_count;++i){
        const auto *layer=get<WearableVisual>(w,child,visual.wearable);if(!layer)break;
        const auto next=layer->next;ecs::ecs_despawn(w.ecs,child);child=next;
    }
}
bool attachment_matches(World &w,const r3::RenderComponents &ids,ecs::EcsEntity child,
                        const EquipmentMeshAsset *expected,const r3::SkinRenderer &pose,bool *visible){
    if(!child.generation){*visible=false;return expected==nullptr;}
    const auto *v=get<scene::Visibility>(w,child,w.scene.visibility);
    if(!v||v->visible!=(expected!=nullptr))return false;
    *visible=v->visible;
    if(!expected)return true;
    const auto *m=get<r3::MeshRenderer>(w,child,ids.mesh);
    const auto *p=get<r3::SkinRenderer>(w,child,ids.skin);
    if(!m||!p||p->frame_a!=pose.frame_a||
       p->frame_b!=pose.frame_b||p->mix!=pose.mix||p->palette.owner!=pose.palette.owner||p->palette.slot!=pose.palette.slot||
       p->palette.generation!=pose.palette.generation)return false;
    return (m->mesh.owner==expected->mesh.owner&&m->mesh.slot==expected->mesh.slot&&m->mesh.generation==expected->mesh.generation&&
       m->material.owner==expected->material.owner&&m->material.slot==expected->material.slot&&m->material.generation==expected->material.generation);
}
bool palette_sample(const ClientAssets &assets,const ActorSkinAsset &skin,const animation::AnimationPlayer &player,
                    uint32_t *a,uint32_t *b){
    const auto *palette=r3::skin_palette_asset(assets.server,skin.palette);
    return palette&&player.ready&&r3::skin_palette_frame(*palette,player.clip,player.sample.frame0,a)&&
           r3::skin_palette_frame(*palette,player.clip,player.sample.frame1,b);
}
} // namespace
uint32_t actor_visual_capacity(const ClientAssets &assets){
    uint32_t result=1;
    for(uint32_t i=0;i<assets.actor_count;++i){
        const auto &s=assets.skins[i];
        const uint64_t n=1ull+uint64_t(s.equipment_count!=0)+uint64_t(s.cargo_count!=0)+s.wearable_slot_count+s.cosmetic_count;
        if(n>UINT32_MAX)return 0;
        if(n>result)result=uint32_t(n);
    }
    return result;
}
bool actor_visual_parts(const World &w,const ActorVisualComponents &visual,ecs::EcsEntity actor,
                        ecs::EcsEntity *out,uint32_t capacity,uint32_t *count){
    if(!count||(capacity&&!out))return false;
    const auto *state=static_cast<const VisualMotion *>(ecs::ecs_get_const(w.ecs,actor,visual.state));
    if(!state){*count=0;return true;}
    const uint64_t total=uint64_t(state->tool.generation!=0)+uint64_t(state->cargo.generation!=0)+state->wearable_count;
    if(total>UINT32_MAX||(out&&capacity<total))return false;
    uint32_t n=0;
    if(state->tool.generation){if(out)out[n]=state->tool;++n;}
    if(state->cargo.generation){if(out)out[n]=state->cargo;++n;}
    auto child=state->wearables;
    for(uint32_t i=0;i<state->wearable_count;++i){
        const auto *layer=static_cast<const WearableVisual *>(ecs::ecs_get_const(w.ecs,child,visual.wearable));
        if(!layer)return false;
        if(out)out[n]=child;
        ++n;child=layer->next;
    }
    if(child.generation)return false;
    *count=n;return true;
}
bool actor_visual_footfalls(const World &w,const ActorVisualComponents &visual,ecs::EcsEntity actor,uint32_t *count){
    if(!count)return false;
    const auto *state=static_cast<const VisualMotion *>(ecs::ecs_get_const(w.ecs,actor,visual.state));
    if(!state)return false;
    *count=state->footfalls;return true;
}
bool actor_visual_register(World &w,ActorVisualComponents *out,ecs::EcsComponent lod){
    if(!out)return false;
    const ecs::EcsComponentDesc defs[]{
        {sizeof(animation::AnimationPlayer),alignof(animation::AnimationPlayer),ecs::ECS_ARCHETYPE},
        {sizeof(VisualMotion),alignof(VisualMotion),ecs::ECS_ARCHETYPE},
        {sizeof(WearableVisual),alignof(WearableVisual),ecs::ECS_ARCHETYPE}};
    ecs::EcsComponent ids[3]{};
    if(ecs::ecs_register_bundle(w.ecs,defs,3,nullptr,0,ids)!=ecs::ECS_OK)return false;
    *out={ids[0],ids[1],ids[2],lod};return true;
}
bool actor_visual_attach(World &w,const renderer3d::RenderComponents &ids,const ActorVisualComponents &visual,
                         const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity actor){
    ActorView a_data{};const auto *a=world_actor_view(w,actor,&a_data);
    if(!a||a->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[a->definition];
    if(!skin.rig.generation)return true; // valid authored rigid actor
    auto *mesh=get<r3::MeshRenderer>(w,actor,ids.mesh);auto *transform=get<scene::Transform>(w,actor,w.scene.local);
    if(!mesh||!transform||!stock)return false;
    mesh->bounds=skin.bounds;mesh->has_bounds=true;
    const auto body=*mesh;
    const uint64_t appearance_code=a->appearance_code,appearance_seed=a->appearance_seed;
    VisualMotion state{};state.x=transform->translation.x;state.z=transform->translation.z;
    state.yaw=skin.forward_yaw;transform->rotation={0,sinf(state.yaw*.5f),0,cosf(state.yaw*.5f)};
    animation::AnimationPlayer player{};player.rig=skin.rig;player.clip=skin.idle_clip;
    if(!animation::animation_player_update(&player,assets.server,assets.rig_type,0))return false;
    r3::SkinRenderer render_pose{skin.palette,0,0,player.sample.fraction};
    if(!palette_sample(assets,skin,player,&render_pose.frame_a,&render_pose.frame_b))return false;
    state.previous_frame=render_pose.frame_a;
    if((skin.equipment_count&&!spawn_attachment(w,ids,actor,body,render_pose,skin.equipment[0].mesh,skin.equipment[0].material,skin.bounds,&state.tool))||
       (skin.cargo_count&&!spawn_attachment(w,ids,actor,body,render_pose,skin.cargo[0].mesh,skin.cargo[0].material,skin.cargo_bounds,&state.cargo))||
       !spawn_wearables(w,ids,visual,assets,skin,actor,body,render_pose,state)||
       !spawn_cosmetics(w,ids,visual,assets,skin,actor,body,render_pose,appearance_code,appearance_seed,state)||
       !update_attachments(w,ids,visual,assets,stock,skin,actor,state,render_pose)){
        discard_parts(w,visual,state);return false;
    }
    if(ecs::ecs_add(w.ecs,actor,ids.skin,&render_pose)==ecs::ECS_OK&&
       ecs::ecs_add(w.ecs,actor,visual.animation,&player)==ecs::ECS_OK&&
       ecs::ecs_add(w.ecs,actor,visual.state,&state)==ecs::ECS_OK)return true;
    discard_parts(w,visual,state);return false;
}
bool actor_visual_equipment_matches(World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                                    const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity e,bool *visible) {
    if(!visible||!stock)return false;
    ActorView a_data{};const auto *a=world_actor_view(w,e,&a_data);const auto *state=get<VisualMotion>(w,e,visual.state);
    const auto *pose=get<r3::SkinRenderer>(w,e,ids.skin);
    if(!a||!state||!pose||a->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[a->definition];
    const EquipmentMeshAsset *tool{},*cargo{};
    return selected_attachment(w,stock,skin,e,&tool,&cargo)&&attachment_matches(w,ids,state->tool,tool,*pose,visible);
}
bool actor_visual_cargo_matches(World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                                const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity e,bool *visible,uint32_t *resource){
    if(!visible||!resource||!stock)return false;
    ActorView a_data{};const auto *a=world_actor_view(w,e,&a_data);const auto *state=get<VisualMotion>(w,e,visual.state);
    const auto *pose=get<r3::SkinRenderer>(w,e,ids.skin);
    if(!a||!state||!pose||a->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[a->definition];
    const EquipmentMeshAsset *tool{},*cargo{};
    if(!selected_attachment(w,stock,skin,e,&tool,&cargo))return false;
    *resource=cargo?cargo->resource:UINT32_MAX;
    return attachment_matches(w,ids,state->cargo,cargo,*pose,visible);
}
bool actor_visual_update(World &w,const renderer3d::RenderComponents &ids,const ActorVisualComponents &visual,
                         const ClientAssets &assets,InventoryLedger *stock,double dt,const Logistics *logistics,
                         const EconomyDefinitions *economy,const Construction *construction,const ecs::EcsEntity *sites,uint32_t site_count,const Combat *combat,const MatchRuntime *match){
    if(!isfinite(dt)||dt<=0||!stock){fprintf(stderr,"Visual tick invalid dt/stock\n");return false;}
    if(!match&&construction)for(uint32_t i=0;i<site_count;++i){
        ConstructionTask work{};
        if(construction_task(construction,sites[i],&work)&&work.phase==CONSTRUCTION_WORKING){
            auto *state=get<VisualMotion>(w,work.worker,visual.state);
            if(state)state->work_site=sites[i];
        }
    }
    const ecs::EcsComponent types[]{w.prefab,w.scene.local,visual.animation,visual.state,ids.skin};
    // ECS query IDs must be sorted; keep column lookup order separate.
    ecs::EcsComponent required[5]{};
    for(unsigned i=0;i<5;++i){
        unsigned j=i;
        while(j&&required[j-1]>types[i]){required[j]=required[j-1];--j;}
        required[j]=types[i];
    }
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(w.ecs,{required,5},{},&query)!=ecs::ECS_OK){fprintf(stderr,"Visual query begin failed\n");return false;}
    ecs::EcsStatus status{};
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t strides[5]{};
        auto *actors=static_cast<const PrefabRef *>(ecs::ecs_batch_column(&batch,types[0],&strides[0]));
        auto *transforms=static_cast<scene::Transform *>(ecs::ecs_batch_column(&batch,types[1],&strides[1]));
        auto *players=static_cast<animation::AnimationPlayer *>(ecs::ecs_batch_column(&batch,types[2],&strides[2]));
        auto *motion=static_cast<VisualMotion *>(ecs::ecs_batch_column(&batch,types[3],&strides[3]));
        auto *poses=static_cast<r3::SkinRenderer *>(ecs::ecs_batch_column(&batch,types[4],&strides[4]));
        if(!actors||!transforms||!players||!motion||!poses||strides[0]!=sizeof(PrefabRef)||
           strides[1]!=sizeof(scene::Transform)||strides[2]!=sizeof(animation::AnimationPlayer)||
           strides[3]!=sizeof(VisualMotion)||strides[4]!=sizeof(r3::SkinRenderer)){fprintf(stderr,"Visual columns invalid %zu/%zu/%zu/%zu/%zu, expected %zu/%zu/%zu/%zu/%zu\n",strides[0],strides[1],strides[2],strides[3],strides[4],sizeof(PrefabRef),sizeof(scene::Transform),sizeof(animation::AnimationPlayer),sizeof(VisualMotion),sizeof(r3::SkinRenderer));return false;}
        for(uint32_t i=0;i<batch.count;++i){
            uint32_t definition{};if(!actors[i].definition||!content_find_actor(*w.content,actors[i].definition->id,&definition)||definition>=assets.actor_count)return false;
            const auto &skin=assets.skins[definition];auto &m=motion[i];auto &t=transforms[i];auto &p=players[i];
            const float dx=t.translation.x-m.x,dz=t.translation.z-m.z;
            m.x=t.translation.x;m.z=t.translation.z;
            const double distance=hypot(double(dx),double(dz));const bool moved=distance>0;
            uint32_t action=skin.idle_clip;
            bool work_sync=false,work_commit=false,extracting_now=false;double work_time{};
            m.footfalls=0;
            ecs::EcsEntity target_entity=m.work_site;m.work_site={};
            if(match){const auto *f=match_actor_frame(*match,batch.entities[i]);target_entity=f?f->construction_site:ecs::EcsEntity{};}
            if(target_entity.generation&&skin.construct_clip!=UINT32_MAX)action=skin.construct_clip;
            else if(logistics&&economy){
                LogisticsTask task{};
                if(match_observed_logistics(match,logistics,batch.entities[i],&task)){
                    work_commit=task.commit.tick!=0&&task.commit.tick==logistics_tick_id(logistics)&&task.commit.amount>0;
                    const bool extracting=work_commit?task.commit.kind==LOGISTICS_COMMIT_EXTRACT:task.phase==LOGISTICS_EXTRACTING;
                    const bool loading=work_commit?task.commit.kind==LOGISTICS_COMMIT_PICKUP:task.phase==LOGISTICS_LOADING;
                    const bool delivering=work_commit?task.commit.kind==LOGISTICS_COMMIT_DROP:task.phase==LOGISTICS_DELIVERING;
                    if(extracting&&task.deposit_index<economy->deposit_count){
                        action=skin.handle_clip;target_entity=task.deposit;
                        const auto &deposit=economy->deposits[task.deposit_index];
                        float marker=skin.pickup_contact,duration=skin.handle_clip_seconds;
                        for(uint32_t j=0;j<skin.equipment_count;++j)if(skin.equipment[j].resource==deposit.required_tool){
                            action=skin.equipment[j].work_clip;marker=skin.equipment[j].work_contact;
                            duration=skin.equipment[j].work_clip_seconds;break;
                        }
                        work_sync=action!=UINT32_MAX;extracting_now=work_sync;
                        if(!work_sync){action=skin.idle_clip;target_entity={};}
                        const bool repeated=m.extraction_continues&&m.extraction_source.index==task.deposit.index&&
                            m.extraction_source.generation==task.deposit.generation;
                        work_time=action_pose_phase(task.elapsed_ns,deposit.work_ns,marker,repeated,work_commit)*duration;
                        m.extraction_source=task.deposit;
                        m.extraction_continues=(repeated||work_commit)&&task.phase==LOGISTICS_EXTRACTING;
                    }else if(loading||delivering){
                        action=skin.handle_clip;target_entity=loading?task.deposit:task.storage;
                        work_sync=action!=UINT32_MAX;if(!work_sync){action=skin.idle_clip;target_entity={};}
                        work_time=action_pose_phase(task.elapsed_ns,economy->handling_ns,
                            loading?skin.pickup_contact:skin.drop_contact,false,work_commit)*skin.handle_clip_seconds;
                    }
                }
            }
            if(!extracting_now){m.extraction_continues=false;m.extraction_source={};}
            bool attacking=false;double attack_time{};
            if(combat){
                CombatTask order{};
                if(match_observed_combat(match,combat,batch.entities[i],&order)&&order.phase==COMBAT_STRIKING){
                    const auto *weapon=world_attack(w,batch.entities[i]);const auto period=weapon?weapon->period_ns:0;
                    if(!period||skin.attack_clip==UINT32_MAX)return false;
                    action=skin.attack_clip;target_entity=order.target;attacking=true;
                    attack_time=double(order.elapsed_ns)/period*skin.attack_clip_seconds;
                }
            }
            const auto *target_transform=get<scene::Transform>(w,target_entity,w.scene.local);
            const float face_x=moved?dx:target_transform?target_transform->translation.x-t.translation.x:0;
            const float face_z=moved?dz:target_transform?target_transform->translation.z-t.translation.z:0;
            if(face_x!=0||face_z!=0){
                const float target=atan2f(face_x,face_z)+skin.forward_yaw;
                // Bounded shortest-arc turn, rather than snapping every grid step.
                const float delta=atan2f(sinf(target-m.yaw),cosf(target-m.yaw));
                const float turn=float(dt*skin.turn_speed);
                const float next=m.yaw+fminf(turn,fmaxf(-turn,delta));
                m.yaw=atan2f(sinf(next),cosf(next));
                t.rotation={0,sinf(m.yaw*.5f),0,cosf(m.yaw*.5f)};
            }
            const uint32_t clip=moved?skin.move_clip:action;
            if(p.clip!=clip){p.clip=clip;p.time=0;m.fade_from=m.previous_frame;m.fade_elapsed=0;m.blending=skin.transition_seconds>0;}
            const float scale=t.scale.x;
            if(!isfinite(scale)||scale<=0)return false;
            p.rate=moved?float(distance/(dt*skin.move_speed*scale)):1;
            const bool sync_attack=attacking&&!moved;
            const bool sync_work=work_sync&&!moved&&!sync_attack;
            if(sync_attack)p.time=attack_time;
            else if(sync_work)p.time=work_time;
            if(moved&&world_health(w,batch.entities[i])>0)m.footfalls=walk_contact_crossings(p.time,dt*p.rate,skin.move_clip_seconds,
                skin.footfall_phases,skin.footfall_count);
            // The committed contact pose must not be hidden behind a blend
            // from idle, even when the action immediately releases its task.
            if(sync_work&&work_commit)m.blending=false;
            if(!animation::animation_player_update(&p,assets.server,assets.rig_type,(sync_attack||sync_work)?0:dt)){fprintf(stderr,"Animation sample failed: clip=%u rate=%g t=%g\n",p.clip,p.rate,p.time);return false;}
            uint32_t f0{},f1{};if(!palette_sample(assets,skin,p,&f0,&f1)){fprintf(stderr,"Palette sample failed\n");return false;}
            auto &pose=poses[i];pose={skin.palette,f0,f1,p.sample.fraction};
            if(m.blending){
                m.fade_elapsed+=float(dt);
                const float blend=fminf(1,m.fade_elapsed/skin.transition_seconds);
                if(blend<1){pose.frame_a=m.fade_from;pose.frame_b=p.sample.fraction<.5f?f0:f1;pose.mix=blend;}
                else m.blending=false;
            }
            m.previous_frame=pose.mix<.5f?pose.frame_a:pose.frame_b;
            if(!update_attachments(w,ids,visual,assets,stock,skin,batch.entities[i],m,pose)){fprintf(stderr,"Attachment state failed\n");return false;}
        }
    }
    if(status!=ecs::ECS_END)fprintf(stderr,"Visual query ended status=%u\n",unsigned(status));
    return status==ecs::ECS_END;
}
}
