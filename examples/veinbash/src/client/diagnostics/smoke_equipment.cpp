#include "client/diagnostics/smoke.hpp"
#include "client/assets/lod.hpp"
#include "client/app/world_runtime.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/render/render.hpp"
#include "client/render/actor_sections.hpp"
#include "veingine/ecs/entity.hpp"
#include "combat_fixture.hpp"
#include "veingine/scene/visibility.hpp"
#include <stdlib.h>

namespace veingine::examples::veinbash::client {
namespace {
namespace fixture=veinbash_test;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Equipment visual fixture line %d: %s\n",__LINE__,#test);return false;}}while(0)
bool handle_equal(assets::AssetHandle a,assets::AssetHandle b){
    return a.owner==b.owner&&a.slot==b.slot&&a.generation==b.generation;
}
bool same_pose(const r3::SkinRenderer &a,const r3::SkinRenderer &b){
    return handle_equal(a.palette,b.palette)&&a.frame_a==b.frame_a&&a.frame_b==b.frame_b&&a.mix==b.mix;
}
template<typename T>const T *get(const Client &c,ecs::EcsEntity entity,ecs::EcsComponent component){
    return static_cast<const T *>(ecs::ecs_get_const(c.present.ecs,entity,component));
}
const WearableMeshAsset *wearable(const ActorSkinAsset &skin,uint32_t slot,uint32_t resource){
    for(uint32_t i=0;i<skin.wearable_count;++i){
        const auto &v=skin.wearables[i];if(v.slot==slot&&v.resource==resource)return &v;
    }
    return nullptr;
}
// Check existing parts, not a second visual registry. The current native
// mesh can already be reduced: validate exact authored binding membership.
bool visible_binding(Client &c,ecs::EcsEntity actor,assets::AssetHandle expected_mesh,assets::AssetHandle expected_material,bool shown,const r3::SkinRenderer &pose){
    uint32_t count{};CHECK(actor_visual_parts(c.present,c.actor_visual_ids,actor,nullptr,0,&count)&&count);
    auto *parts=static_cast<ecs::EcsEntity *>(calloc(count,sizeof(ecs::EcsEntity)));CHECK(parts);
    const auto body=actor_visual_body(c.present,c.actor_visual_ids,actor);
    bool ok=actor_visual_parts(c.present,c.actor_visual_ids,actor,parts,count,&count);uint32_t found=0;
    for(uint32_t i=0;ok&&i<count;++i){
        const auto *mesh=get<r3::MeshRenderer>(c,parts[i],c.render_ids.mesh);
        const auto *visibility=get<scene::Visibility>(c,parts[i],c.present.scene.visibility);
        if(!mesh||!visibility){ok=false;break;}
        const auto *lod=c.actor_visual_ids.lod==UINT32_MAX?nullptr:get<r3::MeshLod>(c,parts[i],c.actor_visual_ids.lod);
        if(!visibility->visible||!client_lod_matches(c.assets,lod,expected_mesh,mesh->mesh))continue;
        const auto *child_pose=get<r3::SkinRenderer>(c,parts[i],c.render_ids.skin);
        const auto *parent=get<scene::Parent>(c,parts[i],c.present.scene.parent);
        ok=child_pose&&same_pose(*child_pose,pose)&&parent&&parent->entity==body&&handle_equal(mesh->material,expected_material);
        ++found;
    }
    free(parts);return ok&&found==uint32_t(shown);
}
struct EquipmentFixture {
    const ActorSkinAsset *skin{};
    const WearableMeshAsset *brace[2]{},*armor{},*replacement{};
    const RegionSectionAsset *forearm{},*sleeve{};
    uint32_t resource[2]{},slot[2]{},replacement_resource{};
};
bool resolve_fixture(Client &c,ecs::EcsEntity actor,EquipmentFixture *out){
    if(!out)return false;
    auto &m=*c.match;auto *stock=logistics_inventory(m.logistics);
    ActorView av{};CHECK(world_actor_view(m.world,actor,&av)&&av.definition<c.assets.actor_count);
    EquipmentFixture result{};result.skin=&c.assets.skins[av.definition];const auto &skin=*result.skin;
    const char *items[]{"ashwood_left_armature","ashwood_right_armature"};
    const char *slots[]{"left_arm_support","right_arm_support"};
    const InventoryEquipmentSlot *layout{};uint32_t count{},armor_item{},armor_slot=UINT32_MAX;
    CHECK(inventory_equipment_layout(stock,actor,&layout,&count));
    for(uint32_t i=0;i<2;++i){
        CHECK(content_find_resource(*c.content,items[i],result.resource+i));
        result.slot[i]=UINT32_MAX;
        for(uint32_t j=0;j<count;++j)if(!strcmp(layout[j].id,slots[i]))result.slot[i]=j;
        CHECK(result.slot[i]!=UINT32_MAX);
        result.brace[i]=wearable(skin,result.slot[i],result.resource[i]);CHECK(result.brace[i]);
    }
    for(uint32_t i=0;i<count;++i)if(!strcmp(layout[i].id,"torso"))armor_slot=i;
    CHECK(armor_slot!=UINT32_MAX&&inventory_slot_resource(stock,actor,armor_slot,&armor_item));
    result.armor=wearable(skin,armor_slot,armor_item);CHECK(result.armor);
    CHECK(content_find_resource(*c.content,"ashwood_right_prosthesis",&result.replacement_resource));
    result.replacement=wearable(skin,result.slot[1],result.replacement_resource);CHECK(result.replacement);
    AnatomyRegionRef right{};CHECK(anatomy_region_resolve(m.world,av.definition,"scarred.human","right_arm",&right));
    for(uint32_t i=0;i<skin.section_count;++i){
        const auto &section=skin.sections[i];
        if(section.region.owner!=right.owner||section.region.layout!=right.layout||section.region.part!=right.part)continue;
        if(section.slot==UINT32_MAX)result.forearm=&section;
        else if(section.slot==armor_slot&&section.resource==armor_item)result.sleeve=&section;
    }
    CHECK(result.forearm&&result.sleeve&&result.forearm->present.generation&&result.forearm->missing.generation&&
        result.sleeve->present.generation&&!result.sleeve->missing.generation&&
        result.forearm->cover_slot==result.slot[1]&&result.forearm->cover_resource==result.replacement_resource);
    *out=result;return true;
}
ecs::EcsEntity section_entity(Client &c,ecs::EcsEntity actor,uint32_t index){
    const auto *parts=get<ActorRegionParts>(c,presentation_proxy(c.present,actor),c.actor_visual_ids.regions);
    if(!parts)return {};
    auto child=parts->head;
    for(uint32_t i=0;i<parts->count;++i){
        const auto *layer=get<ActorRegionChild>(c,child,c.actor_visual_ids.region_child);
        if(!layer)return {};
        if(layer->section==index)return child;
        child=layer->next;
    }
    return {};
}
bool region_layers(Client &c,ecs::EcsEntity actor,const ActorSkinAsset &skin,const r3::SkinRenderer &pose){
    auto *stock=logistics_inventory(c.match->logistics);uint32_t expected_count=0,actual{};
    for(uint32_t i=0;i<skin.section_count;++i){
        const auto &section=skin.sections[i];uint32_t item{};AnatomyRegionState state{};bool active=true,covered=false;
        CHECK(anatomy_region_state(c.match->world,actor,section.region,&state));
        if(section.slot!=UINT32_MAX){
            CHECK(inventory_slot_resource(stock,actor,section.slot,&item));active=item==section.resource;
        }
        if(state==ANATOMY_CUT_BOUNDARY&&section.cover_slot!=UINT32_MAX){
            CHECK(inventory_slot_resource(stock,actor,section.cover_slot,&item));covered=item==section.cover_resource;
        }
        const bool present=active&&state==ANATOMY_PRESENT,cap=active&&state==ANATOMY_CUT_BOUNDARY&&!covered&&section.missing.generation;
        expected_count+=present||cap;
        CHECK(visible_binding(c,actor,section.present,section.present_material,present,pose));
        if(section.missing.generation)CHECK(visible_binding(c,actor,section.missing,section.missing_material,cap,pose));
        CHECK(bool(section_entity(c,actor,i).generation)==(present||cap));
    }
    return actor_regions_parts(c.present.ecs,c.actor_visual_ids,presentation_proxy(c.present,actor),nullptr,0,&actual)&&actual==expected_count;
}
bool refresh(Client &c,double dt){
    return apply_environment(c)&&refresh_presentation(c)&&refresh_sites(c)&&refresh_recruits(c)&&
        actor_visual_update(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,logistics_inventory(c.match->logistics),dt,
            c.match->logistics,&c.match->economy,c.match->construction,c.pending_sites,c.pending_count,c.match->combat,c.match);
}
bool frame(Client &c,const char *prefix,const char *phase,ecs::EcsEntity actor,const EquipmentFixture &f,bool l,bool r,r3::SkinRenderer *same,bool lost=false,bool replaced=false){
    // No authority tick between before/on/off frames. The observed idle
    // animation sample stays bit-exact (including blend) through the equip
    // changes; the only world representation difference is actual gear.
    CHECK(refresh(c,1e-20));
    const auto body=actor_visual_body(c.present,c.actor_visual_ids,actor);
    const auto *pose=get<r3::SkinRenderer>(c,body,c.render_ids.skin);
    CHECK(pose&&(!same->palette.generation||same_pose(*same,*pose)));
    *same=*pose;
    CHECK(visible_binding(c,actor,f.brace[0]->mesh,f.brace[0]->material,l,*pose)&&
        visible_binding(c,actor,f.brace[1]->mesh,f.brace[1]->material,r,*pose)&&
        visible_binding(c,actor,f.armor->mesh,f.armor->material,true,*pose)&&
        visible_binding(c,actor,f.forearm->present,f.forearm->present_material,!lost,*pose)&&
        visible_binding(c,actor,f.sleeve->present,f.sleeve->present_material,!lost,*pose)&&
        visible_binding(c,actor,f.forearm->missing,f.forearm->missing_material,lost&&!replaced,*pose)&&
        visible_binding(c,actor,f.replacement->mesh,f.replacement->material,replaced,*pose)&&
        region_layers(c,actor,*f.skin,*pose));
    char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-%s.bmp",prefix,phase);
    CHECK(n>0&&size_t(n)<sizeof(path));
    if(!draw(&c,nullptr)){fprintf(stderr,"Equipment frame draw: %s (%s)\n",c.error.message,c.status);return false;}
    if(!capture(c,path)){fprintf(stderr,"Equipment framebuffer capture: %s (%s, SDL %s)\n",c.error.message,c.status,SDL_GetError());return false;}
    printf("Actual ECS skinned equipment %s: left=%u right=%u old armor=1 distal=%u sleeve=%u stump=%u replacement=%u pose=%u/%u %.8f\n",phase,unsigned(l),unsigned(r),unsigned(!lost),unsigned(!lost),unsigned(lost&&!replaced),unsigned(replaced),pose->frame_a,pose->frame_b,double(pose->mix));
    return true;
}
bool partitioned_boots(Client &c,ecs::EcsEntity actor,const ActorSkinAsset &skin){
    auto *stock=logistics_inventory(c.match->logistics);
    const InventoryEquipmentSlot *layout{};uint32_t count{},feet=UINT32_MAX,item{};
    CHECK(inventory_equipment_layout(stock,actor,&layout,&count));
    for(uint32_t i=0;i<count;++i)if(!strcmp(layout[i].id,"feet"))feet=i;
    CHECK(feet!=UINT32_MAX&&inventory_slot_resource(stock,actor,feet,&item)&&item!=inventory_no_item);
    const auto *boots=wearable(skin,feet,item);CHECK(boots&&!boots->mesh.generation);
    uint32_t sections=0;
    for(uint32_t i=0;i<skin.section_count;++i)sections+=skin.sections[i].slot==feet&&skin.sections[i].resource==item;
    CHECK(sections==2&&actor_visual_parts(c.present,c.actor_visual_ids,actor,nullptr,0,&count));
    auto *parts=static_cast<ecs::EcsEntity *>(calloc(count,sizeof(ecs::EcsEntity)));CHECK(parts);
    bool ok=actor_visual_parts(c.present,c.actor_visual_ids,actor,parts,count,&count);
    for(uint32_t i=0;i<count&&ok;++i)if(ecs::ecs_has(c.present.ecs,parts[i],c.actor_visual_ids.wearable)){
        const auto *mesh=get<r3::MeshRenderer>(c,parts[i],c.render_ids.mesh);
        if(!mesh||!mesh->mesh.generation)ok=false;
    }
    free(parts);return ok;
}
bool multi_frame(Client &c,const char *prefix,const char *label,ecs::EcsEntity actor,const ActorSkinAsset &skin,r3::SkinRenderer *same,const WearableMeshAsset &replacement,bool equipped){
    CHECK(refresh(c,1e-20));
    const auto *pose=get<r3::SkinRenderer>(c,actor_visual_body(c.present,c.actor_visual_ids,actor),c.render_ids.skin);
    CHECK(pose&&(!same->palette.generation||same_pose(*same,*pose))&&region_layers(c,actor,skin,*pose)&&partitioned_boots(c,actor,skin)&&
          visible_binding(c,actor,replacement.mesh,replacement.material,equipped,*pose));
    *same=*pose;char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-%s.bmp",prefix,label);
    CHECK(n>0&&size_t(n)<sizeof(path)&&draw(&c,nullptr)&&capture(c,path));
    return true;
}
bool restored_multi(Client &c,const char *prefix,ecs::EcsEntity road,ecs::EcsEntity salvager){
    auto &m=*c.match;auto *stock=logistics_inventory(m.logistics);const auto tick=m.tick;
    const ecs::EcsEntity actors[]{road,salvager};const char *labels[]{"multi-roadwarden","multi-salvager"};
    uint32_t left_item{};CHECK(content_find_resource(*c.content,"ashwood_left_prosthesis",&left_item));
    for(uint32_t i=0;i<2;++i){
        const auto actor=actors[i];ActorView av{};
        CHECK(world_actor_view(m.world,actor,&av)&&av.definition<c.assets.actor_count&&
            fixture::region_condition(m.world,actor,"left_arm")==0&&
            (fixture::region_condition(m.world,actor,"left_leg")==0||fixture::region_condition(m.world,actor,"right_leg")==0));
        const auto &skin=c.assets.skins[av.definition];AnatomyRegionRef left{};
        CHECK(anatomy_region_resolve(m.world,av.definition,"scarred.human","left_arm",&left));
        const RegionSectionAsset *part{};
        for(uint32_t j=0;j<skin.section_count;++j){
            const auto &section=skin.sections[j];
            if(section.slot==UINT32_MAX&&section.region.owner==left.owner&&section.region.layout==left.layout&&section.region.part==left.part)part=&section;
        }
        CHECK(part&&part->cover_resource==left_item&&partitioned_boots(c,actor,skin));
        const auto *replacement=wearable(skin,part->cover_slot,left_item);uint32_t equipped{};
        CHECK(replacement&&inventory_slot_resource(stock,actor,part->cover_slot,&equipped)&&equipped==(i?inventory_no_item:left_item));
        CHECK(refresh(c,.25)&&refresh(c,skin.transition_seconds+.137));
        const auto *at=local(c,actor);CHECK(at);c.cx=at->translation.x;c.cz=at->translation.z;c.height=c.config->min_height;
        selection_clear(c.selection);CHECK(selection_add(c.selection,actor));r3::SkinRenderer pose{};
        CHECK(multi_frame(c,prefix,labels[i],actor,skin,&pose,*replacement,!i));
        if(!i){const auto owner=world_owner(m.world,actor);uint64_t carried{},reserved{};
            CHECK(match_unequip_slot(&m,owner,actor,part->cover_slot)==INVENTORY_OK&&
                multi_frame(c,prefix,"multi-roadwarden-stump",actor,skin,&pose,*replacement,false)&&
                inventory_quantity(stock,actor,left_item,&carried)&&carried==1&&
                inventory_equipped_quantity(stock,actor,left_item,&reserved)&&!reserved&&
                match_equip_slot(&m,owner,actor,{},part->cover_slot,left_item)==INVENTORY_OK&&
                multi_frame(c,prefix,"multi-roadwarden-replacement",actor,skin,&pose,*replacement,true));
        }
    }
    CHECK(m.tick==tick&&inventory_integrity(stock));
    puts("Scarred restored multi-region: both actual human rigs, simultaneous missing regions, section-only boot reservation/no dummy mesh, left replacement exclusive PASS");
    return true;
}


// Test fixture only: unequip real reservations, not visual suppression. This
// isolates biological section topology from the independent garment problem.
bool jointed_unequip(Client &c,ecs::EcsEntity actor){
    auto &m=*c.match;auto *stock=logistics_inventory(m.logistics);
    const InventoryEquipmentSlot *layout{};uint32_t count{};
    CHECK(inventory_equipment_layout(stock,actor,&layout,&count));
    const auto owner=world_owner(m.world,actor);
    for(uint32_t i=0;i<count;++i){
        uint32_t item{};CHECK(inventory_slot_resource(stock,actor,i,&item));
        if(item==inventory_no_item)continue;
        const uint32_t released=item;uint64_t before{},after{},reserved{},remaining{};
        CHECK(inventory_quantity(stock,actor,item,&before)&&
              inventory_equipped_quantity(stock,actor,item,&reserved)&&reserved&&
              match_unequip_slot(&m,owner,actor,i)==INVENTORY_OK&&
              inventory_slot_resource(stock,actor,i,&item)&&item==inventory_no_item&&
              inventory_quantity(stock,actor,released,&after)&&after==before&&
              inventory_equipped_quantity(stock,actor,released,&remaining)&&remaining+1==reserved);
    }
    return inventory_integrity(stock);
}
bool jointed_ref(Client &c,ecs::EcsEntity actor,const char *field,AnatomyRegionRef *ref){
    ActorView view{};return world_body_view(c.match->world,actor,&view)&&
        anatomy_region_resolve(c.match->world,view.definition,"jointed.human",field,ref);
}
bool jointed_state(Client &c,ecs::EcsEntity actor,const char *field,AnatomyRegionState expected){
    AnatomyRegionRef ref{};AnatomyRegionState actual{};
    return jointed_ref(c,actor,field,&ref)&&anatomy_region_state(c.match->world,actor,ref,&actual)&&actual==expected;
}
bool jointed_injure(Client &c,ecs::EcsEntity actor,const char *field){
    auto &w=c.match->world;AnatomyRegionRef ref{};AnatomyImpactPlan plan{};bool fatal{};
    const bool ok=jointed_ref(c,actor,field,&ref)&&anatomy_plan_begin(w,actor,&plan)&&
        anatomy_plan_injure(w,plan,ref,0,10)&&anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&anatomy_plan_commit(w,plan);
    if(!ok)anatomy_plan_abort(w,plan);
    return ok;
}
bool jointed_frame(Client &c,const char *prefix,const char *rig,const char *stage,ecs::EcsEntity actor,
                   const ActorSkinAsset &skin,r3::SkinRenderer *same){
    CHECK(refresh(c,1e-20));
    const auto body=actor_visual_body(c.present,c.actor_visual_ids,actor);
    const auto *pose=get<r3::SkinRenderer>(c,body,c.render_ids.skin);
    CHECK(pose&&(!same->palette.generation||same_pose(*same,*pose))&&region_layers(c,actor,skin,*pose));
    *same=*pose;
    char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-%s-%s.bmp",prefix,rig,stage);
    CHECK(n>0&&size_t(n)<sizeof(path)&&draw(&c,nullptr)&&capture(c,path));
    printf("Actual jointed %s %s: sections=%u pose=%u/%u %.8f\n",rig,stage,skin.section_count,pose->frame_a,pose->frame_b,double(pose->mix));
    return true;
}
bool jointed_body_smoke(Client &c,const char *prefix,bool restored){
    auto &m=*c.match;auto *stock=logistics_inventory(m.logistics);
    const char *rigs[]{"roadwarden","salvager"};
    ecs::EcsEntity actors[2]{};
    for(uint32_t i=0;i<(restored?1u:2u);++i){
        if(!restored)actors[i]=fixture::subject(m,rigs[i],c.local_player);
        else visit_actors(c,[&](ecs::EcsEntity actor,const ActorView &a,const scene::Transform &){
            if(a.owner==m.players[c.local_player].entity&&!strcmp(c.content->actors[a.definition]->id,rigs[i])&&
                jointed_state(c,actor,"right_upper_arm",ANATOMY_CUT_BOUNDARY)&&jointed_state(c,actor,"left_thigh",ANATOMY_CUT_BOUNDARY))actors[i]=actor;
        });
        CHECK(actors[i].generation&&jointed_unequip(c,actors[i]));
    }
    const auto tick=m.tick;bool baseline=false;
    const uint32_t count=restored?1u:2u;
    const ActorSkinAsset *skins[2]{};
    r3::SkinRenderer poses[2]{};
    auto select=[&](uint32_t i){
        const auto *at=local(c,actors[i]);if(!at)return false;
        c.cx=at->translation.x;c.cz=at->translation.z;c.height=c.config->min_height;
        selection_clear(c.selection);return selection_add(c.selection,actors[i]);
    };
    // Capture both intact actors before any cut, so original unsplit baseline
    // compares exactly the same world and not a different previously cut actor.
    for(uint32_t i=0;i<count;++i){
        const auto actor=actors[i];ActorView av{};
        CHECK(world_actor_view(m.world,actor,&av)&&av.definition<c.assets.actor_count);
        const auto &skin=c.assets.skins[av.definition];skins[i]=&skin;
        CHECK(skin.section_count==14||(!restored&&!skin.section_count));
        if(!i)baseline=!skin.section_count;else CHECK(baseline==!skin.section_count);
        for(uint32_t j=0;j<skin.section_count;++j){
            const auto &v=skin.sections[j];
            CHECK(v.slot==UINT32_MAX&&!v.missing.generation&&v.cover_slot==UINT32_MAX);
        }
        CHECK(refresh(c,.25)&&refresh(c,skin.transition_seconds+.137)&&select(i));
        if(restored){
            CHECK(jointed_state(c,actor,"right_forearm",ANATOMY_ANCESTOR_MISSING)&&
                  jointed_state(c,actor,"right_hand",ANATOMY_ANCESTOR_MISSING)&&
                  jointed_state(c,actor,"left_shin",ANATOMY_ANCESTOR_MISSING)&&
                  jointed_state(c,actor,"left_foot",ANATOMY_ANCESTOR_MISSING));
            CHECK(jointed_frame(c,prefix,"restored",rigs[i],actor,skin,poses+i));
        }else CHECK(jointed_frame(c,prefix,rigs[i],"intact",actor,skin,poses+i));
    }
    if(!restored&&!baseline)for(uint32_t i=0;i<count;++i){
        const auto actor=actors[i];const auto &skin=*skins[i];CHECK(select(i));
        const char *fields[]{"right_hand","right_forearm","right_upper_arm","left_foot","left_shin","left_thigh"};
        const char *stages[]{"hand","forearm","upper_arm","foot","shin","thigh"};
        for(uint32_t j=0;j<6;++j){
            CHECK(jointed_injure(c,actor,fields[j])&&jointed_state(c,actor,fields[j],ANATOMY_CUT_BOUNDARY));
            if(j==1||j==2)CHECK(jointed_state(c,actor,fields[0],ANATOMY_ANCESTOR_MISSING));
            if(j==2)CHECK(jointed_state(c,actor,fields[1],ANATOMY_ANCESTOR_MISSING));
            if(j==4||j==5)CHECK(jointed_state(c,actor,fields[3],ANATOMY_ANCESTOR_MISSING));
            if(j==5)CHECK(jointed_state(c,actor,fields[4],ANATOMY_ANCESTOR_MISSING));
            CHECK(jointed_frame(c,prefix,rigs[i],stages[j],actor,skin,poses+i));
        }
    }
    CHECK(m.tick==tick&&inventory_integrity(stock));
    puts(restored?"Jointed actual body restore: real saved inherited loss and carried wardrobe preserved PASS":
         baseline?"Jointed intact original body visual baseline PASS":
         "Jointed actual body: both rigs, intact/hand/forearm/arm/foot/shin/thigh, actual unequipped stock retained PASS");
    return true;
}

}
bool smoke_scarred_equipment(Client &c,const char *prefix){
    CHECK(c.match&&c.content&&prefix&&*prefix);
    if(ecsdb::database_find(c.match->world.prefab_database,"jointed.human"))return jointed_body_smoke(c,prefix,false);
    auto &m=*c.match;auto *stock=logistics_inventory(m.logistics);
    const auto human=fixture::subject(m,"roadwarden",c.local_player),wolf=fixture::subject(m,"ash_wolf",1);
    const auto owner=world_owner(m.world,human);
    CHECK(human.generation&&wolf.generation&&owner.generation&&m.world.anatomy);
    EquipmentFixture f{};CHECK(resolve_fixture(c,human,&f));
    const auto other=fixture::subject(m,"salvager",c.local_player);ActorView other_view{};
    CHECK(other.generation&&world_actor_view(m.world,other,&other_view)&&other_view.definition<c.assets.actor_count);
    CHECK(refresh(c,1e-20)&&partitioned_boots(c,human,*f.skin)&&partitioned_boots(c,other,c.assets.skins[other_view.definition]));
    const auto *other_pose=get<r3::SkinRenderer>(c,actor_visual_body(c.present,c.actor_visual_ids,other),c.render_ids.skin);
    CHECK(other_pose&&region_layers(c,other,c.assets.skins[other_view.definition],*other_pose));
    const auto &skin=*f.skin;const auto &resource=f.resource;const auto &slot=f.slot;
    const char *fields[]{"left_arm","right_arm"};uint32_t recipe[2]{UINT32_MAX,UINT32_MAX};
    for(uint32_t i=0;i<2;++i){
        for(uint32_t j=0;j<m.economy.recipe_count;++j){
            const auto &def=m.economy.recipes[j];if(def.output_count==1&&def.outputs[0].resource==resource[i])recipe[i]=j;
        }
        CHECK(recipe[i]!=UINT32_MAX);
    }
    const auto *start=m.players[c.local_player].start;
    CHECK(start&&place(c,c.local_player,start->x,start->z));
    const auto hq=local_headquarters(c);CHECK(hq.generation);
    const auto &r0=m.economy.recipes[recipe[0]],&r1=m.economy.recipes[recipe[1]];
    CHECK(r0.input_count&&r0.input_count==r1.input_count);
    for(uint32_t i=0;i<r0.input_count;++i){
        ecs::EcsEntity worker{};CHECK(r0.inputs[i].resource==r1.inputs[i].resource&&r0.inputs[i].quantity<=UINT64_MAX-r1.inputs[i].quantity&&
            fixture::collect(m,owner,hq,{r0.inputs[i].resource,r0.inputs[i].quantity+r1.inputs[i].quantity},&worker)&&fixture::clear_access(m,owner,hq,worker));
    }
    CHECK(fixture::reach_storage(m,human,hq));
    for(uint32_t i=0;i<2;++i){
        uint64_t quantity{};CHECK(inventory_quantity(stock,hq,resource[i],&quantity)&&!quantity&&match_recipe_start(&m,owner,hq,recipe[i])==LOGISTICS_OK);
        const auto &r=m.economy.recipes[recipe[i]];
        for(uint64_t t=0;t<r.duration_ns/m.step_ns+2;++t)CHECK(match_tick(&m));
        CHECK(inventory_quantity(stock,hq,resource[i],&quantity)&&quantity==1);
    }
    // Settle normal idle state before taking same-pose evidence. Camera
    // is the actual game camera at its authored minimum view height.
    CHECK(refresh(c,.25)&&refresh(c,skin.transition_seconds+.137));
    const auto *at=local(c,human);CHECK(at);
    c.cx=at->translation.x;c.cz=at->translation.z;c.height=c.config->min_height;
    selection_clear(c.selection);CHECK(selection_add(c.selection,human));
    const auto tick=m.tick;r3::SkinRenderer pose{};
    CHECK(frame(c,prefix,"before",human,f,false,false,&pose));
    const uint32_t arm_index=uint32_t(f.forearm-skin.sections),sleeve_index=uint32_t(f.sleeve-skin.sections);
    const auto intact_arm=section_entity(c,human,arm_index),intact_sleeve=section_entity(c,human,sleeve_index);
    CHECK(intact_arm.generation&&intact_sleeve.generation);
    for(uint32_t i=0;i<2;++i){
        uint64_t carried{},reserved{};CHECK(match_equip_slot(&m,owner,human,hq,slot[i],resource[i])==INVENTORY_OK&&
            inventory_quantity(stock,human,resource[i],&carried)&&carried==1&&inventory_equipped_quantity(stock,human,resource[i],&reserved)&&reserved==1);
    }
    CHECK(frame(c,prefix,"equipped",human,f,true,true,&pose)&&section_entity(c,human,arm_index)==intact_arm&&section_entity(c,human,sleeve_index)==intact_sleeve);
    for(uint32_t i=0;i<2;++i){
        uint64_t carried{},reserved{};CHECK(match_unequip_slot(&m,owner,human,slot[i])==INVENTORY_OK&&
            inventory_quantity(stock,human,resource[i],&carried)&&carried==1&&inventory_equipped_quantity(stock,human,resource[i],&reserved)&&!reserved);
    }
    CHECK(frame(c,prefix,"removed",human,f,false,false,&pose)&&m.tick==tick&&section_entity(c,human,arm_index)==intact_arm&&section_entity(c,human,sleeve_index)==intact_sleeve);
    // Actual loss on the same actor: shared authority fixture commands make
    // the same real combat path as the native regression, no synthetic cut.
    CHECK(fixture::scout(m,human,wolf)&&fixture::strike(m,human,wolf,false));
    uint32_t wounded=UINT32_MAX;
    for(uint32_t t=0;t<12&&wounded==UINT32_MAX;++t){
        CHECK(fixture::strike(m,wolf,human,true,false)&&world_alive(m.world,human));
        for(uint32_t i=0;i<2;++i)if(fixture::region_condition(m.world,human,fields[i])<.85f){wounded=i;break;}
    }
    CHECK(wounded!=UINT32_MAX&&match_equip_slot(&m,owner,human,{},slot[wounded],resource[wounded])==INVENTORY_OK);
    CHECK(fixture::strike(m,human,wolf,anatomy_attack_scale(m.world,human)<1,false));
    CHECK(match_unequip_slot(&m,owner,human,slot[wounded])==INVENTORY_OK&&
        fixture::region_condition(m.world,human,fields[1])>0&&match_equip_slot(&m,owner,human,{},slot[1],resource[1])==INVENTORY_OK);
    CHECK(refresh(c,.25)&&refresh(c,skin.transition_seconds+.137));
    at=local(c,human);CHECK(at);c.cx=at->translation.x;c.cz=at->translation.z;pose={};
    CHECK(frame(c,prefix,"before-loss",human,f,false,true,&pose));
    for(uint32_t i=0;i<24&&fixture::region_condition(m.world,human,fields[1])>0;++i)
        CHECK(fixture::strike(m,wolf,human,true,false)&&world_alive(m.world,human));
    uint32_t held_item{};uint64_t carried{},reserved{};
    CHECK(fixture::region_condition(m.world,human,fields[1])==0&&inventory_slot_resource(stock,human,slot[1],&held_item)&&held_item==inventory_no_item&&
        inventory_quantity(stock,human,resource[1],&carried)&&carried==1&&inventory_equipped_quantity(stock,human,resource[1],&reserved)&&!reserved&&
        !inventory_slot_accepts(stock,human,slot[1],resource[1])&&inventory_integrity(stock));
    CHECK(refresh(c,.25)&&refresh(c,skin.transition_seconds+.137));
    at=local(c,human);CHECK(at);c.cx=at->translation.x;c.cz=at->translation.z;pose={};
    CHECK(frame(c,prefix,"lost",human,f,false,false,&pose,true,false)&&
        section_entity(c,human,arm_index)==intact_arm&&!section_entity(c,human,sleeve_index).generation&&!ecs::ecs_alive(c.present.ecs,intact_sleeve));
    const uint32_t replacement=f.replacement_resource;
    uint32_t replacement_recipe=UINT32_MAX;
    for(uint32_t j=0;j<m.economy.recipe_count;++j){
        const auto &def=m.economy.recipes[j];if(def.output_count==1&&def.outputs[0].resource==replacement)replacement_recipe=j;
    }
    CHECK(replacement_recipe!=UINT32_MAX&&fixture::reach_storage(m,human,hq)&&
        inventory_quantity(stock,hq,replacement,&carried)&&!carried&&match_recipe_start(&m,owner,hq,replacement_recipe)==LOGISTICS_OK);
    const auto &replacement_def=m.economy.recipes[replacement_recipe];
    for(uint64_t t=0;t<replacement_def.duration_ns/m.step_ns+2;++t)CHECK(match_tick(&m));
    CHECK(inventory_quantity(stock,hq,replacement,&carried)&&carried==1);
    CHECK(refresh(c,.25)&&refresh(c,skin.transition_seconds+.137));
    at=local(c,human);CHECK(at);c.cx=at->translation.x;c.cz=at->translation.z;pose={};
    const auto replacement_tick=m.tick;
    CHECK(frame(c,prefix,"stump-before",human,f,false,false,&pose,true,false));
    CHECK(match_equip_slot(&m,owner,human,hq,slot[1],replacement)==INVENTORY_OK&&
        inventory_slot_resource(stock,human,slot[1],&held_item)&&held_item==replacement&&
        fixture::region_condition(m.world,human,fields[1])==0&&inventory_integrity(stock));
    CHECK(frame(c,prefix,"replacement",human,f,false,false,&pose,true,true)&&
        !ecs::ecs_alive(c.present.ecs,intact_arm)&&match_unequip_slot(&m,owner,human,slot[1])==INVENTORY_OK);
    CHECK(frame(c,prefix,"stump-after",human,f,false,false,&pose,true,false)&&m.tick==replacement_tick&&
        section_entity(c,human,arm_index).generation&&section_entity(c,human,arm_index)!=intact_arm&&
        match_equip_slot(&m,owner,human,{},slot[1],replacement)==INVENTORY_OK&&
        frame(c,prefix,"replacement-again",human,f,false,false,&pose,true,true));
    uint32_t live_sections=0;bool counts_ok=true;
    const auto count_sections=[&](ecs::EcsEntity e,const ActorView &,const scene::Transform &){
        uint32_t n{};if(!actor_regions_parts(c.present.ecs,c.actor_visual_ids,presentation_proxy(c.present,e),nullptr,0,&n)||n>UINT32_MAX-live_sections)counts_ok=false;
        else live_sections+=n;
    };
    visit_actors(c,count_sections);visit_corpses(c,count_sections);CHECK(counts_ok);
    const auto stats=ecs::ecs_stats(c.present.ecs);
    printf("Sparse regional visual actual live sections=%u, presentation entities=%u, allocated bytes=%zu (derived ceiling=%u); independent exact generation retirement and recreation.\n",
        live_sections,stats.entities,stats.allocated_bytes,ecs::ecs_config(c.present.ecs).max_entities);
    puts("Scarred equipped art: finite harvested/crafted left+right, one actual slot each, shared exact pose/camera before/equipped/removed; normal armor retained; actual lost distal body+sleeve removed, stump/replacement exclusive, no structural churn when unchanged PASS");
    return true;
}
bool smoke_scarred_restored(Client &c,const char *prefix){
    CHECK(c.match&&c.match->tick&&c.match->initial_count==0&&c.content);
    if(ecsdb::database_find(c.match->world.prefab_database,"jointed.human"))return jointed_body_smoke(c,prefix,true);
    ecs::EcsEntity human{},left_road{},left_salvager{};uint32_t found=0,regions=0;
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &){
        if(a.owner!=c.match->players[c.local_player].entity)return;
        const auto *key=c.content->actors[a.definition]->id;
        if(!strcmp(key,"roadwarden")&&fixture::region_condition(c.match->world,e,"right_arm")==0){human=e;++found;}
        if(fixture::region_condition(c.match->world,e,"left_arm")==0){
            if(!strcmp(key,"roadwarden")){left_road=e;++regions;}
            else if(!strcmp(key,"salvager")){left_salvager=e;++regions;}
        }
    });
    if(regions==2&&left_road.generation&&left_salvager.generation)return restored_multi(c,prefix,left_road,left_salvager);
    CHECK(found==1&&human.generation);
    EquipmentFixture f{};CHECK(resolve_fixture(c,human,&f));auto &m=*c.match;
    auto *stock=logistics_inventory(m.logistics);const auto owner=world_owner(m.world,human);uint32_t item{};
    CHECK(inventory_slot_resource(stock,human,f.slot[1],&item)&&item==f.replacement_resource&&!section_entity(c,human,uint32_t(f.forearm-f.skin->sections)).generation&&!section_entity(c,human,uint32_t(f.sleeve-f.skin->sections)).generation);
    CHECK(refresh(c,.25)&&refresh(c,f.skin->transition_seconds+.137));
    const auto *at=local(c,human);CHECK(at);c.cx=at->translation.x;c.cz=at->translation.z;c.height=c.config->min_height;
    selection_clear(c.selection);CHECK(selection_add(c.selection,human));r3::SkinRenderer pose{};const auto tick=m.tick;
    CHECK(frame(c,prefix,"restored",human,f,false,false,&pose,true,true)&&
        match_unequip_slot(&m,owner,human,f.slot[1])==INVENTORY_OK&&frame(c,prefix,"restored-stump",human,f,false,false,&pose,true,false)&&
        match_equip_slot(&m,owner,human,{},f.slot[1],f.replacement_resource)==INVENTORY_OK&&
        frame(c,prefix,"restored-replacement",human,f,false,false,&pose,true,true)&&m.tick==tick);
    puts("Scarred restored actual save: missing distal region + exact equipped replacement reconstructed at launch, detach/reinstall sparse visual PASS");
    return true;
}
} // namespace veingine::examples::veinbash::client
