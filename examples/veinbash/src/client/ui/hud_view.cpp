#include "simulation/actors/mobility.hpp"
#include "client/ui/ui_draw.hpp"
#include "client/ui/console_overlay.hpp"
#include "client/ui/inventory_popup.hpp"
#include "client/ui/hud_equipped.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/commands.hpp"
#include "client/input/input.hpp"
#include "client/input/select_input.hpp"
#include "simulation/economy/logistics.hpp"
#include "simulation/economy/construction.hpp"
#include "simulation/combat.hpp"
#include "simulation/orders.hpp"
#include "simulation/economy/recruitment.hpp"
#include "veingine/ui/draw.hpp"

namespace veingine::examples::veinbash::client {
bool hud(Client &c){
    ui::UiInput console_input{};
    if(!update_minimap_marks(c)||!console_overlay_prepare_draw(c,&console_input)||ui::ui_begin(c.hud,{0,0,float(c.w),float(c.h)},console_input)!=ui::UI_OK)return false;
    world_overlay(c);
    const auto &p=c.config->colors;
    const bool adaptive=c.config->hud_presentation.present;
    const auto accent=color(p.ui_accent),ink=color(p.ui_text),
        muted=color(p.ui_muted),enemy=color(p.ui_warning);
    auto *stock=logistics_inventory(c.match->logistics);
    const auto capabilities=command_capabilities(c);
    const auto layout=command_layout(c,capabilities);
    auto input=prepare_hud_input(c,layout);
    const auto &art=c.config->hud_art;
    const auto *atlas=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.hud_atlas,c.assets.hud_texture_type));
    const auto *map_texture=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.minimap,c.assets.texture_type));
    if(!atlas||!map_texture)return false;
    const ui::UiTexture tex=atlas->id;const ui::UiColor white{1,1,1,1};
    char line[320]{},hover[320]{};
    auto icon=[&](uint32_t tile,ui::UiRect rect,ui::UiColor tint=ui::UiColor{1,1,1,1}){
        hud_sprite(c.hud,tex,art,tile,rect,tint);
    };
    auto resource_icon=[&](uint32_t r){return hud_icon(art.resource_icons,art.resource_count,c.content->resources[r]->id,art.fallback);};
    auto actor_icon=[&](uint32_t a){return hud_icon(art.actor_icons,art.actor_count,c.content->actors[a]->id,art.fallback);};
    auto building_icon=[&](uint32_t b){return hud_icon(art.building_icons,art.building_count,c.content->buildings[b]->id,art.fallback);};
    auto clipped_text=[&](ui::UiRect r,const char *s,ui::UiColor tint,float scale){
        hud_label(c.hud,c.font.font,r,s,tint,scale);
    };
    auto bar=[&](ui::UiRect r,float fraction,ui::UiColor fill){
        if(r.width<=2||r.height<=2)return;
        ui::ui_fill(c.hud,r,{.04f,.04f,.04f,1});
        ui::ui_fill(c.hud,{r.x+1,r.y+1,fmaxf(0,(r.width-2)*clamp(fraction,0,1)),r.height-2},fill);
        ui::ui_border(c.hud,r,1,accent);
    };
    enum class ItemRole {stock,required,output};
    auto item=[&](uint32_t r,ui::UiRect box,uint64_t count,uint64_t required,ItemRole role){
        const bool cost=role==ItemRole::required,output=role==ItemRole::output;
        icon(resource_icon(r),box);
        if(cost)snprintf(line,sizeof(line),"%llu/%llu",(unsigned long long)count,(unsigned long long)required);
        else snprintf(line,sizeof(line),output?"+%llu":"%llu",(unsigned long long)count);
        ui::ui_fill(c.hud,{box.x+1,box.y+box.height-13,box.width-2,12},{.02f,.02f,.02f,.9f});
        clipped_text({box.x+2,box.y+box.height-15,box.width-3,15},line,cost&&count<required?enemy:output?color(p.ui_valid):ink,.54f);
        if(hud_contains(box,c.mx,c.my)){
            const char *name=prefab_name(*c.content->resources[r]);
            if(cost)snprintf(hover,sizeof(hover),"%s | %llu available / %llu required",name,(unsigned long long)count,(unsigned long long)required);
            else snprintf(hover,sizeof(hover),"%s | %s%llu units | %.1f kg",name,output?"Output: ":"",
                          (unsigned long long)count,double(count)*prefab_unit_mass(*c.content->resources[r]));
        }
    };
    // Top bar: actual HQ stock, no fictional money or unsupported upkeep stat.
    hud_frame(c.hud,tex,art,layout.top);
    auto title=layout.top_title;
    if(layout.global_build.width>0)title.width=fmaxf(0,layout.global_build.x-title.x-4);
    clipped_text(title,c.config->scenario_title,accent,.91f);
    if(layout.global_build.width>0){
        const auto box=layout.global_build;icon(c.config->actions[HUD_BUILD].tile,box);
        if(hud_contains(box,c.mx,c.my)||c.choice_mode==HUD_BUILD||c.build_definition!=UINT32_MAX)ui::ui_border(c.hud,box,2,accent);
        const auto *key=action_key(c,HUD_BUILD);
        ui::ui_fill(c.hud,{box.x+2,box.y+2,15,12},{.015f,.015f,.015f,.83f});
        clipped_text({box.x+4,box.y+1,13,14},key,accent,.50f);
    }
    const auto headquarters=local_headquarters(c);
    const auto page=hud_resource_page(layout,c.assets.top_resource_count,c.resource_offset);
    c.resource_offset=page.offset;
    InventoryTotals headquarters_totals{};const bool has_stock=read_stock(c,headquarters,&headquarters_totals);
    for(uint32_t slot=0;slot<page.count;++slot){
        const uint32_t r=c.assets.top_resources[page.offset+slot];const float px=page.cells.x+page.stride*slot;
        if(adaptive){
            const ui::UiRect card{px+1,page.cells.y,page.stride-3,page.cells.height};
            tile(c,card,color(p.ui_panel),hud_contains(card,c.mx,c.my)?accent:color(p.ui_panel));
        }
        const float size=fminf(page.cells.height,page.stride*.48f);
        const ui::UiRect box{px,page.cells.y+(page.cells.height-size)*.5f,size,size};icon(resource_icon(r),box);
        uint32_t row=0,hi=has_stock?headquarters_totals.stacks:0;
        while(row<hi){const uint32_t mid=row+(hi-row)/2;if(c.hud_stock_rows[mid].resource<r)row=mid+1;else hi=mid;}
        const uint64_t qty=has_stock&&row<headquarters_totals.stacks&&c.hud_stock_rows[row].resource==r?c.hud_stock_rows[row].quantity:0;
        if(has_stock)snprintf(line,sizeof(line),"%llu",(unsigned long long)qty);else snprintf(line,sizeof(line),"-");
        clipped_text({px+size+4,page.cells.y,fmaxf(0,page.stride-size-6),page.cells.height},line,ink,.72f);
        if(hud_contains({px,page.cells.y,page.stride,page.cells.height},c.mx,c.my))hud_headquarters_stock_text(hover,sizeof(hover),prefab_name(*c.content->resources[r]),line);
    }
    if(page.previous.width>0){
        clipped_text(page.previous,"<",page.offset?accent:muted,.85f);
        clipped_text(page.next,">",page.offset+page.count<page.total?accent:muted,.85f);
        if(hud_contains(page.previous,c.mx,c.my)||hud_contains(page.next,c.mx,c.my))
            snprintf(hover,sizeof(hover),"Resources %u-%u / %u | Click arrows or scroll",page.offset+1,page.offset+page.count,page.total);
    }
    uint32_t people=0;
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &){if((a.owner == c.match->players[c.local_player].entity)&&world_alive(c.match->world,e))++people;});
    const auto pop=layout.top_population;const float pop_icon=fminf(pop.width,pop.height);
    icon(art.population,{pop.x,pop.y,pop_icon,pop_icon});
    snprintf(line,sizeof(line),"%u",people);
    clipped_text({pop.x+pop_icon+4,pop.y,pop.width-pop_icon-4,pop.height},line,ink,.74f);
    // Three textured sections leave the game field open, with Warcraft-like
    // minimap, portrait/info, and a compact action bar / icon grid.
    // One coherent stone/metal console with relief dividers, not four
    // individual repeated window boxes. Match the reference RTS layout.
    hud_lower_frame(c.hud,tex,art,layout,float(c.w));
    const auto map=layout.map;
    ui::ui_image(c.hud,map,{0,0,1,1},map_texture->id,white);
    ui::ui_image(c.hud,map,{0,0,1,1},c.fog_texture.id,{0,0,0,1});
    ui::ui_image(c.hud,map,{0,0,1,1},c.minimap_marks.id,white);
    minimap_viewport(c,map,accent);
    ui::ui_border(c.hud,map,2,accent);
    ActorView chosen_data{};const auto *chosen=c.selection.count?actor(c,c.selection.entries[0],&chosen_data):nullptr;
    BuildingView building_data{};const auto *building=owned_building(c,c.selected_building,&building_data);
    const auto *source=c.selected_deposit<c.match->economy.deposit_count?c.match->economy.deposits+c.selected_deposit:nullptr;
    uint32_t portrait=art.fallback;float hp=0,max_hp=0;
    const char *heading="SETTLEMENT";
    if(needs_headquarters(c)){const uint32_t d=c.match->players[c.local_player].start->building;portrait=building_icon(d);heading="FOUND YOUR SETTLEMENT";}
    else if(c.build_definition<c.content->building_count){portrait=building_icon(c.build_definition);heading=prefab_name(*c.content->buildings[c.build_definition]);}
    else if(chosen){portrait=actor_icon(chosen->definition);heading=prefab_name(*c.content->actors[chosen->definition]);hp=world_health(c.match->world,c.selection.entries[0]);max_hp=prefab_hp(*c.content->actors[chosen->definition]);}
    else if(source){portrait=resource_icon(source->resource);heading=prefab_name(*c.content->resources[source->resource]);}
    else if(building){portrait=building_icon(building->definition);heading=prefab_name(*c.content->buildings[building->definition]);hp=world_health(c.match->world,c.selected_building);max_hp=prefab_hp(*c.content->buildings[building->definition]);}
    icon(portrait,layout.portrait);
    if(const auto live=client_portrait_texture(&c.portrait,portrait_subject(c));live&&layout.portrait.width>8&&layout.portrait.height>8){
        const auto box=layout.portrait;
        ui::ui_image(c.hud,{box.x+4,box.y+4,box.width-8,box.height-8},{0,1,1,-1},live,white);
    }
    if(adaptive&&max_hp>0){
        if(!hud_health(c.hud,c.font.font,layout.portrait_health,hp,max_hp,color(p.ui_panel),color(p.ui_valid),ink))return false;
    }else if(max_hp>0&&layout.portrait.width>6&&layout.portrait.height>19){
        const ui::UiRect health{layout.portrait.x+3,layout.portrait.y+layout.portrait.height-19,layout.portrait.width-6,15};
        bar(health,hp/max_hp,color(p.ui_valid));
        snprintf(line,sizeof(line),"%.0f / %.0f",hp,max_hp);
        clipped_text({health.x+3,health.y-1,health.width-6,17},line,ink,.59f);
    }
    const auto d=layout.details;
    if(c.selection.count<=1)clipped_text({d.x,d.y,d.width,24},heading,accent,.94f);
    auto detail=[&](float offset,const char *s,ui::UiColor tint=ui::UiColor{.86f,.86f,.82f,1},float scale=.72f){
        if(offset<d.height)clipped_text({d.x,d.y+offset,d.width,fminf(22,d.height-offset)},s,tint,scale);
    };
    const ResourceAmount *costs=nullptr,*outputs=nullptr;uint32_t cost_count=0,output_count=0;ecs::EcsEntity cost_stock{};
    if(needs_headquarters(c)){
        detail(29,"Choose a green site.",color(p.ui_valid),.76f);
        snprintf(line,sizeof(line),"%s [%s]",c.snap_enabled?"Grid":"Free",c.config->snap_toggle_input);
        detail(55,line,muted);
    }else if(c.build_definition<c.match->economy.building_count){
        const auto &def=*c.match->economy.buildings[c.build_definition];
        snprintf(line,sizeof(line),"Place a green site | %.1fs worker labor",double(def.construction_ns)*1e-9);detail(26,line,ink);
        snprintf(line,sizeof(line),"[%s] %s mode | right-click cancel",c.config->snap_toggle_input,c.snap_enabled?"Grid":"Free");
        detail(46,line,muted,.66f);costs=def.construction_inputs;cost_count=def.construction_input_count;cost_stock=headquarters;
        input.material_key={HudMaterialKind::build,c.build_definition,cost_stock};
    }else if(chosen&&c.selection.count>1){
        snprintf(line,sizeof(line),"%u units selected",c.selection.count);
        clipped_text({d.x,d.y,d.width,25},line,accent,.91f);
        const uint32_t offset=roster_offset(c,layout),cap=hud_roster_capacity(layout);
        for(uint32_t i=0;i<cap&&i+offset<c.selection.count;++i){
            const auto e=c.selection.entries[i+offset];ActorView a_data{};const auto *a=actor(c,e,&a_data);if(!a)continue;
            const auto box=hud_roster_cell(layout,i);icon(actor_icon(a->definition),box);
            const float max_hp=prefab_hp(*c.content->actors[a->definition]);
            if(max_hp>0)bar({box.x+2,box.y+box.height-6,box.width-4,5},world_health(c.match->world,e)/max_hp,color(p.ui_valid));
            if(i+offset==0)ui::ui_border(c.hud,box,2,accent);
            if(hud_contains(box,c.mx,c.my)){
                if(max_hp>0)snprintf(hover,sizeof(hover),"%s | HP %.0f | Click: focus, Shift: remove",prefab_name(*c.content->actors[a->definition]),world_health(c.match->world,e));
                else snprintf(hover,sizeof(hover),"%s | Click: focus, Shift: remove",prefab_name(*c.content->actors[a->definition]));
            }
        }
    }else if(chosen){
        const auto worker=c.selection.entries[0];
        LogisticsTask task{};
        const bool has_inventory=inventory_has_container(stock,worker)&&(world_inventory_capacity(c.match->world,worker)||world_physical_inventory(c.match->world,worker));
        if(adaptive)snprintf(line,sizeof(line),"Speed %.1f m/s",double(world_effective_speed(c.match->world,worker)));
        else hud_actor_motion_text(line,sizeof(line),world_effective_speed(c.match->world,worker));
        detail(25,line,ink);
        const auto *move=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,worker,c.match->world.movement));
        const char *phase=move&&move->route.generation?(mobility_immobile(c.match->world,worker)?"Unable to move":move->state==MOVE_BLOCKED?"Waiting for path":"Moving"):"Idle";
        const char *subject=nullptr;float progress=-1;
        if(logistics_task(c.match->logistics,worker,&task)){
            switch(task.phase){
            case LOGISTICS_TO_SOURCE:phase="To warehouse";break;case LOGISTICS_LOADING:phase="Loading";break;
            case LOGISTICS_TO_DEPOSIT:phase="To resource";break;case LOGISTICS_EXTRACTING:phase="Gathering";break;
            case LOGISTICS_PICKING_GROUND:phase="Picking up";break;case LOGISTICS_PICKUP_RECOVERING:phase="Recovering";break;
            case LOGISTICS_TO_STORAGE:phase="Carrying";break;case LOGISTICS_DELIVERING:phase="Unloading";break;
            case LOGISTICS_COMPLETE:phase="Order complete";break;case LOGISTICS_PAUSED:phase="Paused: retry";break;
            }
            if(task.queued_access)phase="Waiting for access";
            else if(task.release_pending)phase="Clearing access";
            if(task.resource<c.content->resource_count&&task.phase!=LOGISTICS_COMPLETE)subject=prefab_name(*c.content->resources[task.resource]);
            if(task.phase==LOGISTICS_EXTRACTING&&task.deposit_index<c.match->economy.deposit_count)
                progress=float(double(task.elapsed_ns)/c.match->economy.deposits[task.deposit_index].work_ns);
            else if(LogisticsGroundAction ground{};logistics_ground_action(c.match->logistics,worker,&ground)&&ground.duration)
                progress=float(double(ground.elapsed)/ground.duration);
            else if((task.phase==LOGISTICS_LOADING||task.phase==LOGISTICS_DELIVERING)&&c.match->economy.handling_ns)
                progress=float(double(task.elapsed_ns)/c.match->economy.handling_ns);
        }
        ecs::EcsEntity assigned_site{};ConstructionTask construction{};
        if(construction_worker_site(c.match->construction,worker,&assigned_site)&&
           construction_task(c.match->construction,assigned_site,&construction)){
            BuildingView b_data{};const auto *b=owned_building(c,assigned_site,&b_data);
            if(b){
                phase=construction.phase==CONSTRUCTION_WORKING?"Building":construction.phase==CONSTRUCTION_TO_SITE?"To building":"Construction paused";
                subject=prefab_name(*c.content->buildings[b->definition]);
                if(construction.phase==CONSTRUCTION_WORKING)
                    progress=float(double(construction.elapsed_ns)/c.match->economy.buildings[b->definition]->construction_ns);
            }
        }
        CombatTask attack{};
        if(combat_task(c.match->combat,worker,&attack)){
            ActorView victim_data{};const auto *victim=actor(c,attack.target,&victim_data);
            if(victim)subject=prefab_name(*c.content->actors[victim->definition]);
            phase=attack.phase==COMBAT_STRIKING?"Attacking":attack.phase==COMBAT_PURSUING?"Pursuing":attack.phase==COMBAT_COMPLETE?"Attack complete":attack.phase==COMBAT_WAITING?"Waiting for attack access":"Attack paused";
            const auto *weapon=world_attack(c.match->world,worker);
            if(attack.phase==COMBAT_STRIKING&&weapon&&weapon->period_ns)
                progress=float(double(attack.elapsed_ns)/weapon->period_ns);
        }
        OrderView orders{};
        if(orders_view(c.match->orders,worker,&orders)&&!orders.active){
            if(orders.last==ORDER_WAITING){phase="Queued: waiting";subject=nullptr;}
            else if(orders.last==ORDER_REJECTED){phase="Order unavailable";subject=nullptr;}
            else if(orders.last==ORDER_INTERRUPTED){phase="Order interrupted";subject=nullptr;}
        }
        hud_actor_phase_text(line,sizeof(line),phase,subject);
        detail(49,line,progress>=0?color(p.ui_valid):muted);
        if(progress>=0)bar({d.x,d.y+76,fminf(180,d.width),9},progress,color(p.ui_valid));
        else if(task.kind==LOGISTICS_HAUL&&task.requested){
            snprintf(line,sizeof(line),"%llu / %llu delivered",(unsigned long long)task.delivered,(unsigned long long)task.requested);detail(68,line,accent,.63f);
        }else if(has_inventory&&c.delivery_target.generation){
            const auto destination=owned_building(c,c.delivery_target)?c.delivery_target:local_headquarters(c);
            BuildingView store_data{};const auto *store=owned_building(c,destination,&store_data);
            if(store){snprintf(line,sizeof(line),"Deliver to: %s",prefab_name(*c.content->buildings[store->definition]));detail(68,line,accent,.64f);}
        }
        // Base component values, not fictitious final damage through armor.
        if(adaptive&&d.height>=127)if(const auto *attack=world_attack(c.match->world,worker)){
            snprintf(line,sizeof(line),"Base damage %.3g",double(attack->damage));
            clipped_text({d.x,d.y+91,d.width,18},line,ink,.68f);
            snprintf(line,sizeof(line),"Reach %.3g m",double(attack->reach));
            clipped_text({d.x,d.y+109,d.width,18},line,ink,.68f);
        }
    }else if(source){
        uint64_t remaining{};
        inventory_deposit_remaining(stock,logistics_deposit_entity(c.match->logistics,c.selected_deposit),&remaining);
        snprintf(line,sizeof(line),"%llu remaining | %.1f kg",(unsigned long long)remaining,double(remaining)*prefab_unit_mass(*c.content->resources[source->resource]));
        detail(28,line,ink);
        const char *tool=source->required_tool<c.content->resource_count?prefab_name(*c.content->resources[source->required_tool]):"Hands";
        snprintf(line,sizeof(line),"Tool: %s | %.2fs / unit",tool,double(source->work_ns)*1e-9);detail(52,line,muted);
    }else if(building){
        const auto &def=*c.match->economy.buildings[building->definition];
        float progress=0;bool show_progress=false;
        if(!building->finished){
            ConstructionTask t{};construction_task(c.match->construction,c.selected_building,&t);
            progress=def.construction_ns?float(double(t.elapsed_ns)/def.construction_ns):0;show_progress=true;
            const char *phase=t.phase==CONSTRUCTION_WORKING?"working":t.phase==CONSTRUCTION_TO_SITE?"worker travelling":"waiting for labor/materials";
            snprintf(line,sizeof(line),"Construction %.0f%% | %s",progress*100,phase);
            costs=def.construction_inputs;cost_count=def.construction_input_count;
            input.material_key={HudMaterialKind::site,building->definition,c.selected_building};
        }else if(c.recruitment_choice<c.match->economy.recruitment_count&&c.match->economy.recruitments[c.recruitment_choice].building==building->definition){
            const auto &r=c.match->economy.recruitments[c.recruitment_choice];RecruitmentTask t{};
            const bool ordered=recruitment_task(c.match->recruitment,c.selected_building,&t)&&t.recruitment==c.recruitment_choice;
            progress=ordered?float(double(t.elapsed_ns)/r.duration_ns):0;show_progress=ordered;
            snprintf(line,sizeof(line),"Train %s | %.1fs | %s",prefab_name(*c.content->actors[r.actor]),double(r.duration_ns)*1e-9,
                !ordered?"ready":t.phase==RECRUITMENT_TRAINING?"training":t.phase==RECRUITMENT_WAITING?"waiting":"complete");
            costs=r.inputs;cost_count=r.input_count;
            input.material_key={HudMaterialKind::recruitment,c.recruitment_choice,c.selected_building};
        }else if(c.recipe_choice<c.match->economy.recipe_count&&c.match->economy.recipes[c.recipe_choice].building==building->definition){
            const auto &r=c.match->economy.recipes[c.recipe_choice];RecipeTask t{};
            const bool ordered=logistics_recipe_task(c.match->logistics,c.selected_building,&t)&&t.recipe==c.recipe_choice;
            progress=ordered?float(double(t.elapsed_ns)/r.duration_ns):0;show_progress=ordered;
            const char *recipe_name=r.output_count==1?prefab_name(*c.content->resources[r.outputs[0].resource]):c.match->economy.source->recipes[c.recipe_choice].id;
            snprintf(line,sizeof(line),"%s | %.1fs | %s",recipe_name,double(r.duration_ns)*1e-9,
                !ordered?recipe_status_text(capabilities.recipe_status,capabilities.recipe_busy):t.phase==RECIPE_RUNNING?"processing":t.phase==RECIPE_PAUSED?recipe_status_text(t.status):"complete");
            costs=r.inputs;cost_count=r.input_count;outputs=r.outputs;output_count=r.output_count;
            input.material_key={HudMaterialKind::recipe,c.recipe_choice,c.selected_building};
        }else snprintf(line,sizeof(line),"Owned warehouse | %s",building->finished?"ready":"unfinished");
        detail(25,line,ink);
        if(show_progress)bar({d.x,d.y+47,fminf(180,d.width),9},progress,color(p.ui_valid));
        cost_stock=c.selected_building;
    }else{
        detail(30,"Select your people or a building.",ink,.82f);
        detail(58,"Right-click for context orders.",muted);
    }
    // Actual requirements and recipe outputs share the same bounded pageable
    // row. No unseen suffix of large authored recipes is silently dropped.
    if(cost_count||output_count){
        if(uint64_t(cost_count)+output_count>UINT32_MAX)return false;
        constexpr float cell=34,gap=5;
        const float y=d.y+fminf(78.f,fmaxf(56.f,layout.status.y-d.y-39.f));
        const auto &key=input.material_key,&previous=c.hud_input.material_key;
        if(!c.hud_input.valid||key.kind!=previous.kind||key.definition!=previous.definition||key.stock!=previous.stock)c.material_offset=0;
        input.materials=hud_paged_row({d.x,y,d.width,cell},cell+gap,cost_count+output_count,c.material_offset);
        const auto &page=input.materials;c.material_offset=page.offset;
        for(uint32_t slot=0;slot<page.count;++slot){
            const uint32_t i=page.offset+slot;
            const float size=fminf(cell,page.stride);
            const ui::UiRect box{page.cells.x+slot*page.stride,page.cells.y,size,size};
            if(i<cost_count){uint64_t have{};inventory_quantity(stock,cost_stock,costs[i].resource,&have);
                item(costs[i].resource,box,have,costs[i].quantity,ItemRole::required);}
            else {const auto &out=outputs[i-cost_count];item(out.resource,box,out.quantity,0,ItemRole::output);}
        }
        if(page.previous.width>0){
            clipped_text(page.previous,"<",page.offset?accent:muted,.85f);
            clipped_text(page.next,">",page.offset+page.count<page.total?accent:muted,.85f);
            if(hud_contains(page.previous,c.mx,c.my)||hud_contains(page.next,c.mx,c.my))
                snprintf(hover,sizeof(hover),"Materials %u-%u / %u | Click arrows or scroll",page.offset+1,page.offset+page.count,page.total);
        }
    }else c.material_offset=0;
    if(group_bar_visible(c))for(uint32_t i=0;i<layout.group_count;++i){
        const auto rect=layout.group_cells[i];const bool filled=c.selection.group_sizes[i]>0;
        if(!filled)continue;
        icon(art.frame[HUD_SLOT],rect,filled?white:ui::UiColor{.55f,.55f,.55f,1});
        snprintf(line,sizeof(line),"%s:%u",c.config->group_input[i],c.selection.group_sizes[i]);
        clipped_text({rect.x+3,rect.y+4,rect.width-6,rect.height-4},line,filled?accent:muted,.65f);
        if(hud_contains(rect,c.mx,c.my))snprintf(hover,sizeof(hover),"Ctrl-click: assign | Click: recall | Double-click: focus");
    }
    const auto container=displayed_stock(c);
    const auto popup_subject=inventory_popup_subject(c);
    if(adaptive&&popup_subject.generation&&c.inventory_popup){
        const auto bounds=layout.inventory_heading;
        tile(c,bounds,color(p.ui_panel),hud_contains(bounds,c.mx,c.my)?accent:muted);
    }
    clipped_text(layout.inventory_heading,
        source?"RESOURCE":popup_subject.generation&&c.inventory_popup?c.config->inventory_popup.open:owned_building(c,container)?"WAREHOUSE":"INVENTORY",accent,.70f);
    const bool physical=popup_subject.generation&&world_physical_inventory(c.match->world,popup_subject);
    if(physical&&c.build_definition==UINT32_MAX&&!needs_headquarters(c)){
        InventoryTotals total{};const auto *lift=world_body_lift(c.match->world,popup_subject);
        const InventoryEquipmentSlot *slots{};uint32_t slot_count{};
        if(lift&&inventory_totals(stock,popup_subject,&total)&&inventory_equipment_layout(stock,popup_subject,&slots,&slot_count)){
            snprintf(line,sizeof(line),"%.1f / %.1f kg",total.mass_kg,lift->max_kg);
            clipped_text({layout.inventory.x,layout.inventory.y,layout.inventory.width,20},line,ink,.68f);
            snprintf(line,sizeof(line),"%s %u/%u",c.config->inventory_popup.equipment,total.equipped_slots,slot_count);
            clipped_text({layout.inventory.x,layout.inventory.y+24,layout.inventory.width,20},line,muted,.68f);
            if(adaptive){
                const ui::UiRect area{layout.inventory.x,layout.inventory.y+45,layout.inventory.width,fmaxf(0,layout.inventory.height-45)};
                if(!hud_equipped_preview(c,popup_subject,stock,area,hover,sizeof(hover)))return false;
            }
        }
    }else if(container.generation&&c.build_definition==UINT32_MAX&&!needs_headquarters(c)){
        StockPage inventory{};const bool valid_stock=present_stock_page(c,layout,container,&inventory);
        const uint32_t offset=inventory.offset,cap=inventory.capacity;
        // Empty presentation cells make the stock browser readable. They
        // are not fabricated gameplay inventory slots/capacity.
        for(uint32_t i=0;i<cap;++i)icon(art.frame[HUD_SLOT],stock_slot(layout,i),{.63f,.63f,.63f,1});
        for(uint32_t slot=0;valid_stock&&slot<inventory.count;++slot){
            const auto row=c.hud_stock_rows[offset+slot];const uint32_t r=row.resource;const uint64_t count=row.quantity;
            const auto box=stock_slot(layout,slot);
            item(r,box,count,0,ItemRole::stock);
            uint64_t worn{};
            if(actor(c,container)&&inventory_equipped_quantity(stock,container,r,&worn)&&worn){
                // The total on the bottom strip includes the equipment reservation;
                // the top strip identifies the actual worn amount, not another stack.
                ui::ui_fill(c.hud,{box.x+1,box.y+1,box.width-2,12},{.02f,.06f,.03f,.92f});
                snprintf(line,sizeof(line),"E:%llu",(unsigned long long)worn);
                clipped_text({box.x+2,box.y,box.width-4,14},line,color(p.ui_valid),.50f);
                if(hud_contains(box,c.mx,c.my)){
                    const InventoryEquipmentSlot *slots{};uint32_t slot_count{};
                    const char *name=nullptr;
                    if(inventory_equipment_layout(stock,container,&slots,&slot_count))
                        for(uint32_t i=0;i<slot_count;++i){
                            uint32_t equipped_resource{};
                            if(inventory_slot_resource(stock,container,i,&equipped_resource)&&equipped_resource==r){name=slots[i].id;break;}
                        }
                    snprintf(hover,sizeof(hover),"%s | %llu/%llu equipped (%s) | Right-click: unequip",
                        prefab_name(*c.content->resources[r]),(unsigned long long)worn,(unsigned long long)count,name?name:"working tool");
                }
            }
            if((owned_building(c,container)&&c.haul_resource==r)||c.equipment_choice==r)ui::ui_border(c.hud,box,2,accent);
        }
        if(valid_stock){
            const auto &totals=inventory.totals;
            snprintf(line,sizeof(line),"%.1f / %.1f kg",totals.mass_kg,totals.capacity.mass_kg);
            clipped_text({layout.inventory.x,layout.inventory_frame.y+layout.inventory_frame.height-31,layout.inventory.width,20},line,ink,.68f);
            if(totals.stacks>cap){
                snprintf(line,sizeof(line),"%u-%u / %u (scroll)",offset+1,offset+cap<totals.stacks?offset+cap:totals.stacks,totals.stacks);
                clipped_text({layout.inventory.x,layout.inventory_frame.y+layout.inventory_frame.height-47,layout.inventory.width,18},line,muted,.55f);
            }
        }
    }else if(source){
        uint64_t remaining{};
        inventory_deposit_remaining(stock,logistics_deposit_entity(c.match->logistics,c.selected_deposit),&remaining);
        icon(resource_icon(source->resource),{layout.inventory.x,layout.inventory.y,40,40});
        snprintf(line,sizeof(line),"%llu units",(unsigned long long)remaining);
        clipped_text({layout.inventory.x+46,layout.inventory.y+10,layout.inventory.width-46,24},line,ink,.7f);
        clipped_text({layout.inventory.x,layout.inventory.y+48,layout.inventory.width,24},"World resource",muted,.65f);
    }else{
        clipped_text({layout.inventory.x,layout.inventory.y,layout.inventory.width,20},needs_headquarters(c)?"Found your HQ":chosen?"No inventory":"Select unit or store",muted,.68f);
    }
    const auto hover_action=hud_hit(layout,c.mx,c.my);
    uint64_t queued=0;
    for(uint32_t i=0;i<c.selection.count;++i){OrderView v{};if(orders_view(c.match->orders,c.selection.entries[i],&v))queued+=v.pending;}
    const char *heading_commands=needs_headquarters(c)?"SETTLEMENT":c.selection.count>1?"GROUP ORDERS":c.selection.count?"UNIT ORDERS":
        building?"FACILITY":source?"RESOURCE":"INSPECT";
    if(queued)snprintf(line,sizeof(line),"%s | %llu queued",heading_commands,(unsigned long long)queued);
    else snprintf(line,sizeof(line),"%s",heading_commands);
    clipped_text(layout.commands_heading,
        hover_action<HUD_ACTION_COUNT?action_name(c,hover_action):c.command_mode<HUD_ACTION_COUNT?action_name(c,c.command_mode):line,accent,.70f);
    for(unsigned i=0;i<HUD_ACTION_COUNT;++i){
        const auto act=HudAction(i);const auto box=layout.command_cells[i];
        if(!(box.width>0))continue;
        uint32_t tile_id=c.config->actions[i].tile;
        if(act==HUD_GATHER&&capabilities.gather_tool<c.content->resource_count)tile_id=resource_icon(capabilities.gather_tool);
        const bool blocked=(capabilities.blocked&hud_action_bit(act))!=0;
        icon(tile_id,box,blocked?ui::UiColor{.38f,.38f,.38f,1}:white);
        if(hover_action==act||c.command_mode==act)ui::ui_border(c.hud,box,2,accent);
        if(adaptive){
            if(!hud_command_badges(c.hud,c.font.font,layout,box,c.config->actions[i],blocked?muted:ink,blocked?muted:accent))return false;
        }else{
            const auto *key=action_key(c,act);
            const float key_width=fminf(box.width-6,ui::ui_measure_text(c.font.font,key,strlen(key)).x*.50f+6);
            ui::ui_fill(c.hud,{box.x+2,box.y+2,key_width,12},{.015f,.015f,.015f,.83f});
            clipped_text({box.x+5,box.y+1,key_width-3,14},key,blocked?muted:accent,.50f);
        }
        if(c.selection.count>1&&capabilities.eligible[i]<c.selection.count){
            char count_label[32]{};snprintf(count_label,sizeof(count_label),"%u/%u",capabilities.eligible[i],c.selection.count);
            const float y=box.y+box.height-14-(adaptive&&box.width>=layout.command_label_min_px?17:0);
            ui::ui_fill(c.hud,{box.x+2,y,box.width-4,12},{.015f,.015f,.015f,.83f});
            clipped_text({box.x+4,y-1,box.width-8,14},count_label,accent,.49f);
        }
    }
    if(input.mode!=HUD_ACTION_COUNT){
        const auto popup=input.popup;
        hud_frame(c.hud,tex,art,popup);
        const uint32_t total=input.choice_total;
        snprintf(line,sizeof(line),"%s  |  %u available",action_name(c,c.choice_mode),total);
        clipped_text({popup.x+13,popup.y+5,popup.width-26,20},line,accent,.70f);
        for(uint32_t row=0;row<input.choice_count;++row){
            const auto i=input.choices[row].id;
            const auto box=input.choices[row].rect;
            const auto item=choice_display(c,c.choice_mode,i);const char *name=item.name?item.name:"";
            uint32_t tile_id=art.fallback;
            switch(item.icon){case ChoiceIcon::building:tile_id=building_icon(item.index);break;
                case ChoiceIcon::resource:tile_id=resource_icon(item.index);break;
                case ChoiceIcon::actor:tile_id=actor_icon(item.index);break;case ChoiceIcon::none:break;}
            tile(c,box,{.035f,.04f,.04f,.94f},hud_contains(box,c.mx,c.my)?accent:muted);
            icon(tile_id,{box.x+2,box.y+2,36,36});
            clipped_text({box.x+46,box.y+9,box.width-51,25},name,ink,.76f);
        }
    }
    if(const auto *weather=environment_sample(c.match->environment)){
        const uint32_t minutes=uint32_t(weather->phase*24*60);
        char clock[96]{};
        snprintf(clock,sizeof(clock),"%02u:%02u | %s",(minutes/60)%24,minutes%60,c.environment_config->weather[weather->weather_to].name);
        const ui::UiRect box=adaptive?layout.top_clock:ui::UiRect{12,float(c.config->header_height)+5,190,25};
        tile(c,box,{.035f,.04f,.04f,.86f},muted);
        clipped_text({box.x+7,box.y+2,box.width-14,fmaxf(0,box.height-4)},clock,accent,.65f);
    }
    const char *status_text=c.status;char command_hint[256]{};
    if(hover_action<HUD_ACTION_COUNT){
        status_text=action_help(c,hover_action);
        if(hover_action==HUD_START_RECIPE&&(capabilities.blocked&hud_action_bit(hover_action))){
            status_text=recipe_status_text(capabilities.recipe_status,capabilities.recipe_busy);
        }else if(hover_action==HUD_GATHER&&capabilities.gather_tool<c.content->resource_count){
            snprintf(command_hint,sizeof(command_hint),"%s [%s]",status_text,prefab_name(*c.content->resources[capabilities.gather_tool]));
            status_text=command_hint;
        }else if(c.selection.count>1&&capabilities.eligible[hover_action]){
            snprintf(command_hint,sizeof(command_hint),"%s  Eligible: %u/%u.",status_text,capabilities.eligible[hover_action],c.selection.count);
            status_text=command_hint;
        }
        // A single contextual status strip below the HUD owns this help.
        // Drawing it again above the action grid created duplicated text
        // over the game field and clipped long tool descriptions.
    }
    else if(hover[0])status_text=hover;
    const bool contextual=hover_action<HUD_ACTION_COUNT||hover[0];
    const bool help_popup=adaptive&&contextual&&!inventory_popup_open(c)&&!console_overlay_open(c);
    if(help_popup){
        auto anchor=hover_action==HUD_BUILD?layout.global_build:
            hover_action<HUD_ACTION_COUNT?layout.command_cells[hover_action]:ui::UiRect{c.mx,c.my,1,1};
        if(!hud_context_help(c.hud,c.font.font,*c.config,{0,0,float(c.w),float(c.h)},hud_help_anchor(layout,anchor),
            hover_action<HUD_ACTION_COUNT?action_name(c,hover_action):nullptr,status_text))return false;
    }else if(!adaptive||(!contextual&&*status_text)){
        tile(c,layout.status,color(p.ui_panel),muted);
        clipped_text({layout.status.x+6,layout.status.y+4,layout.status.width-12,layout.status.height-8},status_text,ink,.65f);
    }
    const auto *cursor=static_cast<const gfx::Texture *>(assets::asset_get(c.assets.server,c.assets.cursors[c.cursor_role],c.assets.hud_texture_type));
    if(!cursor)return false;
    if(c.mx>=0&&c.my>=0&&c.mx<c.w&&c.my<c.h)
        ui::ui_image(c.hud,{c.mx-float(c.config->cursor_art.hot_x),c.my-float(c.config->cursor_art.hot_y),float(cursor->width),float(cursor->height)},{0,0,1,1},cursor->id,white);
    const bool overlay_ok=console_overlay_draw(c)&&inventory_popup_draw(c);
    ui::UiDrawData draw{};
    const bool ok=ui::ui_end(c.hud)==ui::UI_OK&&overlay_ok&&ui::ui_draw_data(c.hud,&draw)==ui::UI_OK&&
           ug::ui_gl_draw(&c.hud_gl,draw,c.w,c.h,{0,0,c.pw,c.ph},&c.error);
    if(ok)c.hud_input=input;else c.hud_input.valid=false;
    return ok;
}
} // namespace veingine::examples::veinbash::client
