#include "client/diagnostics/smoke.hpp"
#include "client/app/world_runtime.hpp"
#include "client/app/util.hpp"
#include "client/render/render.hpp"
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
// Check existing public parts, not a second visual registry or private layout.
// Draw may pick a lower LOD afterwards; this observes the canonical binding
// just after the real attachment update, before the existing LOD pass.
bool visible_binding(Client &c,ecs::EcsEntity actor,const WearableMeshAsset &expected,bool shown,const r3::SkinRenderer &pose){
    uint32_t count{};CHECK(actor_visual_parts(c.present,c.actor_visual_ids,actor,nullptr,0,&count)&&count);
    auto *parts=static_cast<ecs::EcsEntity *>(calloc(count,sizeof(ecs::EcsEntity)));CHECK(parts);
    const auto body=actor_visual_body(c.present,c.actor_visual_ids,actor);
    bool ok=actor_visual_parts(c.present,c.actor_visual_ids,actor,parts,count,&count);uint32_t found=0;
    for(uint32_t i=0;ok&&i<count;++i){
        const auto *mesh=get<r3::MeshRenderer>(c,parts[i],c.render_ids.mesh);
        const auto *visibility=get<scene::Visibility>(c,parts[i],c.present.scene.visibility);
        if(!mesh||!visibility){ok=false;break;}
        if(!visibility->visible||!handle_equal(mesh->mesh,expected.mesh))continue;
        const auto *child_pose=get<r3::SkinRenderer>(c,parts[i],c.render_ids.skin);
        const auto *parent=get<scene::Parent>(c,parts[i],c.present.scene.parent);
        ok=child_pose&&same_pose(*child_pose,pose)&&parent&&parent->entity==body&&handle_equal(mesh->material,expected.material);
        ++found;
    }
    free(parts);return ok&&found==uint32_t(shown);
}
bool refresh(Client &c,double dt){
    return apply_environment(c)&&refresh_presentation(c)&&refresh_sites(c)&&refresh_recruits(c)&&
        actor_visual_update(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,logistics_inventory(c.match->logistics),dt,
            c.match->logistics,&c.match->economy,c.match->construction,c.pending_sites,c.pending_count,c.match->combat,c.match);
}
bool frame(Client &c,const char *prefix,const char *phase,ecs::EcsEntity actor,const WearableMeshAsset &left,const WearableMeshAsset &right,
           const WearableMeshAsset &armor,bool l,bool r,r3::SkinRenderer *same){
    // No authority tick between before/on/off frames. The observed idle
    // animation sample stays bit-exact (including blend) through the equip
    // changes; the only world representation difference is actual gear.
    CHECK(refresh(c,1e-20));
    const auto body=actor_visual_body(c.present,c.actor_visual_ids,actor);
    const auto *pose=get<r3::SkinRenderer>(c,body,c.render_ids.skin);
    CHECK(pose&&(!same->palette.generation||same_pose(*same,*pose)));
    *same=*pose;
    CHECK(visible_binding(c,actor,left,l,*pose)&&visible_binding(c,actor,right,r,*pose)&&visible_binding(c,actor,armor,true,*pose));
    char path[1024]{};const int n=snprintf(path,sizeof(path),"%s-%s.bmp",prefix,phase);
    CHECK(n>0&&size_t(n)<sizeof(path));
    if(!draw(&c,nullptr)){fprintf(stderr,"Equipment frame draw: %s (%s)\n",c.error.message,c.status);return false;}
    if(!capture(c,path)){fprintf(stderr,"Equipment framebuffer capture: %s (%s, SDL %s)\n",c.error.message,c.status,SDL_GetError());return false;}
    printf("Actual ECS skinned equipment %s: left=%u right=%u old armor=1 pose=%u/%u %.8f\n",phase,unsigned(l),unsigned(r),pose->frame_a,pose->frame_b,double(pose->mix));
    return true;
}
}
bool smoke_scarred_equipment(Client &c,const char *prefix){
    CHECK(c.match&&c.content&&prefix&&*prefix);
    auto &m=*c.match;auto *stock=logistics_inventory(m.logistics);
    const auto human=fixture::subject(m,"roadwarden",c.local_player),wolf=fixture::subject(m,"ash_wolf",1);
    const auto owner=world_owner(m.world,human);
    CHECK(human.generation&&wolf.generation&&owner.generation&&m.world.anatomy);
    ActorView av{};CHECK(world_actor_view(m.world,human,&av)&&av.definition<c.assets.actor_count);
    const auto &skin=c.assets.skins[av.definition];
    const char *items[]{"ashwood_left_armature","ashwood_right_armature"};
    const char *fields[]{"left_arm","right_arm"};
    uint32_t resource[2]{},slot[2]{},recipe[2]{UINT32_MAX,UINT32_MAX};
    const WearableMeshAsset *brace[2]{};
    for(uint32_t i=0;i<2;++i){
        CHECK(content_find_resource(*c.content,items[i],resource+i)&&inventory_choose_slot(stock,human,resource[i],slot+i));
        brace[i]=wearable(skin,slot[i],resource[i]);CHECK(brace[i]&&brace[i]->mesh.generation&&brace[i]->material.generation);
        for(uint32_t j=0;j<m.economy.recipe_count;++j){
            const auto &def=m.economy.recipes[j];if(def.output_count==1&&def.outputs[0].resource==resource[i])recipe[i]=j;
        }
        CHECK(recipe[i]!=UINT32_MAX);
    }
    // Existing armor remains visible in every state, not replaced by a brace.
    const InventoryEquipmentSlot *layout{};uint32_t count{},armor_item{},armor_slot=UINT32_MAX;
    CHECK(inventory_equipment_layout(stock,human,&layout,&count));
    for(uint32_t i=0;i<count;++i)if(!strcmp(layout[i].id,"torso"))armor_slot=i;
    CHECK(armor_slot!=UINT32_MAX&&inventory_slot_resource(stock,human,armor_slot,&armor_item));
    const auto *armor=wearable(skin,armor_slot,armor_item);CHECK(armor);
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
    CHECK(frame(c,prefix,"before",human,*brace[0],*brace[1],*armor,false,false,&pose));
    for(uint32_t i=0;i<2;++i){
        uint64_t carried{},reserved{};CHECK(match_equip_slot(&m,owner,human,hq,slot[i],resource[i])==INVENTORY_OK&&
            inventory_quantity(stock,human,resource[i],&carried)&&carried==1&&inventory_equipped_quantity(stock,human,resource[i],&reserved)&&reserved==1);
    }
    CHECK(frame(c,prefix,"equipped",human,*brace[0],*brace[1],*armor,true,true,&pose));
    for(uint32_t i=0;i<2;++i){
        uint64_t carried{},reserved{};CHECK(match_unequip_slot(&m,owner,human,slot[i])==INVENTORY_OK&&
            inventory_quantity(stock,human,resource[i],&carried)&&carried==1&&inventory_equipped_quantity(stock,human,resource[i],&reserved)&&!reserved);
    }
    CHECK(frame(c,prefix,"removed",human,*brace[0],*brace[1],*armor,false,false,&pose)&&m.tick==tick);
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
    CHECK(frame(c,prefix,"before-loss",human,*brace[0],*brace[1],*armor,false,true,&pose));
    for(uint32_t i=0;i<24&&fixture::region_condition(m.world,human,fields[1])>0;++i)
        CHECK(fixture::strike(m,wolf,human,true,false)&&world_alive(m.world,human));
    uint32_t held_item{};uint64_t carried{},reserved{};
    CHECK(fixture::region_condition(m.world,human,fields[1])==0&&inventory_slot_resource(stock,human,slot[1],&held_item)&&held_item==inventory_no_item&&
        inventory_quantity(stock,human,resource[1],&carried)&&carried==1&&inventory_equipped_quantity(stock,human,resource[1],&reserved)&&!reserved&&
        !inventory_slot_accepts(stock,human,slot[1],resource[1])&&inventory_integrity(stock));
    CHECK(refresh(c,.25)&&refresh(c,skin.transition_seconds+.137));
    at=local(c,human);CHECK(at);c.cx=at->translation.x;c.cz=at->translation.z;pose={};
    CHECK(frame(c,prefix,"lost",human,*brace[0],*brace[1],*armor,false,false,&pose));
    uint32_t replacement{};CHECK(content_find_resource(*c.content,"ashwood_right_prosthesis",&replacement)&&!wearable(skin,slot[1],replacement));
    uint32_t replacement_recipe=UINT32_MAX;
    for(uint32_t j=0;j<m.economy.recipe_count;++j){
        const auto &def=m.economy.recipes[j];if(def.output_count==1&&def.outputs[0].resource==replacement)replacement_recipe=j;
    }
    CHECK(replacement_recipe!=UINT32_MAX&&fixture::reach_storage(m,human,hq)&&
        inventory_quantity(stock,hq,replacement,&carried)&&!carried&&match_recipe_start(&m,owner,hq,replacement_recipe)==LOGISTICS_OK);
    const auto &replacement_def=m.economy.recipes[replacement_recipe];
    for(uint64_t t=0;t<replacement_def.duration_ns/m.step_ns+2;++t)CHECK(match_tick(&m));
    CHECK(inventory_quantity(stock,hq,replacement,&carried)&&carried==1&&
        match_equip_slot(&m,owner,human,hq,slot[1],replacement)==INVENTORY_OK&&
        inventory_slot_resource(stock,human,slot[1],&held_item)&&held_item==replacement&&
        fixture::region_condition(m.world,human,fields[1])==0&&inventory_integrity(stock));
    CHECK(refresh(c,.25)&&refresh(c,skin.transition_seconds+.137));
    at=local(c,human);CHECK(at);c.cx=at->translation.x;c.cz=at->translation.z;pose={};
    CHECK(frame(c,prefix,"replacement",human,*brace[0],*brace[1],*armor,false,false,&pose));
    puts("Scarred equipped art: finite harvested/crafted left+right, one actual slot each, shared exact pose/camera before/equipped/removed; normal armor retained; actual lost region releases and hides brace, no prosthesis visual PASS");
    return true;
}
} // namespace veingine::examples::veinbash::client
