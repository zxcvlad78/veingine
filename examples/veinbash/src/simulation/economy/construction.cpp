#include "simulation/actors/mobility.hpp"
#include "simulation/economy/construction_detail.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>

namespace veingine::examples::veinbash {
namespace construction_detail {
template <typename T> const T *get(const Construction *c,ecs::EcsEntity e,ecs::EcsComponent id){
    return static_cast<const T *>(ecs::ecs_get_const(c->world->ecs,e,id));
}
bool headquarters(const Construction *c,ecs::EcsEntity owner) {
    const auto *p=get<Player>(c,owner,c->world->player);
    BuildingView b_data{};const auto *b=p?world_building_view(*c->world,p->headquarters,&b_data):nullptr;
    return b&&(b->owner == owner)&&b->finished&&world_alive(*c->world,p->headquarters);
}
bool owns_actor(const Construction *c,ecs::EcsEntity owner,ecs::EcsEntity worker) {
    return world_motion(*c->world,worker)&&world_owner(*c->world,worker)==owner&&world_alive(*c->world,worker)&&
        get<Player>(c,owner,c->world->player);
}
const BuildingView *owned_site(const Construction *c,ecs::EcsEntity owner,ecs::EcsEntity site,BuildingView *out) {
    const auto *b=world_building_view(*c->world,site,out);
    return b&&(b->owner == owner)&&world_alive(*c->world,site)&&!b->finished&&b->definition<c->defs->building_count&&
        c->defs->buildings[b->definition]->construction_ns?b:nullptr;
}
bool owned_site(const Construction *c,ecs::EcsEntity owner,ecs::EcsEntity site){BuildingView v{};return owned_site(c,owner,site,&v)!=nullptr;}
ConstructionTask *task(const Construction *c,ecs::EcsEntity site) {
    return static_cast<ConstructionTask *>(ecs::ecs_get(c->world->ecs,site,c->task));
}
bool near(const Construction *c,ecs::EcsEntity worker,const LogisticsAccess &point) {
    const auto *t=get<scene::Transform>(c,worker,c->world->scene.local);
    if(!t)return false;
    const double x=double(t->translation.x)-point.x,z=double(t->translation.z)-point.z;
    return x*x+z*z<=double(point.range)*point.range;
}
bool logistics_busy(const Construction *c,ecs::EcsEntity worker) {
    LogisticsTask t{};
    return logistics_task(c->logistics,worker,&t)&&t.phase!=LOGISTICS_COMPLETE;
}
bool ready_materials(const Construction *c,ecs::EcsEntity site,const EconomyPrefab &def) {
    for(uint32_t i=0;i<def.construction_input_count;++i){
        uint64_t have{};
        const auto &amount=def.construction_inputs[i];
        if(!inventory_quantity(logistics_inventory(c->logistics),site,amount.resource,&have)||have<amount.quantity)
            return false;
    }
    return true;
}
bool count_or_busy(const Construction *c,ecs::EcsEntity worker,uint32_t *count,bool *busy,ecs::EcsEntity *assigned_site=nullptr) {
    ecs::EcsQuery q{};
    if(ecs::ecs_query_begin(c->world->ecs,{&c->task,1},{},&q)!=ecs::ECS_OK)return false;
    ecs::EcsBatch rows{};ecs::EcsStatus status{};
    uint32_t total=0;bool assigned=false;
    while((status=ecs::ecs_query_next(&q,&rows))==ecs::ECS_OK){
        size_t stride{};
        const auto *sites=static_cast<const ConstructionTask *>(ecs::ecs_batch_column(&rows,c->task,&stride));
        if(!sites||stride!=sizeof(ConstructionTask)||rows.count>UINT32_MAX-total)return false;
        total+=rows.count;
        if(worker.generation)
            for(uint32_t i=0;i<rows.count;++i)
                if((worker == sites[i].worker)&&
                   (sites[i].phase==CONSTRUCTION_TO_SITE||sites[i].phase==CONSTRUCTION_WORKING)){
                    if(assigned&&assigned_site)return false;
                    assigned=true;if(assigned_site)*assigned_site=rows.entities[i];
                }
    }
    if(status!=ecs::ECS_END)return false;
    if(count)*count=total;
    if(busy)*busy=assigned;
    return true;
}
bool reserve_completion_capacity(Construction *c,uint32_t required) {
    if(required>c->world->max_entities)return false;
    if(required<=c->capacity)return true;
    uint32_t capacity=c->capacity?c->capacity:1;
    while(capacity<required){
        if(capacity>c->world->max_entities/2){capacity=c->world->max_entities;break;}
        capacity*=2;
    }
    if(size_t(capacity)>SIZE_MAX/sizeof(ecs::EcsEntity))return false;
    auto *next=static_cast<ecs::EcsEntity *>(realloc(c->completed,size_t(capacity)*sizeof(ecs::EcsEntity)));
    if(!next)return false;
    c->completed=next;c->capacity=capacity;
    return true;
}
bool reserve_completion(Construction *c) {
    uint32_t count{};
    return count_or_busy(c,{},&count,nullptr)&&count<c->world->max_entities&&reserve_completion_capacity(c,count+1);
}
ConstructionStatus route_status(ActorStatus s) {
    if(s==ACTORS_OK)return CONSTRUCTION_OK;
    if(s==ACTORS_NO_PATH)return CONSTRUCTION_NO_PATH;
    if(s==ACTORS_LIMIT)return CONSTRUCTION_LIMIT;
    if(s==ACTORS_OCCUPIED)return CONSTRUCTION_BLOCKED;
    return CONSTRUCTION_INVALID;
}
ConstructionStatus inventory_status(InventoryStatus s) {
    if(s==INVENTORY_OK)return CONSTRUCTION_OK;
    if(s==INVENTORY_INSUFFICIENT)return CONSTRUCTION_INSUFFICIENT;
    if(s==INVENTORY_CAPACITY)return CONSTRUCTION_CAPACITY;
    if(s==INVENTORY_LIMIT)return CONSTRUCTION_LIMIT;
    if(s==INVENTORY_OWNER)return CONSTRUCTION_OWNER;
    return CONSTRUCTION_INVALID;
}
void stop_matching(Construction *c,const ConstructionTask &t) {
    const auto *m=get<MoveOrder>(c,t.worker,c->world->movement);
    if(m&&t.route.generation&&(m->route == t.route))
        actors_stop(c->actors,t.owner,&t.worker,1);
}
void pause(Construction *c,ConstructionTask &t,ConstructionStatus status,bool stop) {
    if(stop)stop_matching(c,t);
    t.worker={};t.route={};t.phase=CONSTRUCTION_PAUSED;t.status=status;
}
} // namespace construction_detail
using namespace construction_detail;
Construction *construction_create(World *w,Actors *actors,Logistics *log,const EconomyDefinitions *defs,uint32_t site_limit) {
    if(!w||!w->ecs||!w->content||!actors||!log||!logistics_inventory(log)||!defs||defs->content!=w->content||
       !defs->buildings||defs->building_count!=w->content->building_count)return nullptr;
    auto *c=static_cast<Construction *>(calloc(1,sizeof(Construction)));
    if(!c)return nullptr;
    c->world=w;c->actors=actors;c->logistics=log;c->defs=defs;c->remaining=c->site_limit=site_limit;
    if(ecs::ecs_register(w->ecs,{sizeof(ConstructionTask),alignof(ConstructionTask),ecs::ECS_SPARSE},&c->task)!=ecs::ECS_OK){
        free(c);return nullptr;
    }
    return c;
}
uint32_t construction_remaining(const Construction *c) { return c ? c->remaining : 0; }
void construction_destroy(Construction *c) {
    if(!c)return;
    free(c->completed);free(c);
}
ConstructionStatus construction_place(Construction *c,ecs::EcsEntity owner,uint32_t definition,
                                      float x,float z,ecs::EcsEntity *out) {
    if(out)*out={};
    if(!c||!out||definition>=c->defs->building_count||!isfinite(x)||!isfinite(z))return CONSTRUCTION_INVALID;
    if(!headquarters(c,owner))return CONSTRUCTION_OWNER;
    if(!c->remaining)return CONSTRUCTION_LIMIT;
    const auto &def=*c->defs->buildings[definition];
    if(!def.construction_ns||!def.construction_input_count||!def.construction_inputs||
       !def.capacity)return CONSTRUCTION_INVALID;
    if(!logistics_storage_placement_clear(c->logistics,definition,x,z))return CONSTRUCTION_PLACEMENT;
    if(!reserve_completion(c))return CONSTRUCTION_LIMIT;
    struct Context {Construction *construction;ecs::EcsEntity owner;ConstructionStatus status;bool stock,task;} context{c,owner,CONSTRUCTION_OK,false,false};
    const WorldPlacementSetup setup{&context,[](void *opaque,ecs::EcsEntity site){
        auto &p=*static_cast<Context *>(opaque);auto *c=p.construction;
        const auto registered=logistics_register_building(c->logistics,site);
        if(registered!=INVENTORY_OK){p.status=inventory_status(registered);return registered==INVENTORY_LIMIT?PLACEMENT_LIMIT:PLACEMENT_INVALID;}
        p.stock=true;
        const ConstructionTask initial{p.owner,{},{},0,CONSTRUCTION_WAITING,CONSTRUCTION_OK};
        const auto added=ecs::ecs_add(c->world->ecs,site,c->task,&initial);
        if(added!=ecs::ECS_OK){p.status=added==ecs::ECS_LIMIT||added==ecs::ECS_MEMORY?CONSTRUCTION_LIMIT:CONSTRUCTION_INVALID;return p.status==CONSTRUCTION_LIMIT?PLACEMENT_LIMIT:PLACEMENT_INVALID;}
        p.task=true;return PLACEMENT_OK;
    },[](void *opaque,ecs::EcsEntity site){
        auto &p=*static_cast<Context *>(opaque);auto *c=p.construction;
        if(p.task&&ecs::ecs_remove(c->world->ecs,site,c->task)!=ecs::ECS_OK)return false;
        return !p.stock||inventory_detach(logistics_inventory(c->logistics),site,p.owner)==INVENTORY_OK;
    }};
    ecs::EcsEntity site{};const auto placed=world_place_building_with(c->world,owner,definition,x,z,setup,&site);
    if(placed!=PLACEMENT_OK){
        if(placed==PLACEMENT_INTERNAL)return CONSTRUCTION_INVALID;
        if(context.status!=CONSTRUCTION_OK)return context.status;
        return placed==PLACEMENT_LIMIT?CONSTRUCTION_LIMIT:CONSTRUCTION_PLACEMENT;
    }
    --c->remaining;
    *out=site;
    return CONSTRUCTION_OK;
}
ConstructionStatus construction_deliver(Construction *c,ecs::EcsEntity owner,ecs::EcsEntity worker,
                                        ecs::EcsEntity site,ResourceAmount amount) {
    if(!c||!amount.quantity)return CONSTRUCTION_INVALID;
    if(!headquarters(c,owner)||!owns_actor(c,owner,worker)||!owned_site(c,owner,site))return CONSTRUCTION_OWNER;
    if(!task(c,site))return CONSTRUCTION_INVALID;
    LogisticsAccess p{};
    const auto *m=get<MoveOrder>(c,worker,c->world->movement);
    if(!logistics_building_access(c->logistics,owner,site,&p)||!near(c,worker,p))return CONSTRUCTION_BLOCKED;
    if(!m||m->route.generation||logistics_busy(c,worker))return CONSTRUCTION_BUSY;
    auto *stock=logistics_inventory(c->logistics);
    if(world_physical_inventory(*c->world,worker)){
        InventoryCarrier carrier{};uint64_t held{};
        if(!inventory_choose_carrier(stock,owner,worker,amount.resource,true,&carrier)||
           !inventory_endpoint_quantity(stock,carrier.endpoint,amount.resource,&held)||held<amount.quantity)return CONSTRUCTION_INSUFFICIENT;
        return inventory_status(inventory_transfer_endpoint(stock,owner,carrier.endpoint,{site,inventory_no_item},amount));
    }
    return inventory_status(inventory_transfer(stock,owner,worker,site,amount));
}
ConstructionStatus construction_assign(Construction *c,ecs::EcsEntity owner,ecs::EcsEntity worker,
                                       ecs::EcsEntity site,bool replace_order) {
    if(!c)return CONSTRUCTION_INVALID;
    if(!headquarters(c,owner)||!owns_actor(c,owner,worker))return CONSTRUCTION_OWNER;
    BuildingView b_data{};const auto *b=owned_site(c,owner,site,&b_data);
    auto *t=task(c,site);
    if(!b||!t||(t->owner != owner))return CONSTRUCTION_INVALID;
    if(t->worker.generation){
        if(replace_order&&(t->worker == worker))return CONSTRUCTION_OK;
        return CONSTRUCTION_BUSY;
    }
    if(!replace_order&&logistics_busy(c,worker))return CONSTRUCTION_BUSY;
    bool busy=false;ecs::EcsEntity previous_site{};
    if(!count_or_busy(c,worker,nullptr,&busy,&previous_site))return CONSTRUCTION_INVALID;
    if(busy&&!replace_order)return CONSTRUCTION_BUSY;
    if(!ready_materials(c,site,*c->defs->buildings[b->definition])){
        t->status=CONSTRUCTION_INSUFFICIENT;return t->status;
    }
    LogisticsAccess p{};
    if(!logistics_construction_access(c->logistics,owner,site,&p))return CONSTRUCTION_INVALID;
    if(near(c,worker,p)){
        if(actors_stop(c->actors,owner,&worker,1)!=ACTORS_OK)return CONSTRUCTION_INVALID;
        t->phase=CONSTRUCTION_WORKING;t->route={};
    }else{
        const auto result=route_status(actors_move_access(c->actors,owner,worker,p.x,p.z,p.range));
        if(result!=CONSTRUCTION_OK){t->status=result;return result;}
        const auto *m=get<MoveOrder>(c,worker,c->world->movement);
        if(!m||!m->route.generation)return CONSTRUCTION_INVALID;
        t->phase=CONSTRUCTION_TO_SITE;t->route=m->route;
    }
    // A worker who completed delivery can have an automatic access release
    // pending. The newly accepted construction order owns movement now.
    // Only after the material and route preflight succeeds release the
    // previous assignment. A click on an empty/blocked site cannot erase
    // the worker's existing task or cargo.
    if(replace_order&&previous_site.generation){
        auto *old=task(c,previous_site);
        if(!old||(old->worker != worker))return CONSTRUCTION_INVALID;
        pause(c,*old,CONSTRUCTION_OK,false);
    }
    LogisticsTask previous{};
    if(logistics_task(c->logistics,worker,&previous)&&(replace_order||(previous.phase==LOGISTICS_COMPLETE&&previous.release_pending)))
        if(logistics_cancel(c->logistics,owner,worker,false)!=LOGISTICS_OK)return CONSTRUCTION_INVALID;
    t->worker=worker;t->status=CONSTRUCTION_OK;t->progress={};t->failed_access={};
    return CONSTRUCTION_OK;
}
ConstructionStatus construction_cancel(Construction *c,ecs::EcsEntity owner,ecs::EcsEntity site,bool stop_route) {
    if(!c)return CONSTRUCTION_INVALID;
    auto *t=task(c,site);
    if(!t||(t->owner != owner)||!get<Player>(c,owner,c->world->player)||
       !owned_site(c,owner,site))return CONSTRUCTION_OWNER;
    pause(c,*t,CONSTRUCTION_OK,stop_route);
    return CONSTRUCTION_OK;
}
bool construction_retire_dead_worker(Construction *c,ecs::EcsEntity worker){
    if(!c||!ecs::ecs_alive(c->world->ecs,worker)||world_alive(*c->world,worker))return false;
    ecs::EcsEntity site{};
    if(!construction_worker_site(c,worker,&site))return false;
    if(!site.generation)return true;
    auto *t=task(c,site);if(!t||t->worker!=worker)return false;
    pause(c,*t,CONSTRUCTION_OWNER,false);return true;
}
bool construction_worker_site(const Construction *c,ecs::EcsEntity worker,ecs::EcsEntity *out){
    if(!c||!out||!worker.generation)return false;
    *out={};return count_or_busy(c,worker,nullptr,nullptr,out);
}
ConstructionStatus construction_cancel_worker(Construction *c,ecs::EcsEntity owner,ecs::EcsEntity worker,bool stop_route){
    if(!c||!owns_actor(c,owner,worker))return CONSTRUCTION_OWNER;
    ecs::EcsEntity site{};
    if(!construction_worker_site(c,worker,&site))return CONSTRUCTION_INVALID;
    if(!site.generation)return CONSTRUCTION_OK;
    auto *t=task(c,site);if(!t||(t->worker != worker))return CONSTRUCTION_INVALID;
    // The worker's current owner may release the assignment after ownership
    // changes; site stock and completed work remain untouched.
    pause(c,*t,CONSTRUCTION_OK,stop_route);return CONSTRUCTION_OK;
}
bool construction_task(const Construction *c,ecs::EcsEntity site,ConstructionTask *out) {
    if(!c||!out)return false;
    if(const auto *t=get<ConstructionTask>(c,site,c->task)){*out=*t;return true;}
    BuildingView b_data{};const auto *b=world_building_view(*c->world,site,&b_data);
    if(!b||!b->finished||b->definition>=c->defs->building_count)return false;
    const auto duration=c->defs->buildings[b->definition]->construction_ns;
    if(!duration)return false;
    *out={b->owner,{},{},duration,CONSTRUCTION_COMPLETE,CONSTRUCTION_OK};
    return true;
}
bool construction_tick(Construction *c,uint64_t dt) {
    if(!c||!dt)return false;
    ecs::EcsQuery q{};
    if(ecs::ecs_query_begin(c->world->ecs,{&c->task,1},{},&q)!=ecs::ECS_OK)return false;
    ecs::EcsBatch rows{};ecs::EcsStatus status{};
    uint32_t completed=0;
    while((status=ecs::ecs_query_next(&q,&rows))==ecs::ECS_OK){
        size_t stride{};
        auto *sites=static_cast<ConstructionTask *>(ecs::ecs_batch_column(&rows,c->task,&stride));
        if(!sites||stride!=sizeof(ConstructionTask))return false;
        for(uint32_t i=0;i<rows.count;++i){
            auto &t=sites[i];const auto site=rows.entities[i];
            if(t.phase!=CONSTRUCTION_TO_SITE&&t.phase!=CONSTRUCTION_WORKING)continue;
            BuildingView b_data{};const auto *b=owned_site(c,t.owner,site,&b_data);
            if(!b||!headquarters(c,t.owner)||!owns_actor(c,t.owner,t.worker)){
                pause(c,t,CONSTRUCTION_INVALID,true);continue;
            }
            if(logistics_busy(c,t.worker)){pause(c,t,CONSTRUCTION_INTERRUPTED,false);continue;}
            LogisticsAccess p{};
            if(!logistics_construction_access(c->logistics,t.owner,site,&p)){
                pause(c,t,CONSTRUCTION_INVALID,true);continue;
            }
            const auto *m=get<MoveOrder>(c,t.worker,c->world->movement);
            const auto &def=*c->defs->buildings[b->definition];
            if(!ready_materials(c,site,def)){pause(c,t,CONSTRUCTION_INSUFFICIENT,true);continue;}
            if(t.phase==CONSTRUCTION_TO_SITE){
                const bool arrived=m&&m->state==MOVE_ARRIVED&&!m->route.generation&&near(c,t.worker,p);
                if(!m||((m->route != t.route)&&!arrived)){
                    pause(c,t,CONSTRUCTION_INTERRUPTED,false);continue;
                }
                if(arrived){
                    if(actors_stop(c->actors,t.owner,&t.worker,1)!=ACTORS_OK){
                        pause(c,t,CONSTRUCTION_INVALID,true);continue;
                    }
                    t.route={};t.phase=CONSTRUCTION_WORKING;
                }else if(m->state==MOVE_ARRIVED){pause(c,t,CONSTRUCTION_BLOCKED,true);}
                else{
                    if(mobility_immobile(*c->world,t.worker))continue;
                    const bool unavailable=m->state==MOVE_NO_PATH||m->state==MOVE_STALE;
                    const bool stalled=c->defs->blocked_retry_ns?
                        actors_route_stalled(c->actors,t.worker,dt,c->defs->blocked_retry_ns,&t.progress):
                        m->state==MOVE_BLOCKED;
                    if(unavailable||stalled){
                        if(c->defs->blocked_retry_ns&&actors_retry_access(c->actors,t.owner,t.worker,p.x,p.z,p.range,&t.failed_access)==ACTORS_OK){
                            t.route=get<MoveOrder>(c,t.worker,c->world->movement)->route;t.progress={};
                        }else pause(c,t,unavailable?CONSTRUCTION_NO_PATH:CONSTRUCTION_BLOCKED,true);
                    }
                }
                continue; // no counting travel interval as work
            }
            if(!m||m->route.generation||m->state!=MOVE_IDLE||!near(c,t.worker,p)){
                pause(c,t,CONSTRUCTION_INTERRUPTED,false);continue;
            }
            if(t.elapsed_ns>def.construction_ns)return false;
            const uint64_t remaining=def.construction_ns-t.elapsed_ns;
            if(dt<remaining){t.elapsed_ns+=dt;continue;}
            auto *finished=static_cast<ConstructionState *>(ecs::ecs_get(c->world->ecs,site,c->world->construction_state));
            if(!finished||completed==c->capacity)return false;
            // Consume stock only when all physical work is done. Inventory's
            // preflight/commit is atomic even for multiple resource inputs.
            const auto consumed=inventory_convert(logistics_inventory(c->logistics),t.owner,site,
                def.construction_inputs,def.construction_input_count,nullptr,0);
            if(consumed!=INVENTORY_OK){pause(c,t,inventory_status(consumed),false);continue;}
            finished->finished=true;
            t.elapsed_ns=def.construction_ns;t.worker={};t.route={};
            t.phase=CONSTRUCTION_COMPLETE;t.status=CONSTRUCTION_OK;
            c->completed[completed++]=site;
        }
    }
    if(status!=ecs::ECS_END)return false;
    // Structural removal must be deferred past the sparse query. Finished
    // Building + immutable definition can synthesize completed UI state.
    for(uint32_t i=0;i<completed;++i)
        if(ecs::ecs_remove(c->world->ecs,c->completed[i],c->task)!=ecs::ECS_OK)return false;
    return true;
}
} // namespace veingine::examples::veinbash
