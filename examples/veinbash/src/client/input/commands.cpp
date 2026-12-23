#include "client/input/commands.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/app/world_runtime.hpp"
#include "client/input/select_input.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/economy/construction.hpp"
#include "simulation/economy/recruitment.hpp"
#include "simulation/combat.hpp"

namespace veingine::examples::veinbash::client {
void cycle_resource(Client &c){
    BuildingView b_data{};const auto *b=owned_building(c,c.haul_source,&b_data);const uint32_t count=c.content->resource_count;
    if(!b||!count){c.haul_resource=UINT32_MAX;return;}
    auto *stock=logistics_inventory(c.match->logistics);
    const uint32_t start=c.haul_resource<count?c.haul_resource:count-1;
    for(uint32_t i=1;i<=count;++i){
        const uint32_t r=uint32_t((uint64_t(start)+i)%count);uint64_t qty{};
        if(inventory_quantity(stock,c.haul_source,r,&qty)&&qty){c.haul_resource=r;return;}
    }
    c.haul_resource=UINT32_MAX;
}
void cycle_recruitment(Client &c){
    BuildingView b_data{};const auto *b=owned_building(c,c.selected_building,&b_data);const uint32_t count=c.match->economy.recruitment_count;
    if(!b||!b->finished||!count){c.recruitment_choice=UINT32_MAX;return;}
    const uint32_t start=c.recruitment_choice<count?c.recruitment_choice:count-1;
    for(uint32_t i=1;i<=count;++i){
        const uint32_t r=uint32_t((uint64_t(start)+i)%count);
        if(c.match->economy.recruitments[r].building==b->definition){c.recruitment_choice=r;return;}
    }
    c.recruitment_choice=UINT32_MAX;
}
void cycle_recipe(Client &c){
    BuildingView b_data{};const auto *b=owned_building(c,c.selected_building,&b_data);const uint32_t count=c.match->economy.recipe_count;
    if(!b||!b->finished||!count){c.recipe_choice=UINT32_MAX;return;}
    const uint32_t start=c.recipe_choice<count?c.recipe_choice:count-1;
    for(uint32_t i=1;i<=count;++i){
        const uint32_t r=uint32_t((uint64_t(start)+i)%count);
        if(c.match->economy.recipes[r].building==b->definition){c.recipe_choice=r;return;}
    }
    c.recipe_choice=UINT32_MAX;
}
void cycle_build(Client &c){
    if(needs_headquarters(c)||!construction_remaining(c.match->construction))return;
    const uint32_t n=c.match->economy.building_count;if(!n)return;
    const uint32_t start=c.build_definition<n?c.build_definition:n-1;
    for(uint32_t i=1;i<=n;++i){
        const uint32_t b=uint32_t((uint64_t(start)+i)%n);
        if(c.match->economy.buildings[b].construction_ns){c.build_definition=b;c.selected_building={};c.selected_deposit=UINT32_MAX;selection_clear(c.selection);return;}
    }
    c.build_definition=UINT32_MAX;
}
// UI capabilities describe actual authored abilities and inventory. The
// order/work modules remain authoritative and revalidate every submission.
ActorCommandFacts actor_command_facts(Client &c,ecs::EcsEntity e){
    ActorCommandFacts f{};
    if(!selectable(&c,e))return f;
    ActorView a_data{};const auto *a=actor(c,e,&a_data);if(!a||a->definition>=c.content->actor_count)return f;
    f.owned=true;
    const auto *motion=world_motion(c.match->world,e);const auto *attack=world_attack(c.match->world,e);
    f.move=motion&&motion->speed>0;
    f.attack=attack&&attack->damage>0&&attack->reach>0&&attack->period_ns&&attack->impact_ns;
    InventoryTotals totals{};
    if(inventory_totals(logistics_inventory(c.match->logistics),e,&totals)){
        f.equipped=totals.equipped;
        f.carry=totals.capacity.units>0&&totals.capacity.mass_kg>0;
        f.gather=f.carry&&f.move&&(c.gather_no_tool||(f.equipped<c.content->resource_count&&c.gather_tools[f.equipped]));
    }
    LogisticsTask task{};f.retry=logistics_task(c.match->logistics,e,&task)&&task.phase==LOGISTICS_PAUSED;
    return f;
}
bool eligible_order(const ActorCommandFacts &f,OrderKind kind,uint32_t required_tool){
    if(!f.owned)return false;
    switch(kind){
    case ORDER_MOVE:case ORDER_STORAGE_MOVE:case ORDER_CONSTRUCT:return f.move;
    case ORDER_GATHER:return f.move&&f.carry&&(required_tool==inventory_no_tool||f.equipped==required_tool);
    case ORDER_HAUL:return f.move&&f.carry;
    case ORDER_ATTACK:return f.attack;
    case ORDER_STOP:return true;
    }
    return false;
}
bool submit_order(Client &c,OrderCommand command,bool append,uint32_t count=0,uint32_t deposit_index=UINT32_MAX){
    selection_prune(c.selection,selectable,&c);
    const auto owner=c.match->players[c.config->local_player].entity;
    if(!c.selection.count){status(c,"Select people first.");return false;}
    const uint32_t selected=c.selection.count;
    if(!count||count>selected)count=selected;
    uint32_t required_tool=inventory_no_tool;
    if(command.kind==ORDER_GATHER){
        if(deposit_index>=c.match->economy.deposit_count||(logistics_deposit_entity(c.match->logistics,deposit_index) != command.source)){
            status(c,"Resource is no longer available.");return false;
        }
        required_tool=c.match->economy.deposits[deposit_index].required_tool;
    }
    uint32_t eligible=0;
    for(uint32_t i=0;i<selected&&eligible<count;++i){
        const auto e=c.selection.entries[i];
        if(eligible_order(actor_command_facts(c,e),command.kind,required_tool))c.command_members[eligible++]=e;
    }
    if(!eligible){status(c,command.kind==ORDER_GATHER?"No selected unit has a suitable equipped tool.":"No selected unit can perform this order.");return false;}
    const auto r=match_issue(c.match,owner,c.command_members,eligible,command,append);
    if(r.status==ORDER_INTERNAL){c.failed=true;return false;}
    if(!r.accepted){
        const char *reason="Order unavailable";
        if(r.status==ORDER_LIMIT)reason="Order queue capacity reached";
        else if(r.status==ORDER_OWNER)reason="Select your own living units";
        else if(command.kind==ORDER_MOVE||command.kind==ORDER_STORAGE_MOVE){
            if(r.native_status==ACTORS_NO_PATH)reason="No navigable route";
            else if(r.native_status==ACTORS_OCCUPIED)reason="Destination occupied";
            else if(r.native_status==ACTORS_LIMIT)reason="All route slots are busy";
        }else if(command.kind==ORDER_CONSTRUCT){
            if(r.native_status==CONSTRUCTION_INSUFFICIENT)reason="Supply construction materials first";
            else if(r.native_status==CONSTRUCTION_BUSY)reason="Construction site already assigned";
        }else if(command.kind==ORDER_GATHER&&r.native_status==LOGISTICS_TOOL)reason="Equip a suitable tool first";
        else if(command.kind==ORDER_ATTACK&&r.native_status==COMBAT_TARGET_LOST)reason="Target no longer visible";
        snprintf(c.status,sizeof(c.status),"%s. Previous orders kept.",reason);return false;
    }
    if(command.kind==ORDER_STOP){c.target_valid=false;status(c,"Orders canceled for selected units.");return true;}
    const char *name=command.kind==ORDER_ATTACK?"Attack":command.kind==ORDER_GATHER?"Gather/deliver":
        command.kind==ORDER_HAUL?"Haul":command.kind==ORDER_CONSTRUCT?"Construction":"Move";
    if(r.accepted<selected)snprintf(c.status,sizeof(c.status),"%s %s for %u/%u units; others kept their orders.",name,append?"queued":"issued",r.accepted,selected);
    else if(!append&&r.native_status)snprintf(c.status,sizeof(c.status),"%s accepted; check the unit's work status.",name);
    else snprintf(c.status,sizeof(c.status),"%s %s for %u unit%s.",name,append?"queued":"issued",r.accepted,r.accepted==1?"":"s");
    c.target_x=command.x;c.target_z=command.z;
    if(const auto *t=local(c,command.kind==ORDER_GATHER?command.source:command.target)){
        c.target_x=t->translation.x;c.target_z=t->translation.z;
    }
    c.target_valid=true;c.target_hostile=command.kind==ORDER_ATTACK;c.target_age=0;
    return true;
}
bool issue_world_order(Client &c,float gx,float gz,ecs::EcsEntity to_storage,uint32_t picked,bool screen_pick,bool append){
    selection_prune(c.selection,selectable,&c);
    const auto storage=owned_building(c,c.delivery_target)?c.delivery_target:local_headquarters(c);
    uint32_t deposit=picked;double nearest=INFINITY;
    for(uint32_t i=0;!screen_pick&&i<c.match->economy.deposit_count;++i){
        const auto &d=c.match->economy.deposits[i];const double dx=double(gx)-d.x,dz=double(gz)-d.z,dist=dx*dx+dz*dz;
        if(deposit_available(c,i)&&dist<=double(d.interact_range)*d.interact_range&&dist<nearest){deposit=i;nearest=dist;}
    }
    if(!to_storage.generation&&deposit!=UINT32_MAX){
        if(!storage.generation){status(c,"Choose an owned delivery building.");return false;}
        return submit_order(c,{ORDER_GATHER,logistics_deposit_entity(c.match->logistics,deposit),storage,{},gx,gz},append,0,deposit);
    }
    if(to_storage.generation)return submit_order(c,{ORDER_STORAGE_MOVE,{},to_storage,{},gx,gz},append);
    return submit_order(c,{ORDER_MOVE,{},{},{},gx,gz},append);
}
bool issue_move(Client &c,float x,float y,OrderMode mode,bool append){
    const auto owner=c.match->players[c.config->local_player].entity;
    const bool forced_haul=mode==OrderMode::haul,forced_move=mode==OrderMode::move;
    double building_depth=INFINITY,deposit_depth=INFINITY,enemy_depth=INFINITY;
    auto target=pick_building(c,x,y,&building_depth);
    const auto deposit=pick_deposit(c,x,y,&deposit_depth);
    const auto enemy=pick(c,x,y,&enemy_depth,true);
    if(mode==OrderMode::attack){
        if(!enemy.generation){status(c,"Select a visible enemy.");return false;}
        return submit_order(c,{ORDER_ATTACK,{},enemy},append);
    }
    if(mode==OrderMode::gather){
        if(deposit==UINT32_MAX){status(c,"Select a visible resource matching the equipped tool.");return false;}
        const auto &d=c.match->economy.deposits[deposit];return issue_world_order(c,d.x,d.z,{},deposit,true,append);
    }
    if(mode==OrderMode::construct){
        BuildingView b_data{};const auto *b=owned_building(c,target,&b_data);
        if(!b||b->finished){status(c,"Choose an owned unfinished construction site.");return false;}
        return submit_order(c,{ORDER_CONSTRUCT,{},target},append,1);
    }
    if(mode==OrderMode::context&&enemy.generation&&c.selection.count&&
       enemy_depth<building_depth&&enemy_depth<deposit_depth)return submit_order(c,{ORDER_ATTACK,{},enemy},append);
    if(mode==OrderMode::context&&deposit!=UINT32_MAX&&deposit_depth<building_depth)target={};
    if(!forced_move&&c.selection.count&&target.generation){
        BuildingView b_data{};const auto *b=owned_building(c,target,&b_data);
        if((forced_haul||(SDL_GetModState()&SDL_KMOD_CTRL))&&c.haul_resource<c.content->resource_count&&
           owned_building(c,c.haul_source)&&(c.haul_source != target)){
            auto *stock=logistics_inventory(c.match->logistics);uint64_t quantity{};
            if(!inventory_quantity(stock,c.haul_source,c.haul_resource,&quantity)||!quantity){
                status(c,"Choose an available resource in the source building.");return false;}
            return submit_order(c,{ORDER_HAUL,c.haul_source,target,{c.haul_resource,quantity}},append,1);
        }
        if(forced_haul){status(c,"Choose a different owned delivery building with actual source cargo.");return false;}
        if(b&&!b->finished)return submit_order(c,{ORDER_CONSTRUCT,{},target},append,1);
    }
    if(forced_haul){status(c,"Click an owned building as the haul destination.");return false;}
    float gx{},gz{};LogisticsAccess access{};
    const bool to_storage=!forced_move&&target.generation&&c.selection.count&&logistics_building_access(c.match->logistics,owner,target,&access);
    if(to_storage){gx=access.x;gz=access.z;}
    if(!c.selection.count||(!to_storage&&!ground(c,x,y,&gx,&gz))){
        status(c,"Select people and choose a map destination.");return false;}
    return issue_world_order(c,gx,gz,to_storage?target:ecs::EcsEntity{},(to_storage||forced_move)?UINT32_MAX:deposit,true,append);
}
bool found_suggested(Client &c){
    if(!needs_headquarters(c))return false;
    const auto *start=c.match->players[c.config->local_player].start;
    pan_to(c,start->x,start->z);
    const auto preflight=placement_preview(c,start->building,start->x,start->z,true);
    if(preflight!=PLACEMENT_OK){status(c,placement_label(preflight));return false;}
    return place(c,c.config->local_player,start->x,start->z);
}
bool player_build_available(Client &c){
    if(needs_headquarters(c)||!construction_remaining(c.match->construction))return false;
    BuildingView hq_data{};const auto *hq=owned_building(c,local_headquarters(c),&hq_data);
    if(!hq||!(world_health(c.match->world,local_headquarters(c))>0)||!hq->finished)return false;
    for(uint32_t i=0;i<c.match->economy.building_count;++i)if(c.match->economy.buildings[i].construction_ns)return true;
    return false;
}
bool actual_resource(Client &c,ecs::EcsEntity container,uint32_t resource){
    uint64_t qty{};
    return container.generation&&resource<c.content->resource_count&&
        inventory_quantity(logistics_inventory(c.match->logistics),container,resource,&qty)&&qty;
}
bool authored_tool(const Client &c,uint32_t resource){
    for(uint32_t i=0;i<c.match->economy.tool_count;++i)if(c.match->economy.tools[i].resource==resource)return true;
    return false;
}
bool equipment_resource(const Client &c,uint32_t resource){
    if(resource>=c.content->resource_count)return false;
    if(authored_tool(c,resource))return true;
    for(uint32_t i=0;i<c.match->economy.actor_count;++i){
        const auto &a=c.match->economy.actors[i];
        for(uint32_t j=0;j<a.slot_count;++j){
            const auto &slot=a.slots[j];
            for(uint32_t k=0;k<slot.allowed_count;++k)if(slot.allowed[k]==resource)return true;
        }
    }
    return false;
}
bool warehouse_resource(Client &c,uint32_t resource){
    BuildingView source_data{};const auto *source=owned_building(c,c.haul_source,&source_data);
    return source&&world_health(c.match->world,c.haul_source)>0&&source->finished&&actual_resource(c,c.haul_source,resource);
}
bool actual_tool(Client &c,uint32_t resource){
    if(!authored_tool(c,resource))return false;
    if(warehouse_resource(c,resource))return true;
    for(uint32_t i=0;i<c.selection.count;++i)
        if(selectable(&c,c.selection.entries[i])&&actual_resource(c,c.selection.entries[i],resource))return true;
    return false;
}
bool eligible_equipment(Client &c,ecs::EcsEntity e,uint32_t resource,uint32_t *slot){
    if(resource>=c.content->resource_count||!selectable(&c,e)||
       (!actual_resource(c,e,resource)&&!warehouse_resource(c,resource)))return false;
    if(authored_tool(c,resource)){*slot=UINT32_MAX;return true;}
    return inventory_choose_slot(logistics_inventory(c.match->logistics),e,resource,slot);
}
bool any_actual_tool(Client &c){
    for(uint32_t i=0;i<c.match->economy.tool_count;++i)if(actual_tool(c,c.match->economy.tools[i].resource))return true;
    return false;
}
CommandCapabilities command_capabilities(Client &c){
    CommandCapabilities result{};
    auto add=[&](HudAction act,uint32_t count=1){result.mask|=hud_action_bit(act);result.eligible[act]+=count;};
    if(needs_headquarters(c)){add(HUD_FOUND);add(HUD_CENTER);return result;}
    if(c.selection.count){
        BuildingView haul_source_data{};const auto *haul_source=owned_building(c,c.haul_source,&haul_source_data);
        const bool haul=haul_source&&world_health(c.match->world,c.haul_source)>0&&actual_resource(c,c.haul_source,c.haul_resource);
        const bool tool=any_actual_tool(c);
        bool first_gather=true;
        for(uint32_t i=0;i<c.selection.count;++i){
            const auto f=actor_command_facts(c,c.selection.entries[i]);
            if(!f.owned)continue;
            add(HUD_STOP);add(HUD_FOCUS);
            if(f.move){add(HUD_MOVE);if(c.pending_count)add(HUD_CONSTRUCT);}
            if(f.attack)add(HUD_ATTACK);
            if(f.gather){
                add(HUD_GATHER);
                if(first_gather){result.gather_tool=f.equipped;first_gather=false;}
                else if(result.gather_tool!=f.equipped)result.gather_tool=inventory_no_tool;
            }
            if(f.move&&f.carry&&haul)add(HUD_HAUL);
            if(f.carry&&tool)add(HUD_TOOL);
            uint32_t slot{};
            if(f.carry&&eligible_equipment(c,c.selection.entries[i],c.equipment_choice,&slot))add(HUD_EQUIP);
            if(f.retry)add(HUD_RETRY);
        }
    }else if(BuildingView b_data{};world_building_view(c.match->world,c.selected_building,&b_data)&&owned_building(c,c.selected_building)&&world_alive(c.match->world,c.selected_building)){
        const auto *b=&b_data;
        add(HUD_FOCUS);
        InventoryTotals totals{};
        if(inventory_totals(logistics_inventory(c.match->logistics),c.selected_building,&totals)&&totals.stacks)add(HUD_CARGO);
        if(b->finished){
            for(uint32_t i=0;i<c.match->economy.recipe_count;++i)if(c.match->economy.recipes[i].building==b->definition){add(HUD_RECIPE);break;}
            if(c.recipe_choice<c.match->economy.recipe_count&&c.match->economy.recipes[c.recipe_choice].building==b->definition)add(HUD_START_RECIPE);
            for(uint32_t i=0;i<c.match->economy.recruitment_count;++i)if(c.match->economy.recruitments[i].building==b->definition){add(HUD_TRAIN);break;}
            if(c.recruitment_choice<c.match->economy.recruitment_count&&c.match->economy.recruitments[c.recruitment_choice].building==b->definition)add(HUD_START_TRAIN);
            RecruitmentTask task{};
            if(recruitment_task(c.match->recruitment,c.selected_building,&task)&&task.phase!=RECRUITMENT_COMPLETE)add(HUD_CANCEL_TRAIN);
            if(any_actual_tool(c))add(HUD_TOOL);
        }
    }else if(local(c,c.selected_building)||c.selected_deposit<c.match->economy.deposit_count)add(HUD_FOCUS);
    return result;
}
bool action_enabled(Client &c,HudAction act){
    if(act==HUD_BUILD)return player_build_available(c);
    // H remains a global camera shortcut after founding.
    if(act==HUD_CENTER)return true;
    return (command_capabilities(c).mask&hud_action_bit(act))!=0;
}
HudLayout command_layout(Client &c,const CommandCapabilities &caps){
    auto layout=hud_layout(float(c.w),float(c.h),*c.config);
    layout.map=hud_map_fit(layout.map,c.content->map_width,c.content->map_depth);
    hud_commands(&layout,caps.mask,player_build_available(c));return layout;
}
HudLayout command_layout(Client &c){return command_layout(c,command_capabilities(c));}
const char *action_name(HudAction a){
    static constexpr const char *names[]{"Move","Stop","Build","Recipe","Produce","Train","Recruit","Cancel","Tool","Equip","Haul","Retry","Found","Cargo","Center","Attack","Gather","Construct","Focus"};
    static_assert(sizeof(names)/sizeof(*names)==HUD_ACTION_COUNT);
    return a<HUD_ACTION_COUNT?names[a]:"";
}
const char *action_help(HudAction a){
    switch(a){
    case HUD_MOVE:return "Move eligible units to ground. Shift+RMB queues.";
    case HUD_GATHER:return "Gather from a resource matching each equipped tool. Shift queues.";
    case HUD_CONSTRUCT:return "Assign one eligible worker to an owned unfinished site.";
    case HUD_FOCUS:return "Center camera on the selection.";
    case HUD_ATTACK:return "Attack a visible enemy; right-click also uses context.";
    case HUD_STOP:return "Stop selected workers; carried stock is preserved.";
    case HUD_BUILD:return "Choose a building type, click a valid site.";
    case HUD_RECIPE:return "Choose real recipes at the selected finished workshop.";
    case HUD_START_RECIPE:return "Start the selected material recipe.";
    case HUD_TRAIN:return "Choose a worker type at the selected training facility.";
    case HUD_START_TRAIN:return "Train a new worker from actual materials.";
    case HUD_CANCEL_TRAIN:return "Cancel training; unused materials remain.";
    case HUD_TOOL:return "Cycle authored tools for physical equipment.";
    case HUD_EQUIP:return "Equip the selected carried item, or take it at the warehouse access.";
    case HUD_HAUL:return "One eligible unit hauls the chosen finite source stock.";
    case HUD_RETRY:return "Resume a paused logistics order with its existing cargo.";
    case HUD_FOUND:return "Found your headquarters at the suggested valid site.";
    case HUD_CARGO:return "Cycle the actual available resource in the source.";
    case HUD_CENTER:return "Center camera on the suggested headquarters site.";
    default:return "";
    }
}
const char *action_key(const Client &c,HudAction a){
    switch(a){
    case HUD_MOVE:return c.config->production_input[MOVE_CONTROL];
    case HUD_GATHER:return c.config->production_input[GATHER_CONTROL];
    case HUD_CONSTRUCT:return "RMB";
    case HUD_FOCUS:return c.config->input[FOCUS_CONTROL];
    case HUD_ATTACK:return c.config->production_input[ATTACK_CONTROL];
    case HUD_STOP:return c.config->input[STOP_CONTROL];
    case HUD_BUILD:return c.config->production_input[BUILD_CYCLE];
    case HUD_RECIPE:return c.config->production_input[RECIPE_CYCLE];
    case HUD_START_RECIPE:return c.config->production_input[RECIPE_START];
    case HUD_TRAIN:return c.config->production_input[RECRUIT_CYCLE];
    case HUD_START_TRAIN:return c.config->production_input[RECRUIT_START];
    case HUD_CANCEL_TRAIN:return c.config->production_input[RECRUIT_CANCEL];
    case HUD_TOOL:return c.config->production_input[TOOL_CYCLE];
    case HUD_EQUIP:return c.config->production_input[EQUIP_TOOL];
    case HUD_HAUL:return "Ctrl";
    case HUD_RETRY:return c.config->production_input[LOGISTICS_RETRY];
    case HUD_FOUND:return c.config->input[FOUND_CONTROL];
    case HUD_CARGO:return c.config->production_input[CARGO_CYCLE];
    case HUD_CENTER:return c.config->input[CENTER_CONTROL];
    default:return "";
    }
}
// Direct authored choice menu. The same index lookup drives click and rendering;
// no copied recipe/building data or arbitrary key dispatch.
uint32_t choice_count(const Client &c,HudAction mode){
    switch(mode){case HUD_BUILD:return c.match->economy.building_count;
    case HUD_RECIPE:return c.match->economy.recipe_count;
    case HUD_TRAIN:return c.match->economy.recruitment_count;
    case HUD_TOOL:return c.match->economy.tool_count;default:return 0;}
}
bool choice_available(Client &c,HudAction mode,uint32_t i){
    BuildingView b_data{};const auto *b=owned_building(c,c.selected_building,&b_data);
    switch(mode){case HUD_BUILD:return i<c.match->economy.building_count&&c.match->economy.buildings[i].construction_ns;
    case HUD_RECIPE:return b&&b->finished&&i<c.match->economy.recipe_count&&c.match->economy.recipes[i].building==b->definition;
    case HUD_TRAIN:return b&&b->finished&&i<c.match->economy.recruitment_count&&c.match->economy.recruitments[i].building==b->definition;
    case HUD_TOOL:return i<c.match->economy.tool_count&&actual_tool(c,c.match->economy.tools[i].resource);default:return false;}
}
uint32_t choice_total(Client &c){
    uint32_t total=0;for(uint32_t i=0;i<choice_count(c,c.choice_mode);++i)total+=choice_available(c,c.choice_mode,i);return total;
}
uint32_t choice_index(Client &c,uint32_t ordinal){
    for(uint32_t i=0;i<choice_count(c,c.choice_mode);++i)if(choice_available(c,c.choice_mode,i)&&ordinal--==0)return i;
    return UINT32_MAX;
}
ui::UiRect choice_panel(const Client &c,const HudLayout &layout){
    const float w=fminf(338.f,float(c.w)-20),h=choice_rows*42.f+32;
    return {float(c.w)-w-10,layout.commands_frame.y-h-5,w,h};
}
ui::UiRect choice_cell(ui::UiRect panel,uint32_t row){return {panel.x+12,panel.y+25+row*42,panel.width-24,40};}
bool choose_entry(Client &c,uint32_t i){
    if(!choice_available(c,c.choice_mode,i))return false;
    switch(c.choice_mode){
    case HUD_BUILD:c.build_definition=i;c.selected_building={};c.selected_deposit=UINT32_MAX;selection_clear(c.selection);
        status(c,"Left-click a green building footprint; right-click to cancel.");break;
    case HUD_RECIPE:c.recipe_choice=i;c.recruitment_choice=UINT32_MAX;break;
    case HUD_TRAIN:c.recruitment_choice=i;break;
    case HUD_TOOL:c.equipment_choice=c.match->economy.tools[i].resource;break;
    default:return false;
    }
    c.choice_mode=HUD_ACTION_COUNT;c.choice_offset=0;return true;
}
bool choice_click(Client &c,const HudLayout &layout,float x,float y){
    if(c.choice_mode==HUD_ACTION_COUNT)return false;
    const auto p=choice_panel(c,layout);
    if(!hud_contains(p,x,y))return false;
    for(uint32_t i=0;i<choice_rows;++i)if(hud_contains(choice_cell(p,i),x,y))
        choose_entry(c,choice_index(c,c.choice_offset+i));
    return true;
}
bool open_choices(Client &c,HudAction action){
    if(!action_enabled(c,action))return false;
    c.command_mode=HUD_ACTION_COUNT;
    if(c.choice_mode==action){c.choice_mode=HUD_ACTION_COUNT;return true;}
    c.choice_mode=action;c.choice_offset=0;return true;
}
bool invoke_action(Client &c,HudAction action){
    if(!action_enabled(c,action)){status(c,action_help(action));return false;}
    c.command_mode=HUD_ACTION_COUNT;c.choice_mode=HUD_ACTION_COUNT;const auto owner=c.match->players[c.config->local_player].entity;
    switch(action){
    case HUD_MOVE:case HUD_HAUL:case HUD_ATTACK:case HUD_GATHER:case HUD_CONSTRUCT:c.command_mode=action;status(c,action_help(action));return true;
    case HUD_STOP:
        return submit_order(c,{ORDER_STOP},false);
    case HUD_BUILD:cycle_build(c);return true;
    case HUD_RECIPE:c.recruitment_choice=UINT32_MAX;cycle_recipe(c);return true;
    case HUD_START_RECIPE:{const auto r=logistics_recipe_start(c.match->logistics,owner,c.selected_building,c.recipe_choice);
        snprintf(c.status,sizeof(c.status),"Recipe: %s (%u).",r==LOGISTICS_OK?"started":"rejected",unsigned(r));return r==LOGISTICS_OK;}
    case HUD_CARGO:cycle_resource(c);return true;
    case HUD_TRAIN:cycle_recruitment(c);return true;
    case HUD_START_TRAIN:{const auto r=recruitment_start(c.match->recruitment,owner,c.selected_building,c.recruitment_choice);
        snprintf(c.status,sizeof(c.status),"Training: %s (%u).",r==RECRUITMENT_OK?"started/retried":"rejected",unsigned(r));return r==RECRUITMENT_OK;}
    case HUD_CANCEL_TRAIN:{const auto r=recruitment_cancel(c.match->recruitment,owner,c.selected_building);
        snprintf(c.status,sizeof(c.status),"Cancel training: %s (%u).",r==RECRUITMENT_OK?"cancelled":"rejected",unsigned(r));return r==RECRUITMENT_OK;}
    case HUD_TOOL:{
        const uint32_t count=c.match->economy.tool_count;uint32_t start=count-1;
        for(uint32_t i=0;i<count;++i)if(c.match->economy.tools[i].resource==c.equipment_choice){start=i;break;}
        for(uint32_t i=1;i<=count;++i){const auto r=c.match->economy.tools[(uint64_t(start)+i)%count].resource;
            if(actual_tool(c,r)){c.equipment_choice=r;return true;}}
        return false;
    }
    case HUD_EQUIP:{
        uint32_t equipped=0,last_code=unsigned(LOGISTICS_INVALID);const char *kind="tool";
        for(uint32_t i=0;i<c.selection.count;++i){
            const auto e=c.selection.entries[i];const auto f=actor_command_facts(c,e);uint32_t slot{};
            if(!f.owned||!f.carry||!eligible_equipment(c,e,c.equipment_choice,&slot))continue;
            if(slot==UINT32_MAX){
                const auto result=logistics_equip_from_storage(c.match->logistics,owner,e,c.haul_source,c.equipment_choice);
                equipped+=result==LOGISTICS_OK;last_code=unsigned(result);kind="tool";
            }else{
                const auto result=logistics_equip_slot_from_storage(c.match->logistics,owner,e,c.haul_source,slot,c.equipment_choice);
                equipped+=result==INVENTORY_OK;last_code=unsigned(result);kind="equipment";
            }
        }
        snprintf(c.status,sizeof(c.status),"Equipped %u/%u units (%s status %u). Carried stock or physical warehouse access.",equipped,c.selection.count,kind,last_code);return equipped!=0;
    }
    case HUD_RETRY:{
        uint32_t resumed=0;for(uint32_t i=0;i<c.selection.count;++i)if(actor_command_facts(c,c.selection.entries[i]).retry)
            resumed+=logistics_retry(c.match->logistics,owner,c.selection.entries[i])==LOGISTICS_OK;
        snprintf(c.status,sizeof(c.status),"Resumed %u/%u orders; carried cargo preserved.",resumed,c.selection.count);return resumed!=0;
    }
    case HUD_FOUND:return found_suggested(c);
    case HUD_CENTER:pan_to(c,c.match->players[c.config->local_player].start->x,c.match->players[c.config->local_player].start->z);return true;
    case HUD_FOCUS:focus_selection(c);return true;
    default:return false;
    }
}
HudAction key_action(const Client &c,SDL_Scancode key){
    if(key==c.keys[CENTER_CONTROL])return HUD_CENTER;
    if(key==c.keys[STOP_CONTROL])return HUD_STOP;
    if(key==c.keys[FOUND_CONTROL])return HUD_FOUND;
    const HudAction production[]{HUD_BUILD,HUD_RECIPE,HUD_START_RECIPE,HUD_CARGO,HUD_TRAIN,HUD_START_TRAIN,HUD_CANCEL_TRAIN,HUD_TOOL,HUD_EQUIP,HUD_RETRY,HUD_ATTACK,HUD_MOVE,HUD_GATHER};
    static_assert(sizeof(production)/sizeof(*production)==PRODUCTION_CONTROL_COUNT);
    for(unsigned i=0;i<PRODUCTION_CONTROL_COUNT;++i)if(key==c.production_keys[i])return production[i];
    return HUD_ACTION_COUNT;
}
} // namespace veingine::examples::veinbash::client
