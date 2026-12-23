#include "client/diagnostics/smoke.hpp"
#include "client/app/util.hpp"
#include "client/render/view.hpp"
#include "client/input/select_input.hpp"
#include "client/input/commands.hpp"
#include "client/input/input.hpp"
#include "client/render/render.hpp"
#include "client/render/impact_fx.hpp"
#include "simulation/economy/logistics.hpp"
#include "veingine/animation/player.hpp"

namespace veingine::examples::veinbash::client {
bool smoke_gather(Client &c,uint64_t step_ns,const char *cargo_capture) {
    auto *stock=logistics_inventory(c.match->logistics);
    const auto &player=c.match->players[c.local_player];
    uint32_t deposit=UINT32_MAX;ecs::EcsEntity worker{};float nearest=INFINITY;
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &t){
        if((a.owner != player.entity))return;
        InventoryTotals totals{};
        if(!inventory_totals(stock,e,&totals))return;
        for(uint32_t i=0;i<c.match->economy.deposit_count;++i){
            const auto &d=c.match->economy.deposits[i];
            if(d.required_tool==inventory_no_tool||!inventory_has_equipped(stock,e,d.required_tool))continue;
            r3::ScreenPoint3D p{};
            if(!project_deposit(c,i,&p))continue;
            LogisticsAccess access{};if(!logistics_deposit_access(c.match->logistics,i,&access))continue;
            const float distance=hypotf(t.translation.x-access.x,t.translation.z-access.z);
            if(distance<nearest){nearest=distance;worker=e;deposit=i;}
        }
    });
    if(!worker.generation||deposit>=c.match->economy.deposit_count)return false;
    const auto &d=c.match->economy.deposits[deposit];r3::ScreenPoint3D p{};
    LogisticsAccess source_point{};if(!logistics_deposit_access(c.match->logistics,deposit,&source_point))return false;
    if(!project_deposit(c,deposit,&p))return false;
    smoke_left_click(c,p.x,p.y);
    if(c.selected_deposit!=deposit||c.selection.count){fprintf(stderr,"Resource click selected %u, expected %u\n",c.selected_deposit,deposit);return false;}
    if(command_capabilities(c).mask!=hud_action_bit(HUD_FOCUS)||!command_layout(c).global_build.width)return false;
    puts("Veinbash input: actual left-click selected finite resource; inspection-only commands PASS");
    if(c.diagnostics.resource_capture&&(!draw(&c,nullptr)||!capture(c,c.diagnostics.resource_capture)))return false;
    select_one(c,worker,false);
    const auto unit_commands=command_capabilities(c);
    if(!(unit_commands.mask&hud_action_bit(HUD_GATHER))||unit_commands.gather_tool!=d.required_tool||
       (unit_commands.mask&(hud_action_bit(HUD_RECIPE)|hud_action_bit(HUD_TRAIN)|hud_action_bit(HUD_CARGO))))return false;
    if(c.diagnostics.selection_capture){
        const auto *pos=local(c,worker);if(!pos)return false;
        const float ox=c.cx,oz=c.cz,oh=c.height;
        c.cx=pos->translation.x;c.cz=pos->translation.z;c.height=c.config->min_height;
        const bool ok=draw(&c,nullptr)&&capture(c,c.diagnostics.selection_capture);
        c.cx=ox;c.cz=oz;c.height=oh;c.view_valid=camera(c);
        if(!ok||!c.view_valid)return false;
    }
    ecs::EcsEntity unsuitable{};
    visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &){
        if(!unsuitable.generation&&(e != worker)&&(a.owner == player.entity)&&world_health(c.match->world,e)>0&&
           !eligible_order(c,e,ORDER_GATHER,d.required_tool))unsuitable=e;
    });
    MoveOrder unchanged{};LogisticsTask old_task{};bool had_task=false;
    if(unsuitable.generation){
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,unsuitable,c.match->world.movement));
        if(!m)return false;
        unchanged=*m;had_task=logistics_task(c.match->logistics,unsuitable,&old_task);
        select_one(c,unsuitable,true);
    }
    if(!project_deposit(c,deposit,&p)||!smoke_click_action(c,HUD_GATHER)||!view_input(c,p.x,p.y,false))return false;
    if(unsuitable.generation){
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(c.match->world.ecs,unsuitable,c.match->world.movement));
        LogisticsTask actual{};const bool has=logistics_task(c.match->logistics,unsuitable,&actual);
        if(!m||m->route.index!=unchanged.route.index||m->route.generation!=unchanged.route.generation||
           m->state!=unchanged.state||has!=had_task||
           (has&&((actual.deposit != old_task.deposit)||(actual.storage != old_task.storage)||actual.phase!=old_task.phase)))return false;
        selection_remove(c.selection,unsuitable);
        puts("Veinbash HUD: mixed Gather leaves incompatible actor's authoritative route/task untouched PASS");
    }
    puts("Veinbash HUD: actual equipped-tool Gather action PASS");
    uint64_t before{},quantity{};
    if(!inventory_quantity(stock,local_headquarters(c),d.resource,&before))return false;
    // A real worker has to gather several units, carry them, and deliver.
    // The test limit is duration, not a bypass of route/work/capacity rules.
    const uint64_t limit=120000000000ULL/step_ns;
    bool loaded_seen=false,captured=false,work_seen=false,impact_seen=false;
    const bool effect=client_impact_fx_resource_defined(c.impact_fx,d.resource);
    for(uint64_t i=0;i<limit;++i){
        const auto previous_fx=client_impact_fx_stats(c.impact_fx);
        if(!smoke_tick(c,step_ns)||!inventory_quantity(stock,local_headquarters(c),d.resource,&quantity))return false;
        LogisticsTask actual{};
        if(effect&&logistics_task(c.match->logistics,worker,&actual)&&actual.commit.tick==logistics_tick_id(c.match->logistics)&&
           actual.commit.kind==LOGISTICS_COMMIT_EXTRACT&&actual.commit.amount&&surveyed(c,source_point.x,source_point.z)){
            const auto now=client_impact_fx_stats(c.impact_fx);
            if(now.events<=previous_fx.events||now.emitted<=previous_fx.emitted||!now.live)return false;
            if(!client_impact_fx_tick(c.impact_fx,step_ns,[](void *ctx,float x,float z){return surveyed(*static_cast<Client *>(ctx),x,z);},&c))return false;
            const auto duplicate=client_impact_fx_stats(c.impact_fx);
            if(duplicate.events!=now.events||duplicate.emitted!=now.emitted||duplicate.live!=now.live)return false;
            impact_seen=true;
        }
        uint64_t carried{};bool shown{};uint32_t shown_resource{};
        if(!inventory_quantity(stock,worker,d.resource,&carried)||
           !actor_visual_cargo_matches(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,stock,worker,&shown,&shown_resource)||
           shown!=(carried!=0)||(shown&&shown_resource!=d.resource))return false;
        if(carried)loaded_seen=true;
        LogisticsTask state{};
        if(logistics_task(c.match->logistics,worker,&state)&&state.phase==LOGISTICS_EXTRACTING){
            ActorView a_data{};const auto *a=actor(c,worker,&a_data);
            const auto *anim=static_cast<const animation::AnimationPlayer *>(ecs::ecs_get_const(c.present.ecs,presentation_proxy(c.present,worker),c.actor_visual_ids.animation));
            if(a&&anim&&anim->ready&&a->definition<c.assets.actor_count){
                const auto &skin=c.assets.skins[a->definition];uint32_t clip=skin.handle_clip;
                const auto *item=actor_equipped_work_visual(skin,stock,worker,d.required_tool);
                if(item)clip=item->work_clip;else if(d.required_tool!=inventory_no_tool)clip=UINT32_MAX;
                work_seen|=anim->clip==clip;
            }
        }
        if(carried&&cargo_capture&&!captured){
            const auto *pos=local(c,worker);if(!pos)return false;
            const float ox=c.cx,oz=c.cz,oh=c.height;
            c.cx=pos->translation.x;c.cz=pos->translation.z;c.height=c.config->min_height;
            captured=draw(&c,nullptr)&&capture(c,cargo_capture);
            c.cx=ox;c.cz=oz;c.height=oh;
            if(!captured||(effect&&impact_seen&&!client_impact_fx_stats(c.impact_fx).submitted))return false;
        }
        if(quantity>before){
            printf("Veinbash gather/deliver: %llu units delivered in %.2fs; real cargo visibility %s\n",
                   (unsigned long long)(quantity-before),double(i+1)*double(step_ns)*1e-9,loaded_seen&&!shown?"PASS":"FAIL");
            printf("Veinbash actual harvesting animation: %s\n",work_seen?"PASS":"FAIL");
            printf("Veinbash extraction contact particles: %s (%llu events, %llu emitted)\n",(!effect||impact_seen)?"PASS":"FAIL",
                (unsigned long long)client_impact_fx_stats(c.impact_fx).events,(unsigned long long)client_impact_fx_stats(c.impact_fx).emitted);
            return work_seen&&loaded_seen&&!shown&&(!effect||impact_seen)&&(!cargo_capture||captured);
        }
        LogisticsTask task{};
        if(!logistics_task(c.match->logistics,worker,&task)||task.phase==LOGISTICS_PAUSED){
            const auto *position=local(c,worker);
            fprintf(stderr,"Gather smoke paused: %u at %.2f %.2f, site %.2f %.2f\n",unsigned(task.status),position?position->translation.x:0,position?position->translation.z:0,source_point.x,source_point.z);return false;}
    }
    return false;
}
bool smoke_crowd(Client &c,uint64_t step_ns,const char *cargo_capture){
    constexpr uint32_t count=3; // diagnostic fixture size, not a game cap
    auto *stock=logistics_inventory(c.match->logistics);
    const auto owner=c.match->players[c.local_player].entity,hq=local_headquarters(c);
    uint32_t deposit=UINT32_MAX;ecs::EcsEntity workers[count]{};
    double best=INFINITY;
    for(uint32_t d=0;d<c.match->economy.deposit_count;++d){
        const auto &def=c.match->economy.deposits[d];r3::ScreenPoint3D p{};
        LogisticsAccess source_point{};if(def.required_tool==inventory_no_tool||!project_deposit(c,d,&p)||!logistics_deposit_access(c.match->logistics,d,&source_point))continue;
        ecs::EcsEntity candidate[count]{};double distances[count]{INFINITY,INFINITY,INFINITY};
        visit_actors(c,[&](ecs::EcsEntity e,const ActorView &a,const scene::Transform &t){
            if((a.owner != owner)||world_health(c.match->world,e)<=0)return;
            InventoryTotals totals{};
            if(!inventory_totals(stock,e,&totals)||!inventory_has_equipped(stock,e,def.required_tool))return;
            const double dist=hypot(double(t.translation.x)-source_point.x,double(t.translation.z)-source_point.z);
            for(uint32_t n=0;n<count;++n)if(dist<distances[n]){
                for(uint32_t j=count-1;j>n;--j){candidate[j]=candidate[j-1];distances[j]=distances[j-1];}
                distances[n]=dist;candidate[n]=e;break;
            }
        });
        double value=0;for(auto dist:distances)value+=dist;
        if(value<best){best=value;deposit=d;memcpy(workers,candidate,sizeof(workers));}
    }
    if(deposit>=c.match->economy.deposit_count)return false;
    const auto &def=c.match->economy.deposits[deposit];const auto source=logistics_deposit_entity(c.match->logistics,deposit);
    LogisticsAccess access{};uint64_t before{},remaining{},previous[count]{};
    if(!logistics_building_access(c.match->logistics,owner,hq,&access)||
       !inventory_quantity(stock,hq,def.resource,&before)||
       !inventory_deposit_remaining(stock,source,&remaining))return false;
    uint64_t conserved=before+remaining;
    selection_clear(c.selection);
    c.selected_building={};c.inventory_offset=0;
    for(uint32_t n=0;n<count;++n){
        if(!selectable(&c,workers[n])||!selection_add(c.selection,workers[n])||
           !inventory_quantity(stock,workers[n],def.resource,previous+n))return false;
        conserved+=previous[n];
    }
    r3::ScreenPoint3D p{};
    if(!project_deposit(c,deposit,&p)||!view_input(c,p.x,p.y,true))return false;
    for(auto e:workers){LogisticsTask t{};if(!logistics_task(c.match->logistics,e,&t)||(t.deposit != source)||(t.storage != hq))return false;}
    bool unloaded[count]{},captured=false;uint32_t count_unloaded=0;
    uint64_t quantity=before;
    const uint64_t limit=240000000000ULL/step_ns;
    for(uint64_t i=0;i<limit;++i){
        if(!smoke_tick(c,step_ns)||!inventory_quantity(stock,hq,def.resource,&quantity)||
           !inventory_deposit_remaining(stock,source,&remaining))return false;
        uint64_t sum=remaining+quantity;
        bool carrying=false;
        for(uint32_t n=0;n<count;++n){
            uint64_t cargo{};LogisticsTask task{};bool shown{};uint32_t resource{};
            if(!inventory_quantity(stock,workers[n],def.resource,&cargo)||
               !logistics_task(c.match->logistics,workers[n],&task)||
               !actor_visual_cargo_matches(c.present,c.match->world,c.render_ids,c.actor_visual_ids,c.assets,stock,workers[n],&shown,&resource)||
               shown!=(cargo!=0)||(shown&&resource!=def.resource))return false;
            if(task.phase==LOGISTICS_PAUSED){
                const auto *t=local(c,workers[n]);fprintf(stderr,"Crowd: worker %u paused (%u) at %.2f %.2f, delivered %u/%u\n",
                  workers[n].index,unsigned(task.status),t?t->translation.x:0,t?t->translation.z:0,count_unloaded,count);return false;
            }
            if(cargo<previous[n]){
                const auto *t=local(c,workers[n]);
                if(!t||hypot(double(t->translation.x)-access.x,double(t->translation.z)-access.z)>access.range+1e-4)return false;
                if(!unloaded[n]){unloaded[n]=true;++count_unloaded;}
            }
            carrying|=cargo!=0;previous[n]=cargo;sum+=cargo;
        }
        if(sum!=conserved){fprintf(stderr,"Crowd inventory invariant: %llu != %llu\n",(unsigned long long)sum,(unsigned long long)conserved);return false;}
        if(cargo_capture&&!captured&&carrying){
            captured=draw(&c,nullptr)&&capture(c,cargo_capture);if(!captured)return false;
        }
        if(count_unloaded==count&&quantity>before){
            printf("Veinbash GPU crowd: %u/%u actual workers unloaded, %llu units delivered in %.2fs; conserved inventory, no manual parking/retries PASS\n",
              count_unloaded,count,(unsigned long long)(quantity-before),double(i+1)*double(step_ns)*1e-9);
            status(c,"Workers delivered together. Inventory conserved.");
            return inventory_integrity(stock)&&(!cargo_capture||captured);
        }
    }
    fprintf(stderr,"Crowd timed out: %u/%u workers unloaded, HQ gained %llu.\n",count_unloaded,count,(unsigned long long)(quantity-before));
    return false;
}
// End-to-end optional real-client production diagnostic. All material is
// extracted through normal logistics, site visuals swap only after the actual
// construction task completes, and the recipe creates counted stock.
} // namespace veingine::examples::veinbash::client
