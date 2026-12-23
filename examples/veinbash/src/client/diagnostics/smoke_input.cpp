#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/select_input.hpp"
#include "client/input/commands.hpp"
#include "client/input/input.hpp"
#include "client/render/render.hpp"
#include "simulation/world/fog.hpp"
#include "simulation/actors/navigation.hpp"
#include "veingine/scene/visibility.hpp"

namespace veingine::examples::veinbash::client {
void smoke_left_click(Client &c,float x,float y){
    const auto old=SDL_GetModState();SDL_SetModState(SDL_KMOD_NONE);
    SDL_Event event{};event.type=SDL_EVENT_MOUSE_BUTTON_DOWN;event.button.button=SDL_BUTTON_LEFT;
    event.button.x=x;event.button.y=y;event.button.clicks=1;input_event(c,event);
    event.type=SDL_EVENT_MOUSE_BUTTON_UP;input_event(c,event);
    SDL_SetModState(old);
}
bool smoke_facility_commands(Client &c){
    BuildingView b_data{};const auto *b=owned_building(c,c.selected_building,&b_data);
    if(!b)return false;
    bool recipes=false,training=false;
    for(uint32_t i=0;i<c.match->economy.recipe_count;++i)recipes|=c.match->economy.recipes[i].building==b->definition;
    for(uint32_t i=0;i<c.match->economy.recruitment_count;++i)training|=c.match->economy.recruitments[i].building==b->definition;
    const auto mask=command_capabilities(c).mask;
    const auto unit_only=hud_action_bit(HUD_MOVE)|hud_action_bit(HUD_STOP)|hud_action_bit(HUD_ATTACK)|
        hud_action_bit(HUD_GATHER)|hud_action_bit(HUD_CONSTRUCT)|hud_action_bit(HUD_HAUL)|hud_action_bit(HUD_EQUIP)|hud_action_bit(HUD_RETRY);
    return !(mask&unit_only)&&bool(mask&hud_action_bit(HUD_RECIPE))==(b->finished&&recipes)&&
           bool(mask&hud_action_bit(HUD_TRAIN))==(b->finished&&training);
}
bool smoke_click_action(Client &c,HudAction act){
    const auto layout=command_layout(c);
    c.hud_input=prepare_hud_input(c,layout); // same snapshot builder as actual draw; no extra GPU frame
    const auto box=act==HUD_BUILD?layout.global_build:layout.command_cells[act];
    const float x=box.x+box.width*.5f,y=box.y+box.height*.5f;
    return box.width>0&&hud_hit(layout,x,y)==act&&view_input(c,x,y,false);
}
bool smoke_choose_entry(Client &c,HudAction mode,uint32_t index){
    if(!smoke_click_action(c,mode)||c.choice_mode!=mode)return false;
    uint32_t ordinal=0;
    for(;ordinal<choice_total(c);++ordinal)if(choice_index(c,ordinal)==index)break;
    if(ordinal>=choice_total(c))return false;
    if(ordinal>=choice_rows)c.choice_offset=ordinal-choice_rows+1;
    c.hud_input=prepare_hud_input(c,command_layout(c));
    const uint32_t row=ordinal-c.choice_offset;
    if(row>=c.hud_input.choice_count||c.hud_input.choices[row].id!=index)return false;
    const auto box=c.hud_input.choices[row].rect;
    const bool ok=view_input(c,box.x+box.width*.5f,box.y+box.height*.5f,false)&&c.choice_mode==HUD_ACTION_COUNT;
    if(ok)c.hud_input=prepare_hud_input(c,command_layout(c)); // diagnostic next frame, popup no longer visible
    return ok;
}
bool smoke_fog(Client &c){
    const auto player=c.local_player;
    const auto *state=fog_cells(c.match->fog,player);
    uint32_t unknown=0,visible=0,explored=0,hidden=0;
    for(uint32_t i=0;i<map_cell_count(c.match->world.map);++i){
        unknown+=state[i]==FOG_UNKNOWN;visible+=state[i]==FOG_VISIBLE;explored+=state[i]==FOG_EXPLORED;
    }
    bool correct=true;const auto owner=c.match->players[player].entity;
    auto verify=[&](ecs::EcsEntity e,ecs::EcsEntity side,const scene::Transform &t){
        const bool expected=(side == owner)||surveyed(c,t.translation.x,t.translation.z);
        correct&=view_visible(c,e)==expected;
        if(!expected)++hidden;
    };
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &t){verify(e,a.owner,t);});
    visit_buildings(c,[&](ecs::EcsEntity e,const BuildingView &b,const scene::Transform &t){verify(e,b.owner,t);});
    printf("Veinbash fog: %u visible, %u explored, %u unseen cells, %u hidden foreign entities; %s\n",
           visible,explored,unknown,hidden,correct?"PASS":"FAIL");
    return correct&&visible>0&&unknown>0;
}
bool smoke_command(Client &c) {
    if (!c.view_valid)
        return false;
    r3::ScreenPoint3D click{};
    const auto founding=command_capabilities(c);
    if(founding.mask!=(hud_action_bit(HUD_FOUND)|hud_action_bit(HUD_CENTER))||command_layout(c).global_build.width)return false;
    if(!smoke_click_action(c,HUD_FOUND)||!local_headquarters(c).generation)return false;
    if(command_capabilities(c).mask||!command_layout(c).global_build.width)return false;
    puts("Veinbash HUD: founding-only commands and separate player Build PASS");
    ActorView a_data{};const auto *a=actor(c,c.diagnostics.first_actor,&a_data);
    const auto *t = local(c, c.diagnostics.first_actor);
    if (!a || !t)
        return false;
    const uint32_t first_definition=a->definition;
    const auto initial_pos=t->translation;
    if (!project(c, actor_center(c, *a, *t), &click))
        return false;
    r3::ScreenPoint3D second{};
    ecs::EcsEntity second_actor{};
    visit_actors(c, [&](ecs::EcsEntity e, const ActorView &a, const scene::Transform &t) {
        if (!second_actor.generation && (e != c.diagnostics.first_actor) &&
            (a.owner == c.match->players[c.local_player].entity) &&
            project(c, actor_center(c, a, t), &second) && second.x >= 0 && second.x < c.w &&
            second.y > c.config->header_height && second.y < c.h - c.config->hud_height)
            second_actor = e;
    });
    if (!second_actor.generation)
        return false;
    auto mouse=[&](uint32_t type,float x,float y,uint8_t button=SDL_BUTTON_LEFT,uint8_t clicks=1){
        SDL_Event event{};event.type=type;event.button.x=x;event.button.y=y;event.button.button=button;event.button.clicks=clicks;
        input_event(c,event);
    };
    auto key=[&](SDL_Scancode code,SDL_Keymod mod){
        SDL_Event event{};event.type=SDL_EVENT_KEY_DOWN;event.key.scancode=code;event.key.mod=mod;input_event(c,event);
    };
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,fminf(click.x,second.x)-2,fminf(click.y,second.y)-2);
    mouse(SDL_EVENT_MOUSE_BUTTON_UP,fmaxf(click.x,second.x)+2,fmaxf(click.y,second.y)+2);
    if(!contains(c,c.diagnostics.first_actor)||!contains(c,second_actor))return false;
    const uint32_t group_size=c.selection.count;
    const auto group_commands=command_capabilities(c);
    const auto faculty=hud_action_bit(HUD_RECIPE)|hud_action_bit(HUD_TRAIN)|hud_action_bit(HUD_START_RECIPE)|hud_action_bit(HUD_START_TRAIN)|hud_action_bit(HUD_CARGO);
    if((group_commands.mask&faculty)||group_commands.eligible[HUD_MOVE]!=group_size||group_commands.eligible[HUD_STOP]!=group_size)return false;
    uint32_t attack_count=0,gather_count=0;
    for(uint32_t i=0;i<group_size;++i){const auto f=actor_command_facts(c,c.selection.entries[i]);attack_count+=f.attack;gather_count+=f.gather;}
    if(group_commands.eligible[HUD_ATTACK]!=attack_count||group_commands.eligible[HUD_GATHER]!=gather_count)return false;
    key(c.group_keys[0],SDL_KMOD_CTRL);
    if(c.selection.group_sizes[0]!=group_size)return false;
    key(SDL_SCANCODE_ESCAPE,SDL_KMOD_NONE);
    if(c.selection.count)return false;
    key(c.group_keys[0],SDL_KMOD_NONE);
    if(c.selection.count!=group_size||!contains(c,c.diagnostics.first_actor)||!contains(c,second_actor))return false;
    const auto camera_x=c.cx,camera_z=c.cz;
    key(c.action_keys[HUD_MOVE],SDL_KMOD_NONE);
    if(c.command_mode!=HUD_MOVE)return false;
    if(attack_count){key(c.action_keys[HUD_ATTACK],SDL_KMOD_NONE);if(c.command_mode!=HUD_ATTACK)return false;}
    if(gather_count){key(c.action_keys[HUD_GATHER],SDL_KMOD_NONE);if(c.command_mode!=HUD_GATHER)return false;}
    key(SDL_SCANCODE_ESCAPE,SDL_KMOD_NONE);
    if(c.command_mode!=HUD_ACTION_COUNT||c.selection.count!=group_size||c.cx!=camera_x||c.cz!=camera_z)return false;
    puts("Veinbash input: authored WASD order keys do not pan the camera PASS");
    // Actual minimap right click dispatches a real group command without relocating
    // the camera. Pick a surveyed open cell near an existing actor.
    const auto map=minimap(c);const auto center_x=c.cx,center_z=c.cz;
    uint32_t origin_cell{};if(!map_world_to_cell(c.match->world.map,initial_pos.x,initial_pos.z,&origin_cell))return false;
    bool group_order=false;float first_gx{},first_gz{};
    const uint32_t cols=map_columns(c.match->world.map),group_rows=map_rows(c.match->world.map);
    for(int dz=-3;dz<=3&&!group_order;++dz)for(int dx=-3;dx<=3&&!group_order;++dx){
        if(!dx&&!dz)continue;
        const int64_t xx=int64_t(origin_cell%cols)+dx,zz=int64_t(origin_cell/cols)+dz;
        if(xx<0||zz<0||xx>=cols||zz>=group_rows)continue;
        float gx{},gz{};uint16_t cost{};
        const uint32_t cell=uint32_t(zz)*cols+uint32_t(xx);
        if(!map_cell_center(c.match->world.map,cell,&gx,&gz)||!map_cell_cost(c.match->world.map,cell,&cost)||!cost||!surveyed(c,gx,gz))continue;
        mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,map.x+(gx/c.content->map_width+.5f)*map.width,
              map.y+(gz/c.content->map_depth+.5f)*map.height,SDL_BUTTON_RIGHT);
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,c.diagnostics.first_actor,c.match->world.movement));
        group_order=m&&m->route.generation;
        if(group_order){first_gx=gx;first_gz=gz;}
    }
    if(!group_order||c.cx!=center_x||c.cz!=center_z)return false;
    const auto prior=*static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,c.diagnostics.first_actor,c.match->world.movement));
    const auto modifiers=SDL_GetModState();SDL_SetModState(SDL_KMOD_SHIFT);
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,map.x+(first_gx/c.content->map_width+.5f)*map.width,
          map.y+(first_gz/c.content->map_depth+.5f)*map.height,SDL_BUTTON_RIGHT);
    SDL_SetModState(modifiers);
    for(uint32_t i=0;i<c.selection.count;++i){
        OrderView q{};if(!orders_view(c.match->orders,c.selection.entries[i],&q)||!q.active||q.pending!=1)return false;
    }
    const auto queued=*static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,c.diagnostics.first_actor,c.match->world.movement));
    if(queued.route.index!=prior.route.index||queued.route.generation!=prior.route.generation)return false;
    key(c.action_keys[HUD_STOP],SDL_KMOD_NONE);
    for(uint32_t i=0;i<c.selection.count;++i){
        OrderView q{};if(!orders_view(c.match->orders,c.selection.entries[i],&q)||q.active||q.pending)return false;
    }
    puts("Veinbash input: minimap right-click group order, Shift+RMB append, preserved active route and Stop PASS");
    const auto picked=pick(c,click.x,click.y);
    if((picked != c.diagnostics.first_actor))return false;
    SDL_SetModState(SDL_KMOD_SHIFT);
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,click.x,click.y);mouse(SDL_EVENT_MOUSE_BUTTON_UP,click.x,click.y);
    SDL_SetModState(SDL_KMOD_NONE);
    if(contains(c,c.diagnostics.first_actor)||c.selection.count+1!=group_size)return false;
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,click.x,click.y,SDL_BUTTON_LEFT,2);
    mouse(SDL_EVENT_MOUSE_BUTTON_UP,click.x,click.y,SDL_BUTTON_LEFT,2);
    if(!contains(c,c.diagnostics.first_actor))return false;
    for(uint32_t i=0;i<c.selection.count;++i){ActorView member_data{};const auto *member=actor(c,c.selection.entries[i],&member_data);if(!member||member->definition!=first_definition)return false;}
    mouse(SDL_EVENT_MOUSE_BUTTON_DOWN,click.x,click.y);mouse(SDL_EVENT_MOUSE_BUTTON_UP,click.x,click.y);
    if(c.selection.count!=1||!contains(c,c.diagnostics.first_actor))return false;
    puts("Veinbash input: drag selection, Ctrl group assignment, recall, Shift deselection and click PASS");
    // Freeze real unit controls, then change context before a new draw.
    // Clicking the displayed Move slot cannot execute the newly packed
    // facility command that now occupies the same screen position.
    c.hud_input=prepare_hud_input(c,command_layout(c));
    const auto old_move=c.hud_input.layout.command_cells[HUD_MOVE];
    const auto hq=local_headquarters(c);
    if(old_move.width<=0||!hq.generation)return false;
    choose_building(c,hq);
    if(view_input(c,old_move.x+old_move.width*.5f,old_move.y+old_move.height*.5f,false)||
       c.selected_building!=hq||c.choice_mode!=HUD_ACTION_COUNT||c.command_mode!=HUD_ACTION_COUNT)return false;
    select_one(c,c.diagnostics.first_actor,false);
    if(!smoke_click_action(c,HUD_BUILD)||c.choice_mode!=HUD_BUILD)return false;
    c.hud_input=prepare_hud_input(c,command_layout(c));
    if(!c.hud_input.choice_count)return false;
    const auto popup_row=c.hud_input.choices[0].rect;
    const float px=popup_row.x+popup_row.width*.5f,py=popup_row.y+popup_row.height*.5f;
    // Close the real menu but keep its old drawn geometry. A subsequent
    // pointer event there must be consumed, never route to a world Move.
    if(!view_input(c,px,py,true)||c.choice_mode!=HUD_ACTION_COUNT||!invoke_action(c,HUD_MOVE))return false;
    OrderView stale_before{},stale_after{};
    const bool had_orders=orders_view(c.match->orders,c.diagnostics.first_actor,&stale_before);
    if(!view_input(c,px,py,false)||c.command_mode!=HUD_MOVE||
       orders_view(c.match->orders,c.diagnostics.first_actor,&stale_after)!=had_orders||
       (had_orders&&(stale_after.active!=stale_before.active||stale_after.pending!=stale_before.pending||
                     stale_after.kind!=stale_before.kind||stale_after.last!=stale_before.last)))return false;
    c.command_mode=HUD_ACTION_COUNT;c.hud_input=prepare_hud_input(c,command_layout(c));
    puts("Veinbash HUD: stale displayed command rejects changed context and closed popup cannot click through PASS");
    // Use actual inventory UI on an authored wardrobe slot if this scenario
    // has one. The item must remain physical stock through both operations.
    auto *stock=logistics_inventory(c.match->logistics);
    const InventoryEquipmentSlot *slots{};uint32_t slot_count{};
    if(!inventory_equipment_layout(stock,c.diagnostics.first_actor,&slots,&slot_count))return false;
    for(uint32_t slot=0;slot<slot_count;++slot){
        uint32_t item{};
        if(!inventory_slot_resource(stock,c.diagnostics.first_actor,slot,&item))return false;
        if(item==inventory_no_item)continue;
        const auto original_item=item;
        uint64_t before{},after{};
        if(!inventory_quantity(stock,c.diagnostics.first_actor,item,&before)||!before)return false;
        uint32_t ordinal=0;
        for(uint32_t r=0;r<item;++r){uint64_t n{};if(!inventory_quantity(stock,c.diagnostics.first_actor,r,&n))return false;ordinal+=n!=0;}
        const auto inventory_layout=command_layout(c);
        if(ordinal>=stock_capacity(inventory_layout))c.inventory_offset=ordinal;
        StockPage page{};if(!present_stock_page(c,inventory_layout,c.diagnostics.first_actor,&page)||
            ordinal<page.offset||ordinal-page.offset>=page.count)return false;
        const auto box=stock_slot(inventory_layout,ordinal-page.offset);
        if(!view_input(c,box.x+box.width*.5f,box.y+box.height*.5f,true)||
            !inventory_slot_resource(stock,c.diagnostics.first_actor,slot,&item)||item!=inventory_no_item)return false;
        item=original_item;
        if(!inventory_quantity(stock,c.diagnostics.first_actor,item,&after)||before!=after)return false;
        uint32_t chosen{};if(!inventory_choose_slot(stock,c.diagnostics.first_actor,item,&chosen)||
            !view_input(c,box.x+box.width*.5f,box.y+box.height*.5f,false)||c.equipment_choice!=item)return false;
        key(c.action_keys[HUD_EQUIP],SDL_KMOD_NONE);
        uint32_t equipped{};
        if(!inventory_slot_resource(stock,c.diagnostics.first_actor,chosen,&equipped)||equipped!=item||
           !inventory_quantity(stock,c.diagnostics.first_actor,item,&after)||before!=after)return false;
        puts("Veinbash wardrobe: actual carried clothing slot unequip/re-equip via UI, stock conserved PASS");
        c.inventory_offset=0;break;
    }
    c.diagnostics.start_x = initial_pos.x;
    c.diagnostics.start_z = initial_pos.z;
    // Find an open cell near this real actor. No content ID or fixed game
    // coordinates are built into the test.
    uint32_t from{};
    if (!map_world_to_cell(c.match->world.map, c.diagnostics.start_x, c.diagnostics.start_z, &from))
        return false;
    const uint32_t columns = map_columns(c.match->world.map), rows = map_rows(c.match->world.map);
    const int dx[]{-3, 3, 0, 0}, dz[]{0, 0, -3, 3};
    const int sx = int(from % columns), sz = int(from / columns);
    for (unsigned i = 0; i < 4; ++i) {
        int x = sx + dx[i], z = sz + dz[i];
        if (x < 0 || z < 0 || x >= int(columns) || z >= int(rows))
            continue;
        float gx{}, gz{};
        if (!map_cell_center(c.match->world.map, uint32_t(x) + uint32_t(z) * columns, &gx, &gz))
            continue;
        if (project_ground(c,gx,gz,&click) && click.y > c.config->header_height &&
            click.y < c.h - c.config->hud_height && smoke_click_action(c,HUD_MOVE)) {
            // Preview the exact forced ground command without adopting a queue.
            const auto stats=ecs::ecs_stats(c.match->world.ecs);
            OrderView before{},after{};
            const bool had_queue=orders_view(c.match->orders,c.diagnostics.first_actor,&before);
            if(preview_order_cursor(c,click.x,click.y,UINT32_MAX,INFINITY,false)!=CURSOR_MOVE||
               orders_view(c.match->orders,c.diagnostics.first_actor,&after)!=had_queue||
               (had_queue&&(after.active!=before.active||after.pending!=before.pending))||
               ecs::ecs_stats(c.match->world.ecs).allocated_bytes!=stats.allocated_bytes)return false;
            if(!view_input(c,click.x,click.y,false))continue;
            if(!orders_view(c.match->orders,c.diagnostics.first_actor,&after)||!after.active)return false;
            puts("Veinbash input: cursor preview and real order dispatch agree, preview is read-only PASS");
            c.diagnostics.commanded = true;
            puts("Veinbash HUD: actual Order button + destination PASS");
            return true;
        }
    }
    return false;
}
bool smoke_order_fifo(Client &c,uint64_t step_ns,const char *capture_path){
    if(c.selection.count!=1)return false;
    const auto unit=c.selection.entries[0];ActorView a_data{};const auto *a=actor(c,unit,&a_data);const auto *t=local(c,unit);
    if(!a||!t)return false;
    const auto origin=t->translation;
    const auto &def=*c.content->actors[a->definition];
    const float radius=actor_collision_radius(c.match->world,unit);
    const auto *map=c.match->world.map;uint32_t current{};
    const float cell_size=map_cell_size(map);
    if(!map_world_to_cell(map,origin.x,origin.z,&current))return false;
    auto *flow=flow_create(map_cell_count(map),c.match_config->actors.max_flow_bytes);
    if(!flow)return false;
    if(!flow_build(flow,map,current,radius)){flow_destroy(flow);return false;}
    struct Point{float x,z;uint64_t rank;};
    Point points[3]{};
    for(auto &point:points)point.rank=UINT64_MAX;
    for(uint32_t cell=0;cell<map_cell_count(map);++cell){
        float x{},z{};uint32_t next{};uint64_t rank{};
        if(!map_cell_center(map,cell,&x,&z)||!map_footprint_clear(map,x,z,2*radius,2*radius)||
           hypotf(x-origin.x,z-origin.z)<cell_size*2||hypotf(x-origin.x,z-origin.z)>cell_size*6||
           !surveyed(c,x,z))continue;
        const auto route=flow_next(flow,map,cell,&next,&rank);
        if(route!=FlowStatus::step)continue;
        bool occupied=false;
        visit_actors(c,[&](ecs::EcsEntity e,const ActorView &,const scene::Transform &tr){
            if((e != unit)&&hypotf(x-tr.translation.x,z-tr.translation.z)<radius+actor_collision_radius(c.match->world,e)+cell_size)occupied=true;
        });
        if(occupied)continue;
        for(unsigned j=0;j<3;++j)if(rank<points[j].rank){
            for(unsigned k=2;k>j;--k)points[k]=points[k-1];
            points[j]={x,z,rank};break;
        }
    }
    flow_destroy(flow);
    if(points[2].rank==UINT64_MAX)return false;
    const auto layout=minimap(c);auto click=[&](Point p,bool append){
        const auto old=SDL_GetModState();SDL_SetModState(append?SDL_KMOD_SHIFT:SDL_KMOD_NONE);
        SDL_Event event{};event.type=SDL_EVENT_MOUSE_BUTTON_DOWN;event.button.button=SDL_BUTTON_RIGHT;
        event.button.x=layout.x+(p.x/c.content->map_width+.5f)*layout.width;
        event.button.y=layout.y+(p.z/c.content->map_depth+.5f)*layout.height;
        event.button.clicks=1;input_event(c,event);SDL_SetModState(old);
    };
    click(points[0],false);
    auto movement=[&](){return static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,unit,c.match->world.movement));};
    const auto *m=movement();if(!m||!m->route.generation)return false;
    const auto first=*m;
    click(points[1],true);click(points[2],true);
    OrderView q{};
    if(!orders_view(c.match->orders,unit,&q)||!q.active||q.pending!=2||!movement()||
       movement()->route.index!=first.route.index||movement()->route.generation!=first.route.generation)return false;
    if(capture_path&&(!draw(&c,nullptr)||!capture(c,capture_path)))return false;
    uint32_t previous=2,goal=first.destination,completed=0;
    for(uint64_t i=0;i<60000000000ULL/step_ns;++i){
        const auto before=local(c,unit)->translation;
        if(!smoke_tick(c,step_ns)||!orders_view(c.match->orders,unit,&q)||!movement())return false;
        const auto after=local(c,unit)->translation;
        if(hypotf(after.x-before.x,after.z-before.z)>float(double(prefab_speed(def))*step_ns*1e-9)+1e-4f)return false;
        if(q.pending<previous||(!q.active&&!q.pending)){
            float gx{},gz{};
            if(!map_cell_center(map,goal,&gx,&gz)||hypotf(after.x-gx,after.z-gz)>1e-4f)return false;
            ++completed;previous=q.pending;goal=movement()->destination;
        }
        if(!q.active&&!q.pending)break;
    }
    if(completed!=3||q.last!=ORDER_COMPLETED||q.pending||q.active)return false;
    click(points[0],false);click(points[1],true);
    if(!orders_view(c.match->orders,unit,&q)||!q.active||q.pending!=1||!smoke_click_action(c,HUD_STOP)||
       !orders_view(c.match->orders,unit,&q)||q.active||q.pending||movement()->state!=MOVE_IDLE)return false;
    puts("Veinbash GPU queue: 3 real RMB / Shift+RMB destinations, unchanged active route, exact physical arrivals, FIFO and Stop PASS");
    return true;
}
// Dedicated visual diagnostic: time/weather state advances through the real
// fixed-tick environment API; other gameplay is not fast-forwarded for the
// weather search. A short physical actor sequence first proves live portraits.
} // namespace veingine::examples::veinbash::client
