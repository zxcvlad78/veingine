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
    ecs::EcsEntity tool{},cargo{},work_site{},extraction_source{};
    float x{},z{},yaw{},fade_elapsed{};
    uint32_t previous_frame{},fade_from{},footfalls{};
    bool blending{},extraction_continues{};
};
template<typename T>T *get(World &w,ecs::EcsEntity e,ecs::EcsComponent id){
    return static_cast<T *>(ecs::ecs_get(w.ecs,e,id));
}
bool attachment_visual(World &w,const r3::RenderComponents &ids,ecs::EcsEntity child,
                       const EquipmentMeshAsset *choice,const r3::SkinRenderer &pose){
    if(!child.generation)return !choice;
    auto *visibility=get<scene::Visibility>(w,child,w.scene.visibility);
    if(!visibility)return false;
    visibility->visible=choice!=nullptr;
    if(!choice)return true; // do not touch hidden mesh or palette each tick
    auto *mesh=get<r3::MeshRenderer>(w,child,ids.mesh);
    auto *render_pose=get<r3::SkinRenderer>(w,child,ids.skin);
    if(!mesh||!render_pose)return false;
    *render_pose=pose;
    mesh->mesh=choice->mesh;mesh->material=choice->material;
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
    const bool possible_cargo=stock.units>uint64_t(stock.equipped!=inventory_no_tool);
    for(uint32_t i=0;possible_cargo&&i<skin.cargo_count;++i){
        const auto &e=skin.cargo[i];uint64_t count{};
        if(!inventory_quantity(ledger,actor,e.resource,&count))return false;
        if(e.resource==stock.equipped&&count)--count;
        const double weight=double(count)*w.content->resources[e.resource].unit_mass;
        if(weight>mass){mass=weight;*cargo=&e;}
    }
    return true;
}
bool update_attachments(World &w,const r3::RenderComponents &ids,InventoryLedger *ledger,
                        const ActorSkinAsset &skin,ecs::EcsEntity actor,const VisualMotion &state,const r3::SkinRenderer &pose){
    const EquipmentMeshAsset *tool{},*cargo{};
    return selected_attachment(w,ledger,skin,actor,&tool,&cargo)&&
           attachment_visual(w,ids,state.tool,tool,pose)&&attachment_visual(w,ids,state.cargo,cargo,pose);
}
bool spawn_attachment(World &w,const r3::RenderComponents &ids,ecs::EcsEntity actor,
                      const r3::MeshRenderer &body,const r3::SkinRenderer &pose,const EquipmentMeshAsset &item,
                      const r3::Bounds3D &bounds,ecs::EcsEntity *out){
    const ecs::EcsComponent types[]{ids.mesh,ids.skin};
    if(ecs::ecs_spawn(w.ecs,{types,2},out)!=ecs::ECS_OK)return false;
    r3::MeshRenderer draw=body;draw.mesh=item.mesh;draw.material=item.material;draw.bounds=bounds;
    scene::Parent parent{actor};scene::Visibility visible{false};
    return ecs::ecs_set(w.ecs,*out,ids.mesh,&draw)==ecs::ECS_OK&&
           ecs::ecs_set(w.ecs,*out,ids.skin,&pose)==ecs::ECS_OK&&
           ecs::ecs_set(w.ecs,*out,w.scene.parent,&parent)==ecs::ECS_OK&&
           ecs::ecs_add(w.ecs,*out,w.scene.visibility,&visible)==ecs::ECS_OK;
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
uint32_t actor_visual_parts(const World &w,const ActorVisualComponents &visual,ecs::EcsEntity actor,ecs::EcsEntity out[2]){
    if(!out)return 0;
    const auto *state=static_cast<const VisualMotion *>(ecs::ecs_get_const(w.ecs,actor,visual.state));
    if(!state)return 0;
    uint32_t count=0;
    if(state->tool.generation)out[count++]=state->tool;
    if(state->cargo.generation)out[count++]=state->cargo;
    return count;
}
bool actor_visual_footfalls(const World &w,const ActorVisualComponents &visual,ecs::EcsEntity actor,uint32_t *count){
    if(!count)return false;
    const auto *state=static_cast<const VisualMotion *>(ecs::ecs_get_const(w.ecs,actor,visual.state));
    if(!state)return false;
    *count=state->footfalls;return true;
}
bool actor_visual_register(World &w,ActorVisualComponents *out){
    if(!out)return false;
    ActorVisualComponents ids{};
    if(animation::animation_register(w.ecs,&ids.animation)!=ecs::ECS_OK||
       ecs::ecs_register(w.ecs,{sizeof(VisualMotion),alignof(VisualMotion),ecs::ECS_ARCHETYPE},&ids.state)!=ecs::ECS_OK)return false;
    *out=ids;return true;
}
bool actor_visual_attach(World &w,const renderer3d::RenderComponents &ids,const ActorVisualComponents &visual,
                         const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity actor){
    const auto *a=get<Actor>(w,actor,w.actor);
    if(!a||a->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[a->definition];
    if(!skin.rig.generation)return true; // valid authored rigid actor
    auto *mesh=get<r3::MeshRenderer>(w,actor,ids.mesh);auto *transform=get<scene::Transform>(w,actor,w.scene.local);
    if(!mesh||!transform||!stock)return false;
    mesh->bounds=skin.bounds;mesh->has_bounds=true;
    const auto body=*mesh;
    VisualMotion state{};state.x=transform->translation.x;state.z=transform->translation.z;
    state.yaw=skin.forward_yaw;transform->rotation={0,sinf(state.yaw*.5f),0,cosf(state.yaw*.5f)};
    animation::AnimationPlayer player{};player.rig=skin.rig;player.clip=skin.idle_clip;
    if(!animation::animation_player_update(&player,assets.server,assets.rig_type,0))return false;
    r3::SkinRenderer render_pose{skin.palette,0,0,player.sample.fraction};
    if(!palette_sample(assets,skin,player,&render_pose.frame_a,&render_pose.frame_b))return false;
    state.previous_frame=render_pose.frame_a;
    if((skin.equipment_count&&!spawn_attachment(w,ids,actor,body,render_pose,skin.equipment[0],skin.bounds,&state.tool))||
       (skin.cargo_count&&!spawn_attachment(w,ids,actor,body,render_pose,skin.cargo[0],skin.cargo_bounds,&state.cargo))||
       !update_attachments(w,ids,stock,skin,actor,state,render_pose))return false;
    return ecs::ecs_add(w.ecs,actor,ids.skin,&render_pose)==ecs::ECS_OK&&
           ecs::ecs_add(w.ecs,actor,visual.animation,&player)==ecs::ECS_OK&&
           ecs::ecs_add(w.ecs,actor,visual.state,&state)==ecs::ECS_OK;
}
bool actor_visual_equipment_matches(World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                                    const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity e,bool *visible) {
    if(!visible||!stock)return false;
    const auto *a=get<Actor>(w,e,w.actor);const auto *state=get<VisualMotion>(w,e,visual.state);
    const auto *pose=get<r3::SkinRenderer>(w,e,ids.skin);
    if(!a||!state||!pose||a->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[a->definition];
    const EquipmentMeshAsset *tool{},*cargo{};
    return selected_attachment(w,stock,skin,e,&tool,&cargo)&&attachment_matches(w,ids,state->tool,tool,*pose,visible);
}
bool actor_visual_cargo_matches(World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                                const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity e,bool *visible,uint32_t *resource){
    if(!visible||!resource||!stock)return false;
    const auto *a=get<Actor>(w,e,w.actor);const auto *state=get<VisualMotion>(w,e,visual.state);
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
                         const EconomyDefinitions *economy,const Construction *construction,const ecs::EcsEntity *sites,uint32_t site_count,const Combat *combat){
    if(!isfinite(dt)||dt<=0||!stock){fprintf(stderr,"Visual tick invalid dt/stock\n");return false;}
    if(construction)for(uint32_t i=0;i<site_count;++i){
        ConstructionTask work{};
        if(construction_task(construction,sites[i],&work)&&work.phase==CONSTRUCTION_WORKING){
            auto *state=get<VisualMotion>(w,work.worker,visual.state);
            if(state)state->work_site=sites[i];
        }
    }
    const ecs::EcsComponent types[]{w.actor,w.scene.local,visual.animation,visual.state,ids.skin};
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
        auto *actors=static_cast<const Actor *>(ecs::ecs_batch_column(&batch,types[0],&strides[0]));
        auto *transforms=static_cast<scene::Transform *>(ecs::ecs_batch_column(&batch,types[1],&strides[1]));
        auto *players=static_cast<animation::AnimationPlayer *>(ecs::ecs_batch_column(&batch,types[2],&strides[2]));
        auto *motion=static_cast<VisualMotion *>(ecs::ecs_batch_column(&batch,types[3],&strides[3]));
        auto *poses=static_cast<r3::SkinRenderer *>(ecs::ecs_batch_column(&batch,types[4],&strides[4]));
        if(!actors||!transforms||!players||!motion||!poses||strides[0]!=sizeof(Actor)||
           strides[1]!=sizeof(scene::Transform)||strides[2]!=sizeof(animation::AnimationPlayer)||
           strides[3]!=sizeof(VisualMotion)||strides[4]!=sizeof(r3::SkinRenderer)){fprintf(stderr,"Visual columns invalid %zu/%zu/%zu/%zu/%zu, expected %zu/%zu/%zu/%zu/%zu\n",strides[0],strides[1],strides[2],strides[3],strides[4],sizeof(Actor),sizeof(scene::Transform),sizeof(animation::AnimationPlayer),sizeof(VisualMotion),sizeof(r3::SkinRenderer));return false;}
        for(uint32_t i=0;i<batch.count;++i){
            if(actors[i].definition>=assets.actor_count)return false;
            const auto &skin=assets.skins[actors[i].definition];auto &m=motion[i];auto &t=transforms[i];auto &p=players[i];
            const float dx=t.translation.x-m.x,dz=t.translation.z-m.z;
            m.x=t.translation.x;m.z=t.translation.z;
            const double distance=hypot(double(dx),double(dz));const bool moved=distance>0;
            uint32_t action=skin.idle_clip;
            bool work_sync=false,work_commit=false,extracting_now=false;double work_time{};
            m.footfalls=0;
            ecs::EcsEntity target_entity=m.work_site;m.work_site={};
            if(target_entity.generation)action=skin.construct_clip;
            else if(logistics&&economy){
                LogisticsTask task{};
                if(logistics_task(logistics,batch.entities[i],&task)){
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
                        work_sync=true;extracting_now=true;
                        const bool repeated=m.extraction_continues&&m.extraction_source.index==task.deposit.index&&
                            m.extraction_source.generation==task.deposit.generation;
                        work_time=action_pose_phase(task.elapsed_ns,deposit.work_ns,marker,repeated,work_commit)*duration;
                        m.extraction_source=task.deposit;
                        m.extraction_continues=(repeated||work_commit)&&task.phase==LOGISTICS_EXTRACTING;
                    }else if(loading||delivering){
                        action=skin.handle_clip;target_entity=loading?task.deposit:task.storage;
                        work_sync=true;
                        work_time=action_pose_phase(task.elapsed_ns,economy->handling_ns,
                            loading?skin.pickup_contact:skin.drop_contact,false,work_commit)*skin.handle_clip_seconds;
                    }
                }
            }
            if(!extracting_now){m.extraction_continues=false;m.extraction_source={};}
            bool attacking=false;double attack_time{};
            if(combat){
                CombatTask order{};
                if(combat_task(combat,batch.entities[i],&order)&&order.phase==COMBAT_STRIKING){
                    const auto period=w.content->actors[actors[i].definition].attack_period_ns;
                    if(!period)return false;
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
            p.rate=moved?float(distance/(dt*skin.move_speed)):1;
            const bool sync_attack=attacking&&!moved;
            const bool sync_work=work_sync&&!moved&&!sync_attack;
            if(sync_attack)p.time=attack_time;
            else if(sync_work)p.time=work_time;
            if(moved&&actors[i].hp>0)m.footfalls=walk_contact_crossings(p.time,dt*p.rate,skin.move_clip_seconds,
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
            if(!update_attachments(w,ids,stock,skin,batch.entities[i],m,pose)){fprintf(stderr,"Attachment state failed\n");return false;}
        }
    }
    if(status!=ecs::ECS_END)fprintf(stderr,"Visual query ended status=%u\n",unsigned(status));
    return status==ecs::ECS_END;
}
}
