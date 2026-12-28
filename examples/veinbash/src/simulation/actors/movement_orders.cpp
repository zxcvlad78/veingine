#include "simulation/actors/movement_detail.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <float.h>
#include <stdint.h>
#include <stdlib.h>

namespace veingine::examples::veinbash {
using detail::no_waypoint;
using detail::length;
using detail::route_slot;
using detail::destination;
using detail::less_entity;
using detail::selected;
using detail::bump;
using detail::acquire_route;
using detail::acquire_selected_route;
using detail::commit_selected_route;
using detail::terrain_line_cost;
namespace {
bool owns(const World &w, ecs::EcsEntity owner, ecs::EcsEntity entity, float *radius,bool allow_dead=false) {
    if (!(allow_dead?world_motion(w,entity):world_live_motion(w,entity))||world_owner(w,entity)!=owner||
        !ecs::ecs_has(w.ecs, entity, w.movement)) return false;
    if (radius){
        *radius=actor_collision_radius(w,entity);
        if(!isfinite(*radius))return false;
    }
    return true;
}
bool reserve_formation(Actors *a,uint32_t count){
    if(count<=a->formation_capacity)return true;
    uint32_t cap=a->formation_capacity?a->formation_capacity:1;
    while(cap<count){
        if(cap>a->config.max_actors/2){cap=a->config.max_actors;break;}
        cap*=2;
    }
    constexpr size_t stride=sizeof(FormationMember)+sizeof(FormationCell);
    static_assert(alignof(FormationMember)>=alignof(FormationCell));
    const size_t growth=size_t(cap-a->formation_capacity);
    if(size_t(cap)>SIZE_MAX/stride||growth>(SIZE_MAX-a->stats.scratch_bytes)/stride)return false;
    auto *members=static_cast<FormationMember *>(malloc(size_t(cap)*stride));
    if(!members)return false;
    free(a->formation_members);
    a->formation_members=members;
    a->formation_cells=reinterpret_cast<FormationCell *>(members+cap);
    a->stats.scratch_bytes+=growth*stride;a->formation_capacity=cap;
    return true;
}
int entity_compare(const void *p,const void *q){
    const auto a=*static_cast<const ecs::EcsEntity *>(p),b=*static_cast<const ecs::EcsEntity *>(q);
    return less_entity(a,b)?-1:less_entity(b,a)?1:0;
}
int member_compare(const void *p,const void *q){
    const auto &a=*static_cast<const FormationMember *>(p),&b=*static_cast<const FormationMember *>(q);
    if(a.distance!=b.distance)return a.distance<b.distance?-1:1;
    if(a.lateral!=b.lateral)return a.lateral<b.lateral?-1:1;
    return a.priority<b.priority?-1:a.priority>b.priority?1:0;
}
int slot_compare(const void *p,const void *q){
    const auto &a=*static_cast<const FormationCell *>(p),&b=*static_cast<const FormationCell *>(q);
    if(a.forward!=b.forward)return a.forward>b.forward?-1:1;
    if(a.lateral!=b.lateral)return a.lateral<b.lateral?-1:1;
    return a.cell<b.cell?-1:a.cell>b.cell?1:0;
}
// Only blocked player clicks need a cold connectivity probe. One temporary
// bounded field from a selected member finds the nearest statically clear
// reachable cell, rather than trying an unbounded sequence of full routes.
ActorStatus nearest_anchor(Actors *a,ecs::EcsEntity member,float x,float z,float radius,uint32_t *goal){
    const auto *map=a->world->map;
    float px{},pz{};
    if(map_cell_center(map,*goal,&px,&pz)&&map_footprint_clear(map,px,pz,2*radius,2*radius))return ACTORS_OK;
    const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,member,a->world->scene.local));
    uint32_t source{};
    if(!t||!map_world_to_cell(map,t->translation.x,t->translation.z,&source))return ACTORS_NO_PATH;
    auto *probe=flow_create(map_cell_count(map),a->config.max_flow_bytes);
    if(!probe)return ACTORS_LIMIT;
    if(!flow_build(probe,map,source,radius)){flow_destroy(probe);return ACTORS_NO_PATH;}
    uint32_t best=no_waypoint;double best_distance=INFINITY;
    for(uint32_t cell=0;cell<map_cell_count(map);++cell){
        uint32_t ignored{};
        if(!map_cell_center(map,cell,&px,&pz))continue;
        const double dx=double(px)-x,dz=double(pz)-z,d=dx*dx+dz*dz;
        if(d>=best_distance)continue;
        const auto status=flow_next(probe,map,cell,&ignored);
        if((status!=FlowStatus::step&&status!=FlowStatus::reached)||
           !map_footprint_clear(map,px,pz,2*radius,2*radius))continue;
        best=cell;best_distance=d;
    }
    flow_destroy(probe);
    if(best==no_waypoint)return ACTORS_NO_PATH;
    *goal=best;return ACTORS_OK;
}
int point_key_compare(const void *p,const void *q){
    const auto a=static_cast<const spatial::Point *>(p)->key,b=static_cast<const spatial::Point *>(q)->key;
    return a<b?-1:a>b?1:0;
}
bool reserved(const Actors *a,uint32_t claims,uint32_t cell){
    uint32_t lo=0,hi=claims;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(a->proposed[mid].key<cell)lo=mid+1;else hi=mid;}
    return lo<claims&&a->proposed[lo].key==cell;
}
struct FormationVisit {const Actors *a;uint32_t count;float x,z,radius;const uint8_t *selected_rows;};
bool formation_clear(const spatial::Point *point,void *opaque){
    const auto &q=*static_cast<const FormationVisit *>(opaque);
    const auto &row=q.a->rows[point->key];
    // Snapshot stores full generational identity; fail closed if an external
    // caller broke the batch contract by despawning an indexed actor.
    if(q.a->access_ready&&!ecs::ecs_alive(q.a->world->ecs,row.entity))return false;
    if(q.selected_rows?q.selected_rows[point->key]!=0:selected(q.a,q.count,row.entity))return true;
    const double dx=double(point->x)-q.x,dz=double(point->z)-q.z;
    const double r=double(q.radius)+row.radius;
    return dx*dx+dz*dz>=r*r;
}
bool slot_clear(const Actors *a,uint32_t count,float x,float z,float radius,const uint8_t *selected_rows=nullptr){
    FormationVisit visit{a,count,x,z,radius,selected_rows};
    const auto hit=spatial::grid_visit_radius(a->grid,x,z,
        detail::conservative_radius(double(radius)+a->max_radius),formation_clear,&visit);
    return hit.status==spatial::SPATIAL_OK&&!hit.stopped;
}
bool prepare_access_snapshot(Actors *a){
    if(a->access_ready)return true;
    const uint32_t cells=map_cell_count(a->world->map);
    if(!a->access_claims){
        if(size_t(cells)>(SIZE_MAX-a->stats.scratch_bytes)/sizeof(uint32_t))return false;
        a->access_claims=static_cast<uint32_t *>(calloc(cells,sizeof(uint32_t)));
        if(!a->access_claims)return false;
        a->stats.scratch_bytes+=size_t(cells)*sizeof(uint32_t);
    }else for(uint32_t i=0;i<cells;++i)a->access_claims[i]=0;
    bump(a->stats.access_snapshot_builds);
    if(!detail::collect(a))return false;
    bool valid=detail::rebuild(a,a->old_positions,a->count);
    for(uint32_t i=0;i<a->count;++i){
        auto &row=a->rows[i];
        if(valid)if(const auto *route=route_slot(a,row.order->route)){
            const uint32_t cell=destination(*route,*row.order);
            if(cell>=cells||a->access_claims[cell]==UINT32_MAX)valid=false;
            else ++a->access_claims[cell];
        }
        // Repurpose the existing movement scratch: only copied entity, radius,
        // and old_positions remain usable in the command phase. No extra O(N)
        // buffer and no borrowed column can survive a task insert/remove.
        row.order=nullptr;row.transform=nullptr;
    }
    a->access_ready=valid;return valid;
}
uint32_t actor_reserved_cell(Actors *a,ecs::EcsEntity actor){
    const auto *order=static_cast<const MoveOrder *>(ecs::ecs_get_const(a->world->ecs,actor,a->world->movement));
    if(order)if(const auto *route=route_slot(a,order->route))return destination(*route,*order);
    return no_waypoint;
}
void release_access_claim(Actors *a,uint32_t cell){
    if(!a->access_ready||cell==no_waypoint)return;
    if(cell>=map_cell_count(a->world->map)||!a->access_claims[cell])a->access_ready=false;
    else --a->access_claims[cell];
}
// Check reservations on neighboring cells too when large actors need
// separation beyond one cell. The largest live radius is conservative for
// mixed-size groups; actual occupancy below uses exact pair radii.
bool access_claim_clear(const Actors *a,uint32_t cell,uint32_t own,float radius){
    const auto *map=a->world->map;
    const uint32_t cols=map_columns(map),rows=map_rows(map),cx=cell%cols,cz=cell/cols;
    const double r=double(radius)+a->max_radius,size=map_cell_size(map);
    const double extent=ceil(r/size);
    const uint32_t x0=uint32_t(fmax(0.,double(cx)-extent)),z0=uint32_t(fmax(0.,double(cz)-extent));
    const uint32_t x1=uint32_t(fmin(double(cols-1),double(cx)+extent)),z1=uint32_t(fmin(double(rows-1),double(cz)+extent));
    for(uint32_t z=z0;z<=z1;++z)for(uint32_t x=x0;x<=x1;++x){
        const uint32_t other=x+z*cols;
        if(a->access_claims[other]<=(other==own?1u:0u))continue;
        const double dx=(double(x)-cx)*size,dz=(double(z)-cz)*size;
        if(dx*dx+dz*dz<r*r)return false;
    }
    return true;
}
template<typename Visit> void access_cells(const TerrainMap *map,float x,float z,double low,double high,Visit visit){
    const auto cols=map_columns(map),rows=map_rows(map);
    const double size=map_cell_size(map),cx=double(x)/size+cols*.5,cz=double(z)/size+rows*.5;
    const double extent=high/size;
    if(cx+extent<0||cz+extent<0||cx-extent>=cols||cz-extent>=rows)return;
    const uint32_t x0=uint32_t(fmax(0.,floor(cx-extent))),z0=uint32_t(fmax(0.,floor(cz-extent)));
    const uint32_t x1=uint32_t(fmin(double(cols-1),floor(cx+extent))),z1=uint32_t(fmin(double(rows-1),floor(cz+extent)));
    for(uint32_t iz=z0;iz<=z1;++iz)for(uint32_t ix=x0;ix<=x1;++ix){
        const uint32_t cell=ix+iz*cols;float px{},pz{};
        if(!map_cell_center(map,cell,&px,&pz))continue;
        const double dx=double(px)-x,dz=double(pz)-z,d=dx*dx+dz*dz;
        if(d>=low*low&&d<=high*high)visit(cell,px,pz,d);
    }
}
ActorStatus access_order(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range,bool leave,
                         float avoid_x=0,float avoid_z=0,float avoid_range=0,AccessPredicate filter=nullptr,void *context=nullptr){
    float radius{};
    if(!a||!isfinite(x)||!isfinite(z)||!isfinite(range)||!(range>0)||!isfinite(avoid_range)||avoid_range<0||
       (avoid_range>0&&(!isfinite(avoid_x)||!isfinite(avoid_z)))||!ecs::ecs_has(a->world->ecs,owner,a->world->player)||!owns(*a->world,owner,actor,&radius))return ACTORS_INVALID;
    const auto *map=a->world->map;
    const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,actor,a->world->scene.local));
    uint32_t current{};
    if(!t||!map_world_to_cell(map,t->translation.x,t->translation.z,&current))return ACTORS_NO_PATH;
    const float ox=t->translation.x,oz=t->translation.z;
    const double low=leave?double(range)+radius:0.,high=leave?low+a->egress_metres:range;
    uint32_t anchor=no_waypoint;double nearest=INFINITY;
    // Both arrival and egress share the authored access anchor. Egress
    // reverses the shared tree toward an outside slot, not one map per worker.
    access_cells(map,x,z,0,range,[&](uint32_t cell,float px,float pz,double d){
        if(d<nearest&&map_footprint_clear(map,px,pz,2*radius,2*radius)){anchor=cell;nearest=d;}
    });
    if(anchor==no_waypoint){if(!leave)return ACTORS_NO_PATH;anchor=current;}
    if(!prepare_access_snapshot(a))return ACTORS_LIMIT;
    a->spawned[0]=actor;
    RouteHandle handle{};RouteSlot stage{};RouteSlot *route{};
    auto fail=[&](ActorStatus status){flow_destroy(stage.field);return status;};
    auto acquired=acquire_selected_route(a,anchor,radius,1,&handle,&stage,&route);
    if(acquired!=ACTORS_OK)return fail(acquired);
    uint32_t ignored{};
    const auto reachable=flow_next(route->field,map,current,&ignored);
    if(reachable==FlowStatus::unreachable&&anchor!=current){
        // If the nearest access anchor is on the other side of a wall,
        // root the same tree at the worker instead and search the authored
        // circle for a reachable alternative. No per-candidate flow rebuild.
        flow_destroy(stage.field);stage={};anchor=current;route=nullptr;
        acquired=acquire_selected_route(a,anchor,radius,1,&handle,&stage,&route);
        if(acquired!=ACTORS_OK)return fail(acquired);
    }else if(reachable!=FlowStatus::step&&reachable!=FlowStatus::reached)return fail(ACTORS_NO_PATH);
    // Prepare the existing parent tree once, so every candidate can use a
    // true path cost instead of Euclidean proximity to the worker. Direct
    // legal approaches may be shorter than the common-ancestor path.
    if(!flow_prepare_tree(route->field,map))return fail(ACTORS_INVALID);
    route->tree=true;
    const auto uniform=flow_uniform_cost(route->field,map);
    const double cell_size=map_cell_size(map);
    float center_x{},center_z{};uint16_t cell_cost{};
    if(!map_cell_center(map,current,&center_x,&center_z)||!map_cell_cost(map,current,&cell_cost)||!cell_cost)return fail(ACTORS_NO_PATH);
    const double start_cost=length(double(ox)-center_x,double(oz)-center_z)/cell_size*cell_cost;
    const spatial::Point origin{0,ox,oz};
    const uint32_t own=actor_reserved_cell(a,actor);
    bool legal=false;uint32_t best=no_waypoint;double cost=INFINITY,tie=INFINITY;
    access_cells(map,x,z,low,high,[&](uint32_t cell,float px,float pz,double target_distance){
        const auto status=flow_next(route->field,map,cell,&ignored);
        if((status!=FlowStatus::step&&status!=FlowStatus::reached)||!map_footprint_clear(map,px,pz,2*radius,2*radius)||
           (filter&&!filter(context,px,pz)))return;
        // A queue cell near the destination must not be a worker's current
        // previous-access cell, even when both circles are closely spaced.
        if(leave&&avoid_range>0&&hypot(double(px)-avoid_x,double(pz)-avoid_z)<double(avoid_range)+radius)return;
        legal=true;
        const double distance=length(double(px)-ox,double(pz)-oz)/cell_size;
        // A straight lower bound cannot beat the selected weighted cost.
        if(distance>cost||!access_claim_clear(a,cell,own,radius))return;
        if(!slot_clear(a,1,px,pz,radius))return;
        uint64_t tree_cost{};
        if(!flow_path_cost(route->field,map,current,cell,&tree_cost))return;
        double rank=double(tree_cost)+start_cost,direct{};
        const spatial::Point endpoint{0,px,pz};
        if(terrain_line_cost(map,route->field,radius,origin,endpoint,uniform,&direct))rank=fmin(rank,direct);
        const double secondary=target_distance;
        if(rank<cost||(rank==cost&&secondary<tie)){best=cell;cost=rank;tie=secondary;}
    });
    if(best==no_waypoint)return fail(legal?ACTORS_OCCUPIED:ACTORS_NO_PATH);
    release_access_claim(a,own);
    commit_selected_route(a,handle,stage);
    const MoveOrder order{handle,no_waypoint,MOVE_TRAVELLING,no_waypoint,best,0,owner};
    if(ecs::ecs_set(a->world->ecs,actor,a->world->movement,&order)!=ecs::ECS_OK){a->access_ready=false;return ACTORS_INVALID;}
    if(a->access_ready)++a->access_claims[best];
    return ACTORS_OK;
}
} // namespace
ActorStatus actors_move(Actors *a, ecs::EcsEntity owner, const ecs::EcsEntity *units, uint32_t count,
                        float x, float z) {
    if (!a || !units || !count || !ecs::ecs_has(a->world->ecs, owner, a->world->player))
        return ACTORS_INVALID;
    if (count > a->config.max_actors) return ACTORS_INVALID;
    float radius = 0;
    for (uint32_t i = 0; i < count; ++i) {
        float member_radius{};
        if (!owns(*a->world, owner, units[i], &member_radius)) return ACTORS_INVALID;
        radius = fmaxf(radius, member_radius);
    }
    uint32_t goal{};
    if (!map_world_to_cell(a->world->map, x, z, &goal)) return ACTORS_NO_PATH;
    RouteHandle route{};
    const auto status = acquire_route(a, goal, radius, &route);
    if (status != ACTORS_OK) return status;
    const MoveOrder order{route,no_waypoint,MOVE_TRAVELLING,no_waypoint,no_waypoint,0,owner};
    for (uint32_t i = 0; i < count; ++i)
        if (ecs::ecs_set(a->world->ecs, units[i], a->world->movement, &order) != ecs::ECS_OK)
            return ACTORS_INVALID;
    a->access_ready=false;
    return ACTORS_OK;
}
ActorStatus actors_move_formation(Actors *a,ecs::EcsEntity owner,const ecs::EcsEntity *units,uint32_t count,float x,float z){
    if(!a||!units||!count||count>a->config.max_actors||!ecs::ecs_has(a->world->ecs,owner,a->world->player))
        return ACTORS_INVALID;
    const auto *map=a->world->map;
    uint32_t goal{};
    if(!map_world_to_cell(map,x,z,&goal))return ACTORS_NO_PATH;
    // Validate every member before touching any existing order. Copy to the
    // existing cold spawn scratch so selection enumeration is deterministic
    // and duplicate entity handles can never create extra slot reservations.
    float radius=0;double sum_x=0,sum_z=0;
    for(uint32_t i=0;i<count;++i)a->spawned[i]=units[i];
    for(uint32_t i=1;i<count;++i)if(less_entity(a->spawned[i],a->spawned[i-1])){
        qsort(a->spawned,count,sizeof(*a->spawned),entity_compare);
        break;
    }
    for(uint32_t i=1;i<count;++i)if((a->spawned[i-1] == a->spawned[i]))return ACTORS_INVALID;
    bool stable_order=true;
    for(uint32_t i=0;i<count;++i){
        const auto e=a->spawned[i];float r{};
        if(!owns(*a->world,owner,e,&r))return ACTORS_INVALID;
        const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,e,a->world->scene.local));
        if(!t||!isfinite(t->translation.x)||!isfinite(t->translation.z)||!isfinite(r)||!(r>0))return ACTORS_INVALID;
        radius=fmaxf(radius,r);sum_x+=t->translation.x;sum_z+=t->translation.z;
        const uint64_t priority=world_arbitration_key(*a->world,e);if(!priority)return ACTORS_INVALID;
        // Reuse command-only proposal key scratch before reservation.
        // No malformed selection may trigger formation allocation.
        a->proposed[i].key=priority;
        if(i&&a->proposed[i-1].key>=priority)stable_order=false;
    }
    if(!reserve_formation(a,count))return ACTORS_LIMIT;
    for(uint32_t i=0;i<count;++i)a->formation_members[i]={a->spawned[i],0,a->proposed[i].key,0};
    if(!stable_order){
        qsort(a->formation_members,count,sizeof(*a->formation_members),member_compare);
        sum_x=sum_z=0;
        for(uint32_t i=0;i<count;++i){
            const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,a->formation_members[i].entity,a->world->scene.local));
            sum_x+=t->translation.x;sum_z+=t->translation.z;
        }
    }
    const auto anchor=nearest_anchor(a,a->formation_members[0].entity,x,z,radius,&goal);
    if(anchor!=ACTORS_OK)return anchor;
    RouteHandle handle{};RouteSlot staged{};RouteSlot *route{};
    const auto acquired=acquire_selected_route(a,goal,radius,count,&handle,&staged,&route);
    auto fail=[&](ActorStatus status){flow_destroy(staged.field);return status;};
    if(acquired!=ACTORS_OK)return fail(acquired);
    double forward_x=double(x)-sum_x/count,forward_z=double(z)-sum_z/count;
    if(!forward_x&&!forward_z)forward_x=1; // stable world-axis tie when already centered
    for(uint32_t i=0;i<count;++i){
        const auto entity=a->formation_members[i].entity;
        const auto *t=static_cast<const scene::Transform *>(ecs::ecs_get_const(a->world->ecs,entity,a->world->scene.local));
        uint32_t current{},ignored{};uint64_t cost{};
        if(!t||!map_world_to_cell(map,t->translation.x,t->translation.z,&current))return fail(ACTORS_NO_PATH);
        const auto status=flow_next(route->field,map,current,&ignored,&cost);
        if(status!=FlowStatus::step&&status!=FlowStatus::reached)return fail(ACTORS_NO_PATH);
        a->formation_members[i].distance=cost;a->formation_members[i].lateral=-forward_z*t->translation.x+forward_x*t->translation.z;
    }
    // A formation rebuild may reorder the shared scratch even on failure.
    // Invalidate any earlier access snapshot before touching those buffers.
    a->access_ready=false;
    if(!detail::collect(a)||!detail::rebuild(a,a->old_positions,a->count))return fail(ACTORS_INVALID);
    // Preserve others' pending targets (including exact-point logistics
    // access) without a second grid allocation. Reuse proposal keys during
    // this owner-thread command as sorted cell reservations.
    uint32_t claims=0;
    for(uint32_t i=0;i<a->count;++i){
        const auto &row=a->rows[i];
        // Grid keys are the immutable row indices from this rebuild.
        // Reuse the movement proposal scratch only until the command ends;
        // every movement plan initializes it again before reading it.
        const bool member=selected(a,count,row.entity);
        a->accepted[i]=uint8_t(member);
        if(member)continue;
        if(const auto *other=route_slot(a,row.order->route))
            a->proposed[claims++]={destination(*other,*row.order),0,0};
    }
    qsort(a->proposed,claims,sizeof(*a->proposed),point_key_compare);
    const auto cols=map_columns(map),rows=map_rows(map),cx=goal%cols,cz=goal/cols;
    const double interval=ceil(2.*radius/map_cell_size(map));
    if(!isfinite(interval)||interval<1||interval>fmax(double(cols),double(rows)))return fail(ACTORS_OCCUPIED);
    const uint32_t spacing=uint32_t(interval);
    const auto maximum_x=cx>cols-1-cx?cx:cols-1-cx;
    const auto maximum_z=cz>rows-1-cz?cz:rows-1-cz;
    const int64_t max_ring=(maximum_x>maximum_z?maximum_x:maximum_z)/spacing;
    uint32_t found=0;
    auto candidate=[&](int64_t dx,int64_t dz){
        if(found==count)return;
        const int64_t ix=int64_t(cx)+dx*spacing,iz=int64_t(cz)+dz*spacing;
        if(ix<0||iz<0||ix>=cols||iz>=rows)return;
        const uint32_t cell=uint32_t(ix)+uint32_t(iz)*cols;
        uint32_t ignored{};
        const auto status=flow_next(route->field,map,cell,&ignored);
        if((status!=FlowStatus::step&&status!=FlowStatus::reached)||reserved(a,claims,cell))return;
        float px{},pz{};
        if(!map_cell_center(map,cell,&px,&pz)||!map_footprint_clear(map,px,pz,2*radius,2*radius))return;
        if(!slot_clear(a,count,px,pz,radius,a->accepted))return;
        a->formation_cells[found++]={cell,forward_x*px+forward_z*pz,-forward_z*px+forward_x*pz};
    };
    candidate(0,0);
    // Nearest Chebyshev rings, one perimeter visit per candidate lattice
    // cell. The spacing derives from largest member diameter; no fixed unit
    // count/formation radius and no per-actor whole-map search.
    for(int64_t r=1;r<=max_ring&&found<count;++r){
        for(int64_t dx=-r;dx<=r&&found<count;++dx){candidate(dx,-r);candidate(dx,r);}
        for(int64_t dz=-r+1;dz<r&&found<count;++dz){candidate(-r,dz);candidate(r,dz);}
    }
    if(found!=count)return fail(ACTORS_OCCUPIED);
    bool needs_tree=false;
    for(uint32_t i=0;i<count;++i)needs_tree|=a->formation_cells[i].cell!=goal;
    if(needs_tree){
        if(!flow_prepare_tree(route->field,map))return fail(ACTORS_INVALID);
        route->tree=true;
    }
    // Leading members fill the furthest side first, reducing the chance
    // that an early arrival parks at the entrance of a shared bottleneck.
    qsort(a->formation_members,count,sizeof(*a->formation_members),member_compare);
    qsort(a->formation_cells,count,sizeof(*a->formation_cells),slot_compare);
    commit_selected_route(a,handle,staged);
    // All entity membership, reachability and capacities are now checked;
    // non-structural ecs_set cannot fail for these validated live members.
    for(uint32_t i=0;i<count;++i){
        const MoveOrder order{handle,no_waypoint,MOVE_TRAVELLING,no_waypoint,a->formation_cells[i].cell,0,owner};
        if(ecs::ecs_set(a->world->ecs,a->formation_members[i].entity,a->world->movement,&order)!=ecs::ECS_OK)
            return fail(ACTORS_INVALID);
    }
    a->access_ready=false;
    return ACTORS_OK;
}
bool actors_access_begin(Actors *a){
    if(!a||a->access_batch)return false;
    a->access_batch=true;a->access_ready=false;return true;
}
void actors_access_end(Actors *a){if(a){a->access_ready=false;a->access_batch=false;}}
ActorStatus actors_move_access(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range){
    if(!a)return ACTORS_INVALID;
    const bool temporary=!a->access_batch;
    if(temporary&&!actors_access_begin(a))return ACTORS_INVALID;
    const auto result=access_order(a,owner,actor,x,z,range,false);
    if(temporary)actors_access_end(a);
    return result;
}
ActorStatus actors_move_access_filtered(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range,
                                       AccessPredicate filter,void *context){
    if(!a||!filter)return ACTORS_INVALID;
    const bool temporary=!a->access_batch;
    if(temporary&&!actors_access_begin(a))return ACTORS_INVALID;
    const auto result=access_order(a,owner,actor,x,z,range,false,0,0,0,filter,context);
    if(temporary)actors_access_end(a);
    return result;
}
ActorStatus actors_retry_access(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,
                                float x,float z,float range,AccessRetryHistory *history){
    if(!a||!history||history->count>access_failed_slot_limit)return ACTORS_INVALID;
    const auto *map=a->world->map;const auto revision=map_revision(map);
    if(history->revision!=revision){*history={};history->revision=revision;}
    const uint32_t failed=actor_reserved_cell(a,actor);
    if(failed<map_cell_count(map)){
        bool present=false;
        for(uint32_t i=0;i<history->count;++i)present|=history->slots[i]==failed;
        if(!present){
            if(history->count==access_failed_slot_limit)return ACTORS_NO_PATH;
            history->slots[history->count++]=failed;
        }
    }
    struct Filter {const TerrainMap *map;const AccessRetryHistory *history;};
    Filter filter{map,history};
    auto available=[](void *opaque,float px,float pz){
        const auto &f=*static_cast<const Filter *>(opaque);uint32_t cell{};
        if(!map_world_to_cell(f.map,px,pz,&cell))return false;
        for(uint32_t i=0;i<f.history->count;++i)if(f.history->slots[i]==cell)return false;
        return true;
    };
    return actors_move_access_filtered(a,owner,actor,x,z,range,available,&filter);
}
bool actors_access_target_available(Actors *a,ecs::EcsEntity actor,float x,float z,float range){
    if(!a||!isfinite(x)||!isfinite(z)||!isfinite(range)||!(range>0))return false;
    const auto owner=world_owner(*a->world,actor);
    float radius{};if(!owner.generation||!owns(*a->world,owner,actor,&radius))return false;
    const bool temporary=!a->access_batch;if(temporary&&!actors_access_begin(a))return false;
    auto done=[&](bool result){if(temporary)actors_access_end(a);return result;};
    const uint32_t cell=actor_reserved_cell(a,actor);float px{},pz{};
    const auto *map=a->world->map;
    if(!map_cell_center(map,cell,&px,&pz)||!map_footprint_clear(map,px,pz,2*radius,2*radius)||
       hypot(double(px)-x,double(pz)-z)>range||!prepare_access_snapshot(a)||!access_claim_clear(a,cell,cell,radius))return done(false);
    a->spawned[0]=actor;
    return done(slot_clear(a,1,px,pz,radius));
}
ActorStatus actors_leave_access(Actors *a,ecs::EcsEntity owner,ecs::EcsEntity actor,float x,float z,float range,
                                float avoid_x,float avoid_z,float avoid_range){
    if(!a)return ACTORS_INVALID;
    const bool temporary=!a->access_batch;
    if(temporary&&!actors_access_begin(a))return ACTORS_INVALID;
    const auto result=access_order(a,owner,actor,x,z,range,true,avoid_x,avoid_z,avoid_range);
    if(temporary)actors_access_end(a);
    return result;
}
ActorStatus actors_stop(Actors *a, ecs::EcsEntity owner, const ecs::EcsEntity *units, uint32_t count) {
    if (!a || !units || !count || count>a->config.max_actors ||
        !ecs::ecs_has(a->world->ecs, owner, a->world->player)) return ACTORS_INVALID;
    for (uint32_t i = 0; i < count; ++i) if (!owns(*a->world, owner, units[i], nullptr,true)) return ACTORS_INVALID;
    const MoveOrder order{};
    for (uint32_t i = 0; i < count; ++i){
        if(a->access_ready)release_access_claim(a,actor_reserved_cell(a,units[i]));
        if (ecs::ecs_set(a->world->ecs, units[i], a->world->movement, &order) != ecs::ECS_OK){a->access_ready=false;return ACTORS_INVALID;}
    }
    return ACTORS_OK;
}
} // namespace veingine::examples::veinbash
