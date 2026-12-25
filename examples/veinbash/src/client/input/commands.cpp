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
        if(c.match->economy.buildings[b]->construction_ns){c.build_definition=b;c.selected_building={};c.selected_deposit=UINT32_MAX;selection_clear(c.selection);return;}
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
        f.carry=totals.capacity.units>0&&totals.capacity.mass_kg>0;
        const bool physical=world_physical_inventory(c.match->world,e)&&world_body_lift(c.match->world,e);
        const auto *stock=logistics_inventory(c.match->logistics);
        const InventoryEquipmentSlot *slots{};uint32_t count{};bool has_tool=false,ambiguous=false;
        if(inventory_equipment_layout(stock,e,&slots,&count))for(uint32_t i=0;i<count;++i){
            uint32_t item{};
            // Physical carriers are actual authored grips, not pooled actor
            // capacity. Availability of a specific resource is checked by
            // the native order handler, including type, load and range.
            if(physical&&slots[i].grip)f.carry=true;
            if(!inventory_slot_resource(stock,e,i,&item)||item>=c.content->resource_count||
               !c.gather_tools[item]||!inventory_has_equipped(stock,e,item))continue;
            if(has_tool&&f.gather_tool!=item)ambiguous=true;
            else f.gather_tool=item;
            has_tool=true;
        }
        if(ambiguous)f.gather_tool=inventory_no_tool;
        f.gather=f.carry&&f.move&&(c.gather_no_tool||has_tool);
    }
    LogisticsTask task{};f.retry=logistics_task(c.match->logistics,e,&task)&&task.phase==LOGISTICS_PAUSED;
    return f;
}
namespace {
bool eligible_native_order(Client &,ecs::EcsEntity,OrderKind,uint32_t);
bool order_uses_tool(OrderKind);
const char *order_name(const Client &,OrderKind);
const char *order_error(OrderKind,uint32_t);
bool order_marker(OrderKind);
bool order_hostile(OrderKind);
}
bool eligible_order(Client &c,ecs::EcsEntity actor,OrderKind kind,uint32_t tool){return eligible_native_order(c,actor,kind,tool);}
namespace {
bool command_tool(const Client &c,const OrderCommand &command,uint32_t deposit_index,uint32_t *required){
    *required=inventory_no_tool;
    if(!order_uses_tool(command.kind))return true;
    if(deposit_index>=c.match->economy.deposit_count||logistics_deposit_entity(c.match->logistics,deposit_index)!=command.source)return false;
    *required=c.match->economy.deposits[deposit_index].required_tool;return true;
}
bool target_eligible(Client &c,ecs::EcsEntity actor,const OrderCommand &command,uint32_t required){
    return eligible_order(c,actor,command.kind,required)&&match_order_can_issue(c.match,c.match->players[c.local_player].entity,actor,command);
}
}
bool submit_order(Client &c,OrderCommand command,bool append,uint32_t count=0,uint32_t deposit_index=UINT32_MAX){
    selection_prune(c.selection,selectable,&c);
    const auto owner=c.match->players[c.local_player].entity;
    if(!c.selection.count){status(c,"Select people first.");return false;}
    const uint32_t selected=c.selection.count;
    if(!count||count>selected)count=selected;
    uint32_t required_tool{};
    if(!command_tool(c,command,deposit_index,&required_tool)){status(c,"Resource is no longer available.");return false;}
    uint32_t eligible=0;
    for(uint32_t i=0;i<selected&&eligible<count;++i){
        const auto e=c.selection.entries[i];
        if(target_eligible(c,e,command,required_tool))c.command_members[eligible++]=e;
    }
    if(!eligible){status(c,order_uses_tool(command.kind)?"No selected unit has a suitable equipped tool.":"No selected unit can perform this order.");return false;}
    const auto r=match_issue(c.match,owner,c.command_members,eligible,command,append);
    if(r.status==ORDER_INTERNAL){c.failed=true;return false;}
    if(!r.accepted){
        const char *reason="Order unavailable";
        if(r.status==ORDER_LIMIT)reason="Order queue capacity reached";
        else if(r.status==ORDER_OWNER)reason="Select your own living units";
        else if(const auto *specific=order_error(command.kind,r.native_status))reason=specific;
        snprintf(c.status,sizeof(c.status),"%s. Previous orders kept.",reason);return false;
    }
    if(!order_marker(command.kind)){c.target_valid=false;status(c,action_name(c,HUD_STOP));return true;}
    const char *name=order_name(c,command.kind);
    if(r.accepted<selected)snprintf(c.status,sizeof(c.status),"%s %s for %u/%u units; others kept their orders.",name,append?"queued":"issued",r.accepted,selected);
    else if(!append&&r.native_status)snprintf(c.status,sizeof(c.status),"%s accepted; check the unit's work status.",name);
    else snprintf(c.status,sizeof(c.status),"%s %s for %u unit%s.",name,append?"queued":"issued",r.accepted,r.accepted==1?"":"s");
    c.target_x=command.x;c.target_z=command.z;
    if(const auto *t=local(c,order_uses_tool(command.kind)?command.source:command.target)){
        c.target_x=t->translation.x;c.target_z=t->translation.z;
    }
    c.target_valid=true;c.target_hostile=order_hostile(command.kind);c.target_age=0;
    return true;
}
namespace {
struct TargetIntent {OrderCommand command{};uint32_t deposit{UINT32_MAX},limit{};const char *error{};bool valid{};};
TargetIntent target(OrderCommand c,uint32_t limit=0,uint32_t deposit=UINT32_MAX){return {c,deposit,limit,nullptr,true};}
TargetIntent invalid_target(const char *error){TargetIntent t{};t.error=error;return t;}
TargetIntent ground_intent(Client &c,float gx,float gz,ecs::EcsEntity to_storage,uint32_t deposit,bool screen_pick){
    const auto storage=owned_building(c,c.delivery_target)?c.delivery_target:local_headquarters(c);
    double nearest=INFINITY;
    for(uint32_t i=0;!screen_pick&&i<c.match->economy.deposit_count;++i){
        LogisticsAccess d{};if(!logistics_deposit_access(c.match->logistics,i,&d))continue;
        const double dx=double(gx)-d.x,dz=double(gz)-d.z,dist=dx*dx+dz*dz;
        if(deposit_available(c,i)&&dist<=double(d.range)*d.range&&dist<nearest){deposit=i;nearest=dist;}
    }
    if(!to_storage.generation&&deposit!=UINT32_MAX){
        if(!storage.generation)return invalid_target("Choose an owned delivery building.");
        return target({ORDER_GATHER,logistics_deposit_entity(c.match->logistics,deposit),storage,{},gx,gz},0,deposit);
    }
    if(to_storage.generation)return target({ORDER_STORAGE_MOVE,{},to_storage,{},gx,gz});
    return target({ORDER_MOVE,{},{},{},gx,gz});
}
TargetIntent screen_intent(Client &c,float x,float y,OrderMode mode,bool control,uint32_t deposit,double deposit_depth){
    const auto owner=c.match->players[c.local_player].entity;
    const bool forced_haul=mode==OrderMode::haul,forced_move=mode==OrderMode::move;
    double building_depth=INFINITY,enemy_depth=INFINITY;
    auto building=pick_building(c,x,y,&building_depth);
    const auto enemy=pick(c,x,y,&enemy_depth,true);
    if(mode==OrderMode::attack){
        if(!enemy.generation)return invalid_target("Select a visible enemy.");
        return target({ORDER_ATTACK,{},enemy});
    }
    if(mode==OrderMode::gather){
        if(deposit==UINT32_MAX)return invalid_target("Select a visible resource matching the equipped tool.");
        LogisticsAccess d{};if(!logistics_deposit_access(c.match->logistics,deposit,&d))return invalid_target("Resource is no longer available.");
        return ground_intent(c,d.x,d.z,{},deposit,true);
    }
    if(mode==OrderMode::construct){
        BuildingView b_data{};const auto *b=owned_building(c,building,&b_data);
        if(!b||b->finished)return invalid_target("Choose an owned unfinished construction site.");
        return target({ORDER_CONSTRUCT,{},building},1);
    }
    if(mode==OrderMode::context&&enemy.generation&&c.selection.count&&enemy_depth<building_depth&&enemy_depth<deposit_depth)
        return target({ORDER_ATTACK,{},enemy});
    if(mode==OrderMode::context&&deposit!=UINT32_MAX&&deposit_depth<building_depth)building={};
    if(!forced_move&&c.selection.count&&building.generation){
        BuildingView b_data{};const auto *b=owned_building(c,building,&b_data);
        if((forced_haul||control)&&c.haul_resource<c.content->resource_count&&owned_building(c,c.haul_source)&&(c.haul_source!=building)){
            auto *stock=logistics_inventory(c.match->logistics);uint64_t quantity{};
            if(!inventory_quantity(stock,c.haul_source,c.haul_resource,&quantity)||!quantity)
                return invalid_target("Choose an available resource in the source building.");
            return target({ORDER_HAUL,c.haul_source,building,{c.haul_resource,quantity}},1);
        }
        if(forced_haul)return invalid_target("Choose a different owned delivery building with actual source cargo.");
        if(b&&!b->finished)return target({ORDER_CONSTRUCT,{},building},1);
    }
    if(forced_haul)return invalid_target("Click an owned building as the haul destination.");
    float gx{},gz{};LogisticsAccess access{};
    const bool to_storage=!forced_move&&building.generation&&c.selection.count&&logistics_building_access(c.match->logistics,owner,building,&access);
    if(to_storage){gx=access.x;gz=access.z;}
    if(!c.selection.count||(!to_storage&&!ground(c,x,y,&gx,&gz)))return invalid_target("Select people and choose a map destination.");
    return ground_intent(c,gx,gz,to_storage?building:ecs::EcsEntity{},(to_storage||forced_move)?UINT32_MAX:deposit,true);
}
bool submit_intent(Client &c,const TargetIntent &t,bool append){
    if(!t.valid){status(c,t.error);return false;}
    return submit_order(c,t.command,append,t.limit,t.deposit);
}
}
bool issue_world_order(Client &c,float gx,float gz,ecs::EcsEntity to_storage,uint32_t picked,bool screen_pick,bool append){
    selection_prune(c.selection,selectable,&c);return submit_intent(c,ground_intent(c,gx,gz,to_storage,picked,screen_pick),append);
}
bool issue_move(Client &c,float x,float y,OrderMode mode,bool append){
    selection_prune(c.selection,selectable,&c);double depth=INFINITY;const auto deposit=pick_deposit(c,x,y,&depth);
    return submit_intent(c,screen_intent(c,x,y,mode,(SDL_GetModState()&SDL_KMOD_CTRL)!=0,deposit,depth),append);
}
bool found_suggested(Client &c){
    if(!needs_headquarters(c))return false;
    const auto *start=c.match->players[c.local_player].start;
    pan_to(c,start->x,start->z);
    const auto preflight=placement_preview(c,start->building,start->x,start->z,true);
    if(preflight!=PLACEMENT_OK){status(c,placement_label(preflight));return false;}
    return place(c,c.local_player,start->x,start->z);
}
bool player_build_available(Client &c){
    if(needs_headquarters(c)||!construction_remaining(c.match->construction))return false;
    BuildingView hq_data{};const auto *hq=owned_building(c,local_headquarters(c),&hq_data);
    if(!hq||!world_alive(c.match->world,local_headquarters(c))||!hq->finished)return false;
    for(uint32_t i=0;i<c.match->economy.building_count;++i)if(c.match->economy.buildings[i]->construction_ns)return true;
    return false;
}
bool actual_resource(Client &c,ecs::EcsEntity container,uint32_t resource){
    uint64_t qty{};
    return container.generation&&resource<c.content->resource_count&&
        inventory_quantity(logistics_inventory(c.match->logistics),container,resource,&qty)&&qty;
}
bool equipment_resource(const Client &c,uint32_t resource){
    if(resource>=c.content->resource_count)return false;
    for(uint32_t i=0;i<c.match->economy.actor_count;++i){
        const auto &a=*c.match->economy.actors[i];
        for(uint32_t j=0;j<a.slot_count;++j){
            const auto &slot=a.slots[j];
            for(uint32_t k=0;k<slot.allowed_count;++k)if(slot.allowed[k]==resource)return true;
        }
    }
    return false;
}
bool warehouse_resource(Client &c,uint32_t resource){
    BuildingView source_data{};const auto *source=owned_building(c,c.haul_source,&source_data);
    return source&&world_alive(c.match->world,c.haul_source)&&source->finished&&actual_resource(c,c.haul_source,resource);
}
bool eligible_equipment(Client &c,ecs::EcsEntity e,uint32_t resource,uint32_t *slot){
    if(resource>=c.content->resource_count||!selectable(&c,e)||
       (!actual_resource(c,e,resource)&&!warehouse_resource(c,resource)))return false;
    return inventory_choose_slot(logistics_inventory(c.match->logistics),e,resource,slot);
}
bool actual_tool(Client &c,uint32_t resource){
    for(uint32_t i=0;i<c.selection.count;++i){
        uint32_t slot{};
        if(eligible_equipment(c,c.selection.entries[i],resource,&slot))return true;
    }
    return false;
}
bool any_actual_tool(Client &c){
    for(uint32_t i=0;i<c.match->economy.tool_count;++i)if(actual_tool(c,c.match->economy.tools[i].resource))return true;
    return false;
}
namespace {
enum Fact : uint32_t { F_OWNED=1u<<0,F_MOVE=1u<<1,F_ATTACK=1u<<2,F_GATHER=1u<<3,F_HAUL=1u<<4,F_CONSTRUCT=1u<<5,
    F_TOOL=1u<<6,F_EQUIP=1u<<7,F_RETRY=1u<<8,F_FOCUS=1u<<9,F_FOUND=1u<<10,F_CENTER=1u<<11,F_CARGO=1u<<12,
    F_RECIPES=1u<<13,F_RECIPE_SELECTED=1u<<14,F_TRAINING=1u<<15,F_TRAIN_SELECTED=1u<<16,F_TRAIN_ACTIVE=1u<<17,F_RECIPE_ACTIVE=1u<<18 };
struct ChoiceProvider {uint32_t (*count)(const Client &);bool (*available)(Client &,uint32_t);void (*choose)(Client &,uint32_t);ChoiceDisplay (*display)(const Client &,uint32_t);};
uint32_t building_count(const Client &c){return c.match->economy.building_count;}
uint32_t recipe_count(const Client &c){return c.match->economy.recipe_count;}
uint32_t training_count(const Client &c){return c.match->economy.recruitment_count;}
uint32_t tool_count(const Client &c){return c.match->economy.tool_count;}
bool building_choice(Client &c,uint32_t i){return i<building_count(c)&&c.match->economy.buildings[i]->construction_ns;}
bool recipe_choice(Client &c,uint32_t i){BuildingView data{};const auto *b=owned_building(c,c.selected_building,&data);return b&&b->finished&&i<recipe_count(c)&&c.match->economy.recipes[i].building==b->definition;}
bool training_choice(Client &c,uint32_t i){BuildingView data{};const auto *b=owned_building(c,c.selected_building,&data);return b&&b->finished&&i<training_count(c)&&c.match->economy.recruitments[i].building==b->definition;}
bool tool_choice(Client &c,uint32_t i){return i<tool_count(c)&&actual_tool(c,c.match->economy.tools[i].resource);}
void choose_building(Client &c,uint32_t i){c.build_definition=i;c.selected_building={};c.selected_deposit=UINT32_MAX;selection_clear(c.selection);status(c,"Left-click a green building footprint; right-click to cancel.");}
void choose_recipe(Client &c,uint32_t i){c.recipe_choice=i;c.recruitment_choice=UINT32_MAX;}
void choose_training(Client &c,uint32_t i){c.recruitment_choice=i;}
void choose_tool(Client &c,uint32_t i){c.equipment_choice=c.match->economy.tools[i].resource;}
ChoiceDisplay display_building(const Client &c,uint32_t i){return {prefab_name(*c.content->buildings[i]),ChoiceIcon::building,i};}
ChoiceDisplay display_recipe(const Client &c,uint32_t i){
    const auto &recipe=c.match->economy.recipes[i];
    if(recipe.output_count!=1)return {c.match->economy.source->recipes[i].id,ChoiceIcon::none,0};
    const auto r=recipe.outputs[0].resource;return {prefab_name(*c.content->resources[r]),ChoiceIcon::resource,r};
}
ChoiceDisplay display_training(const Client &c,uint32_t i){const auto a=c.match->economy.recruitments[i].actor;return {prefab_name(*c.content->actors[a]),ChoiceIcon::actor,a};}
ChoiceDisplay display_tool(const Client &c,uint32_t i){const auto r=c.match->economy.tools[i].resource;return {prefab_name(*c.content->resources[r]),ChoiceIcon::resource,r};}
constexpr ChoiceProvider build_choices{building_count,building_choice,choose_building,display_building};
constexpr ChoiceProvider recipe_choices{recipe_count,recipe_choice,choose_recipe,display_recipe};
constexpr ChoiceProvider train_choices{training_count,training_choice,choose_training,display_training};
constexpr ChoiceProvider tool_choices{tool_count,tool_choice,choose_tool,display_tool};
bool invoke_target(Client &c,HudAction a){c.command_mode=a;status(c,action_help(c,a));return true;}
bool invoke_stop(Client &c,HudAction){return submit_order(c,{ORDER_STOP},false);}
bool invoke_build(Client &c,HudAction){cycle_build(c);return true;}
bool invoke_recipe(Client &c,HudAction){c.recruitment_choice=UINT32_MAX;cycle_recipe(c);return true;}
bool invoke_train(Client &c,HudAction){cycle_recruitment(c);return true;}
bool invoke_cargo(Client &c,HudAction){cycle_resource(c);return true;}
bool invoke_found(Client &c,HudAction){return found_suggested(c);}
bool invoke_center(Client &c,HudAction){pan_to(c,c.match->players[c.local_player].start->x,c.match->players[c.local_player].start->z);return true;}
bool invoke_focus(Client &c,HudAction){focus_selection(c);return true;}
bool invoke_tool(Client &c,HudAction){
    const uint32_t count=tool_count(c);if(!count)return false;uint32_t start=count-1;
    for(uint32_t i=0;i<count;++i)if(c.match->economy.tools[i].resource==c.equipment_choice){start=i;break;}
    for(uint32_t i=1;i<=count;++i){const auto r=c.match->economy.tools[(uint64_t(start)+i)%count].resource;if(actual_tool(c,r)){c.equipment_choice=r;return true;}}
    return false;
}
bool invoke_facility(Client &c,HudAction a,ImmediateKind kind,uint32_t choice){
    const auto owner=c.match->players[c.local_player].entity;
    const auto r=match_execute_immediate(c.match,owner,kind,{c.selected_building,{},choice});
    snprintf(c.status,sizeof(c.status),"%s: %s (%u).",action_name(c,a),r.accepted?"accepted":"rejected",r.native_status);return r.accepted;
}
bool invoke_produce(Client &c,HudAction a){return invoke_facility(c,a,IMMEDIATE_RECIPE,c.recipe_choice);}
bool invoke_cancel_recipe(Client &c,HudAction a){return invoke_facility(c,a,IMMEDIATE_CANCEL_RECIPE,0);}
bool invoke_recruit(Client &c,HudAction a){return invoke_facility(c,a,IMMEDIATE_RECRUIT,c.recruitment_choice);}
bool invoke_cancel_train(Client &c,HudAction a){return invoke_facility(c,a,IMMEDIATE_CANCEL_RECRUIT,0);}
bool invoke_equip(Client &c,HudAction a){
    uint32_t equipped=0,last_code=unsigned(INVENTORY_INVALID);const auto owner=c.match->players[c.local_player].entity;
    for(uint32_t i=0;i<c.selection.count;++i){const auto e=c.selection.entries[i];const auto f=actor_command_facts(c,e);uint32_t slot{};
        if(!f.owned||!f.carry||!eligible_equipment(c,e,c.equipment_choice,&slot))continue;
        const auto r=match_execute_immediate(c.match,owner,IMMEDIATE_EQUIP_SLOT,{e,c.haul_source,c.equipment_choice,slot});equipped+=r.accepted;last_code=r.native_status;
    }
    snprintf(c.status,sizeof(c.status),"%s: %u/%u (status %u).",action_name(c,a),equipped,c.selection.count,last_code);return equipped!=0;
}
bool invoke_retry(Client &c,HudAction a){
    uint32_t resumed=0;const auto owner=c.match->players[c.local_player].entity;
    for(uint32_t i=0;i<c.selection.count;++i)if(actor_command_facts(c,c.selection.entries[i]).retry)
        resumed+=match_execute_immediate(c.match,owner,IMMEDIATE_RETRY_LOGISTICS,{c.selection.entries[i]}).accepted;
    snprintf(c.status,sizeof(c.status),"%s: %u/%u. Carried cargo preserved.",action_name(c,a),resumed,c.selection.count);return resumed!=0;
}
bool always(Client &){return true;}
constexpr OrderKind no_order=static_cast<OrderKind>(UINT8_MAX);
enum ActorNeed : uint8_t { N_OWNED=1,N_MOVE=2,N_ATTACK=4,N_CARRY=8 };
const char *move_error(uint32_t s){return s==ACTORS_NO_PATH?"No navigable route":s==ACTORS_OCCUPIED?"Destination occupied":s==ACTORS_LIMIT?"All route slots are busy":nullptr;}
const char *construct_error(uint32_t s){return s==CONSTRUCTION_INSUFFICIENT?"Supply construction materials first":s==CONSTRUCTION_BUSY?"Construction site already assigned":nullptr;}
const char *gather_error(uint32_t s){return s==LOGISTICS_TOOL?"Equip a suitable tool first":nullptr;}
const char *attack_error(uint32_t s){return s==COMBAT_TARGET_LOST?"Target no longer visible":nullptr;}
struct UiActionHandler {HudAction kind;uint32_t need;OrderMode mode;OrderKind order;CursorRole cursor;
    bool (*global)(Client &);bool (*invoke)(Client &,HudAction);const ChoiceProvider *choices;
    uint8_t actor_need{};bool tool{},marker{},hostile{};const char *(*error)(uint32_t){};};
// One native local intent registration owns presentation availability, target
// mode/cursor, invocation and optional choice provider. Authored metadata may
// hide/reorder rows but never grants the actual match command permission.
constexpr UiActionHandler action_handlers[]{
    {HUD_MOVE,F_MOVE,OrderMode::move,ORDER_MOVE,CURSOR_MOVE,nullptr,invoke_target,nullptr,N_MOVE,false,true,false,move_error},
    {HUD_STOP,F_OWNED,OrderMode::context,ORDER_STOP,CURSOR_DEFAULT,nullptr,invoke_stop,nullptr,N_OWNED,false,false,false,nullptr},
    {HUD_BUILD,0,OrderMode::context,no_order,CURSOR_DEFAULT,player_build_available,invoke_build,&build_choices},
    {HUD_RECIPE,F_RECIPES,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_recipe,&recipe_choices},
    {HUD_START_RECIPE,F_RECIPE_SELECTED,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_produce,nullptr},
    {HUD_TRAIN,F_TRAINING,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_train,&train_choices},
    {HUD_START_TRAIN,F_TRAIN_SELECTED,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_recruit,nullptr},
    {HUD_CANCEL_TRAIN,F_TRAIN_ACTIVE,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_cancel_train,nullptr},
    {HUD_TOOL,F_TOOL,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_tool,&tool_choices},
    {HUD_EQUIP,F_EQUIP,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_equip,nullptr},
    {HUD_HAUL,F_HAUL,OrderMode::haul,ORDER_HAUL,CURSOR_HAUL,nullptr,invoke_target,nullptr,N_MOVE|N_CARRY,false,true,false,nullptr},
    {HUD_RETRY,F_RETRY,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_retry,nullptr},
    {HUD_FOUND,F_FOUND,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_found,nullptr},
    {HUD_CARGO,F_CARGO,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_cargo,nullptr},
    {HUD_CENTER,F_CENTER,OrderMode::context,no_order,CURSOR_DEFAULT,always,invoke_center,nullptr},
    {HUD_ATTACK,F_ATTACK,OrderMode::attack,ORDER_ATTACK,CURSOR_ATTACK,nullptr,invoke_target,nullptr,N_ATTACK,false,true,true,attack_error},
    {HUD_GATHER,F_GATHER,OrderMode::gather,ORDER_GATHER,CURSOR_GATHER,nullptr,invoke_target,nullptr,N_MOVE|N_CARRY,true,true,false,gather_error},
    {HUD_CONSTRUCT,F_CONSTRUCT,OrderMode::construct,ORDER_CONSTRUCT,CURSOR_CONSTRUCT,nullptr,invoke_target,nullptr,N_MOVE,false,true,false,construct_error},
    {HUD_FOCUS,F_FOCUS,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_focus,nullptr},
    {HUD_CANCEL_RECIPE,F_RECIPE_ACTIVE,OrderMode::context,no_order,CURSOR_DEFAULT,nullptr,invoke_cancel_recipe,nullptr}};
constexpr bool actions_valid(){
    if(sizeof(action_handlers)/sizeof(*action_handlers)!=HUD_ACTION_COUNT)return false;
    for(uint32_t i=0;i<HUD_ACTION_COUNT;++i){const auto &a=action_handlers[i];if(a.kind!=HudAction(i)||!a.invoke||(!a.need&&!a.global))return false;
        if(a.mode!=OrderMode::context&&(a.order==no_order||a.cursor==CURSOR_DEFAULT||a.invoke!=invoke_target))return false;
        if((a.order!=no_order)!=bool(a.actor_need))return false;}
    return true;
}
static_assert(actions_valid());
const UiActionHandler *action_handler(HudAction a){return a<HUD_ACTION_COUNT?action_handlers+uint32_t(a):nullptr;}
const UiActionHandler *order_action(OrderKind kind){
    if(kind==ORDER_STORAGE_MOVE)kind=ORDER_MOVE;
    if(kind==no_order)return nullptr;
    for(const auto &a:action_handlers)if(a.order==kind)return &a;
    return nullptr;
}
bool eligible_native_order(Client &c,ecs::EcsEntity actor,OrderKind kind,uint32_t tool){
    const auto *h=order_action(kind);if(!h||!h->actor_need)return false;
    const auto f=actor_command_facts(c,actor);if(!f.owned)return false;
    uint8_t facts=N_OWNED;if(f.move)facts|=N_MOVE;if(f.attack)facts|=N_ATTACK;if(f.carry)facts|=N_CARRY;
    const auto *stock=logistics_inventory(c.match->logistics);
    // For staged physical work the output resource is part of the authority
    // check in target_eligible. The coarse tool filter must not reject a real
    // two-hand tool (or a currently loaded output grip) before that check.
    return (facts&h->actor_need)==h->actor_need&&(!h->tool||tool==inventory_no_tool||
        (world_physical_inventory(c.match->world,actor)?inventory_has_equipped(stock,actor,tool):inventory_tool_usable(stock,actor,tool,true)));
}
bool order_uses_tool(OrderKind kind){const auto *h=order_action(kind);return h&&h->tool;}
const char *order_name(const Client &c,OrderKind kind){const auto *h=order_action(kind);return h&&c.config->actions[h->kind].present?action_name(c,h->kind):order_key(kind);}
const char *order_error(OrderKind kind,uint32_t status){const auto *h=order_action(kind);return h&&h->error?h->error(status):nullptr;}
bool order_marker(OrderKind kind){const auto *h=order_action(kind);return h&&h->marker;}
bool order_hostile(OrderKind kind){const auto *h=order_action(kind);return h&&h->hostile;}

const ChoiceProvider *choice_provider(HudAction a){const auto *h=action_handler(a);return h?h->choices:nullptr;}
}
OrderMode action_target_mode(HudAction a){const auto *h=action_handler(a);return h?h->mode:OrderMode::context;}
bool action_has_choices(HudAction a){return choice_provider(a)!=nullptr;}
CursorRole preview_order_cursor(Client &c,float x,float y,uint32_t deposit,double depth,bool control){
    if(!c.selection.count)return deposit==UINT32_MAX?CURSOR_DEFAULT:CURSOR_INSPECT;
    const auto intent=screen_intent(c,x,y,action_target_mode(c.command_mode),control,deposit,depth);
    uint32_t tool{};if(!intent.valid||!command_tool(c,intent.command,intent.deposit,&tool))return CURSOR_INVALID;
    bool eligible=false;for(uint32_t i=0;i<c.selection.count&&!eligible;++i)eligible=target_eligible(c,c.selection.entries[i],intent.command,tool);
    if(!eligible)return CURSOR_INVALID;
    const auto *h=order_action(intent.command.kind);if(!h)return CURSOR_INVALID;
    if(h->cursor==CURSOR_GATHER&&tool<c.content->resource_count){const auto &art=c.config->cursor_art;
        for(uint32_t i=0;i<art.tool_count;++i)if(!strcmp(art.tools[i].key,c.content->resources[tool]->id))return CursorRole(art.tools[i].tile);}
    return h->cursor;
}
CommandCapabilities command_capabilities(Client &c){
    CommandCapabilities result{};
    auto add=[&](uint32_t facts){for(uint32_t i=0;i<c.config->action_count;++i){const auto &h=*action_handler(c.config->action_order[i]);
        if(h.need&&(facts&h.need)==h.need){result.mask|=hud_action_bit(h.kind);++result.eligible[h.kind];}}};
    if(needs_headquarters(c)){add(F_FOUND|F_CENTER);return result;}
    if(c.selection.count){
        BuildingView haul_source_data{};const auto *haul_source=owned_building(c,c.haul_source,&haul_source_data);
        const bool haul=haul_source&&world_alive(c.match->world,c.haul_source)&&actual_resource(c,c.haul_source,c.haul_resource);
        const bool tool=any_actual_tool(c);bool first_gather=true;
        for(uint32_t i=0;i<c.selection.count;++i){const auto f=actor_command_facts(c,c.selection.entries[i]);if(!f.owned)continue;
            uint32_t facts=F_OWNED|F_FOCUS;
            if(f.move){facts|=F_MOVE;if(c.pending_count)facts|=F_CONSTRUCT;}
            if(f.attack)facts|=F_ATTACK;
            if(f.gather){facts|=F_GATHER;if(first_gather){result.gather_tool=f.gather_tool;first_gather=false;}
                else if(result.gather_tool!=f.gather_tool)result.gather_tool=inventory_no_tool;}
            if(f.move&&f.carry&&haul)facts|=F_HAUL;
            if(f.carry&&tool)facts|=F_TOOL;
            uint32_t slot{};if(f.carry&&eligible_equipment(c,c.selection.entries[i],c.equipment_choice,&slot))facts|=F_EQUIP;
            if(f.retry){facts|=F_RETRY;}add(facts);
        }
    }else if(BuildingView b_data{};world_building_view(c.match->world,c.selected_building,&b_data)&&owned_building(c,c.selected_building)&&world_alive(c.match->world,c.selected_building)){
        const auto *b=&b_data;uint32_t facts=F_FOCUS;InventoryTotals totals{};
        if(inventory_totals(logistics_inventory(c.match->logistics),c.selected_building,&totals)&&totals.stacks)facts|=F_CARGO;
        if(b->finished){
            for(uint32_t i=0;i<c.match->economy.recipe_count;++i)if(c.match->economy.recipes[i].building==b->definition){facts|=F_RECIPES;break;}
            RecipeTask recipe_task{};
            if(logistics_recipe_task(c.match->logistics,c.selected_building,&recipe_task)&&recipe_task.phase!=RECIPE_COMPLETE){
                facts|=F_RECIPE_ACTIVE;result.recipe_busy=recipe_task.phase==RECIPE_RUNNING;
            }
            if(recipe_choice(c,c.recipe_choice)){
                facts|=F_RECIPE_SELECTED;
                result.recipe_status=match_recipe_start_status(*c.match,b->owner,c.selected_building,c.recipe_choice);
                if(result.recipe_status!=LOGISTICS_OK)result.blocked|=hud_action_bit(HUD_START_RECIPE);
            }
            for(uint32_t i=0;i<c.match->economy.recruitment_count;++i)if(c.match->economy.recruitments[i].building==b->definition){facts|=F_TRAINING;break;}
            if(training_choice(c,c.recruitment_choice))facts|=F_TRAIN_SELECTED;
            RecruitmentTask task{};if(recruitment_task(c.match->recruitment,c.selected_building,&task)&&task.phase!=RECRUITMENT_COMPLETE)facts|=F_TRAIN_ACTIVE;
            if(any_actual_tool(c))facts|=F_TOOL;
        }add(facts);
    }else if(local(c,c.selected_building)||c.selected_deposit<c.match->economy.deposit_count)add(F_FOCUS);
    return result;
}
bool action_enabled(Client &c,HudAction act){
    const auto *h=action_handler(act);if(!h||!c.config->actions[act].present)return false;
    if(h->global)return h->global(c);
    const auto caps=command_capabilities(c);return (caps.mask&~caps.blocked&hud_action_bit(act))!=0;
}
HudLayout command_layout(Client &c,const CommandCapabilities &caps){
    auto layout=hud_layout(float(c.w),float(c.h),*c.config);
    layout.map=hud_map_fit(layout.map,c.content->map_width,c.content->map_depth);
    hud_commands(&layout,*c.config,caps.mask,action_enabled(c,HUD_BUILD));return layout;
}
HudLayout command_layout(Client &c){return command_layout(c,command_capabilities(c));}
const char *action_name(const Client &c,HudAction a){return a<HUD_ACTION_COUNT?c.config->actions[a].label:"";}
const char *action_help(const Client &c,HudAction a){return a<HUD_ACTION_COUNT?c.config->actions[a].help:"";}
const char *recipe_status_text(LogisticsStatus status,bool busy){
    if(busy)return "Production in progress";
    switch(status){
    case LOGISTICS_OK:return "Recipe ready";
    case LOGISTICS_INSUFFICIENT:return "Missing materials";
    case LOGISTICS_CAPACITY:return "Storage full";
    case LOGISTICS_LIMIT:return "Item or entity limit reached";
    case LOGISTICS_BLOCKED:return "Workshop unavailable";
    case LOGISTICS_STALE:return "Workshop or recipe changed";
    default:return "Production unavailable";
    }
}
const char *action_key(const Client &c,HudAction a){return a<HUD_ACTION_COUNT?c.config->actions[a].hint:"";}
// Direct authored choice menu. The same index lookup drives click and rendering;
// no copied recipe/building data or arbitrary key dispatch.
uint32_t choice_count(const Client &c,HudAction mode){const auto *p=choice_provider(mode);return p?p->count(c):0;}
bool choice_available(Client &c,HudAction mode,uint32_t i){const auto *p=choice_provider(mode);return p&&p->available(c,i);}
ChoiceDisplay choice_display(const Client &c,HudAction mode,uint32_t i){const auto *p=choice_provider(mode);return p&&i<p->count(c)?p->display(c,i):ChoiceDisplay{};}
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
    const auto *provider=choice_provider(c.choice_mode);if(!provider)return false;
    provider->choose(c,i);
    c.choice_mode=HUD_ACTION_COUNT;c.choice_offset=0;return true;
}
HudInputSnapshot prepare_hud_input(Client &c,const HudLayout &layout){
    HudInputSnapshot s{};s.layout=layout;s.valid=true;s.mode=c.choice_mode;
    if(s.mode==HUD_ACTION_COUNT)return s;
    s.popup=choice_panel(c,layout);s.choice_total=choice_total(c);
    const uint32_t max=s.choice_total>choice_rows?s.choice_total-choice_rows:0;
    c.choice_offset=c.choice_offset<max?c.choice_offset:max;
    uint32_t skip=c.choice_offset;
    const uint32_t total=choice_count(c,s.mode);
    for(uint32_t i=0;i<total&&s.choice_count<choice_rows;++i){
        if(!choice_available(c,s.mode,i))continue;
        if(skip){--skip;continue;}
        const uint32_t row=s.choice_count++;
        s.choices[row]={choice_cell(s.popup,row),i};
    }
    return s;
}
bool choice_click(Client &c,float x,float y){
    const auto &s=c.hud_input;
    if(!s.valid||!hud_contains(s.popup,x,y))return false;
    const uint32_t id=hud_presented_choice(s,c.choice_mode,x,y);
    // Consume a visible (possibly now closed) popup without falling through
    // to the world. Revalidate exact ID/capability rather than re-indexing.
    if(id!=UINT32_MAX&&(!action_enabled(c,c.choice_mode)||!choose_entry(c,id)))
        status(c,"Displayed choice is no longer available.");
    return true;
}
bool open_choices(Client &c,HudAction action){
    if(!action_has_choices(action)||!action_enabled(c,action))return false;
    c.command_mode=HUD_ACTION_COUNT;
    if(c.choice_mode==action){c.choice_mode=HUD_ACTION_COUNT;return true;}
    c.choice_mode=action;c.choice_offset=0;return true;
}
bool invoke_action(Client &c,HudAction action){
    const auto *h=action_handler(action);
    if(!h||!action_enabled(c,action)){
        if(action==HUD_START_RECIPE){const auto caps=command_capabilities(c);status(c,recipe_status_text(caps.recipe_status,caps.recipe_busy));}
        else status(c,action_help(c,action));
        return false;
    }
    c.command_mode=HUD_ACTION_COUNT;c.choice_mode=HUD_ACTION_COUNT;return h->invoke(c,action);
}
HudAction key_action(const Client &c,SDL_Scancode key){
    if(key==SDL_SCANCODE_UNKNOWN)return HUD_ACTION_COUNT;
    for(uint32_t i=0;i<HUD_ACTION_COUNT;++i)if(c.config->actions[i].keyboard&&c.action_keys[i]==key)return HudAction(i);
    return HUD_ACTION_COUNT;
}
} // namespace veingine::examples::veinbash::client
