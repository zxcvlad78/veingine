#include "simulation/actors/mobility.hpp"
#include "simulation/anatomy.hpp"
#include "simulation/armor.hpp"
#include "simulation/surface/stain_runtime.hpp"
#include "simulation/combat_detail.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "content/content.hpp"
#include "simulation/world/map.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>

namespace veingine::examples::veinbash {
namespace combat_detail {
template<typename T> const T *get(const Combat *c,ecs::EcsEntity e,ecs::EcsComponent id){
    return static_cast<const T *>(ecs::ecs_get_const(c->world->ecs,e,id));
}
const Owner *actor(const Combat *c,ecs::EcsEntity e){
    const auto *a=get<Owner>(c,e,c->world->owner);
    return a&&world_motion(*c->world,e)&&ecs::ecs_has(c->world->ecs,a->owner,c->world->player)?a:nullptr;
}
const scene::Transform *position(const Combat *c,ecs::EcsEntity e){
    const auto *t=get<scene::Transform>(c,e,c->world->scene.local);
    return t&&isfinite(t->translation.x)&&isfinite(t->translation.y)&&isfinite(t->translation.z)?t:nullptr;
}
bool clear_cell(const TerrainMap *m,int64_t x,int64_t z){
    if(x<0||z<0||x>=map_columns(m)||z>=map_rows(m))return false;
    uint16_t cost{};
    return map_cell_cost(m,uint32_t(x)+uint32_t(z)*map_columns(m),&cost)&&cost;
}
// Exact grid supercover traversal of the straight attack segment. At a
// corner both side cells must be traversable, preventing corner clipping.
// The same map overlay as movement blocks walls, buildings, water and trees.
bool clear_segment(const TerrainMap *m,float x,float z,float tx,float tz){
    uint32_t first{},last{};
    if(!map_world_to_cell(m,x,z,&first)||!map_world_to_cell(m,tx,tz,&last))return false;
    const auto cols=map_columns(m);
    int64_t ix=first%cols,iz=first/cols;
    const int64_t ex=last%cols,ez=last/cols;
    if(!clear_cell(m,ix,iz))return false;
    const double size=map_cell_size(m);
    const double start_x=double(x)/size+cols*.5,start_z=double(z)/size+map_rows(m)*.5;
    const double dx=(double(tx)-x)/size,dz=(double(tz)-z)/size;
    const int sx=(dx>0)-(dx<0),sz=(dz>0)-(dz<0);
    const double step_x=sx?1/fabs(dx):INFINITY,step_z=sz?1/fabs(dz):INFINITY;
    double next_x=sx?(double(ix)+(sx>0?1:0)-start_x)/dx:INFINITY;
    double next_z=sz?(double(iz)+(sz>0?1:0)-start_z)/dz:INFINITY;
    while(ix!=ex||iz!=ez){
        if(ix==ex)next_x=INFINITY;
        if(iz==ez)next_z=INFINITY;
        if(next_x<next_z){
            ix+=sx;next_x+=step_x;
        }else if(next_z<next_x){
            iz+=sz;next_z+=step_z;
        }else{
            if(!isfinite(next_x)||!clear_cell(m,ix+sx,iz)||!clear_cell(m,ix,iz+sz))return false;
            ix+=sx;iz+=sz;next_x+=step_x;next_z+=step_z;
        }
        if(!clear_cell(m,ix,iz))return false;
    }
    return true;
}
bool within_strike(const TerrainMap *m,scene::Vec3 p,scene::Vec3 target,double range){
    const double dx=double(p.x)-target.x,dy=double(p.y)-target.y,dz=double(p.z)-target.z;
    return dx*dx+dy*dy+dz*dz<=range*range&&clear_segment(m,p.x,p.z,target.x,target.z);
}
struct Destination {
    const TerrainMap *map;
    scene::Vec3 target;
    double range;
    const uint32_t *failed{};
    uint32_t failed_count{};
};
bool valid_destination(void *opaque,float x,float z){
    const auto &d=*static_cast<const Destination *>(opaque);
    if(d.failed_count){
        uint32_t cell{};
        if(!map_world_to_cell(d.map,x,z,&cell))return false;
        for(uint32_t i=0;i<d.failed_count;++i)if(d.failed[i]==cell)return false;
    }
    float y{};
    return map_sample(d.map,x,z,&y)&&within_strike(d.map,{x,y,z},d.target,d.range);
}
bool valid_attack(const Attack *d){
    return d&&d->period_ns&&d->impact_ns&&d->impact_ns<=d->period_ns&&isfinite(d->damage)&&d->damage>0&&isfinite(d->reach)&&d->reach>0;
}
bool damage_profile_for(const Combat *c,ecs::EcsEntity actor,uint32_t *out){
    if(!out)return false;
    *out=UINT32_MAX;if(!c->profiles_by_prefab)return true;
    const auto *prefab=world_prefab(*c->world,actor);if(!prefab)return false;
    const auto index=uint32_t(prefab-c->world->content->prefabs);
    if(index>=c->world->content->prefab_count)return false;
    *out=c->profiles_by_prefab[index];return true;
}
bool typed_period_valid(const Combat *c,uint32_t profile,const Attack &attack){
    return profile==UINT32_MAX||(c->typed_step_ns&&attack.period_ns>=c->typed_step_ns);
}
double reach(const Combat *c,ecs::EcsEntity a,ecs::EcsEntity b,const Attack &d){
    return double(actor_collision_radius(*c->world,a))+d.reach+actor_collision_radius(*c->world,b);
}
bool stop_owned(Combat *c,ecs::EcsEntity e,CombatTask &t){
    const auto *m=get<MoveOrder>(c,e,c->world->movement);
    if(t.route.generation&&m&&(m->route == t.route)&&(m->authorized_owner == t.owner)){
        const auto *a=actor(c,e);
        // An invalidated owner is no longer authorized to issue Stop. The
        // movement system independently discards that stale route before
        // moving; combat must still retire its own task without failing.
        if(a&&actors_stop(c->actors,a->owner,&e,1)!=ACTORS_OK)return false;
    }
    t.route={};t.reserved_slot=UINT32_MAX;
    return true;
}
bool end(Combat *c,ecs::EcsEntity e,CombatTask &t,CombatPhase phase,CombatStatus status){
    if(!stop_owned(c,e,t))return false;
    t.phase=phase;t.status=status;t.elapsed_ns=t.retry_ns=0;
    return true;
}
uint64_t saturating_add(uint64_t a,uint64_t b){return b>UINT64_MAX-a?UINT64_MAX:a+b;}
void refresh_failed(CombatTask &t,const TerrainMap *map,scene::Vec3 target){
    if(!t.failed_count)return;
    const double x=double(target.x)-t.failed_origin.x,y=double(target.y)-t.failed_origin.y,z=double(target.z)-t.failed_origin.z;
    // Half a nav cell is the inherent spatial precision of a reserved
    // cell-center route. Once the target moves that far (or geometry
    // changes), the previous access snapshot/history is no longer useful.
    const double extent=map_cell_size(map)*.5;
    if(t.failed_revision!=map_revision(map)||x*x+y*y+z*z>=extent*extent)t.failed_count=0;
}
void remember_failed(CombatTask &t,const TerrainMap *map,scene::Vec3 target,uint32_t cell){
    if(cell>=map_cell_count(map))return;
    if(!t.failed_count){t.failed_origin=target;t.failed_revision=map_revision(map);}
    for(uint32_t i=0;i<t.failed_count;++i)if(t.failed_slots[i]==cell)return;
    if(t.failed_count==combat_failed_slot_limit){
        // Bounded recent history: keep the newest failures, so an exhausted
        // list cannot permanently forbid a valid destination.
        for(uint32_t i=1;i<t.failed_count;++i)t.failed_slots[i-1]=t.failed_slots[i];
        --t.failed_count;
    }
    t.failed_slots[t.failed_count++]=cell;
}
CombatStatus movement_status(ActorStatus status){
    switch(status){
    case ACTORS_OK:return COMBAT_OK;
    case ACTORS_NO_PATH:return COMBAT_NO_PATH;
    case ACTORS_OCCUPIED:return COMBAT_BLOCKED;
    case ACTORS_LIMIT:return COMBAT_LIMIT;
    default:return COMBAT_INVALID;
    }
}
bool advance(Combat *c,ecs::EcsEntity e,CombatTask &t,uint64_t dt,CombatVisible visible,void *context){
    if(t.phase==COMBAT_COMPLETE||t.phase==COMBAT_PAUSED)return true;
    const auto *a=actor(c,e);
    if(!a||(a->owner != t.owner)||!(world_health(*c->world,e)>0))return end(c,e,t,COMBAT_PAUSED,COMBAT_OWNER);
    const auto *definition=world_attack(*c->world,e);
    const auto *p=position(c,e);
    const auto *b=actor(c,t.target);
    const auto *target=position(c,t.target);
    if(!valid_attack(definition)||!p||!b||!target||(a->owner == b->owner)||
       (visible&&!visible(context,t.owner,t.target)))return end(c,e,t,COMBAT_PAUSED,COMBAT_TARGET_LOST);
    uint32_t profile{};
    if(!damage_profile_for(c,e,&profile)||!typed_period_valid(c,profile,*definition))return end(c,e,t,COMBAT_PAUSED,COMBAT_INVALID);
    if(!(world_health(*c->world,t.target)>0))return end(c,e,t,COMBAT_COMPLETE,COMBAT_OK);
    const auto *m=get<MoveOrder>(c,e,c->world->movement);
    if(!m)return false;
    // The old movement order cannot be resurrected after the dispatcher
    // replaced it. Arrival explicitly clears its route in actors_tick.
    if((!t.route.generation&&m->route.generation)||
       (t.route.generation&&(m->route != t.route)&&
        !((m->state==MOVE_ARRIVED||m->state==MOVE_STALE)&&!m->route.generation)))
        return end(c,e,t,COMBAT_PAUSED,COMBAT_INTERRUPTED);
    const auto range=reach(c,e,t.target,*definition);
    if(!isfinite(range)||range>FLT_MAX)return end(c,e,t,COMBAT_PAUSED,COMBAT_INVALID);
    const auto target_position=target->translation;
    if(within_strike(c->world->map,p->translation,target_position,range)){
        if(t.phase!=COMBAT_STRIKING){
            // Arrival tick was spent travelling. Begin an entirely new
            // strike interval at the real position and clear the pursuit.
            if(!stop_owned(c,e,t))return false;
            if(actors_stop(c->actors,t.owner,&e,1)!=ACTORS_OK)return false;
            t.phase=COMBAT_STRIKING;t.status=COMBAT_OK;t.elapsed_ns=t.retry_ns=0;t.progress={};
            t.failed_count=0;
            return true;
        }
        const uint64_t period=definition->period_ns,impact=definition->impact_ns;
        if(t.elapsed_ns>=period)t.elapsed_ns=0; // a changed live attack starts a new windup
        uint64_t hits=dt/period;
        const uint64_t remainder=dt%period,needed=period-t.elapsed_ns;
        // A complete cycle always contains one impact. For a partial cycle,
        // count crossing the authored hit phase, including wraparound,
        // rather than damaging at the end of the animation recovery.
        const uint64_t until_hit=t.elapsed_ns<impact?impact-t.elapsed_ns:needed+impact;
        if(remainder>=until_hit)++hits;
        t.elapsed_ns=remainder>=needed?remainder-needed:t.elapsed_ns+remainder;
        if(!hits)return true;
        // All actors eligible in this fixed interval contribute actual
        // impacts before anyone's HP changes. A lethal hit later in the
        // publication pass cannot retroactively suppress a simultaneous
        // strike by its victim.
        const double function=c->world->anatomy?anatomy_attack_scale(*c->world,e):1.0;
        if(!isfinite(function))return false;
        if(function<=0)return end(c,e,t,COMBAT_PAUSED,COMBAT_NO_ATTACK);
        if(c->hit_count>=c->hit_capacity||(profile!=UINT32_MAX&&hits!=1))return false;
        const uint64_t target_priority=world_arbitration_key(*c->world,t.target),attacker_priority=world_arbitration_key(*c->world,e);
        if(!target_priority||!attacker_priority)return false;
        c->hits[c->hit_count++]={t.target,target_priority,attacker_priority,double(hits)*definition->damage*function,profile};
        t.committed_hits=hits;
        return true;
    }
    // A moving target may invalidate a slot. Keep an actually progressing
    // route rather than rebuilding the shared field for every target step.
    if(mobility_immobile(*c->world,e)){t.elapsed_ns=0;t.phase=COMBAT_PURSUING;t.status=COMBAT_BLOCKED;return true;}
    const auto *map=c->world->map;
    refresh_failed(t,map,target_position);
    t.elapsed_ns=0;
    bool force_retry=false;
    if(t.route.generation&&(m->route == t.route)){
        float gx{},gz{};
        Destination d{map,target_position,range};
        const bool slot_valid=map_cell_center(map,t.reserved_slot,&gx,&gz)&&valid_destination(&d,gx,gz);
        if(slot_valid){
            // A legal geometric strike center can be newly occupied by a
            // real actor. Validate it when blocked or within the adjacent
            // cell approach distance. The combat access batch shares one
            // lazy spatial snapshot; distant travelling actors skip it.
            const double to_slot=hypot(double(gx)-p->translation.x,double(gz)-p->translation.z);
            const bool near_slot=to_slot<=double(map_cell_size(map))+actor_collision_radius(*c->world,e);
            if((m->state==MOVE_BLOCKED||near_slot)&&
               !actors_access_target_available(c->actors,e,target_position.x,target_position.z,float(range))){
                remember_failed(t,map,target_position,t.reserved_slot);
                force_retry=true;
            }else{
                // Do not reset the clock just because the solver changed its
                // state from BLOCKED to TRAVELLING. Real progress, not the
                // nominal route state, is the only reset condition.
                if(!actors_route_stalled(c->actors,e,dt,c->blocked_retry_ns,&t.progress)){
                    t.phase=COMBAT_PURSUING;
                    t.status=m->state==MOVE_BLOCKED?COMBAT_BLOCKED:m->state==MOVE_NO_PATH?COMBAT_NO_PATH:COMBAT_OK;
                    t.retry_ns=0;
                    return true;
                }
                remember_failed(t,map,target_position,t.reserved_slot);
                force_retry=true;
            }
        }
    }
    if(t.phase==COMBAT_STRIKING||(t.route.generation&&!m->route.generation&&
       (m->state==MOVE_ARRIVED||m->state==MOVE_STALE)))force_retry=true;
    t.retry_ns=force_retry?c->blocked_retry_ns:saturating_add(t.retry_ns,dt);
    if(t.retry_ns<c->blocked_retry_ns)return true;
    t.retry_ns=0;t.progress={};
    Destination d{map,target_position,range,t.failed_slots,t.failed_count};
    const auto status=actors_move_access_filtered(c->actors,t.owner,e,target_position.x,target_position.z,float(range),valid_destination,&d);
    if(status==ACTORS_OK){
        const auto *move=get<MoveOrder>(c,e,c->world->movement);
        if(!move||!move->route.generation||move->destination>=map_cell_count(map))return false;
        t.route=move->route;t.reserved_slot=move->destination;t.phase=COMBAT_PURSUING;t.status=COMBAT_OK;
        t.progress={};
        return true;
    }
    if(!stop_owned(c,e,t))return false;
    // Nothing remains reachable under this exclusion snapshot. On the next
    // authored retry interval revisit the actual positions rather than
    // permanently excluding them or looping in an unbounded same-tick retry.
    if((status==ACTORS_NO_PATH||status==ACTORS_OCCUPIED)&&t.failed_count)t.failed_count=0;
    t.phase=COMBAT_WAITING;t.status=movement_status(status);
    return true;
}
// Stable numeric accumulation order independent of the sparse task insertion
// order. In-place heapsort avoids qsort's implementation-dependent temporary
// allocation and recursion. We sort only actors whose impact phase was crossed,
// not the full population: grouping is deterministic even for mixed damage.
bool hit_less(const CombatHit &a,const CombatHit &b){
    if(a.target_priority!=b.target_priority)return a.target_priority<b.target_priority;
    return a.attacker_priority<b.attacker_priority;
}
bool apply_hits(Combat *c,bool &death,uint64_t tick){
    algorithm::heap_sort(c->hits,c->hit_count,hit_less);
    for(uint32_t first=0;first<c->hit_count;){
        const auto target=c->hits[first].target;
        uint32_t last=first+1;
        while(last<c->hit_count&&target==c->hits[last].target)++last;
        // All impacts were eligible in this fixed interval before vitality
        // changes. One staged target transaction owns its local consequences.
        auto *victim=static_cast<Health *>(ecs::ecs_get(c->world->ecs,target,c->world->health));
        if(!victim||!(victim->hp>0))return false;
        AnatomyImpactPlan plan{};bool fatal=false;
        if(!anatomy_plan_begin(*c->world,target,&plan))return false;
        const auto abort=[&](){armor_abort(c->armor);anatomy_plan_abort(*c->world,plan);return false;};
        if(!armor_begin(c->armor,target))return abort();
        double damage=0;
        for(uint32_t i=first;i<last;++i){
            const auto &hit=c->hits[i];AnatomyRegionRef region{};
            if(!isfinite(hit.damage)||!(hit.damage>0)||
               (plan.owner&&!anatomy_plan_select(*c->world,plan,hit.attacker_priority,hit.target_priority,tick,&region)))return abort();
            // Scalar-only authored data has its original explicit response;
            // it is not guessed to be a fabricated physical damage type.
            DamageImpact impact{hit.damage,hit.damage,0};
            if(hit.profile!=UINT32_MAX){
                // An authored anatomy with no remaining selectable region
                // has no physical typed target. No ghost vitality or injury.
                if(plan.owner&&!region.owner)continue;
                if(!armor_hit_begin(c->armor,region,plan.owner?&plan:nullptr)||!damage_resolve(c->damage,hit.profile,hit.damage,&impact,c->armor?armor_transmit:nullptr,c->armor)||
                   !armor_hit_end(c->armor))return abort();
            }
            AnatomyInjury injury{};
            if(region.owner&&!anatomy_plan_injure(*c->world,plan,region,impact.tissue,impact.joint,&injury))return abort();
            if(c->stains&&injury.fluid!=surface::no_fluid&&hit.profile!=UINT32_MAX){
                const double tissue_fraction=impact.tissue>0?impact.release_tissue/impact.tissue:0;
                const double joint_fraction=impact.joint>0?impact.release_joint/impact.joint:0;
                const double volume=injury.tissue_applied*injury.ul_per_tissue*tissue_fraction+
                    (injury.direct_cut?injury.cut_ul*joint_fraction:0);
                if(!isfinite(volume)||volume<0)return abort();
                const uint32_t ul=uint32_t(fmin(UINT32_MAX,floor(volume)));
                // Stage only, never publish before anatomy/vitality and the whole
                // successful fixed tick commit. No invented contact position.
                if(ul){const auto *p=position(c,target);if(!p||!stain_runtime_stage(c->stains,p->translation.x,p->translation.z,injury.fluid,ul))return abort();}
            }
            damage+=impact.vitality;
            if(!isfinite(damage))return abort();
        }
        if((plan.owner&&!anatomy_plan_preflight(*c->world,plan,&fatal))||!armor_preflight(c->armor))return abort();
        // Physical support-loss preflight may stage new ECS compositions.
        // Never reuse a borrowed Health address across structural preparation.
        victim=static_cast<Health *>(ecs::ecs_get(c->world->ecs,target,c->world->health));
        if(!victim||!(victim->hp>0))return abort();
        const bool lethal=fatal||damage>=victim->hp;
        // Preflight all regional/slot transitions before the fallible route
        // retirement; then publish one local payload and one vitality value.
        if(lethal){
            const auto *target_owner=actor(c,target);
            if(!target_owner||actors_stop(c->actors,target_owner->owner,&target,1)!=ACTORS_OK)return abort();
        }
        victim=static_cast<Health *>(ecs::ecs_get(c->world->ecs,target,c->world->health));
        if(!victim||!(victim->hp>0))return abort();
        if(!armor_preflight(c->armor)||(plan.owner&&!anatomy_plan_commit(*c->world,plan)))return abort();
        // All physical ground structure was staged before the final
        // preflight. Anatomy commit changes only existing payload/links;
        // the refreshed Durability and Health addresses stay valid.
        armor_commit(c->armor);
        if(lethal){
            victim->hp=0;death=true;
            c->hits[c->death_count++].target=target; // compact prefix of already consumed sorted hits
        }else if(damage>0)victim->hp=float(double(victim->hp)-damage);
        first=last;
    }
    return true;
}
bool finish_dead_tasks(Combat *c){
    ecs::EcsQuery q{};ecs::EcsBatch batch{};
    if(ecs::ecs_query_begin(c->world->ecs,{&c->task,1},{},&q)!=ecs::ECS_OK)return false;
    ecs::EcsStatus result{};
    while((result=ecs::ecs_query_next(&q,&batch))==ecs::ECS_OK){
        size_t stride{};
        auto *tasks=static_cast<CombatTask *>(ecs::ecs_batch_column(&batch,c->task,&stride));
        if(!tasks||stride!=sizeof(CombatTask))return false;
        for(uint32_t i=0;i<batch.count;++i){
            auto &t=tasks[i];
            if(t.phase==COMBAT_COMPLETE||t.phase==COMBAT_PAUSED)continue;
            const auto e=batch.entities[i];
            const auto *target=actor(c,t.target),*self=actor(c,e);
            // A mutual kill completes both accepted attacks; death with a
            // still-living enemy instead terminates the attacker's own task.
            if(target&&!(world_health(*c->world,t.target)>0)){
                if(!end(c,e,t,COMBAT_COMPLETE,COMBAT_OK))return false;
            }else if(!self||!(world_health(*c->world,e)>0)){
                if(!end(c,e,t,COMBAT_PAUSED,COMBAT_OWNER))return false;
            }
        }
    }
    return result==ecs::ECS_END;
}
} // namespace combat_detail
using namespace combat_detail;

Combat *combat_create(World *w,Actors *actors,uint64_t blocked_retry_ns,const DamageCatalog *catalog,uint64_t step_ns,StainRuntime *stains){
    if(!w||!w->ecs||!w->map||!w->content||!actors||!blocked_retry_ns||!w->max_entities||
       size_t(w->max_entities)>SIZE_MAX/sizeof(CombatHit))return nullptr;
    auto *c=static_cast<Combat *>(calloc(1,sizeof(Combat)));
    if(!c)return nullptr;
    c->world=w;c->actors=actors;c->hit_capacity=w->max_entities;c->blocked_retry_ns=blocked_retry_ns;
    if(catalog){if(!damage_catalog_valid(*catalog)){combat_destroy(c);return nullptr;}c->damage=*catalog;}
    bool typed=false;
    for(uint32_t i=0;i<w->content->prefab_count;++i)if(prefab_attack_damage_profile(w->content->prefabs[i])){typed=true;break;}
    if(typed){
        if(!step_ns||!c->damage.profile_count||size_t(w->content->prefab_count)>SIZE_MAX/sizeof(uint32_t)){combat_destroy(c);return nullptr;}
        c->profiles_by_prefab=static_cast<uint32_t *>(malloc(size_t(w->content->prefab_count)*sizeof(uint32_t)));
        if(!c->profiles_by_prefab){combat_destroy(c);return nullptr;}
        c->typed_step_ns=step_ns;c->stains=stains;
        for(uint32_t i=0;i<w->content->prefab_count;++i){
            const auto &prefab=w->content->prefabs[i];auto &profile=c->profiles_by_prefab[i];profile=UINT32_MAX;
            const auto *binding=prefab_attack_damage_profile(prefab);if(!binding)continue;
            const auto *attack=prefab_attack(prefab);
            if(!valid_attack(attack)||!prefab_motion(prefab)||!damage_profile_find(c->damage,binding->key,&profile)||!typed_period_valid(c,profile,*attack)){
                fprintf(stderr,"Invalid typed attack profile or sub-step cadence: %s (%s)\n",prefab.id,binding->key);
                combat_destroy(c);return nullptr;
            }
        }
    }
    c->hits=static_cast<CombatHit *>(malloc(size_t(c->hit_capacity)*sizeof(CombatHit)));
    if(!c->hits||ecs::ecs_register(w->ecs,{sizeof(CombatTask),alignof(CombatTask),ecs::ECS_SPARSE},&c->task)!=ecs::ECS_OK){
        combat_destroy(c);return nullptr;
    }
    return c;
}
bool combat_has_armor(const Combat *c){return c&&c->armor;}
bool combat_bind_armor(Combat *c,const EconomyDefinitions &e,InventoryLedger *stock,const ArmorConfig &config){
    return c&&!c->armor&&(!config.count||c->profiles_by_prefab)&&armor_create(*c->world,e,stock,config,c->damage,&c->armor);
}
void combat_destroy(Combat *c){if(c){armor_destroy(c->armor);free(c->profiles_by_prefab);free(c->hits);free(c);}}
CombatStatus combat_assign(Combat *c,ecs::EcsEntity owner,ecs::EcsEntity e,ecs::EcsEntity enemy,
                           CombatVisible visible,void *context){
    if(!c||(e == enemy))return COMBAT_INVALID;
    const auto *a=actor(c,e),*b=actor(c,enemy);
    if(!a||!(world_health(*c->world,e)>0)||(owner != a->owner))return COMBAT_OWNER;
    if(!b||!(world_health(*c->world,enemy)>0)||(owner == b->owner)||!position(c,e)||!position(c,enemy)||
       (visible&&!visible(context,owner,enemy)))return COMBAT_TARGET_LOST;
    const auto *def=world_attack(*c->world,e);
    if(!valid_attack(def)||(c->world->anatomy&&!(anatomy_attack_scale(*c->world,e)>0)))return COMBAT_NO_ATTACK;
    uint32_t profile{};
    if(!damage_profile_for(c,e,&profile)||!typed_period_valid(c,profile,*def))return COMBAT_INVALID;
    if(!isfinite(reach(c,e,enemy,*def))||reach(c,e,enemy,*def)>FLT_MAX)return COMBAT_INVALID;
    CombatTask previous{};
    const bool had=combat_task(c,e,&previous);
    // Reserve/create the order before replacing movement; restore the old
    // task transactionally if the validated actor cannot stop.
    const CombatTask task{owner,enemy,{},0,c->blocked_retry_ns,COMBAT_WAITING,COMBAT_OK};
    const auto result=had?ecs::ecs_set(c->world->ecs,e,c->task,&task):ecs::ecs_add(c->world->ecs,e,c->task,&task);
    if(result!=ecs::ECS_OK)return result==ecs::ECS_LIMIT||result==ecs::ECS_MEMORY?COMBAT_LIMIT:COMBAT_INVALID;
    if(actors_stop(c->actors,owner,&e,1)!=ACTORS_OK){
        if(had)ecs::ecs_set(c->world->ecs,e,c->task,&previous);
        else ecs::ecs_remove(c->world->ecs,e,c->task);
        return COMBAT_INVALID;
    }
    return COMBAT_OK;
}
CombatStatus combat_cancel(Combat *c,ecs::EcsEntity owner,ecs::EcsEntity e,bool stop_route){
    if(!c)return COMBAT_INVALID;
    const auto *a=actor(c,e);
    if(!a||(a->owner != owner))return COMBAT_OWNER;
    CombatTask t{};
    if(!combat_task(c,e,&t))return COMBAT_OK;
    // Current actor ownership authorizes cancellation of a stale inherited
    // task. Stop only that task's original route, never a new owner's route.
    if(stop_route&&!stop_owned(c,e,t))return COMBAT_INVALID;
    return ecs::ecs_remove(c->world->ecs,e,c->task)==ecs::ECS_OK?COMBAT_OK:COMBAT_INVALID;
}
bool combat_retire_dead_actor(Combat *c,ecs::EcsEntity e){
    if(!c||!ecs::ecs_alive(c->world->ecs,e)||world_alive(*c->world,e))return false;
    return !ecs::ecs_has(c->world->ecs,e,c->task)||ecs::ecs_remove(c->world->ecs,e,c->task)==ecs::ECS_OK;
}
bool combat_task(const Combat *c,ecs::EcsEntity e,CombatTask *out){
    if(!c||!out)return false;
    const auto *t=get<CombatTask>(c,e,c->task);
    if(!t)return false;
    *out=*t;return true;
}
bool combat_tick(Combat *c,uint64_t dt,CombatVisible visible,void *context,bool *death,uint64_t tick){
    if(death)*death=false;
    if(!c||!dt||(c->world->anatomy&&!tick)||(c->profiles_by_prefab&&dt!=c->typed_step_ns)||!actors_access_begin(c->actors))return false;
    bool killed=false;
    c->hit_count=0;c->death_count=0;
    ecs::EcsQuery q{};ecs::EcsBatch batch{};
    bool good=ecs::ecs_query_begin(c->world->ecs,{&c->task,1},{},&q)==ecs::ECS_OK;
    ecs::EcsStatus result{};
    while(good&&(result=ecs::ecs_query_next(&q,&batch))==ecs::ECS_OK){
        size_t stride{};
        auto *tasks=static_cast<CombatTask *>(ecs::ecs_batch_column(&batch,c->task,&stride));
        if(!tasks||stride!=sizeof(CombatTask)){good=false;break;}
        for(uint32_t i=0;i<batch.count&&good;++i){
            tasks[i].committed_hits=0;
            good=advance(c,batch.entities[i],tasks[i],dt,visible,context);
        }
    }
    good=good&&result==ecs::ECS_END;
    if(good&&c->hit_count)good=apply_hits(c,killed,tick)&&finish_dead_tasks(c);
    c->hit_count=0;
    actors_access_end(c->actors);
    if(good&&death)*death=killed;
    return good;
}
uint32_t combat_death_count(const Combat *c){return c?c->death_count:0;}
ecs::EcsEntity combat_death(const Combat *c,uint32_t index){return c&&index<c->death_count?c->hits[index].target:ecs::EcsEntity{};}
} // namespace veingine::examples::veinbash
