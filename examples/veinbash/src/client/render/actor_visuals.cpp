#include "simulation/match/match.hpp"
#include "client/render/actor_visuals.hpp"
#include "client/render/actor_attachment.hpp"
#include "client/render/actor_sections.hpp"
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
    ecs::EcsEntity body{},cargo{},wearables{},work_site{},extraction_source{};
    uint32_t wearable_count{},definition{};
    float x{},z{},yaw{},fade_elapsed{};
    uint32_t previous_frame{},fade_from{},footfalls{};
    bool blending{},extraction_continues{},root_rotated{},corpse_pose{};
};
struct WearableVisual {ecs::EcsEntity next;uint32_t slot;bool has_lod;bool cosmetic{};uint32_t choice{};};
template<typename T>T *get(ecs::EcsWorld *world,ecs::EcsEntity e,ecs::EcsComponent id){
    return static_cast<T *>(ecs::ecs_get(world,e,id));
}
template<typename T>T *get(PresentationWorld &p,ecs::EcsEntity e,ecs::EcsComponent id){return get<T>(p.ecs,e,id);}
// The authoritative actor is a world root with uniform positive scale.
// The presentation child needs inverse(root rotation) * desired world yaw.
bool identity_rotation(scene::Quaternion q){
    return q.x==0&&q.y==0&&q.z==0&&isfinite(q.w)&&q.w!=0;
}
bool body_rotation(scene::Quaternion root,float yaw,scene::Quaternion *out){
    if(!isfinite(yaw))return false;
    const float sn=sinf(yaw*.5f),cs=cosf(yaw*.5f);
    if(identity_rotation(root)){
        *out={0,sn,0,cs};return true;
    }
    const double n=double(root.x)*root.x+double(root.y)*root.y+double(root.z)*root.z+double(root.w)*root.w;
    if(!isfinite(n)||n<=0)return false;
    const double inv=1/sqrt(n),x=root.x*inv,y=root.y*inv,z=root.z*inv,w=root.w*inv;
    *out={float(z*sn-x*cs),float(w*sn-y*cs),float(-z*cs-x*sn),float(w*cs+y*sn)};
    return true;
}
bool selected_cargo(const World &,InventoryLedger *ledger,const ActorSkinAsset &skin,ecs::EcsEntity actor,
                    const CargoMeshAsset **cargo){
    *cargo=nullptr;if(!skin.cargo_count)return true;
    uint32_t resource{};
    if(!inventory_visual_cargo(ledger,actor,&resource))return false;
    *cargo=actor_visual_cargo_asset(skin,resource);return true;
}
const WearableMeshAsset *find_wearable(const ActorSkinAsset &skin,uint32_t slot,uint32_t resource){
    uint32_t lo=0,hi=skin.wearable_count;
    while(lo<hi){
        const uint32_t mid=lo+(hi-lo)/2;const auto &w=skin.wearables[mid];
        if(w.slot<slot||(w.slot==slot&&w.resource<resource))lo=mid+1;else hi=mid;
    }
    return lo<skin.wearable_count&&skin.wearables[lo].slot==slot&&skin.wearables[lo].resource==resource?skin.wearables+lo:nullptr;
}
// Shared by the actual local/remote attachment update and its native matcher.
struct WearableGeometry {assets::AssetHandle mesh{},material{};};
bool wearable_geometry(const WearableMeshAsset *choice,const ActorVisualRead &read,WearableGeometry *out){
    *out={};if(!choice)return true;
    *out={choice->mesh,choice->material};
    if(!choice->fit_count)return true;
    uint32_t resource{};
    if(!choice->fits||!read.slot(read.context,choice->fit_slot,&resource))return false;
    uint32_t lo=0,hi=choice->fit_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2u;if(choice->fits[mid].resource<resource)lo=mid+1;else hi=mid;}
    if(lo<choice->fit_count&&choice->fits[lo].resource==resource)*out={choice->fits[lo].mesh,choice->fits[lo].material};
    return true;
}
bool update_attachments_source(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                        const ClientAssets &assets,const ActorSkinAsset &skin,
                        const VisualMotion &state,const r3::SkinRenderer &pose,const ActorVisualRead &read){
    const auto *cargo=read.cargo;
    if(!read.slot||!actor_attachment_update(world,ids,state.cargo,cargo?cargo->mesh:assets::AssetHandle{},cargo?cargo->material:assets::AssetHandle{},pose))return false;
    auto child=state.wearables;uint32_t n=0;
    while(child.generation){
        if(n++>=state.wearable_count)return false;
        const auto *layer=get<WearableVisual>(world,child,visual.wearable);
        if(!layer)return false;
        assets::AssetHandle chosen_mesh{},chosen_material{};
        if(layer->cosmetic){
            if(layer->slot>=skin.cosmetic_count)return false;
            const auto &group=skin.cosmetics[layer->slot];
            if(layer->choice>=group.choice_count)return false;
            uint32_t covered=inventory_no_item;
            if(group.hidden_by_slot!=UINT32_MAX&&!read.slot(read.context,group.hidden_by_slot,&covered))return false;
            if(covered==inventory_no_item){
                chosen_mesh=group.choices[layer->choice].mesh;chosen_material=group.choices[layer->choice].material;
            }
        }else{
            uint32_t resource{};
            if(!read.slot(read.context,layer->slot,&resource))return false;
            WearableGeometry chosen{};
            if(!wearable_geometry(find_wearable(skin,layer->slot,resource),read,&chosen))return false;
            chosen_mesh=chosen.mesh;chosen_material=chosen.material;
        }
        if(!actor_attachment_update(world,ids,child,chosen_mesh,chosen_material,pose))return false;
        if(chosen_mesh.generation&&layer->has_lod){
            uint32_t set{};auto *lod=get<r3::MeshLod>(world,child,visual.lod);
            if(!lod||!client_mesh_lod(assets,chosen_mesh,&set))return false;
            lod->set=set;
        }
        child=layer->next;
    }
    return n==state.wearable_count;
}
struct LedgerVisualRead {const InventoryLedger *ledger;ecs::EcsEntity actor;const World *world;};
bool ledger_slot(void *opaque,uint32_t slot,uint32_t *resource){
    const auto &read=*static_cast<const LedgerVisualRead *>(opaque);
    return inventory_slot_resource(read.ledger,read.actor,slot,resource);
}
bool ledger_region(void *opaque,AnatomyRegionRef region,AnatomyRegionState *state){
    const auto &read=*static_cast<const LedgerVisualRead *>(opaque);
    return read.world&&anatomy_region_state(*read.world,read.actor,region,state);
}
bool update_attachments(PresentationWorld &p,const World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                        const ClientAssets &assets,InventoryLedger *ledger,const ActorSkinAsset &skin,
                        ecs::EcsEntity actor,ecs::EcsEntity proxy,const VisualMotion &state,const r3::SkinRenderer &pose,bool *dirty,const CargoMeshAsset **selected=nullptr){
    const CargoMeshAsset *cargo{};
    if(!selected_cargo(w,ledger,skin,actor,&cargo))return false;
    LedgerVisualRead source{ledger,actor,&w};const ActorVisualRead read{&source,ledger_slot,cargo,ledger_region};
    if(!update_attachments_source(p.ecs,ids,visual,assets,skin,state,pose,read)||
       !actor_regions_update(p.ecs,ids,visual,assets,skin,proxy,pose,read,dirty))return false;
    if(selected)*selected=cargo;
    return true;
}
bool spawn_wearables(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,const ClientAssets &assets,
                     const ActorSkinAsset &skin,ecs::EcsEntity actor,const r3::MeshRenderer &body,
                     const r3::SkinRenderer &pose,VisualMotion &state){
    for(uint32_t begin=0;begin<skin.wearable_count;){
        uint32_t end=begin+1;const auto &first=skin.wearables[begin];
        while(end<skin.wearable_count&&skin.wearables[end].slot==first.slot)++end;
        uint32_t core=begin;
        while(core<end&&!skin.wearables[core].mesh.generation)++core;
        if(core==end){begin=end;continue;} // all alternatives are independent region sections
        const auto &first_core=skin.wearables[core];
        ecs::EcsEntity child{};
        if(!actor_attachment_spawn(world,ids,actor,body,pose,first_core.mesh,first_core.material,skin.bounds,&child))return false;
        uint32_t first_set{};bool lod=visual.lod!=UINT32_MAX&&client_mesh_lod(assets,first_core.mesh,&first_set);
        for(uint32_t j=core;lod&&j<end;++j){
            const auto &w=skin.wearables[j];uint32_t set{};
            if(w.mesh.generation)lod=client_mesh_lod(assets,w.mesh,&set);
            for(uint32_t k=0;lod&&k<w.fit_count;++k)lod=client_mesh_lod(assets,w.fits[k].mesh,&set);
        }
        WearableVisual layer{state.wearables,first.slot,lod};
        if(ecs::ecs_add(world,child,visual.wearable,&layer)!=ecs::ECS_OK||
           (lod&&ecs::ecs_add(world,child,visual.lod,&first_set)!=ecs::ECS_OK)){
            ecs::ecs_despawn(world,child);return false;
        }
        state.wearables=child;++state.wearable_count;begin=end;
    }
    return state.wearable_count==skin.wearable_core_slot_count;
}
bool spawn_cosmetics(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,const ClientAssets &assets,
                    const ActorSkinAsset &skin,ecs::EcsEntity actor,const r3::MeshRenderer &body,
                    const r3::SkinRenderer &pose,uint64_t code,VisualMotion &state){
    if(!skin.cosmetic_count)return code==0;
    if(!skin.cosmetics||!skin.cosmetic_combinations)return false;
    if(code>=skin.cosmetic_combinations)return false;
    for(uint32_t group_id=0;group_id<skin.cosmetic_count;++group_id){
        const auto &group=skin.cosmetics[group_id];if(!group.choice_count||!group.choices)return false;
        const uint32_t choice_id=uint32_t(code%group.choice_count);code/=group.choice_count;
        const auto &choice=group.choices[choice_id];if(!choice.mesh.generation)continue;
        ecs::EcsEntity child{};
        if(!actor_attachment_spawn(world,ids,actor,body,pose,choice.mesh,choice.material,skin.bounds,&child))return false;
        uint32_t set{};const bool lod=visual.lod!=UINT32_MAX&&client_mesh_lod(assets,choice.mesh,&set);
        WearableVisual layer{state.wearables,group_id,lod,true,choice_id};r3::MeshLod lod_choice{set};
        if(ecs::ecs_add(world,child,visual.wearable,&layer)!=ecs::ECS_OK||
           (lod&&ecs::ecs_add(world,child,visual.lod,&lod_choice)!=ecs::ECS_OK)){
            ecs::ecs_despawn(world,child);return false;
        }
        state.wearables=child;++state.wearable_count;
    }
    return code==0;
}
void discard_parts(ecs::EcsWorld *world,const ActorVisualComponents &visual,const VisualMotion &state){
    if(state.cargo.generation)ecs::ecs_despawn(world,state.cargo);
    auto child=state.wearables;
    for(uint32_t i=0;child.generation&&i<state.wearable_count;++i){
        const auto *layer=get<WearableVisual>(world,child,visual.wearable);if(!layer)break;
        const auto next=layer->next;ecs::ecs_despawn(world,child);child=next;
    }
}
template<typename Attachment> bool attachment_matches(ecs::EcsWorld *world,const r3::RenderComponents &ids,ecs::EcsEntity child,
                        const Attachment *expected,const r3::SkinRenderer &pose,bool *visible){
    if(expected&&!expected->mesh.generation)expected=nullptr;
    if(!child.generation){*visible=false;return expected==nullptr;}
    const auto *v=get<scene::Visibility>(world,child,ids.scene.visibility);
    if(!v||v->visible!=(expected!=nullptr))return false;
    *visible=v->visible;
    if(!expected)return true;
    const auto *m=get<r3::MeshRenderer>(world,child,ids.mesh);
    const auto *child_pose=get<r3::SkinRenderer>(world,child,ids.skin);
    if(!m||!child_pose||child_pose->frame_a!=pose.frame_a||
       child_pose->frame_b!=pose.frame_b||child_pose->mix!=pose.mix||child_pose->palette.owner!=pose.palette.owner||child_pose->palette.slot!=pose.palette.slot||
       child_pose->palette.generation!=pose.palette.generation)return false;
    return (m->mesh.owner==expected->mesh.owner&&m->mesh.slot==expected->mesh.slot&&m->mesh.generation==expected->mesh.generation&&
       m->material.owner==expected->material.owner&&m->material.slot==expected->material.slot&&m->material.generation==expected->material.generation);
}
bool palette_sample(const ClientAssets &assets,const ActorSkinAsset &skin,const animation::AnimationPlayer &player,
                    uint32_t *a,uint32_t *b){
    const auto *palette=r3::skin_palette_asset(assets.server,skin.palette);
    const auto *rig=static_cast<const animation::RigData *>(assets::asset_get(assets.server,skin.rig,assets.rig_type));
    return palette&&rig&&assets::skeleton_layout_matches(skin.skeleton,rig->layout)&&
           assets::skeleton_layout_matches(skin.skeleton,palette->skeleton)&&player.ready&&r3::skin_palette_frame(*palette,player.clip,player.sample.frame0,a)&&
           r3::skin_palette_frame(*palette,player.clip,player.sample.frame1,b);
}
// Initial attachment and a live-to-dead transition share one authored static
// pose. Loading a save never advances authoritative time just to lie a body down.
bool corpse_pose(const ClientAssets &assets,const ActorSkinAsset &skin,VisualMotion &m,
                animation::AnimationPlayer &player,const scene::Transform &root,
                scene::Transform &body,r3::SkinRenderer &pose){
    m.footfalls=0;
    if(m.corpse_pose)return true;
    if(skin.corpse_clip!=UINT32_MAX){
        player.clip=skin.corpse_clip;player.time=skin.corpse_time;player.rate=1;
        if(!animation::animation_player_update(&player,assets.server,assets.rig_type,0))return false;
        uint32_t f0{},f1{};if(!palette_sample(assets,skin,player,&f0,&f1))return false;
        pose={skin.palette,f0,f1,player.sample.fraction};
        scene::Quaternion q{};if(!body_rotation(root.rotation,m.yaw,&q))return false;
        const float sn=sinf(skin.corpse_roll*.5f),cs=cosf(skin.corpse_roll*.5f);
        body.rotation={q.x*cs+q.y*sn,q.y*cs-q.x*sn,q.z*cs+q.w*sn,q.w*cs-q.z*sn};
    }
    m.corpse_pose=true;m.blending=false;m.extraction_continues=false;return true;
}
bool corpse_ground_contact(const ActorSkinAsset &skin,const scene::Transform &root,
                           const CargoMeshAsset *cargo,scene::Transform &body){
    if(skin.corpse_clip==UINT32_MAX)return true;
    const auto rot=root.rotation;
    const double norm=double(rot.x)*rot.x+double(rot.y)*rot.y+double(rot.z)*rot.z+double(rot.w)*rot.w;
    if(!isfinite(norm)||norm<=0)return false;
    const double h=fmaxf(skin.corpse_offset,cargo?cargo->corpse_ground_offset:0);
    body.translation={float(h*2*(double(rot.x)*rot.y+double(rot.z)*rot.w)/norm),
        float(h*(1-2*(double(rot.x)*rot.x+double(rot.z)*rot.z)/norm)),
        float(h*2*(double(rot.y)*rot.z-double(rot.x)*rot.w)/norm)};
    return true;
}
struct PoseAction {uint32_t clip;float face_x,face_z;double time;bool synchronized,contact,count_contacts,nonloop;uint32_t exact_frame{UINT32_MAX};};
const WearableMeshAsset *equipped_work_visual_source(const ActorSkinAsset &skin,const ActorVisualRead &read,uint32_t resource){
    if(resource==inventory_no_tool||!read.slot)return nullptr;
    for(uint32_t i=0;i<skin.wearable_count;++i){
        const auto &item=skin.wearables[i];uint32_t equipped{};
        if(item.resource==resource&&item.work_clip!=UINT32_MAX&&read.slot(read.context,item.slot,&equipped)&&equipped==resource)return &item;
    }
    return nullptr;
}
bool map_pose_action(const ActorSkinAsset &skin,const ActorVisualRead &read,const ActorActionSample &sample,float dx,float dz,
                     bool moved,bool count_contacts,const ActorActionObservation *observed,PoseAction *out){
    if(!out||!actor_action_sample_valid(sample))return false;
    PoseAction result{skin.idle_clip,sample.face_x,sample.face_z,0,false,false,count_contacts,false};
    const bool commit=sample.flags&ACTOR_ACTION_COMMITTED;
    switch(sample.kind){
    case ACTOR_ACTION_IDLE:break;
    case ACTOR_ACTION_CONSTRUCT:
        if(skin.construct_clip!=UINT32_MAX)result.clip=skin.construct_clip;
        break;
    case ACTOR_ACTION_EXTRACT:{
        result.clip=skin.handle_clip;float marker=skin.pickup_contact,duration=skin.handle_clip_seconds;
        if(sample.tool!=inventory_no_tool){
            const auto *item=equipped_work_visual_source(skin,read,sample.tool);
            result.clip=item?item->work_clip:UINT32_MAX;
            if(item){marker=item->work_contact;duration=item->work_clip_seconds;}
        }
        if(result.clip==UINT32_MAX){result.clip=skin.idle_clip;result.face_x=result.face_z=0;break;}
        result.synchronized=true;result.contact=commit;
        result.time=action_pose_progress(sample.phase,marker,sample.flags&ACTOR_ACTION_REPEATED,commit)*duration;
        break;
    }
    case ACTOR_ACTION_PICKUP:case ACTOR_ACTION_DROP:
        if(skin.handle_clip!=UINT32_MAX){
            result.clip=skin.handle_clip;result.synchronized=true;result.contact=commit;
            result.time=action_pose_progress(sample.phase,sample.kind==ACTOR_ACTION_PICKUP?skin.pickup_contact:skin.drop_contact,false,commit)*skin.handle_clip_seconds;
        }else result.face_x=result.face_z=0;
        break;
    case ACTOR_ACTION_GROUND_PICKUP:{
        // Local native observation supplies the actual equipped support tool
        // and contact fraction. No new remote wire state; an unbound action
        // never pretends that the legacy warehouse clip meets the ground.
        if(observed&&read.slot)for(uint32_t i=0;i<skin.ground_pickup_count;++i){
            const auto &binding=skin.ground_pickups[i];uint32_t equipped{};
            if(binding.slot!=observed->ground_slot||binding.tool!=observed->ground_tool||binding.resource!=observed->ground_resource||
               !read.slot(read.context,binding.slot,&equipped)||equipped!=binding.tool)continue;
            double phase{};
            if(!finite_action_pose_progress(sample.phase,observed->ground_contact_phase,binding.contact,commit,&phase))return false;
            result.clip=binding.clip;result.synchronized=true;result.contact=commit;result.nonloop=true;
            result.time=phase*binding.seconds;if(commit)result.exact_frame=binding.contact_frame;
            break;
        }
        break;
    }
    case ACTOR_ACTION_STRIKE:
        if(skin.attack_clip==UINT32_MAX)return false;
        result.clip=skin.attack_clip;result.synchronized=true;result.time=double(sample.phase)*skin.attack_clip_seconds;
        break;
    }
    if(moved&&!result.nonloop){result.face_x=dx;result.face_z=dz;}
    *out=result;return true;
}
bool advance_pose(const ClientAssets &assets,const ActorSkinAsset &skin,VisualMotion &m,animation::AnimationPlayer &player,
                  const scene::Transform &t,scene::Transform &body,r3::SkinRenderer &pose,double dt,double distance,const PoseAction &action){
    const bool moved=distance>0;m.footfalls=0;
    const float previous_yaw=m.yaw;
    if(action.face_x!=0||action.face_z!=0){
        const float target=atan2f(action.face_x,action.face_z)+skin.forward_yaw;
        // Bounded shortest-arc turn, rather than snapping every grid step.
        const float delta=atan2f(sinf(target-m.yaw),cosf(target-m.yaw));
        const float turn=float(dt*skin.turn_speed);
        const float next=m.yaw+fminf(turn,fmaxf(-turn,delta));
        m.yaw=atan2f(sinf(next),cosf(next));
    }
    const bool root_rotated=!identity_rotation(t.rotation);
    if((previous_yaw!=m.yaw||root_rotated||m.root_rotated)&&
       !body_rotation(t.rotation,m.yaw,&body.rotation))return false;
    m.root_rotated=root_rotated;
    const uint32_t clip=moved?skin.move_clip:action.clip;
    if(player.clip!=clip){player.clip=clip;player.time=0;m.fade_from=m.previous_frame;m.fade_elapsed=0;m.blending=skin.transition_seconds>0;}
    const float scale=t.scale.x;
    if(!isfinite(scale)||scale<=0)return false;
    player.rate=moved?float(distance/(dt*skin.move_speed*scale)):1;
    player.loop=moved||!action.nonloop;
    if(action.synchronized&&!moved)player.time=action.time;
    if(moved&&action.count_contacts)m.footfalls=walk_contact_crossings(player.time,dt*player.rate,skin.move_clip_seconds,
        skin.footfall_phases,skin.footfall_count);
    if(action.contact&&!moved)m.blending=false;
    if(!animation::animation_player_update(&player,assets.server,assets.rig_type,(action.synchronized&&!moved)?0:dt)){fprintf(stderr,"Animation sample failed: clip=%u rate=%g t=%g\n",player.clip,player.rate,player.time);return false;}
    if(!moved&&action.exact_frame!=UINT32_MAX)player.sample={action.exact_frame,action.exact_frame,0};
    uint32_t f0{},f1{};if(!palette_sample(assets,skin,player,&f0,&f1)){fprintf(stderr,"Palette sample failed\n");return false;}
    pose={skin.palette,f0,f1,player.sample.fraction};
    if(m.blending){
        m.fade_elapsed+=float(dt);
        const float blend=fminf(1,m.fade_elapsed/skin.transition_seconds);
        if(blend<1){pose.frame_a=m.fade_from;pose.frame_b=player.sample.fraction<.5f?f0:f1;pose.mix=blend;}
        else m.blending=false;
    }
    m.previous_frame=pose.mix<.5f?pose.frame_a:pose.frame_b;
    return true;
}
} // namespace
const CargoMeshAsset *actor_visual_cargo_asset(const ActorSkinAsset &skin,uint32_t resource){
    if(resource==inventory_no_item)return nullptr;
    for(uint32_t i=0;i<skin.cargo_count;++i)if(skin.cargo[i].resource==resource)return skin.cargo+i;
    return nullptr;
}
const WearableMeshAsset *actor_equipped_work_visual(const ActorSkinAsset &skin,const InventoryLedger *stock,
                                                    ecs::EcsEntity actor,uint32_t resource){
    LedgerVisualRead source{stock,actor,nullptr};
    return equipped_work_visual_source(skin,{&source,ledger_slot},resource);
}
ecs::EcsEntity actor_visual_body_proxy(const ecs::EcsWorld *world,const ActorVisualComponents &visual,ecs::EcsEntity proxy){
    const auto *state=static_cast<const VisualMotion *>(ecs::ecs_get_const(world,proxy,visual.state));
    return state?state->body:proxy;
}
const ActorSkinAsset *actor_visual_skin_proxy(const ecs::EcsWorld *world,const ActorVisualComponents &visual,const ClientAssets &assets,ecs::EcsEntity proxy){
    const auto *state=static_cast<const VisualMotion *>(ecs::ecs_get_const(world,proxy,visual.state));
    return state&&assets.skins&&state->definition<assets.actor_count?assets.skins+state->definition:nullptr;
}
ecs::EcsEntity actor_visual_body(const PresentationWorld &p,const ActorVisualComponents &visual,ecs::EcsEntity actor){
    return actor_visual_body_proxy(p.ecs,visual,presentation_proxy(p,actor));
}
// A rigged body, optional cargo, one item per authored wearable slot and
// one cosmetic per group all own actual skinned meshes. Rigid roots own none.
static bool skinned_parts(const ClientAssets &assets,uint32_t *out){
    if(!out||(assets.actor_count&&!assets.skins))return false;
    uint32_t maximum=0;
    for(uint32_t i=0;i<assets.actor_count;++i){
        const auto &s=assets.skins[i];
        if(!s.rig.generation)continue;
        const uint64_t n=1ull+uint64_t(s.cargo_count!=0)+s.wearable_core_slot_count+s.cosmetic_count+s.section_count;
        if(n>UINT32_MAX)return false;
        if(n>maximum)maximum=uint32_t(n);
    }
    *out=maximum;return true;
}
uint32_t actor_visual_world_capacity(const ClientAssets &assets){
    uint32_t parts{};
    return skinned_parts(assets,&parts)&&parts<UINT32_MAX?parts+1:0; // include root
}
uint32_t actor_visual_capacity(const ClientAssets &assets){
    uint32_t parts{};
    return skinned_parts(assets,&parts)?(parts?parts:1):0; // rigid portrait root
}
bool actor_visual_skinned_capacity(const ClientAssets &assets,const ActorRuntimeConfig &actors,uint32_t presentation_limit,uint32_t *out){
    const uint32_t bodies=actor_body_limit(actors);uint32_t parts{};
    if(!out||!actors.max_actors||bodies<actors.max_actors||!presentation_limit||!skinned_parts(assets,&parts))return false;
    // Retained corpses still own the body and its actual equipment skin poses.
    const uint64_t required=uint64_t(bodies)*parts;
    if(required>presentation_limit)return false;
    *out=uint32_t(required);return true;
}
bool actor_visual_parts_proxy(const ecs::EcsWorld *world,const ActorVisualComponents &visual,ecs::EcsEntity proxy,
                        ecs::EcsEntity *out,uint32_t capacity,uint32_t *count){
    if(!count||(capacity&&!out))return false;
    const auto *state=static_cast<const VisualMotion *>(ecs::ecs_get_const(world,proxy,visual.state));
    if(!state){*count=0;return true;}
    uint32_t sections{};if(!actor_regions_parts(world,visual,proxy,nullptr,0,&sections))return false;
    const uint64_t total=uint64_t(state->cargo.generation!=0)+state->wearable_count+sections;
    if(total>UINT32_MAX||(out&&capacity<total))return false;
    uint32_t n=0;
    if(state->cargo.generation){if(out)out[n]=state->cargo;++n;}
    auto child=state->wearables;
    for(uint32_t i=0;i<state->wearable_count;++i){
        const auto *layer=static_cast<const WearableVisual *>(ecs::ecs_get_const(world,child,visual.wearable));
        if(!layer)return false;
        if(out)out[n]=child;
        ++n;child=layer->next;
    }
    if(child.generation||!actor_regions_parts(world,visual,proxy,out?out+n:nullptr,out?capacity-n:0,&sections))return false;
    *count=n+sections;return true;
}
bool actor_visual_parts(const PresentationWorld &p,const ActorVisualComponents &visual,ecs::EcsEntity actor,
                        ecs::EcsEntity *out,uint32_t capacity,uint32_t *count){
    return actor_visual_parts_proxy(p.ecs,visual,presentation_proxy(p,actor),out,capacity,count);
}
bool actor_visual_footfalls(const PresentationWorld &p,const ActorVisualComponents &visual,ecs::EcsEntity actor,uint32_t *count){
    if(!count)return false;
    const auto proxy=presentation_proxy(p,actor);
    const auto *state=static_cast<const VisualMotion *>(ecs::ecs_get_const(p.ecs,proxy,visual.state));
    if(!state)return false;
    *count=state->footfalls;return true;
}
bool actor_visual_register_proxy(ecs::EcsWorld *world,ActorVisualComponents *out,ecs::EcsComponent lod){
    if(!out)return false;
    const ecs::EcsComponentDesc defs[]{
        {sizeof(animation::AnimationPlayer),alignof(animation::AnimationPlayer),ecs::ECS_ARCHETYPE},
        {sizeof(VisualMotion),alignof(VisualMotion),ecs::ECS_ARCHETYPE},
        {sizeof(WearableVisual),alignof(WearableVisual),ecs::ECS_ARCHETYPE},
        {0,1,ecs::ECS_ARCHETYPE},
        {sizeof(ActorRegionParts),alignof(ActorRegionParts),ecs::ECS_SPARSE},
        {sizeof(ActorRegionChild),alignof(ActorRegionChild),ecs::ECS_SPARSE}};
    ecs::EcsComponent ids[6]{};
    if(ecs::ecs_register_bundle(world,defs,6,nullptr,0,ids)!=ecs::ECS_OK)return false;
    *out={ids[0],ids[1],ids[2],ids[3],lod,ids[4],ids[5]};return true;
}
bool actor_visual_register(PresentationWorld &p,ActorVisualComponents *out,ecs::EcsComponent lod){return actor_visual_register_proxy(p.ecs,out,lod);}
bool actor_visual_detach_proxy(ecs::EcsWorld *world,const ActorVisualComponents &visual,ecs::EcsEntity proxy){
    const auto *state=get<VisualMotion>(world,proxy,visual.state);if(!state)return true;
    const auto owned=*state;if(!actor_regions_detach(world,visual,proxy))return false;discard_parts(world,visual,owned);
    return ecs::ecs_despawn(world,owned.body)==ecs::ECS_OK;
}
bool actor_visual_detach(PresentationWorld &p,const ActorVisualComponents &visual,ecs::EcsEntity proxy){return actor_visual_detach_proxy(p.ecs,visual,proxy);}
bool actor_visual_attach_proxy(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                         const ClientAssets &assets,ecs::EcsEntity proxy,uint32_t definition,uint64_t appearance_code,
                         const scene::Transform &root,const r3::MeshRenderer &body,const ActorVisualRead &read,bool include_cargo,bool corpse){
    if(!world||!proxy.generation||definition>=assets.actor_count||!read.slot)return false;
    const auto &skin=assets.skins[definition];if(!skin.rig.generation||(skin.section_count&&!read.region))return false;
    const auto root_rotation=root.rotation;
    VisualMotion state{};state.x=root.translation.x;state.z=root.translation.z;
    state.yaw=skin.forward_yaw;state.definition=definition;state.root_rotated=!identity_rotation(root_rotation);
    animation::AnimationPlayer player{};player.rig=skin.rig;player.clip=skin.idle_clip;
    if(!animation::animation_player_update(&player,assets.server,assets.rig_type,0))return false;
    r3::SkinRenderer render_pose{skin.palette,0,0,player.sample.fraction};
    if(!palette_sample(assets,skin,player,&render_pose.frame_a,&render_pose.frame_b))return false;
    scene::Transform body_transform{};
    if(!body_rotation(root_rotation,state.yaw,&body_transform.rotation)||
       (corpse&&(!corpse_pose(assets,skin,state,player,root,body_transform,render_pose)||
                 !corpse_ground_contact(skin,root,read.cargo,body_transform))))return false;
    state.previous_frame=render_pose.frame_a;
    auto mesh=body;mesh.bounds=skin.bounds;mesh.has_bounds=true;
    if(!actor_attachment_spawn(world,ids,proxy,mesh,render_pose,mesh.mesh,mesh.material,skin.bounds,&state.body))return false;
    auto fail=[&](){actor_regions_detach(world,visual,proxy);discard_parts(world,visual,state);ecs::ecs_despawn(world,state.body);return false;};
    const scene::Visibility shown{true};r3::MeshLod lod{};
    if(ecs::ecs_set(world,state.body,ids.scene.local,&body_transform)!=ecs::ECS_OK||
       ecs::ecs_set(world,state.body,ids.scene.visibility,&shown)!=ecs::ECS_OK||
       (visual.lod!=UINT32_MAX&&client_mesh_lod(assets,mesh.mesh,&lod.set)&&ecs::ecs_add(world,state.body,visual.lod,&lod)!=ecs::ECS_OK))return fail();
    if((include_cargo&&skin.cargo_count&&!actor_attachment_spawn(world,ids,state.body,mesh,render_pose,skin.cargo[0].mesh,skin.cargo[0].material,skin.cargo_bounds,&state.cargo))||
       !spawn_wearables(world,ids,visual,assets,skin,state.body,mesh,render_pose,state)||
       !spawn_cosmetics(world,ids,visual,assets,skin,state.body,mesh,render_pose,appearance_code,state)||
       !update_attachments_source(world,ids,visual,assets,skin,state,render_pose,read)||
       !actor_regions_attach(world,ids,visual,assets,skin,proxy,state.body,read))return fail();
    if(ecs::ecs_add(world,proxy,visual.animation,&player)!=ecs::ECS_OK)return fail();
    if(ecs::ecs_add(world,proxy,visual.state,&state)==ecs::ECS_OK)return true;
    ecs::ecs_remove(world,proxy,visual.animation);return fail();
}
bool actor_visual_attach(PresentationWorld &p,const World &w,const renderer3d::RenderComponents &ids,const ActorVisualComponents &visual,
                         const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity actor,const r3::MeshRenderer &body){
    ActorView a_data{};const auto *a=world_body_view(w,actor,&a_data);
    if(!a||a->definition>=assets.actor_count||!stock)return false;
    const auto *root=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,actor,w.scene.local));
    const auto proxy=presentation_proxy(p,actor);const auto &skin=assets.skins[a->definition];const CargoMeshAsset *cargo{};
    if(!root||!selected_cargo(w,stock,skin,actor,&cargo))return false;
    LedgerVisualRead source{stock,actor,&w};
    return actor_visual_attach_proxy(p.ecs,ids,visual,assets,proxy,a->definition,a->appearance_code,*root,body,{&source,ledger_slot,cargo,ledger_region},true,world_corpse(w,actor));
}
bool actor_visual_equipment_matches(PresentationWorld &p,const World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                                    const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity e,bool *visible) {
    if(!visible||!stock)return false;
    ActorView a_data{};const auto *a=world_body_view(w,e,&a_data);const auto *state=get<VisualMotion>(p,presentation_proxy(p,e),visual.state);
    const auto *pose=get<r3::SkinRenderer>(p,actor_visual_body(p,visual,e),ids.skin);
    if(!a||!state||!pose||a->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[a->definition];
    *visible=false;
    auto child=state->wearables;
    for(uint32_t n=0;n<state->wearable_count;++n){
        const auto *layer=get<WearableVisual>(p,child,visual.wearable);if(!layer)return false;
        if(!layer->cosmetic){
            bool work_slot=false;
            for(uint32_t j=0;j<skin.wearable_count;++j)if(skin.wearables[j].slot==layer->slot&&skin.wearables[j].work_clip!=UINT32_MAX){work_slot=true;break;}
            if(work_slot){
                uint32_t item{};bool shown{};
                if(!inventory_slot_resource(stock,e,layer->slot,&item))return false;
                const auto *expected=find_wearable(skin,layer->slot,item);
                LedgerVisualRead source{stock,e,&w};const ActorVisualRead read{&source,ledger_slot,nullptr,ledger_region};
                WearableGeometry fitted{};
                if(!wearable_geometry(expected,read,&fitted)||!attachment_matches(p.ecs,ids,child,&fitted,*pose,&shown))return false;
                *visible|=shown&&expected&&expected->work_clip!=UINT32_MAX;
            }
        }
        child=layer->next;
    }
    return !child.generation;
}
bool actor_visual_cargo_matches(PresentationWorld &p,const World &w,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                                const ClientAssets &assets,InventoryLedger *stock,ecs::EcsEntity e,bool *visible,uint32_t *resource){
    if(!visible||!resource||!stock)return false;
    ActorView a_data{};const auto *a=world_body_view(w,e,&a_data);const auto *state=get<VisualMotion>(p,presentation_proxy(p,e),visual.state);
    const auto *pose=get<r3::SkinRenderer>(p,actor_visual_body(p,visual,e),ids.skin);
    if(!a||!state||!pose||a->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[a->definition];
    const CargoMeshAsset *cargo{};
    if(!selected_cargo(w,stock,skin,e,&cargo))return false;
    *resource=cargo?cargo->resource:UINT32_MAX;
    return attachment_matches(p.ecs,ids,state->cargo,cargo,*pose,visible);
}
bool actor_visual_proxy_stats(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                              const ClientAssets &assets,ecs::EcsEntity proxy,const ActorVisualRead &read,ActorVisualStats *out){
    if(!read.slot||!out)return false;
    const auto *state=get<VisualMotion>(world,proxy,visual.state);
    const auto *player=get<animation::AnimationPlayer>(world,proxy,visual.animation);
    if(!state||!player||state->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[state->definition];
    const auto *pose=get<r3::SkinRenderer>(world,state->body,ids.skin);
    if(!pose)return false;
    ActorVisualStats result{};result.clip=player->clip;result.frame_a=pose->frame_a;result.frame_b=pose->frame_b;result.mix=pose->mix;result.walking=player->clip==skin.move_clip&&skin.move_clip!=skin.idle_clip;
    auto child=state->wearables;
    for(uint32_t n=0;n<state->wearable_count;++n){
        const auto *layer=get<WearableVisual>(world,child,visual.wearable);if(!layer)return false;
        bool shown{};
        if(layer->cosmetic){
            if(layer->slot>=skin.cosmetic_count)return false;
            const auto &group=skin.cosmetics[layer->slot];uint32_t covered=inventory_no_item;
            if(layer->choice>=group.choice_count||(group.hidden_by_slot!=UINT32_MAX&&!read.slot(read.context,group.hidden_by_slot,&covered)))return false;
            const auto *expected=covered==inventory_no_item?group.choices+layer->choice:nullptr;
            if(!attachment_matches(world,ids,child,expected,*pose,&shown))return false;
            result.cosmetics+=shown;
        }else{
            uint32_t resource{};
            WearableGeometry fitted{};
            if(!read.slot(read.context,layer->slot,&resource)||!wearable_geometry(find_wearable(skin,layer->slot,resource),read,&fitted)||
               !attachment_matches(world,ids,child,&fitted,*pose,&shown))return false;
            result.wearables+=shown;
        }
        child=layer->next;
    }
    if(child.generation||!attachment_matches(world,ids,state->cargo,read.cargo,*pose,&result.cargo))return false;
    *out=result;return true;
}
bool actor_visual_update_proxy(ecs::EcsWorld *world,const r3::RenderComponents &ids,const ActorVisualComponents &visual,
                               const ClientAssets &assets,ecs::EcsEntity proxy,const scene::Transform &root,double dt,const ActorVisualRead &read,const ActorActionSample &sample,bool authoritative_stationary){
    if(!isfinite(dt)||dt<=0||(authoritative_stationary&&sample.kind==ACTOR_ACTION_IDLE))return false;
    auto *m=get<VisualMotion>(world,proxy,visual.state);auto *player=get<animation::AnimationPlayer>(world,proxy,visual.animation);
    if(!m||!player||m->definition>=assets.actor_count)return false;
    const auto &skin=assets.skins[m->definition];
    if(skin.section_count&&!read.region)return false;
    auto *body=get<scene::Transform>(world,m->body,ids.scene.local);
    auto *pose=get<r3::SkinRenderer>(world,m->body,ids.skin);
    if(!body||!pose)return false;
    const float dx=root.translation.x-m->x,dz=root.translation.z-m->z;m->x=root.translation.x;m->z=root.translation.z;
    // Always consume the presented position, including residual correction,
    // so leaving the stationary phase cannot accumulate synthetic gait.
    const double distance=authoritative_stationary?0:hypot(double(dx),double(dz));
    PoseAction action{};
    if(!map_pose_action(skin,read,sample,dx,dz,distance>0,false,nullptr,&action))return false;
    bool dirty{};const auto body_entity=m->body;
    return advance_pose(assets,skin,*m,*player,root,*body,*pose,dt,distance,action)&&
           update_attachments_source(world,ids,visual,assets,skin,*m,*pose,read)&&
           actor_regions_update(world,ids,visual,assets,skin,proxy,*pose,read,&dirty)&&
           (!dirty||actor_regions_reconcile(world,ids,visual,assets,skin,proxy,body_entity,read));
}
bool actor_visual_update(PresentationWorld &p,const World &w,const renderer3d::RenderComponents &ids,const ActorVisualComponents &visual,
                         const ClientAssets &assets,InventoryLedger *stock,double dt,const Logistics *logistics,
                         const EconomyDefinitions *economy,const Construction *construction,const ecs::EcsEntity *sites,uint32_t site_count,const Combat *combat,const MatchRuntime *match){
    if(!isfinite(dt)||dt<=0||!stock){fprintf(stderr,"Visual tick invalid dt/stock\n");return false;}
    // Match content is immutable for its lifetime. A new catalog requires
    // rebuilding bindings; never reinterpret cached indices under a new asset.
    if(!w.content||(assets.content.generation&&
       assets::asset_get(assets.server,assets.content,assets.content_type)!=w.content))return false;
    if(!match&&construction)for(uint32_t i=0;i<site_count;++i){
        ConstructionTask work{};
        if(construction_task(construction,sites[i],&work)&&work.phase==CONSTRUCTION_WORKING){
            auto *state=get<VisualMotion>(p,presentation_proxy(p,work.worker),visual.state);
            if(state)state->work_site=sites[i];
        }
    }
    const ecs::EcsComponent types[]{p.authority_link,p.scene.local,visual.animation,visual.state};
    // ECS query IDs must be sorted; keep column lookup order separate.
    ecs::EcsComponent required[4]{};
    for(unsigned i=0;i<4;++i){
        unsigned j=i;
        while(j&&required[j-1]>types[i]){required[j]=required[j-1];--j;}
        required[j]=types[i];
    }
    ecs::EcsQuery query{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(p.ecs,{required,4},{},&query)!=ecs::ECS_OK){fprintf(stderr,"Visual query begin failed\n");return false;}
    ecs::EcsStatus status{};uint32_t dirty_count=0;
    while((status=ecs::ecs_query_next(&query,&batch))==ecs::ECS_OK){
        size_t strides[4]{};
        auto *actors=static_cast<const ecs::EcsEntity *>(ecs::ecs_batch_column_const(&batch,types[0],&strides[0]));
        auto *transforms=static_cast<const scene::Transform *>(ecs::ecs_batch_column_const(&batch,types[1],&strides[1]));
        auto *players=static_cast<animation::AnimationPlayer *>(ecs::ecs_batch_column(&batch,types[2],&strides[2]));
        auto *motion=static_cast<VisualMotion *>(ecs::ecs_batch_column(&batch,types[3],&strides[3]));
        if(!actors||!transforms||!players||!motion||strides[0]!=sizeof(ecs::EcsEntity)||
           strides[1]!=sizeof(scene::Transform)||strides[2]!=sizeof(animation::AnimationPlayer)||
           strides[3]!=sizeof(VisualMotion))return false;
        for(uint32_t i=0;i<batch.count;++i){
            auto &m=motion[i];const auto &t=transforms[i];auto &player=players[i];
            if(m.definition>=assets.actor_count||m.definition>=w.content->actor_count||
               w.content->actors[m.definition]!=world_prefab(w,actors[i]))return false;
            const auto &skin=assets.skins[m.definition];
            auto *body=get<scene::Transform>(p,m.body,p.scene.local);
            auto *render_pose=get<r3::SkinRenderer>(p,m.body,ids.skin);
            if(!body||!render_pose)return false;
            const auto update_parts=[&](const CargoMeshAsset **cargo=nullptr){
                bool dirty{};const auto proxy=batch.entities[i];
                if(!update_attachments(p,w,ids,visual,assets,stock,skin,actors[i],proxy,m,*render_pose,&dirty,cargo))return false;
                if(dirty){
                    if(!visual.region_dirty||dirty_count>=visual.region_dirty_capacity)return false;
                    visual.region_dirty[dirty_count++]=proxy;
                }
                return true;
            };
            if(world_corpse(w,actors[i])){
                if(!corpse_pose(assets,skin,m,player,t,*body,*render_pose))return false;
                // Static retained body, no clip advancement, gait, or work
                // animation. Its actual equipment still follows the ledger.
                const CargoMeshAsset *cargo{};
                if(!update_parts(&cargo)||!corpse_ground_contact(skin,t,cargo,*body))return false;
                continue;
            }
            const float dx=t.translation.x-m.x,dz=t.translation.z-m.z;
            m.x=t.translation.x;m.z=t.translation.z;
            double distance=hypot(double(dx),double(dz));
            ecs::EcsEntity site=m.work_site;m.work_site={};
            if(match){const auto *f=match_actor_frame(*match,actors[i]);site=f?f->construction_site:ecs::EcsEntity{};}
            ActorActionObservation observed{};
            if(!actor_action_observe(w,actors[i],site,logistics,economy,combat,match,&observed))return false;
            auto sample=observed.sample;
            // A presentation refresh can span the last movement and entry
            // into a stationary task (e.g. after load or a late frame).
            // Do not turn that already consumed displacement into new gait.
            if(distance>0&&sample.kind!=ACTOR_ACTION_IDLE){
                const auto *move=static_cast<const MoveOrder *>(ecs::ecs_get_const(w.ecs,actors[i],w.movement));
                if(move&&!move->route.generation&&(move->state==MOVE_IDLE||move->state==MOVE_ARRIVED))distance=0;
            }
            const bool moved=distance>0;
            const bool repeated=sample.kind==ACTOR_ACTION_EXTRACT&&m.extraction_continues&&m.extraction_source==observed.target;
            if(sample.kind==ACTOR_ACTION_EXTRACT){
                sample.flags&=~ACTOR_ACTION_REPEATED;if(repeated)sample.flags|=ACTOR_ACTION_REPEATED;
            }
            LedgerVisualRead read{stock,actors[i],&w};PoseAction pose_action{};
            if(!map_pose_action(skin,{&read,ledger_slot,nullptr,ledger_region},sample,dx,dz,moved,moved&&world_alive(w,actors[i]),&observed,&pose_action))return false;
            if(sample.kind==ACTOR_ACTION_EXTRACT&&pose_action.synchronized){
                m.extraction_source=observed.target;
                m.extraction_continues=(repeated||(sample.flags&ACTOR_ACTION_COMMITTED))&&observed.extracting;
            }else {m.extraction_continues=false;m.extraction_source={};}
            if(!advance_pose(assets,skin,m,player,t,*body,*render_pose,dt,pose_action.nonloop?0:distance,pose_action))return false;
            if(!update_parts()){fprintf(stderr,"Attachment state failed\n");return false;}
        }
    }
    if(status!=ecs::ECS_END){fprintf(stderr,"Visual query ended status=%u\n",unsigned(status));return false;}
    // Structural reconciliation happens only after the dense query has ended.
    // Reuse the bounded actor collection scratch; only changed shape/gear
    // actors are visited again, current poses are read after query release.
    for(uint32_t i=0;i<dirty_count;++i){
        const auto proxy=visual.region_dirty[i],actor=presentation_authority(p,proxy);
        const auto *state=get<VisualMotion>(p,proxy,visual.state);
        if(!actor.generation||!state||state->definition>=assets.actor_count)return false;
        const auto definition=state->definition;const auto body=state->body;
        LedgerVisualRead source{stock,actor,&w};
        if(!actor_regions_reconcile(p.ecs,ids,visual,assets,assets.skins[definition],proxy,body,{&source,ledger_slot,nullptr,ledger_region}))return false;
    }
    return true;
}
}
