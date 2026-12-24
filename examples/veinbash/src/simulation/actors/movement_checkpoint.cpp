#include "simulation/actors/movement_checkpoint.hpp"
#include "simulation/actors/movement_detail.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "veingine/ecs/query.hpp"
#include <stdlib.h>
#include <math.h>
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
constexpr uint32_t none=UINT32_MAX;
#define FIELD(name,type) {#name,#name,PropertyType::type,offsetof(MovementCheckpointRow,name),0}
constexpr Property fields[]{FIELD(actor,u64),FIELD(owner,u64),FIELD(goal,u32),FIELD(destination,u32),FIELD(waypoint,u32),FIELD(detour,u32),FIELD(steps,u32),FIELD(state,u32),FIELD(radius,f32),FIELD(tree,boolean),FIELD(direct,boolean),FIELD(current,boolean),FIELD(valid,boolean)};
#undef FIELD
bool valid(const void *p){
    const auto &r=*static_cast<const MovementCheckpointRow *>(p);
    if(!r.actor||r.state>MOVE_STALE)return false;
    if(r.goal==none)return !r.radius&&!r.tree&&!r.current&&!r.valid&&!r.direct&&r.destination==none&&r.waypoint==none&&r.detour==none&&!r.steps&&
        (r.state==MOVE_IDLE||r.state==MOVE_ARRIVED||r.state==MOVE_STALE);
    return r.owner&&r.radius>0&&(r.state==MOVE_TRAVELLING||r.state==MOVE_BLOCKED||r.state==MOVE_NO_PATH)&&
        (!r.steps||r.detour!=none)&&(r.destination==none||r.destination==r.goal||r.tree);
}
bool less(const MovementCheckpointRow &a,const MovementCheckpointRow &b){return a.actor<b.actor;}
bool cells_valid(const MovementCheckpointRow &r,uint32_t n){
    return (r.goal==none||r.goal<n)&&(r.destination==none||r.destination<n)&&(r.waypoint==none||r.waypoint<n)&&(r.detour==none||r.detour<n);
}
struct Native {ecs::EcsEntity actor;MoveOrder move;uint64_t clearance;uint32_t first_row;};
bool active_actors(const World &w,uint32_t *count){
    const ecs::EcsComponent ids[]{w.scene.local,w.movement,w.motion};ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{ids,3},{&w.corpse,1},&q)!=ecs::ECS_OK)return false;
    *count=0;ecs::EcsStatus s{};
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){if(b.count>UINT32_MAX-*count)return false;*count+=b.count;}
    return s==ecs::ECS_END;
}
}
const schema::Schema movement_checkpoint_schema{"veinbash.save.movement","Movement checkpoint",fields,nullptr,
    {sizeof(MovementCheckpointRow),alignof(MovementCheckpointRow),ecs::ECS_ARCHETYPE},uint32_t(sizeof(fields)/sizeof(*fields)),false,valid,1};
bool movement_checkpoint_collect(const Actors *a,MovementCheckpointRow *rows,uint32_t capacity,uint32_t *count,uint64_t *serial){
    if(count)*count=0;
    if(!a||!count||!serial||(capacity&&!rows)||a->access_batch||!world_identity_enabled(*a->world))return false;
    const auto &w=*a->world;const ecs::EcsComponent ids[]{w.scene.local,w.movement,w.motion};
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{ids,3},{&w.corpse,1},&q)!=ecs::ECS_OK)return false;
    uint32_t n=0;ecs::EcsStatus s{};
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){
        size_t stride{};const auto *m=static_cast<const MoveOrder *>(ecs::ecs_batch_column_const(&b,w.movement,&stride));
        if(!m||stride!=sizeof(MoveOrder)||b.count>capacity-n)return false;
        for(uint32_t i=0;i<b.count;++i){
            auto &r=rows[n++];r={};r.actor=world_identity(w,b.entities[i]);r.state=m[i].state;
            if(m[i].authorized_owner.generation)r.owner=world_identity(w,m[i].authorized_owner);
            if(m[i].route.generation){
                const auto *route=detail::route_slot(const_cast<Actors *>(a),m[i].route);
                if(!route||!r.owner)return false;
                r.goal=route->goal;r.radius=route->radius;r.tree=route->tree;r.current=route->revision==map_revision(w.map);r.valid=route->valid;
                r.destination=m[i].destination;r.waypoint=m[i].waypoint;r.detour=m[i].detour_goal;r.steps=m[i].detour_steps;r.direct=m[i].direct_checked;
            }
            if(!schema::schema_value_valid(movement_checkpoint_schema,&r)||!cells_valid(r,map_cell_count(w.map)))return false;
        }
    }
    if(s!=ecs::ECS_END)return false;
    if(n)algorithm::heap_sort(rows,n,less);
    for(uint32_t i=1;i<n;++i)if(!less(rows[i-1],rows[i]))return false;
    *count=n;*serial=a->appearance_serial;return true;
}
bool movement_checkpoint_restore(Actors *a,const MovementCheckpointRow *rows,uint32_t count,uint64_t serial,size_t budget){
    if(!a||(count&&!rows)||a->access_batch||!world_identity_enabled(*a->world)||count>a->config.max_actors||serial<count||
       count>budget/sizeof(Native))return false;
    auto &w=*a->world;uint32_t expected{};
    if(!active_actors(w,&expected)||expected!=count)return false;
    for(uint32_t i=0;i<a->config.max_routes;++i)if(a->routes[i].generation||a->routes[i].field)return false;
    auto *native=count?static_cast<Native *>(calloc(count,sizeof(Native))):nullptr;
    if(count&&!native)return false;
    bool ok=true;const uint32_t cells=map_cell_count(w.map);uint32_t route_count=0;
    for(uint32_t i=0;i<count&&ok;++i){
        const auto &r=rows[i];auto &n=native[i];
        if(!schema::schema_value_valid(movement_checkpoint_schema,&r)||!cells_valid(r,cells)||(i&&!less(rows[i-1],r))){ok=false;break;}
        n.actor=world_resolve_identity(w,r.actor);const auto owner=r.owner?world_resolve_identity(w,r.owner):ecs::EcsEntity{};
        const auto *m=static_cast<const MoveOrder *>(ecs::ecs_get_const(w.ecs,n.actor,w.movement));
        if(!m||m->route.generation||m->state!=MOVE_IDLE||!world_alive(w,n.actor)||!world_motion(w,n.actor)||
           !ecs::ecs_has(w.ecs,n.actor,w.scene.local)||(r.owner&&!ecs::ecs_has(w.ecs,owner,w.player))){ok=false;break;}
        n.move.state=MoveState(r.state);n.move.authorized_owner=owner;
        if(r.goal==none){n.move.waypoint=r.state==MOVE_IDLE?0:none;continue;}
        const float actor_radius=actor_collision_radius(w,n.actor);uint64_t actor_clearance{};
        if(world_owner(w,n.actor)!=owner||!flow_clearance_key(w.map,r.radius,&n.clearance)||
           (r.radius<actor_radius&&(!flow_clearance_key(w.map,actor_radius,&actor_clearance)||actor_clearance!=n.clearance))||r.steps>(2*a->detour_max_ring+1)*(2*a->detour_max_ring+1)){
            ok=false;break;
        }
        uint32_t known=UINT32_MAX;
        // A bounded scan of actual shared slots, not a population-wide pair comparison.
        for(uint32_t j=0;j<route_count;++j)if(a->routes[j].goal==r.goal&&a->routes[j].clearance_key==n.clearance){known=j;break;}
        if(known==UINT32_MAX){
            if(route_count==a->config.max_routes){ok=false;break;}
            known=route_count++;native[known].first_row=i;auto &slot=a->routes[known];
            slot.goal=r.goal;slot.clearance_key=n.clearance;slot.radius=r.radius;slot.tree=r.tree;
            slot.revision=map_revision(w.map);slot.generation=1;slot.active=true;
            slot.field=flow_create(cells,a->config.max_flow_bytes);
            if(!slot.field){ok=false;break;}
            slot.valid=flow_build(slot.field,w.map,r.goal,r.radius)&&(!r.tree||flow_prepare_tree(slot.field,w.map));
        }else {
            const auto &first=rows[native[known].first_row];
            if(first.tree!=r.tree||first.radius!=r.radius||first.current!=r.current||first.valid!=r.valid){ok=false;break;}
        }
        const auto &slot=a->routes[known];
        if(r.current&&slot.valid!=r.valid){ok=false;break;}
        n.move.route={known,1};n.move.destination=r.destination;
        n.move.waypoint=r.current?r.waypoint:none;n.move.detour_goal=r.current?r.detour:none;
        n.move.detour_steps=r.current?r.steps:0;n.move.direct_checked=r.current&&r.direct;
    }
    if(ok){
        for(uint32_t i=0;i<count;++i)*static_cast<MoveOrder *>(ecs::ecs_get(w.ecs,native[i].actor,w.movement))=native[i].move;
        a->last_map_revision=map_revision(w.map);a->appearance_serial=serial;
        for(uint32_t j=0;j<route_count;++j)a->stats.route_bytes+=flow_allocated_bytes(a->routes[j].field);
    }else{
        for(uint32_t j=0;j<route_count;++j){flow_destroy(a->routes[j].field);a->routes[j]={};}
    }
    free(native);return ok;
}
}
