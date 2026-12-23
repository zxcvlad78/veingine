#include "simulation/economy/recruitment.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include <math.h>
#include <stdlib.h>

namespace veingine::examples::veinbash {
struct Recruitment {
    World *world;
    Actors *actors;
    Logistics *logistics;
    const EconomyDefinitions *defs;
    ecs::EcsComponent task;
    ecs::EcsEntity *ready; // completion causes structural mutations; defer past query
    uint32_t capacity;
};
namespace {
template <typename T> const T *get(const Recruitment *r,ecs::EcsEntity e,ecs::EcsComponent c){
    return static_cast<const T *>(ecs::ecs_get_const(r->world->ecs,e,c));
}
RecruitmentTask *task(const Recruitment *r,ecs::EcsEntity e){
    return static_cast<RecruitmentTask *>(ecs::ecs_get(r->world->ecs,e,r->task));
}
const BuildingView *owned(const Recruitment *r,ecs::EcsEntity owner,ecs::EcsEntity e,BuildingView *out){
    const auto *b=world_building_view(*r->world,e,out);
    return b&&world_alive(*r->world,e)&&(b->owner == owner)&&get<Player>(r,owner,r->world->player)&&
           b->definition<r->defs->building_count?b:nullptr;
}
bool owned(const Recruitment *r,ecs::EcsEntity owner,ecs::EcsEntity e){BuildingView b{};return owned(r,owner,e,&b)!=nullptr;}
bool materials(const Recruitment *r,ecs::EcsEntity e,const EconomyRecruitment &def){
    if(!def.input_count||!def.inputs)return false;
    for(uint32_t i=0;i<def.input_count;++i){
        uint64_t have{};const auto &term=def.inputs[i];
        if(!term.quantity||!inventory_quantity(logistics_inventory(r->logistics),e,term.resource,&have)||
           have<term.quantity)return false;
    }
    return true;
}
RecruitmentStatus inventory_status(InventoryStatus s){
    switch(s){
    case INVENTORY_OK:return RECRUITMENT_OK;
    case INVENTORY_INSUFFICIENT:return RECRUITMENT_INSUFFICIENT;
    case INVENTORY_LIMIT:return RECRUITMENT_LIMIT;
    case INVENTORY_CAPACITY:return RECRUITMENT_CAPACITY;
    case INVENTORY_OWNER:return RECRUITMENT_OWNER;
    default:return RECRUITMENT_INVALID;
    }
}
void wait(RecruitmentTask &t,RecruitmentStatus s){t.phase=RECRUITMENT_WAITING;t.status=s;}
bool reserve(Recruitment *r){
    ecs::EcsQuery q{};ecs::EcsBatch rows{};
    if(ecs::ecs_query_begin(r->world->ecs,{&r->task,1},{},&q)!=ecs::ECS_OK)return false;
    uint32_t count=0;ecs::EcsStatus s{};
    while((s=ecs::ecs_query_next(&q,&rows))==ecs::ECS_OK){
        if(rows.count>UINT32_MAX-count)return false;
        count+=rows.count;
    }
    if(s!=ecs::ECS_END||count>=r->world->max_entities)return false;
    if(count+1<=r->capacity)return true;
    uint32_t n=r->capacity?r->capacity:1;
    while(n<count+1){
        if(n>r->world->max_entities/2){n=r->world->max_entities;break;}
        n*=2;
    }
    if(size_t(n)>SIZE_MAX/sizeof(ecs::EcsEntity))return false;
    auto *next=static_cast<ecs::EcsEntity *>(realloc(r->ready,size_t(n)*sizeof(ecs::EcsEntity)));
    if(!next)return false;
    r->ready=next;r->capacity=n;return true;
}
// Do not retain ECS column pointers across actor spawn/sparse registration.
// A failed transaction rolls back the private newborn actor and empty stock
// before returning. Nothing is published or consumed on blocked/capacity paths.
bool complete(Recruitment *r,ecs::EcsEntity building){
    const auto *old=task(r,building);
    if(!old||old->phase!=RECRUITMENT_TRAINING||old->recruitment>=r->defs->recruitment_count)return false;
    auto t=*old;const auto &def=r->defs->recruitments[t.recruitment];
    BuildingView b_data{};const auto *b=owned(r,t.owner,building,&b_data);
    if(!b||!b->finished||b->definition!=def.building){wait(t,RECRUITMENT_OWNER);}
    else if(!materials(r,building,def)){wait(t,RECRUITMENT_INSUFFICIENT);}
    else {
        LogisticsAccess p{};uint32_t cell{};float x{},z{};
        auto *map=r->world->map;
        if(!logistics_building_access(r->logistics,t.owner,building,&p)||
           !map_world_to_cell(map,p.x,p.z,&cell)||!map_cell_center(map,cell,&x,&z)||
           hypot(double(x)-p.x,double(z)-p.z)>p.range){wait(t,RECRUITMENT_BLOCKED);}
        else {
            const ActorSpawn spawn{t.owner,def.actor,x,z};ecs::EcsEntity newborn{};
            struct Setup {Recruitment *r;ecs::EcsEntity owner,building;const EconomyRecruitment *def;InventoryStatus status;};
            Setup setup{r,t.owner,building,&def,INVENTORY_OK};
            const ActorSpawnSetup hooks{&setup,[](void *opaque,ecs::EcsEntity e){
                auto &s=*static_cast<Setup *>(opaque);
                s.status=logistics_register_recruited_actor(s.r->logistics,e);
                if(s.status==INVENTORY_OK)s.status=inventory_convert(logistics_inventory(s.r->logistics),s.owner,s.building,
                    s.def->inputs,s.def->input_count,nullptr,0);
                return s.status==INVENTORY_OK;
            },[](void *opaque,ecs::EcsEntity e){
                auto &s=*static_cast<Setup *>(opaque);auto *ledger=logistics_inventory(s.r->logistics);
                InventoryTotals totals{};
                return !inventory_totals(ledger,e,&totals)||inventory_detach(ledger,e,s.owner)==INVENTORY_OK;
            }};
            const auto placed=actors_spawn_with(r->actors,spawn,hooks,&newborn);
            if(placed==ACTORS_INTERNAL)return false;
            if(placed!=ACTORS_OK){
                wait(t,placed==ACTORS_OCCUPIED?RECRUITMENT_BLOCKED:
                       placed==ACTORS_LIMIT?RECRUITMENT_LIMIT:
                       placed==ACTORS_SETUP_REJECTED?inventory_status(setup.status):RECRUITMENT_INVALID);
            }else{t.elapsed_ns=def.duration_ns;t.spawned=newborn;t.phase=RECRUITMENT_COMPLETE;t.status=RECRUITMENT_OK;}
        }
    }
    auto *out=task(r,building);
    if(!out)return false;
    *out=t;return true;
}
} // namespace
Recruitment *recruitment_create(World *w,Actors *actors,Logistics *log,const EconomyDefinitions *defs){
    if(!w||!w->ecs||!w->content||!w->map||!actors||!log||!logistics_inventory(log)||!defs||
       defs->content!=w->content||(defs->recruitment_count&&!defs->recruitments)||
       defs->actor_count!=w->content->actor_count||defs->building_count!=w->content->building_count)return nullptr;
    auto *r=static_cast<Recruitment *>(calloc(1,sizeof(Recruitment)));
    if(!r)return nullptr;
    r->world=w;r->actors=actors;r->logistics=log;r->defs=defs;
    if(ecs::ecs_register(w->ecs,{sizeof(RecruitmentTask),alignof(RecruitmentTask),ecs::ECS_SPARSE},&r->task)!=ecs::ECS_OK){
        free(r);return nullptr;
    }
    return r;
}
void recruitment_destroy(Recruitment *r){if(r){free(r->ready);free(r);}}
RecruitmentStatus recruitment_start(Recruitment *r,ecs::EcsEntity owner,ecs::EcsEntity building,uint32_t index){
    if(!r||!logistics_bootstrap_finished(r->logistics)||index>=r->defs->recruitment_count)return RECRUITMENT_INVALID;
    BuildingView b_data{};const auto *b=owned(r,owner,building,&b_data);
    if(!b)return RECRUITMENT_OWNER;
    if(!b->finished)return RECRUITMENT_BLOCKED;
    const auto &def=r->defs->recruitments[index];
    if(def.building!=b->definition||def.actor>=r->defs->actor_count||!def.duration_ns||
       !def.input_count||!def.inputs)return RECRUITMENT_INVALID;
    auto *old=task(r,building);
    if(old&&old->phase==RECRUITMENT_TRAINING)return RECRUITMENT_BUSY;
    if(!materials(r,building,def))return RECRUITMENT_INSUFFICIENT;
    const uint64_t elapsed=old&&(old->owner == owner)&&old->phase==RECRUITMENT_WAITING&&
        old->recruitment==index?old->elapsed_ns:0;
    if(elapsed>def.duration_ns)return RECRUITMENT_INVALID;
    const RecruitmentTask next{owner,index,elapsed,RECRUITMENT_TRAINING,RECRUITMENT_OK,{}};
    if(old){*old=next;return RECRUITMENT_OK;}
    if(!reserve(r))return RECRUITMENT_LIMIT;
    const auto added=ecs::ecs_add(r->world->ecs,building,r->task,&next);
    return added==ecs::ECS_OK?RECRUITMENT_OK:RECRUITMENT_LIMIT;
}
RecruitmentStatus recruitment_cancel(Recruitment *r,ecs::EcsEntity owner,ecs::EcsEntity building){
    if(!r)return RECRUITMENT_INVALID;
    if(!owned(r,owner,building))return RECRUITMENT_OWNER;
    const auto *t=task(r,building);
    if(!t)return RECRUITMENT_OK;
    if((t->owner != owner))return RECRUITMENT_OWNER;
    return ecs::ecs_remove(r->world->ecs,building,r->task)==ecs::ECS_OK?RECRUITMENT_OK:RECRUITMENT_INVALID;
}
bool recruitment_task(const Recruitment *r,ecs::EcsEntity building,RecruitmentTask *out){
    if(!r||!out)return false;
    const auto *t=get<RecruitmentTask>(r,building,r->task);
    if(!t)return false;
    *out=*t;return true;
}
bool recruitment_tick(Recruitment *r,uint64_t dt){
    if(!r||!dt)return false;
    ecs::EcsQuery q{};ecs::EcsBatch rows{};ecs::EcsStatus s{};uint32_t count=0;
    if(ecs::ecs_query_begin(r->world->ecs,{&r->task,1},{},&q)!=ecs::ECS_OK)return false;
    while((s=ecs::ecs_query_next(&q,&rows))==ecs::ECS_OK){
        size_t stride{};
        auto *tasks=static_cast<RecruitmentTask *>(ecs::ecs_batch_column(&rows,r->task,&stride));
        if(!tasks||stride!=sizeof(RecruitmentTask))return false;
        for(uint32_t i=0;i<rows.count;++i){
            auto &t=tasks[i];const auto e=rows.entities[i];
            if(t.phase!=RECRUITMENT_TRAINING)continue;
            BuildingView b_data{};const auto *b=owned(r,t.owner,e,&b_data);
            if(t.recruitment>=r->defs->recruitment_count||!b||!b->finished||
               r->defs->recruitments[t.recruitment].building!=b->definition){wait(t,RECRUITMENT_OWNER);continue;}
            const auto &def=r->defs->recruitments[t.recruitment];
            if(t.elapsed_ns>def.duration_ns)return false;
            if(!materials(r,e,def)){wait(t,RECRUITMENT_INSUFFICIENT);continue;}
            const uint64_t remaining=def.duration_ns-t.elapsed_ns;
            if(dt<remaining){t.elapsed_ns+=dt;continue;}
            t.elapsed_ns=def.duration_ns;
            if(count==r->capacity)return false;
            r->ready[count++]=e;
        }
    }
    if(s!=ecs::ECS_END)return false;
    for(uint32_t i=0;i<count;++i)if(!complete(r,r->ready[i]))return false;
    return true;
}
} // namespace veingine::examples::veinbash
