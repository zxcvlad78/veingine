#include "combat.hpp"
#include "content.hpp"
#include "map.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <float.h>
#include <math.h>
#include <stdlib.h>

namespace veingine::examples::veinbash {
struct CombatHit { ecs::EcsEntity target; uint32_t attacker_index; double damage; };
struct Combat {
    World *world;
    Actors *actors;
    ecs::EcsComponent task;
    // At most one accumulated impact per attacking entity per fixed tick.
    // Allocate against the world's hard entity limit once, never during tick.
    CombatHit *hits;
    uint32_t hit_count, hit_capacity;
    uint64_t blocked_retry_ns;
};
namespace {
bool same(ecs::EcsEntity a,ecs::EcsEntity b){return a.index==b.index&&a.generation==b.generation;}
bool same(RouteHandle a,RouteHandle b){return a.index==b.index&&a.generation==b.generation;}
template<typename T> const T *get(const Combat *c,ecs::EcsEntity e,ecs::EcsComponent id){
    return static_cast<const T *>(ecs::ecs_get_const(c->world->ecs,e,id));
}
const Actor *actor(const Combat *c,ecs::EcsEntity e){
    const auto *a=get<Actor>(c,e,c->world->actor);
    return a&&a->definition<c->world->content->actor_count&&ecs::ecs_has(c->world->ecs,a->owner,c->world->player)?a:nullptr;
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
bool valid_attack(const ActorDef &d){
    return d.attack_period_ns&&d.attack_impact_ns&&d.attack_impact_ns<=d.attack_period_ns&&isfinite(d.attack_damage)&&d.attack_damage>0&&
        isfinite(d.attack_reach)&&d.attack_reach>0;
}
double reach(const Combat *c,const Actor &a,const Actor &b){
    const auto &d=c->world->content->actors[a.definition];
    return double(d.radius)+d.attack_reach+c->world->content->actors[b.definition].radius;
}
bool stop_owned(Combat *c,ecs::EcsEntity e,CombatTask &t){
    const auto *m=get<MoveOrder>(c,e,c->world->movement);
    if(t.route.generation&&m&&same(m->route,t.route)&&same(m->authorized_owner,t.owner)){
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
bool progressing(Combat *c,ecs::EcsEntity e,CombatTask &t,const ActorDef &d){
    const auto revision=map_revision(c->world->map);
    if(t.route_revision!=revision){
        t.route_revision=revision;t.best_rank=UINT64_MAX;t.best_detour_goal=UINT32_MAX;t.stalled_ns=0;
    }
    RouteProgress p{};
    if(!actors_route_progress(c->actors,e,&p))return false;
    // Rank is monotone along the real tree, including winding routes and
    // their branches; distance resolves progress within the same cell/rank.
    // Require a fraction of attainable travel during the retry interval
    // (capped by cell precision), so roundoff and small repeated sidesteps
    // cannot reset the timer indefinitely.
    const double threshold=fmax(DBL_EPSILON,fmin(double(map_cell_size(c->world->map))*.25,
        double(d.speed)*double(c->blocked_retry_ns)*1e-9*.25));
    bool improved=false;
    if(p.rank<t.best_rank){
        t.best_rank=p.rank;t.best_distance=p.metres;
        // A genuine new global low earns a new retained-detour epoch; simply
        // changing/clearing a local goal does not grant another timeout.
        t.best_detour_goal=UINT32_MAX;
        improved=true;
    }else if(p.rank==t.best_rank&&t.best_distance-p.metres>=threshold){
        t.best_distance=p.metres;improved=true;
    }
    if(p.detour_steps){
        if(t.best_detour_goal==UINT32_MAX){
            t.best_detour_goal=p.detour_goal;
            t.best_detour_steps=p.detour_steps;t.best_detour_distance=p.detour_metres;
            // Capturing the baseline is not itself movement.
        }else if(t.best_detour_goal==p.detour_goal&&
                 (p.detour_steps<t.best_detour_steps||
                  (p.detour_steps==t.best_detour_steps&&t.best_detour_distance-p.detour_metres>=threshold))){
            t.best_detour_steps=p.detour_steps;t.best_detour_distance=p.detour_metres;improved=true;
        }
    }
    return improved;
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
    if(!a||!same(a->owner,t.owner)||!(a->hp>0))return end(c,e,t,COMBAT_PAUSED,COMBAT_OWNER);
    const auto &definition=c->world->content->actors[a->definition];
    const auto *p=position(c,e);
    const auto *b=actor(c,t.target);
    const auto *target=position(c,t.target);
    if(!valid_attack(definition)||!p||!b||!target||same(a->owner,b->owner)||
       (visible&&!visible(context,t.owner,t.target)))return end(c,e,t,COMBAT_PAUSED,COMBAT_TARGET_LOST);
    if(!(b->hp>0))return end(c,e,t,COMBAT_COMPLETE,COMBAT_OK);
    const auto *m=get<MoveOrder>(c,e,c->world->movement);
    if(!m)return false;
    // The old movement order cannot be resurrected after the dispatcher
    // replaced it. Arrival explicitly clears its route in actors_tick.
    if((!t.route.generation&&m->route.generation)||
       (t.route.generation&&!same(m->route,t.route)&&
        !((m->state==MOVE_ARRIVED||m->state==MOVE_STALE)&&!m->route.generation)))
        return end(c,e,t,COMBAT_PAUSED,COMBAT_INTERRUPTED);
    const auto range=reach(c,*a,*b);
    if(!isfinite(range)||range>FLT_MAX)return end(c,e,t,COMBAT_PAUSED,COMBAT_INVALID);
    const auto target_position=target->translation;
    if(within_strike(c->world->map,p->translation,target_position,range)){
        if(t.phase!=COMBAT_STRIKING){
            // Arrival tick was spent travelling. Begin an entirely new
            // strike interval at the real position and clear the pursuit.
            if(!stop_owned(c,e,t))return false;
            if(actors_stop(c->actors,t.owner,&e,1)!=ACTORS_OK)return false;
            t.phase=COMBAT_STRIKING;t.status=COMBAT_OK;t.elapsed_ns=t.retry_ns=t.stalled_ns=0;
            t.failed_count=0;
            return true;
        }
        const uint64_t period=definition.attack_period_ns,impact=definition.attack_impact_ns;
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
        if(c->hit_count>=c->hit_capacity)return false;
        c->hits[c->hit_count++]={t.target,e.index,double(hits)*definition.attack_damage};
        return true;
    }
    // A moving target may invalidate a slot. Keep an actually progressing
    // route rather than rebuilding the shared field for every target step.
    const auto *map=c->world->map;
    refresh_failed(t,map,target_position);
    t.elapsed_ns=0;
    bool force_retry=false;
    if(t.route.generation&&same(m->route,t.route)){
        float gx{},gz{};
        Destination d{map,target_position,range};
        const bool slot_valid=map_cell_center(map,t.reserved_slot,&gx,&gz)&&valid_destination(&d,gx,gz);
        if(slot_valid){
            // A legal geometric strike center can be newly occupied by a
            // real actor. Validate it when blocked or within the adjacent
            // cell approach distance. The combat access batch shares one
            // lazy spatial snapshot; distant travelling actors skip it.
            const double to_slot=hypot(double(gx)-p->translation.x,double(gz)-p->translation.z);
            const bool near_slot=to_slot<=double(map_cell_size(map))+definition.radius;
            if((m->state==MOVE_BLOCKED||near_slot)&&
               !actors_access_target_available(c->actors,e,target_position.x,target_position.z,float(range))){
                remember_failed(t,map,target_position,t.reserved_slot);
                force_retry=true;
            }else{
                // Do not reset the clock just because the solver changed its
                // state from BLOCKED to TRAVELLING. Real progress, not the
                // nominal route state, is the only reset condition.
                t.stalled_ns=progressing(c,e,t,definition)?0:saturating_add(t.stalled_ns,dt);
                if(t.stalled_ns<c->blocked_retry_ns){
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
    t.retry_ns=t.stalled_ns=0;
    Destination d{map,target_position,range,t.failed_slots,t.failed_count};
    const auto status=actors_move_access_filtered(c->actors,t.owner,e,target_position.x,target_position.z,float(range),valid_destination,&d);
    if(status==ACTORS_OK){
        const auto *move=get<MoveOrder>(c,e,c->world->movement);
        if(!move||!move->route.generation||move->destination>=map_cell_count(map))return false;
        t.route=move->route;t.reserved_slot=move->destination;t.phase=COMBAT_PURSUING;t.status=COMBAT_OK;
        t.route_revision=map_revision(map);t.best_rank=UINT64_MAX;t.best_detour_goal=UINT32_MAX;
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
    if(a.target.index!=b.target.index)return a.target.index<b.target.index;
    if(a.target.generation!=b.target.generation)return a.target.generation<b.target.generation;
    return a.attacker_index<b.attacker_index;
}
void hit_swap(CombatHit &a,CombatHit &b){const CombatHit tmp=a;a=b;b=tmp;}
void sift_hits(CombatHit *hits,uint32_t root,uint32_t count){
    while(root<count/2){
        uint32_t child=root*2+1;
        if(child+1<count&&hit_less(hits[child],hits[child+1]))++child;
        if(!hit_less(hits[root],hits[child]))return;
        hit_swap(hits[root],hits[child]);root=child;
    }
}
void sort_hits(CombatHit *hits,uint32_t count){
    for(uint32_t i=count/2;i>0;--i)sift_hits(hits,i-1,count);
    for(uint32_t end=count;end>1;--end){
        hit_swap(hits[0],hits[end-1]);
        sift_hits(hits,0,end-1);
    }
}
bool apply_hits(Combat *c){
    sort_hits(c->hits,c->hit_count);
    for(uint32_t first=0;first<c->hit_count;){
        const auto target=c->hits[first].target;
        double damage=0;
        uint32_t last=first;
        do{damage+=c->hits[last++].damage;}while(last<c->hit_count&&same(target,c->hits[last].target));
        // No structural mutation or other HP writer is permitted inside the
        // fixed combat interval, so this is the same live target all these
        // attacks were evaluated against. A target is written exactly once.
        auto *victim=static_cast<Actor *>(ecs::ecs_get(c->world->ecs,target,c->world->actor));
        if(!victim||!(victim->hp>0)||!isfinite(damage)||!(damage>0))return false;
        if(damage>=victim->hp){
            // Corpses keep their real inventory and footprint. Stop any
            // residual movement (including unrelated work) before HP0.
            if(actors_stop(c->actors,victim->owner,&target,1)!=ACTORS_OK)return false;
            victim->hp=0;
        }else victim->hp=float(double(victim->hp)-damage);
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
            if(target&&!(target->hp>0)){
                if(!end(c,e,t,COMBAT_COMPLETE,COMBAT_OK))return false;
            }else if(!self||!(self->hp>0)){
                if(!end(c,e,t,COMBAT_PAUSED,COMBAT_OWNER))return false;
            }
        }
    }
    return result==ecs::ECS_END;
}
} // namespace

Combat *combat_create(World *w,Actors *actors,uint64_t blocked_retry_ns){
    if(!w||!w->ecs||!w->map||!w->content||!actors||!blocked_retry_ns||!w->max_entities||
       size_t(w->max_entities)>SIZE_MAX/sizeof(CombatHit))return nullptr;
    auto *c=static_cast<Combat *>(calloc(1,sizeof(Combat)));
    if(!c)return nullptr;
    c->world=w;c->actors=actors;c->hit_capacity=w->max_entities;c->blocked_retry_ns=blocked_retry_ns;
    c->hits=static_cast<CombatHit *>(malloc(size_t(c->hit_capacity)*sizeof(CombatHit)));
    if(!c->hits||ecs::ecs_register(w->ecs,{sizeof(CombatTask),alignof(CombatTask),ecs::ECS_SPARSE},&c->task)!=ecs::ECS_OK){
        combat_destroy(c);return nullptr;
    }
    return c;
}
void combat_destroy(Combat *c){if(c){free(c->hits);free(c);}}
CombatStatus combat_assign(Combat *c,ecs::EcsEntity owner,ecs::EcsEntity e,ecs::EcsEntity enemy,
                           CombatVisible visible,void *context){
    if(!c||same(e,enemy))return COMBAT_INVALID;
    const auto *a=actor(c,e),*b=actor(c,enemy);
    if(!a||!(a->hp>0)||!same(owner,a->owner))return COMBAT_OWNER;
    if(!b||!(b->hp>0)||same(owner,b->owner)||!position(c,e)||!position(c,enemy)||
       (visible&&!visible(context,owner,enemy)))return COMBAT_TARGET_LOST;
    const auto &def=c->world->content->actors[a->definition];
    if(!valid_attack(def))return COMBAT_NO_ATTACK;
    if(!isfinite(reach(c,*a,*b))||reach(c,*a,*b)>FLT_MAX)return COMBAT_INVALID;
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
    if(!a||!same(a->owner,owner))return COMBAT_OWNER;
    CombatTask t{};
    if(!combat_task(c,e,&t))return COMBAT_OK;
    // Current actor ownership authorizes cancellation of a stale inherited
    // task. Stop only that task's original route, never a new owner's route.
    if(stop_route&&!stop_owned(c,e,t))return COMBAT_INVALID;
    return ecs::ecs_remove(c->world->ecs,e,c->task)==ecs::ECS_OK?COMBAT_OK:COMBAT_INVALID;
}
bool combat_task(const Combat *c,ecs::EcsEntity e,CombatTask *out){
    if(!c||!out)return false;
    const auto *t=get<CombatTask>(c,e,c->task);
    if(!t)return false;
    *out=*t;return true;
}
bool combat_tick(Combat *c,uint64_t dt,CombatVisible visible,void *context){
    if(!c||!dt||!actors_access_begin(c->actors))return false;
    c->hit_count=0;
    ecs::EcsQuery q{};ecs::EcsBatch batch{};
    bool good=ecs::ecs_query_begin(c->world->ecs,{&c->task,1},{},&q)==ecs::ECS_OK;
    ecs::EcsStatus result{};
    while(good&&(result=ecs::ecs_query_next(&q,&batch))==ecs::ECS_OK){
        size_t stride{};
        auto *tasks=static_cast<CombatTask *>(ecs::ecs_batch_column(&batch,c->task,&stride));
        if(!tasks||stride!=sizeof(CombatTask)){good=false;break;}
        for(uint32_t i=0;i<batch.count&&good;++i)
            good=advance(c,batch.entities[i],tasks[i],dt,visible,context);
    }
    good=good&&result==ecs::ECS_END;
    if(good&&c->hit_count)good=apply_hits(c)&&finish_dead_tasks(c);
    c->hit_count=0;
    actors_access_end(c->actors);
    return good;
}
} // namespace veingine::examples::veinbash
