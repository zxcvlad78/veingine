#include "command_input.hpp"
#include <stdio.h>
#include <string.h>
namespace veingine::examples::veinbash::remote {
HudAction keyboard_action(const ClientConfig &cfg,SDL_Scancode scancode){
    if(scancode==SDL_SCANCODE_UNKNOWN)return HUD_ACTION_COUNT;
    for(uint32_t i=0;i<cfg.action_count&&i<HUD_ACTION_COUNT;++i){
        const auto action=cfg.action_order[i];if(action>=HUD_ACTION_COUNT)continue;
        const auto &meta=cfg.actions[action];
        if(meta.present&&meta.keyboard&&SDL_GetScancodeFromName(meta.hint)==scancode)return action;
    }
    return HUD_ACTION_COUNT;
}
bool issue_actor_order(server::RemoteService *client,OrderKind kind,PortableOrderRequest &request,uint64_t *seq){
    const auto *key=order_key(kind);if(!key||strlen(key)>=sizeof(request.key))return false;
    strcpy(request.key,key);return server::remote_order(client,request,seq);
}
bool command_action(CommandInput &input,const EconomyContent &economy,const server::Projection &p,server::RemoteService *client,uint64_t selection,HudAction action,char *message,size_t cap){
    if(!message||!cap)return false;
    const HudModel model{selection,0,&input.placement,&input.haul,&input.production,input.mode,nullptr};
    bool global{};const auto mask=hud_capabilities(p,economy,model,&global);
    if(!(mask&hud_action_bit(action))&&!(action==HUD_BUILD&&global)){snprintf(message,cap,"No current capability for this selection");return false;}
    if(action==HUD_FOUND||action==HUD_BUILD){
        if(!placement_begin(input.placement,action==HUD_FOUND?PlacementMode::headquarters:PlacementMode::site))return false;
        input.mode=HUD_ACTION_COUNT;snprintf(message,cap,"%s | choose ground; repeat Build to cycle",placement_prefab(input.placement));return true;
    }
    input.placement.mode=PlacementMode::none;
    if(action==HUD_MOVE||action==HUD_HAUL||action==HUD_ATTACK||action==HUD_GATHER||action==HUD_CONSTRUCT){
        input.mode=action;
        const char *hint=action==HUD_MOVE?"Move: choose terrain":action==HUD_HAUL?"Haul: choose owned delivery building":
            action==HUD_ATTACK?"Attack: choose visible hostile actor":action==HUD_GATHER?"Gather: choose visible resource":"Construct: choose owned unfinished site";
        snprintf(message,cap,"%s",hint);return true;
    }
    input.mode=HUD_ACTION_COUNT;
    if(action==HUD_STOP){
        PortableOrderRequest request{};request.actor=selection;
        if(!issue_actor_order(client,ORDER_STOP,request,&input.latest_order)){snprintf(message,cap,"Stop not queued");return false;}
        snprintf(message,cap,"Stop queued for authority");return true;
    }
    ProductionAction kind{};
    switch(action){
    case HUD_RECIPE:kind=ProductionAction::select_recipe;break;
    case HUD_START_RECIPE:kind=ProductionAction::start_recipe;break;
    case HUD_TRAIN:kind=ProductionAction::select_recruitment;break;
    case HUD_START_TRAIN:kind=ProductionAction::start_recruitment;break;
    case HUD_CANCEL_TRAIN:kind=ProductionAction::cancel_recruitment;break;
    default:return false;
    }
    PortableProductionRequest request{};const char *choice{};
    const auto result=production_input(input.production,economy,p,selection,kind,&request,&choice);
    if(result==ProductionStatus::chosen){snprintf(message,cap,"Production selected: %s",choice);return true;}
    if(result==ProductionStatus::ready&&server::remote_production(client,request,&input.latest_order)){
        snprintf(message,cap,"Production queued: %s %s",request.key,request.choice);return true;
    }
    snprintf(message,cap,"Production not queued");return false;
}
bool command_target(CommandInput &input,const server::Projection &p,server::RemoteService *client,uint64_t selection,uint64_t *delivery,const ContextOrderPick &target,char *message,size_t cap){
    if(!message||!cap||!delivery)return false;
    auto pick=target;
    if(input.mode==HUD_MOVE){pick.own=pick.hostile=pick.deposit=0;pick.haul=false;}
    else if(input.mode==HUD_HAUL){pick.haul=true;pick.hostile=pick.deposit=0;}
    else if(input.mode==HUD_ATTACK){
        pick.own=pick.deposit=0;pick.haul=false;pick.ground=false;
        if(!pick.hostile){snprintf(message,cap,"Choose visible hostile actor");return false;}
    }else if(input.mode==HUD_GATHER){
        pick.own=pick.hostile=0;pick.haul=false;pick.ground=false;
        if(!pick.deposit){snprintf(message,cap,"Choose visible finite resource");return false;}
    }else if(input.mode==HUD_CONSTRUCT){
        pick.hostile=pick.deposit=0;pick.haul=false;pick.ground=false;
        const auto *site=server::projection_find(p,pick.own);
        if(!site||!site->owned||!site->building||site->finished){snprintf(message,cap,"Choose owned unfinished site");return false;}
    }
    PortableOrderRequest request{};const auto result=context_order(p,selection,input.haul,delivery,pick,&request);
    if(result==ContextOrderStatus::ready&&server::remote_order(client,request,&input.latest_order)){
        snprintf(message,cap,"Order queued: %s",request.key);input.mode=HUD_ACTION_COUNT;
        if(pick.haul&&input.haul.content)haul_select(input.haul,*input.haul.content,p,input.haul.source,false);
        return true;
    }
    const char *why="Order not queued; select owned movable actor";
    if(result==ContextOrderStatus::stock)why="Choose sampled source stock, then worker and different owned delivery";
    else if(result==ContextOrderStatus::delivery)why="Choose owned delivery building, then worker and resource";
    else if(result==ContextOrderStatus::ground)why="Choose valid terrain";
    else if(result==ContextOrderStatus::target)why="Target no longer visible";
    snprintf(message,cap,"%s",why);return false;
}
}
