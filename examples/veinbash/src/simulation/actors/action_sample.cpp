#include "simulation/actors/action_sample.hpp"
#include "simulation/match/match.hpp"
#include "veingine/ecs/component.hpp"
#include <math.h>
namespace veingine::examples::veinbash {
namespace {
float progress(uint64_t elapsed,uint64_t period){return period?float(fmin(1.,double(elapsed)/period)):0;}
}
bool actor_action_sample_valid(const ActorActionSample &v){
    if(v.kind>ACTOR_ACTION_GROUND_PICKUP||(v.flags&~(ACTOR_ACTION_REPEATED|ACTOR_ACTION_COMMITTED))||
       !isfinite(v.phase)||v.phase<0||v.phase>1||!isfinite(v.face_x)||!isfinite(v.face_z))return false;
    // The small tolerance accounts for one normalized float rounding.
    if(double(v.face_x)*v.face_x+double(v.face_z)*v.face_z>1.000001)return false;
    if(v.kind!=ACTOR_ACTION_EXTRACT&&(v.tool!=inventory_no_item||(v.flags&ACTOR_ACTION_REPEATED)))return false;
    if(v.kind==ACTOR_ACTION_IDLE)return !v.flags&&v.phase==0&&v.face_x==0&&v.face_z==0;
    if(v.kind==ACTOR_ACTION_CONSTRUCT)return !v.flags&&v.phase==0;
    return true;
}
ecs::EcsEntity actor_action_construction(const Orders *orders,const Construction *construction,ecs::EcsEntity actor){
    OrderCommand command{};ConstructionTask task{};
    if(!orders_active_command(orders,actor,&command)||command.kind!=ORDER_CONSTRUCT||
       !construction_task(construction,command.target,&task)||task.worker!=actor||task.phase!=CONSTRUCTION_WORKING)return {};
    return command.target;
}
bool actor_action_observe(const World &w,ecs::EcsEntity actor,ecs::EcsEntity site,
                          const Logistics *logistics,const EconomyDefinitions *economy,const Combat *combat,const MatchRuntime *observation,
                          ActorActionObservation *out){
    if(!out||!world_motion(w,actor))return false;
    ActorActionObservation result{};auto &sample=result.sample;ecs::EcsEntity facing_target{};
    if(site.generation){sample.kind=ACTOR_ACTION_CONSTRUCT;result.target=site;}
    else if(logistics&&economy){
        LogisticsTask task{};
        if(match_observed_logistics(observation,logistics,actor,&task)){
            const bool committed=task.commit.tick&&task.commit.tick==logistics_tick_id(logistics)&&task.commit.amount;
            const bool extracting=committed?task.commit.kind==LOGISTICS_COMMIT_EXTRACT:task.phase==LOGISTICS_EXTRACTING;
            const bool loading=committed?task.commit.kind==LOGISTICS_COMMIT_PICKUP:task.phase==LOGISTICS_LOADING;
            const bool delivering=committed?task.commit.kind==LOGISTICS_COMMIT_DROP:task.phase==LOGISTICS_DELIVERING;
            if(extracting&&task.deposit_index<economy->deposit_count){
                const auto &deposit=economy->deposits[task.deposit_index];
                sample.kind=ACTOR_ACTION_EXTRACT;sample.tool=deposit.required_tool;result.target=task.deposit;
                const bool ground_contact=committed&&task.phase==LOGISTICS_PICKING_GROUND;
                sample.phase=ground_contact?1.f:progress(task.elapsed_ns,deposit.work_ns);
                sample.flags=(committed?ACTOR_ACTION_COMMITTED:0u)|
                    (!ground_contact&&task.commit.kind==LOGISTICS_COMMIT_EXTRACT&&task.commit.tick?ACTOR_ACTION_REPEATED:0u);
                result.extracting=task.phase==LOGISTICS_EXTRACTING;
            }else if(LogisticsGroundAction ground{};logistics_ground_action(logistics,actor,&ground)){
                sample.kind=ACTOR_ACTION_GROUND_PICKUP;result.target=ground.target;
                result.ground_target_valid=true;result.ground_x=ground.x;result.ground_z=ground.z;
                // Maintain source-facing direction; the authored ground anchor
                // is lateral/forward, not a new aim target.
                facing_target=task.deposit;
                if(!ground.contact||ground.contact>ground.duration||task.deposit_index>=economy->deposit_count)return false;
                result.ground_tool=economy->deposits[task.deposit_index].required_tool;result.ground_resource=task.resource;
                result.ground_slot=ground.primary_slot;
                result.ground_contact_phase=progress(ground.contact,ground.duration);
                sample.phase=progress(ground.elapsed,ground.duration);
                if(ground.elapsed<ground.duration&&sample.phase==1.f)sample.phase=nextafterf(1.f,0.f);
                sample.flags=ground.committed?ACTOR_ACTION_COMMITTED:0u;
            }else if(loading||delivering){
                sample.kind=loading?ACTOR_ACTION_PICKUP:ACTOR_ACTION_DROP;
                result.target=loading?task.deposit:task.storage;
                sample.phase=progress(task.elapsed_ns,economy->handling_ns);
                sample.flags=committed?ACTOR_ACTION_COMMITTED:0u;
            }
        }
    }
    if(combat){
        CombatTask task{};
        if(match_observed_combat(observation,combat,actor,&task)&&(task.phase==COMBAT_STRIKING||task.committed_hits)){
            const auto *weapon=world_attack(w,actor);
            if(!weapon||!weapon->period_ns)return false;
            sample={};sample.kind=ACTOR_ACTION_STRIKE;result.target=task.target;result.extracting=false;result.ground_target_valid=false;facing_target={};
            sample.phase=progress(task.committed_hits?weapon->impact_ns:task.elapsed_ns,weapon->period_ns);
            sample.flags=task.committed_hits?ACTOR_ACTION_COMMITTED:0u;
        }
    }
    if(!facing_target.generation)facing_target=result.target;
    if(facing_target.generation){
        const auto *body=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,actor,w.scene.local));
        const auto *target=static_cast<const scene::Transform *>(ecs::ecs_get_const(w.ecs,facing_target,w.scene.local));
        if(!body)return false;
        if(target){
            const double x=double(target->translation.x)-body->translation.x,z=double(target->translation.z)-body->translation.z;
            const double distance=hypot(x,z);
            if(!isfinite(distance))return false;
            if(distance>0){sample.face_x=float(x/distance);sample.face_z=float(z/distance);}
        }
    }
    if(!actor_action_sample_valid(sample))return false;
    *out=result;return true;
}
}
