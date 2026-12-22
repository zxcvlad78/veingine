#include "client_actor_visuals.hpp"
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
    ecs::EcsEntity tool{};
    float x{},z{},yaw{},fade_elapsed{};
    uint32_t previous_frame{},fade_from{};
    bool blending{};
};
template<typename T>T *get(World &w,ecs::EcsEntity e,ecs::EcsComponent id){
    return static_cast<T *>(ecs::ecs_get(w.ecs,e,id));
}
bool equipment_visual(World &w,const r3::RenderComponents &ids,InventoryLedger *ledger,
                      const ActorSkinAsset &skin,ecs::EcsEntity actor,const VisualMotion &state,const r3::SkinRenderer &pose){
    if(!state.tool.generation)return true;
    auto *visibility=get<scene::Visibility>(w,state.tool,w.scene.visibility);
    auto *mesh=get<r3::MeshRenderer>(w,state.tool,ids.mesh);
    auto *render_pose=get<r3::SkinRenderer>(w,state.tool,ids.skin);
    if(!visibility||!mesh||!render_pose)return false;
    *render_pose=pose;
    InventoryTotals stock{};
    if(!inventory_totals(ledger,actor,&stock))return false;
    visibility->visible=false;
    for(uint32_t i=0;i<skin.equipment_count;++i){
        const auto &e=skin.equipment[i];
        if(e.resource!=stock.equipped)continue;
        uint64_t count{};
        if(!inventory_quantity(ledger,actor,e.resource,&count))return false;
        if(!count)break;
        mesh->mesh=e.mesh;mesh->material=e.material;visibility->visible=true;break;
    }
    return true;
}
bool palette_sample(const ClientAssets &assets,const ActorSkinAsset &skin,const animation::AnimationPlayer &player,
                    uint32_t *a,uint32_t *b){
    const auto *palette=r3::skin_palette_asset(assets.server,skin.palette);
    return palette&&player.ready&&r3::skin_palette_frame(*palette,player.clip,player.sample.frame0,a)&&
           r3::skin_palette_frame(*palette,player.clip,player.sample.frame1,b);
}
} // namespace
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
    if(skin.equipment_count){
        const ecs::EcsComponent types[]{ids.mesh,ids.skin};
        if(ecs::ecs_spawn(w.ecs,{types,2},&state.tool)!=ecs::ECS_OK)return false;
        r3::MeshRenderer tool=body;tool.mesh=skin.equipment[0].mesh;tool.material=skin.equipment[0].material;
        scene::Parent parent{actor};scene::Visibility visible{false};
        if(ecs::ecs_set(w.ecs,state.tool,ids.mesh,&tool)!=ecs::ECS_OK||
           ecs::ecs_set(w.ecs,state.tool,ids.skin,&render_pose)!=ecs::ECS_OK||
           ecs::ecs_set(w.ecs,state.tool,w.scene.parent,&parent)!=ecs::ECS_OK||
           ecs::ecs_add(w.ecs,state.tool,w.scene.visibility,&visible)!=ecs::ECS_OK||
           !equipment_visual(w,ids,stock,skin,actor,state,render_pose))return false;
    }
    return ecs::ecs_add(w.ecs,actor,ids.skin,&render_pose)==ecs::ECS_OK&&
           ecs::ecs_add(w.ecs,actor,visual.animation,&player)==ecs::ECS_OK&&
           ecs::ecs_add(w.ecs,actor,visual.state,&state)==ecs::ECS_OK;
}
bool actor_visual_equipment_matches(World &w,const renderer3d::RenderComponents &ids,const ActorVisualComponents &visual,
                                    const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity e,bool *visible) {
    if(!visible||!stock)return false;
    const auto *a=get<Actor>(w,e,w.actor);const auto *state=get<VisualMotion>(w,e,visual.state);
    const auto *pose=get<r3::SkinRenderer>(w,e,ids.skin);
    if(!a||!state||!pose||a->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[a->definition];InventoryTotals totals{};
    if(!inventory_totals(stock,e,&totals))return false;
    const EquipmentMeshAsset *expected{};
    for(uint32_t i=0;i<skin.equipment_count;++i)if(skin.equipment[i].resource==totals.equipped){expected=skin.equipment+i;break;}
    if(!state->tool.generation){*visible=false;return expected==nullptr;}
    const auto *v=get<scene::Visibility>(w,state->tool,w.scene.visibility);
    const auto *m=get<r3::MeshRenderer>(w,state->tool,ids.mesh);
    const auto *p=get<r3::SkinRenderer>(w,state->tool,ids.skin);
    if(!v||!m||!p||v->visible!=(expected!=nullptr)||p->frame_a!=pose->frame_a||
       p->frame_b!=pose->frame_b||p->mix!=pose->mix||p->palette.owner!=pose->palette.owner||p->palette.slot!=pose->palette.slot||
       p->palette.generation!=pose->palette.generation)return false;
    *visible=v->visible;
    return !expected||(m->mesh.owner==expected->mesh.owner&&m->mesh.slot==expected->mesh.slot&&m->mesh.generation==expected->mesh.generation);
}
bool actor_visual_update(World &w,const renderer3d::RenderComponents &ids,const ActorVisualComponents &visual,
                         const ClientAssets &assets,InventoryLedger *stock,double dt){
    if(!isfinite(dt)||dt<=0||!stock){fprintf(stderr,"Visual tick invalid dt/stock\n");return false;}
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
            if(moved){
                const float target=atan2f(dx,dz)+skin.forward_yaw;
                // Bounded shortest-arc turn, rather than snapping every grid step.
                const float delta=atan2f(sinf(target-m.yaw),cosf(target-m.yaw));
                const float turn=float(dt*skin.turn_speed);
                const float next=m.yaw+fminf(turn,fmaxf(-turn,delta));
                m.yaw=atan2f(sinf(next),cosf(next));
                t.rotation={0,sinf(m.yaw*.5f),0,cosf(m.yaw*.5f)};
            }
            const uint32_t clip=moved?skin.move_clip:skin.idle_clip;
            if(p.clip!=clip){p.clip=clip;p.time=0;m.fade_from=m.previous_frame;m.fade_elapsed=0;m.blending=skin.transition_seconds>0;}
            p.rate=moved?float(distance/(dt*skin.move_speed)):1;
            if(!animation::animation_player_update(&p,assets.server,assets.rig_type,dt)){fprintf(stderr,"Animation sample failed: clip=%u rate=%g t=%g\n",p.clip,p.rate,p.time);return false;}
            uint32_t f0{},f1{};if(!palette_sample(assets,skin,p,&f0,&f1)){fprintf(stderr,"Palette sample failed\n");return false;}
            auto &pose=poses[i];pose={skin.palette,f0,f1,p.sample.fraction};
            if(m.blending){
                m.fade_elapsed+=float(dt);
                const float blend=fminf(1,m.fade_elapsed/skin.transition_seconds);
                if(blend<1){pose.frame_a=m.fade_from;pose.frame_b=p.sample.fraction<.5f?f0:f1;pose.mix=blend;}
                else m.blending=false;
            }
            m.previous_frame=pose.mix<.5f?pose.frame_a:pose.frame_b;
            if(!equipment_visual(w,ids,stock,skin,batch.entities[i],m,pose)){fprintf(stderr,"Equipment state failed\n");return false;}
        }
    }
    if(status!=ecs::ECS_END)fprintf(stderr,"Visual query ended status=%u\n",unsigned(status));
    return status==ecs::ECS_END;
}
}
