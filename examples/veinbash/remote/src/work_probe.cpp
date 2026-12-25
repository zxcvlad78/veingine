#include "work_probe.hpp"
#include <math.h>
#include <stdio.h>
#include <string.h>
namespace veingine::examples::veinbash::remote {
namespace s=server;
namespace {
bool equipped(const s::Projection &p,const s::ProjectedEntity &actor,uint32_t tool){
    if(tool==inventory_no_tool)return true;
    uint32_t n{};const auto *rows=s::projection_equipment_rows(p,actor,&n);
    for(uint32_t i=0;i<n;++i)if(rows[i].resource==tool)return true;
    return false;
}
bool capture_phase(View &v,const char *prefix,const char *phase){
    if(!prefix)return false;
    char path[4096]{};const int n=snprintf(path,sizeof(path),"%s.%s.bmp",prefix,phase);
    return n>0&&size_t(n)<sizeof(path)&&view_capture(v,path);
}
}
bool work_probe_open(WorkProbe *p,const ClientAssets &assets){
    const auto *content=client_content(assets);
    const auto *economy=client_economy(assets);const auto *cfg=client_match_config(assets);
    char error[256]{};
    return p&&content&&economy&&cfg&&economy_resolve(*economy,*content,&p->economy,cfg->economy_bytes,error,sizeof(error));
}
void work_probe_close(WorkProbe *p){if(p){economy_definitions_destroy(&p->economy);*p={};}}
bool work_probe_tick(WorkProbe &probe,View &v,s::RemoteService *client,const s::Projection &p,const PlacementInput &placement,uint64_t *selection){
    if(!selection||!client)return false;
    const auto *content=client_content(v.assets->client);const auto *cfg=client_config(v.assets->client);
    if(probe.mobility&&!probe.zero_verified){
        for(uint32_t i=0;i<p.count;++i){
            const auto &row=p.current[i];if(!row.owned||!row.movable||row.effective_speed!=0)continue;
            probe.zero_actor=row.id;*selection=row.id;
            v.x=row.transform.translation.x;v.z=row.transform.translation.z;v.height=cfg->min_height;return true;
        }
        return false;
    }
    if(!probe.actor){
        const auto *hq=placement_headquarters(placement,p);if(!hq)return false;
        double best=INFINITY;
        for(uint32_t i=0;i<p.count;++i){
            const auto &actor=p.current[i];if(!actor.owned||!actor.movable||actor.effective_speed<=0)continue;
            uint32_t definition{};
            if(!content_find_actor(*content,actor.render.prefab,&definition))return false;
            const auto &skin=v.assets->client.skins[definition];if(!skin.rig.generation)continue;
            for(uint32_t j=0;j<p.deposit_count;++j){
                const auto &deposit=p.deposits[j];
                if(!deposit.render.remaining||deposit.render.deposit>=probe.economy.deposit_count||
                   !actor_visual_cargo_asset(skin,deposit.render.resource))continue;
                const auto &def=probe.economy.deposits[deposit.render.deposit];
                if(!equipped(p,actor,def.required_tool))continue;
                const auto &x=actor.transform.translation,&y=deposit.transform.translation,&z=hq->transform.translation;
                const double distance=hypot(double(x.x)-y.x,double(x.z)-y.z)+hypot(double(z.x)-y.x,double(z.z)-y.z);
                if(distance<best){
                    best=distance;probe.actor=actor.id;probe.source=deposit.id;probe.home=hq->id;
                    probe.resource=deposit.render.resource;probe.tool=def.required_tool;probe.initial_remaining=deposit.render.remaining;
                }
            }
        }
        if(!probe.actor||probe.resource>=content->resource_count)return false;
        probe.initial_speed=s::projection_find(p,probe.actor)->effective_speed;
        printf("REMOTE_WORK_SELECTED actor=%llu source=%llu home=%llu resource=%s\n",(unsigned long long)probe.actor,
            (unsigned long long)probe.source,(unsigned long long)probe.home,content->resources[probe.resource]->id);fflush(stdout);
    }
    const auto *actor=s::projection_find(p,probe.actor);
    if(!actor||!actor->owned)return false;
    *selection=probe.actor;
    // Diagnostic camera follows actual selected visible actor, using authored
    // minimum RTS zoom. No transform is written to the simulation.
    v.x=actor->transform.translation.x;v.z=actor->transform.translation.z;v.height=cfg->min_height;
    const char *key=content->resources[probe.resource]->id;
    if(!probe.stock_requested){
        if(!s::remote_stock_request(client,probe.home,key))return false;
        probe.stock_requested=true;return true;
    }
    if(!probe.issued){
        const auto status=s::remote_stock_result(client);
        if(status.state==s::RemoteStockState::denied||status.state==s::RemoteStockState::abandoned)return false;
        if(status.state!=s::RemoteStockState::ready)return true;
        if(status.building!=probe.home||strcmp(status.resource,key))return false;
        probe.initial_stock=status.quantity;
        printf("REMOTE_WORK_STOCK base=%llu tick=%llu\n",(unsigned long long)status.quantity,(unsigned long long)status.tick);fflush(stdout);
        PortableOrderRequest order{};order.actor=probe.actor;order.source=probe.source;order.target=probe.home;
        strcpy(order.key,order_key(ORDER_GATHER));
        if(!s::remote_order(client,order,&probe.sequence))return false;
        probe.issued=true;
        printf("REMOTE_WORK_QUEUED sequence=%llu\n",(unsigned long long)probe.sequence);fflush(stdout);
    }
    const auto order=s::remote_order_result(client,probe.sequence).state;
    if(order==s::RemoteOrderState::rejected||order==s::RemoteOrderState::abandoned)return false;
    if(probe.unloaded&&!probe.final_requested){
        if(!s::remote_stock_request(client,probe.home,key))return false;
        probe.final_requested=true;
    }else if(probe.final_requested){
        const auto result=s::remote_stock_result(client);
        if(result.state==s::RemoteStockState::denied||result.state==s::RemoteStockState::abandoned)return false;
        if(result.state==s::RemoteStockState::ready){
            if(result.building!=probe.home||strcmp(result.resource,key)||result.quantity<=probe.initial_stock)return false;
            const auto *source=s::projection_find_deposit(p,probe.source);
            if(source&&source->render.remaining>=probe.initial_remaining)return false;
            if(probe.mobility&&(!probe.zero_verified||!(probe.loaded_speed>0&&probe.loaded_speed<probe.initial_speed)||
               probe.unloaded_speed!=probe.initial_speed))return false;
            if(probe.mobility)printf("REMOTE_MOBILITY_WORK actor=%llu initial=%.5f carried=%.5f unloaded=%.5f zero_actor=%llu PASS\n",
                (unsigned long long)probe.actor,double(probe.initial_speed),double(probe.loaded_speed),double(probe.unloaded_speed),(unsigned long long)probe.zero_actor);
            probe.complete=true;
            printf("REMOTE_WORK_DELIVERED actor=%llu source=%llu resource=%s before=%llu after=%llu tick=%llu\n",
                (unsigned long long)probe.actor,(unsigned long long)probe.source,key,
                (unsigned long long)probe.initial_stock,(unsigned long long)result.quantity,(unsigned long long)result.tick);
        }
    }
    return true;
}
bool work_probe_observe(WorkProbe &probe,View &v,s::RemoteService *client,const s::Projection &p,const char *capture){
    if(probe.mobility&&probe.zero_actor&&!probe.zero_verified){
        const auto *row=s::projection_find(p,probe.zero_actor);
        const auto *pose=row?view_presented_pose(v,p,uint32_t(row-p.current)):nullptr;ActorVisualStats stats{};
        if(!row||row->effective_speed!=0||!pose||pose->translation.x!=row->transform.translation.x||
           pose->translation.z!=row->transform.translation.z||!view_visual_stats(v,p,row->id,&stats)||stats.walking||
           !v.hud.presented||v.hud.presented_selection!=row->id||!capture_phase(v,capture,"zero"))return false;
        probe.zero_verified=true;printf("REMOTE_MOBILITY_ZERO actor=%llu speed=0 exact_pose=1 idle=1 PASS\n",(unsigned long long)row->id);
        return true;
    }
    if(!probe.issued||s::remote_order_result(client,probe.sequence).state!=s::RemoteOrderState::reconciled)return true;
    const auto *row=s::projection_find(p,probe.actor);ActorVisualStats actual{};
    if(!row||!view_visual_stats(v,p,probe.actor,&actual))return false;
    const auto &skin=v.assets->client.skins[v.proxies[row-p.current].definition];
    // Observe actual projected action, mesh and owned aggregate stock, never
    // a fabricated private task. Periodic test log distinguishes missed
    // short presentation phases from an actual stalled native route.
    const auto *cfg=client_match_config(v.assets->client);const uint64_t interval=UINT64_C(5000000000)/cfg->step_ns;
    if(!probe.last_progress||p.tick-probe.last_progress>=interval){
        const auto *home=s::projection_find(p,probe.home);const auto &pos=row->transform.translation;
        printf("REMOTE_WORK_PROGRESS tick=%llu action=%u cargo=%u clip=%u walk=%u x=%.3f z=%.3f stock=%llu\n",
            (unsigned long long)p.tick,unsigned(row->action.kind),unsigned(actual.cargo),actual.clip,unsigned(actual.walking),double(pos.x),double(pos.z),
            (unsigned long long)(home&&home->has_stock?home->stock.units:0));fflush(stdout);probe.last_progress=p.tick;
    }
    bool work_clip=false;
    if(probe.tool==inventory_no_tool)work_clip=actual.clip==skin.handle_clip;
    else for(uint32_t i=0;i<skin.wearable_count;++i)
        if(skin.wearables[i].resource==probe.tool&&skin.wearables[i].work_clip==actual.clip){work_clip=true;break;}
    if(!probe.extract&&row->action.kind==ACTOR_ACTION_EXTRACT&&work_clip&&!actual.walking){
        if(!capture_phase(v,capture,"extract"))return false;
        probe.extract=true;printf("REMOTE_WORK_EXTRACT actor=%llu phase=%.4f clip=%u\n",(unsigned long long)probe.actor,double(row->action.phase),actual.clip);
    }
    if(!probe.cargo&&row->action.cargo==probe.resource&&actual.cargo&&actual.walking){
        if(!view_capture(v,capture))return false;
        probe.loaded_speed=row->effective_speed;probe.cargo=true;printf("REMOTE_WORK_CARGO actor=%llu resource=%u walk=1\n",(unsigned long long)probe.actor,probe.resource);
    }
    if(probe.mobility&&probe.cargo&&!probe.drop&&row->action.kind==ACTOR_ACTION_DROP)
        printf("REMOTE_MOBILITY_DROP_SAMPLE tick=%llu phase=%.4f clip=%u expected=%u walking=%u speed=%.5f\n",
            (unsigned long long)p.tick,double(row->action.phase),actual.clip,skin.handle_clip,unsigned(actual.walking),double(row->effective_speed));
    if(probe.cargo&&!probe.drop&&row->action.kind==ACTOR_ACTION_DROP&&actual.clip==skin.handle_clip&&!actual.walking){
        if(!capture_phase(v,capture,"drop"))return false;
        probe.drop=true;printf("REMOTE_WORK_DROP actor=%llu phase=%.4f clip=%u\n",(unsigned long long)probe.actor,double(row->action.phase),actual.clip);
    }
    if(probe.extract&&probe.cargo&&probe.drop&&!probe.unloaded&&row->action.cargo==inventory_no_item&&!actual.cargo){
        if(!capture_phase(v,capture,"unloaded"))return false;
        probe.unloaded_speed=row->effective_speed;probe.unloaded=true;printf("REMOTE_WORK_UNLOADED actor=%llu\n",(unsigned long long)probe.actor);
    }
    return true;
}
}
