#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/select_input.hpp"
#include "client/app/world_runtime.hpp"
#include "client/input/commands.hpp"
#include "client/input/input.hpp"
#include "simulation/actors/actors.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/economy/construction.hpp"
#include "simulation/economy/recruitment.hpp"
#include "simulation/world/map.hpp"
#include <stdlib.h>

namespace veingine::examples::veinbash::client {
bool smoke_production(Client &c,uint64_t step_ns,bool haul_outputs){
    const auto owner=c.match->players[c.local_player].entity,headquarters=local_headquarters(c);
    auto *stock=logistics_inventory(c.match->logistics);
    auto tick=[&](){return smoke_tick(c,step_ns);};
    if(c.selection.count&&
       (logistics_cancel(c.match->logistics,owner,c.selection.entries[0])!=LOGISTICS_OK||
        (haul_outputs&&!smoke_clear_access(c,owner,c.selection.entries[0],headquarters,step_ns))))return false;
    uint32_t completed_recipes=0;
    for(uint32_t recipe_id=0;recipe_id<c.match->economy.recipe_count;++recipe_id){
        if(!c.match->economy.buildings[c.match->economy.recipes[recipe_id].building]->construction_ns)continue;
        const auto &recipe=c.match->economy.recipes[recipe_id];const auto &definition=*c.match->economy.buildings[recipe.building];
        const auto *hq_transform=local(c,headquarters);if(!hq_transform)return false;
        const auto hq=hq_transform->translation;
        ecs::EcsEntity site{};const float cell=map_cell_size(c.match->world.map);
        const auto &shape=*c.content->buildings[recipe.building];
        const float span=fmaxf(prefab_width(shape),prefab_depth(shape));
        const unsigned min_ring=unsigned(ceilf(span*.5f/cell)),max_ring=unsigned(ceilf(span*4/cell));
        for(unsigned ring=min_ring;ring<max_ring&&!site.generation;++ring)
            for(int dz=-int(ring);dz<=int(ring)&&!site.generation;++dz)
                for(int dx=-int(ring);dx<=int(ring)&&!site.generation;++dx){
                    if(abs(dx)!=int(ring)&&abs(dz)!=int(ring))continue;
                    uint32_t id{};float x{},z{};
                    if(!map_world_to_cell(c.match->world.map,hq.x+float(dx)*cell,hq.z+float(dz)*cell,&id)||
                       !map_cell_center(c.match->world.map,id,&x,&z)||
                       placement_preview(c,recipe.building,x,z,false)!=PLACEMENT_OK)continue;
                    const float aim_x=x+cell*.18f,aim_z=z+cell*.13f;
                    const bool want_grid=completed_recipes==0;
                    if(!want_grid&&placement_preview(c,recipe.building,aim_x,aim_z,false)!=PLACEMENT_OK)continue;
                    const float old_x=c.cx,old_z=c.cz;
                    c.cx=x;c.cz=z;c.view_valid=camera(c);
                    r3::ScreenPoint3D click{};
                    if(!c.view_valid||!project_ground(c,aim_x,aim_z,&click)||
                       !smoke_choose_entry(c,HUD_BUILD,recipe.building))return false;
                    if(c.snap_enabled!=want_grid){SDL_Event event{};event.type=SDL_EVENT_KEY_DOWN;event.key.scancode=c.snap_toggle_key;input_event(c,event);}
                    if(c.snap_enabled!=want_grid)return false;
                    const auto chosen=snap_placement(c,recipe.building,aim_x,aim_z,false);
                    if(chosen.status!=PLACEMENT_OK||!view_input(c,click.x,click.y,false))return false;
                    site=c.selected_building;
                    if(!smoke_facility_commands(c))return false;
                    const auto *actual=local(c,site);
                    if(!actual||hypotf(actual->translation.x-chosen.x,actual->translation.z-chosen.z)>1e-3f)return false;
                    if(!want_grid&&hypotf(actual->translation.x-x,actual->translation.z-z)<cell*.1f)return false;
                    printf("Veinbash placement: %s real menu + offset click %.2f %.2f -> %.2f %.2f PASS\n",want_grid?"grid":"free",aim_x,aim_z,chosen.x,chosen.z);
                    c.cx=old_x;c.cz=old_z;c.view_valid=camera(c);
                    if(c.failed||!c.view_valid)return false;
                }
        if(!site.generation)return false;
        const auto *st=local(c,site);if(!st)return false;const auto where=st->translation;
        ecs::EcsEntity worker{};
        auto clear_access=[&](ecs::EcsEntity storage){return smoke_clear_access(c,owner,worker,storage,step_ns);};
        auto supply=[&](ResourceAmount amount){
            uint64_t have{};if(!inventory_quantity(stock,site,amount.resource,&have))return false;
            if(have>=amount.quantity)return true;
            uint32_t deposit=UINT32_MAX;float best=INFINITY;worker={};
            visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &t){
                if((a.owner != owner))return;
                InventoryTotals totals{};if(!inventory_totals(stock,e,&totals))return;
                for(uint32_t i=0;i<c.match->economy.deposit_count;++i){
                    const auto &d=c.match->economy.deposits[i];
                    uint64_t left{};
                    if(d.resource!=amount.resource||(d.required_tool!=inventory_no_tool&&!inventory_has_equipped(stock,e,d.required_tool))||
                       !inventory_deposit_remaining(stock,logistics_deposit_entity(c.match->logistics,i),&left)||left<amount.quantity-have)continue;
                    LogisticsAccess access{};if(!logistics_deposit_access(c.match->logistics,i,&access))continue;
                    const float distance=hypotf(t.translation.x-access.x,t.translation.z-access.z)+hypotf(where.x-access.x,where.z-access.z);
                    if(distance<best){best=distance;worker=e;deposit=i;}
                }
            });
            if(!worker.generation||logistics_assign(c.match->logistics,owner,worker,logistics_deposit_entity(c.match->logistics,deposit),site)!=LOGISTICS_OK)return false;
            unsigned retries=0;
            for(uint64_t i=0;i<360000000000ULL/step_ns;++i){
                if(!tick()||!inventory_quantity(stock,site,amount.resource,&have))return false;
                if(have>=amount.quantity){logistics_cancel(c.match->logistics,owner,worker);return true;}
                LogisticsTask t{};if(!logistics_task(c.match->logistics,worker,&t)||t.phase==LOGISTICS_PAUSED){
                    if(t.status==LOGISTICS_BLOCKED&&retries++<3&&smoke_clear_traffic(c,owner,worker,step_ns))continue;
                    const auto *p=local(c,worker);
                    fprintf(stderr,"Production supply paused: %u resource %u, worker %.2f %.2f\n",unsigned(t.status),amount.resource,
                            p?p->translation.x:0,p?p->translation.z:0);return false;
                }
            }
            return false;
        };
        if(logistics_recipe_start(c.match->logistics,owner,site,recipe_id)==LOGISTICS_OK)return false;
        for(uint32_t i=0;i<definition.construction_input_count;++i)
            if(!supply(definition.construction_inputs[i])||(i+1<definition.construction_input_count&&!clear_access(site)))return false;
        if(!worker.generation||construction_assign(c.match->construction,owner,worker,site)!=CONSTRUCTION_OK)return false;
        bool complete=false;
        for(uint64_t i=0;i<(definition.construction_ns+120000000000ULL)/step_ns;++i){
            if(!tick())return false;
            BuildingView b_data{};const auto *b=owned_building(c,site,&b_data);if(b&&b->finished){complete=true;break;}
        }
        if(!complete||!clear_access(site))return false;
        for(uint32_t i=0;i<recipe.input_count;++i)if(!supply(recipe.inputs[i])||!clear_access(site))return false;
        uint64_t before{},quantity{};
        if(!inventory_quantity(stock,site,recipe.outputs[0].resource,&before)||
           logistics_recipe_start(c.match->logistics,owner,site,recipe_id)!=LOGISTICS_OK)return false;
        for(uint64_t i=0;i<recipe.duration_ns/step_ns+2;++i)if(!tick())return false;
        if(!inventory_quantity(stock,site,recipe.outputs[0].resource,&quantity)||quantity!=before+recipe.outputs[0].quantity)return false;
        choose_building(c,site);if(!smoke_facility_commands(c))return false;
        c.recipe_choice=recipe_id;c.cx=where.x;c.cz=where.z;
        status(c,"Production completed. Output is stored in the workshop.");
        printf("Veinbash GPU production: actual site built at %.1f %.1f, %llu %s produced PASS\n",where.x,where.z,
               (unsigned long long)(quantity-before),prefab_name(*c.content->resources[recipe.outputs[0].resource]));
        if(haul_outputs){
            uint64_t hq_before{},hq_after{};
            const auto output=recipe.outputs[0];
            if(!inventory_quantity(stock,headquarters,output.resource,&hq_before))return false;
            const auto assigned=logistics_haul(c.match->logistics,owner,worker,site,headquarters,output);
            if(assigned!=LOGISTICS_OK){fprintf(stderr,"Output haul assignment rejected: %u resource %u\n",unsigned(assigned),output.resource);return false;}
            bool delivered=false;unsigned retries=0;
            for(uint64_t j=0;j<360000000000ULL/step_ns;++j){
                if(!tick()||!inventory_quantity(stock,headquarters,output.resource,&hq_after))return false;
                LogisticsTask haul{};
                if(!logistics_task(c.match->logistics,worker,&haul)||haul.phase==LOGISTICS_PAUSED){
                    if(haul.status==LOGISTICS_BLOCKED&&retries++<3&&smoke_clear_traffic(c,owner,worker,step_ns))continue;
                    const auto *p=local(c,worker);
                    fprintf(stderr,"Output haul paused: status %u resource %u loaded %llu delivered %llu at %.2f %.2f\n",
                        unsigned(haul.status),output.resource,(unsigned long long)haul.loaded,(unsigned long long)haul.delivered,
                        p?p->translation.x:0,p?p->translation.z:0);
                    return false;
                }
                if(haul.phase==LOGISTICS_COMPLETE){delivered=hq_after==hq_before+output.quantity;break;}
            }
            if(!delivered){fprintf(stderr,"Output haul incomplete: %u resource, HQ delta %llu\n",output.resource,(unsigned long long)(hq_after-hq_before));return false;}
            if(logistics_cancel(c.match->logistics,owner,worker)!=LOGISTICS_OK||!clear_access(headquarters))return false;
            printf("Veinbash GPU production delivery: %llu %s delivered to HQ PASS\n",
                (unsigned long long)output.quantity,prefab_name(*c.content->resources[output.resource]));
        }
        ++completed_recipes;
    }
    return completed_recipes!=0;
}
bool smoke_training(Client &c,uint64_t step_ns){
    const auto hq=local_headquarters(c);
    BuildingView b_data{};const auto *b=owned_building(c,hq,&b_data);
    auto *stock=logistics_inventory(c.match->logistics);
    if(!b||!b->finished)return false;
    const uint32_t building=b->definition;
    auto affordable=[&](const ResourceAmount *items,uint32_t count){
        for(uint32_t i=0;i<count;++i){uint64_t have{};
            if(!inventory_quantity(stock,hq,items[i].resource,&have)||have<items[i].quantity)return false;}
        return true;
    };
    auto tick=[&](){return smoke_tick(c,step_ns);};
    uint32_t choice=UINT32_MAX;
    for(uint32_t i=0;i<c.match->economy.recruitment_count;++i){
        const auto &r=c.match->economy.recruitments[i];
        if(r.building==building&&affordable(r.inputs,r.input_count)&&r.actor<c.assets.actor_count&&
           c.assets.skins[r.actor].wearable_count){
            const auto &skin=c.assets.skins[r.actor];
            for(uint32_t j=0;j<skin.wearable_count;++j)if(skin.wearables[j].work_clip!=UINT32_MAX){choice=i;break;}
            if(choice!=UINT32_MAX)break;
        }
    }
    if(choice==UINT32_MAX)return false;
    const auto &def=c.match->economy.recruitments[choice];
    // Choose a craftable tool whose visual is authored for this body. Prefer a
    // different tool than the starting role to exercise real cross-role equipment.
    const auto &skin=c.assets.skins[def.actor];
    uint32_t recipe=UINT32_MAX,tool=UINT32_MAX;
    for(uint32_t i=0;i<c.match->economy.recipe_count;++i){
        const auto &r=c.match->economy.recipes[i];
        if(r.building!=building||!r.output_count||!affordable(r.inputs,r.input_count))continue;
        for(uint32_t j=0;j<skin.wearable_count;++j)if(skin.wearables[j].work_clip!=UINT32_MAX&&skin.wearables[j].resource==r.outputs[0].resource){
            const auto &binding=skin.wearables[j];const auto &layout=*c.match->economy.actors[def.actor];
            if(binding.slot>=layout.slot_count)return false;
            if(recipe==UINT32_MAX||layout.slots[binding.slot].initial!=binding.resource){
                recipe=i;tool=binding.resource;
            }
        }
    }
    if(recipe==UINT32_MAX)return false;
    const auto &craft=c.match->economy.recipes[recipe];uint64_t tool_before{},tool_after{};
    choose_building(c,hq);
    if(!smoke_facility_commands(c)||!smoke_choose_entry(c,HUD_RECIPE,recipe))return false;
    if(c.recipe_choice!=recipe||!inventory_quantity(stock,hq,tool,&tool_before)||!smoke_click_action(c,HUD_START_RECIPE))return false;
    for(uint64_t i=0;i<craft.duration_ns/step_ns+2;++i)if(!tick())return false;
    if(!inventory_quantity(stock,hq,tool,&tool_after)||tool_after!=tool_before+craft.outputs[0].quantity)return false;
    const uint32_t population=actors_stats(c.match->actors).actors;
    choose_building(c,hq);
    if(!smoke_choose_entry(c,HUD_TRAIN,choice))return false;
    if(c.recruitment_choice!=choice||!smoke_click_action(c,HUD_START_TRAIN))return false;
    for(uint64_t i=0;i<def.duration_ns/step_ns+2;++i)if(!tick())return false;
    RecruitmentTask task{};
    if(!recruitment_task(c.match->recruitment,hq,&task)||task.phase!=RECRUITMENT_COMPLETE||
       actors_stats(c.match->actors).actors!=population+1||!task.spawned.generation){
        fprintf(stderr,"Recruitment smoke failed phase=%u status=%u\n",unsigned(task.phase),unsigned(task.status));return false;
    }
    InventoryTotals totals{};bool shown{};
    if(!inventory_totals(stock,task.spawned,&totals)||totals.units||totals.equipped_slots!=0||
       !actor_visual_equipment_matches(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,stock,task.spawned,&shown)||shown)return false;
    // Select the real crafted stock item by clicking its visible slot.
    choose_building(c,hq);bool picked=false;
    const auto inventory_layout=command_layout(c);
    StockPage page{};if(!present_stock_page(c,inventory_layout,hq,&page))return false;
    for(uint32_t i=0;i<page.totals.stacks;++i){
        if(c.hud_stock_rows[i].resource!=tool)continue;
        if(i<page.offset||i-page.offset>=page.count){
            c.inventory_offset=i;if(!present_stock_page(c,inventory_layout,hq,&page))return false;
        }
        if(i<page.offset||i-page.offset>=page.count)return false;
        const auto box=stock_slot(inventory_layout,i-page.offset);
        picked=view_input(c,box.x+box.width*.5f,box.y+box.height*.5f,false);break;
    }
    if(!picked||c.equipment_choice!=tool)return false;
    select_one(c,task.spawned,false);
    if(bool(command_capabilities(c).mask&hud_action_bit(HUD_GATHER))!=c.gather_no_tool)return false;
    if(!smoke_click_action(c,HUD_EQUIP)||!tick()||
       !actor_visual_equipment_matches(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,stock,task.spawned,&shown)||!shown||
       !inventory_quantity(stock,hq,tool,&tool_after)||tool_after!=tool_before+craft.outputs[0].quantity-1)return false;
    const auto equipped_commands=command_capabilities(c);
    if(bool(equipped_commands.mask&hud_action_bit(HUD_GATHER))!=(c.gather_no_tool||c.gather_tools[tool]))return false;
    puts("Veinbash HUD: authored facility recipes/training, unarmed/equipped contextual Gather and Equip PASS");
    const auto *p=local(c,task.spawned);if(!p)return false;
    c.cx=p->translation.x;c.cz=p->translation.z;
    status(c,"Training completed; tool crafted and physically equipped.");
    printf("Veinbash GPU recruitment: %s trained, %s actually crafted and equipped; population %u -> %u PASS\n",
        prefab_name(*c.content->actors[def.actor]),prefab_name(*c.content->resources[tool]),population,population+1);
    return inventory_integrity(stock);
}
} // namespace veingine::examples::veinbash::client
