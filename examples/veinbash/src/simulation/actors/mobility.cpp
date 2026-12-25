#include "simulation/actors/mobility.hpp"
#include "simulation/anatomy.hpp"
#include "simulation/economy/inventory.hpp"
#include "content/content.hpp"
#include "content/lua_read.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
struct Mobility {
    const LocomotionProfileDef *profiles{};
    uint32_t *by_prefab{},*dirty_slots{};
    ecs::EcsEntity *dirty{};
    InventoryLedger *inventory{};
    size_t bytes{};
    uint64_t recomputed{};
    uint32_t count{},capacity{};
    bool invalid{};
};
namespace {
constexpr uint32_t none=UINT32_MAX;
uint32_t find_profile(const LocomotionConfig &c,const char *key){
    for(uint32_t i=0;i<c.count;++i)if(!strcmp(c.profiles[i].key,key))return i;
    return none;
}
uint32_t profile_index(const World &w,const PrefabDefinition &p){
    if(!w.mobility||!w.content)return none;
    const auto index=uint32_t(&p-w.content->prefabs);
    return index<w.content->prefab_count&&w.mobility->by_prefab[index]?w.mobility->by_prefab[index]-1:none;
}
double burden(const LocomotionProfileDef &p,double fraction){
    if(!p.count)return 1;
    // The full curve was validated at load. Only interpolation of actual
    // normalized mass occurs on a dirty actor, never in the movement hot loop.
    uint32_t lo=0,hi=p.count-1;
    while(hi-lo>1){const auto mid=lo+(hi-lo)/2;if(fraction<p.curve[mid].load)hi=mid;else lo=mid;}
    const auto &a=p.curve[lo],&b=p.curve[hi];
    return double(a.speed)+(double(b.speed)-a.speed)*(fraction-a.load)/(double(b.load)-a.load);
}
bool refresh(World &w,ecs::EcsEntity e){
    auto &m=*w.mobility;
    if(!ecs::ecs_alive(w.ecs,e)||world_corpse(w,e))return true;
    const auto *motion=world_motion(w,e);const auto *prefab=world_prefab(w,e);
    auto *cache=static_cast<EffectiveMotion *>(ecs::ecs_get(w.ecs,e,w.effective_motion));
    if(!motion||!prefab||!cache||!isfinite(motion->speed)||motion->speed<0)return false;
    const uint32_t profile=profile_index(w,*prefab);if(profile==none)return false;
    const auto &policy=m.profiles[profile];
    double load=1;
    if(policy.count){
        InventoryTotals total{};
        if(!m.inventory||!inventory_totals(m.inventory,e,&total)||!isfinite(total.mass_kg)||total.mass_kg<0)return false;
        if(world_physical_inventory(w,e)){
            const auto *lift=world_body_lift(w,e);
            if(!lift||!body_lift_valid(*lift)||total.capacity.units)return false;
            load=burden(policy,total.mass_kg>=lift->max_kg?1:total.mass_kg/lift->max_kg);
        }else{
            if(!inventory_capacity_valid(total.capacity)||total.mass_kg>total.capacity.mass_kg)return false;
            load=burden(policy,total.mass_kg/total.capacity.mass_kg);
        }
    }
    const double function=anatomy_locomotion_scale(w,e);
    if(!isfinite(function)||function<0||function>1||!isfinite(load)||load<0||load>1)return false;
    // Each physical input applies once. Tissue/joint function sets gait
    // capability; the authored curve describes the actual carried burden.
    // No hidden reduction of inventory capacity or second mass/HP authority.
    cache->speed=float(double(motion->speed)*function*load);
    if(m.recomputed!=UINT64_MAX)++m.recomputed;
    return isfinite(cache->speed)&&cache->speed>=0&&cache->speed<=motion->speed;
}
}
bool mobility_configure(World &w,const LocomotionConfig &c){
    if(!w.ecs||!w.content||w.mobility||w.effective_motion!=none||bool(c.count)!=bool(c.profiles)||
       bool(c.count)!=bool(c.budget)||c.count==none)return false;
    for(uint32_t i=0;i<c.count;++i){
        const auto &p=c.profiles[i];
        if(!p.key||!lua_read::key_valid(p.key,strlen(p.key))||!locomotion_curve_valid(p.curve,p.count))return false;
        for(uint32_t j=0;j<i;++j)if(!strcmp(c.profiles[j].key,p.key))return false;
    }
    bool used=false;
    for(uint32_t i=0;i<w.content->prefab_count;++i){
        const auto &p=w.content->prefabs[i];const auto *key=prefab_locomotion_profile(p);
        const bool gait=anatomy_locomotion_authored(w,p);
        if(!key){if(gait)return false;continue;}
        const uint32_t n=find_profile(c,key->key);
        if(n==none||!prefab_motion(p)||(!c.profiles[n].count&&!gait)||
           (c.profiles[n].count&&!prefab_inventory_capacity(p)&&!(prefab_physical_inventory(p)&&prefab_body_lift(p))))return false;
        used=true;
    }
    if(!used)return true; // legacy: no registration, no queue, no extra arena
    if(!w.max_entities||w.max_entities==none||c.budget<sizeof(Mobility))return false;
    size_t left=c.budget-sizeof(Mobility);
    if(w.content->prefab_count>left/sizeof(uint32_t))return false;
    left-=size_t(w.content->prefab_count)*sizeof(uint32_t);
    constexpr size_t stride=sizeof(uint32_t)+sizeof(ecs::EcsEntity);
    if(w.max_entities>left/stride)return false;
    auto *m=static_cast<Mobility *>(calloc(1,sizeof(Mobility)));if(!m)return false;
    m->by_prefab=static_cast<uint32_t *>(calloc(w.content->prefab_count,sizeof(uint32_t)));
    m->dirty_slots=static_cast<uint32_t *>(calloc(w.max_entities,sizeof(uint32_t)));
    m->dirty=static_cast<ecs::EcsEntity *>(malloc(size_t(w.max_entities)*sizeof(ecs::EcsEntity)));
    if(!m->by_prefab||!m->dirty_slots||!m->dirty){mobility_destroy(m);return false;}
    m->profiles=c.profiles;m->capacity=w.max_entities;
    m->bytes=sizeof(Mobility)+size_t(w.content->prefab_count)*sizeof(uint32_t)+size_t(w.max_entities)*stride;
    for(uint32_t i=0;i<w.content->prefab_count;++i)
        if(const auto *key=prefab_locomotion_profile(w.content->prefabs[i]))m->by_prefab[i]=find_profile(c,key->key)+1;
    const ecs::EcsComponentDesc desc{sizeof(EffectiveMotion),alignof(EffectiveMotion),ecs::ECS_ARCHETYPE};
    if(ecs::ecs_register(w.ecs,desc,&w.effective_motion)!=ecs::ECS_OK){mobility_destroy(m);w.effective_motion=none;return false;}
    w.mobility=m;return true;
}
void mobility_destroy(Mobility *m){if(m){free(m->by_prefab);free(m->dirty_slots);free(m->dirty);free(m);}}
bool mobility_bind_inventory(World &w,InventoryLedger *stock){
    if(!w.mobility)return true;
    if(!stock||w.mobility->inventory)return false;
    w.mobility->inventory=stock;return true;
}
ecs::EcsComponent mobility_component_for(const World &w,const PrefabDefinition &p){
    return profile_index(w,p)!=none?w.effective_motion:none;
}
void mobility_mark_dirty(World &w,ecs::EcsEntity e){
    if(!w.mobility||!ecs::ecs_has(w.ecs,e,w.effective_motion))return;
    auto &m=*w.mobility;
    if(e.index>=m.capacity){m.invalid=true;return;}
    auto &slot=m.dirty_slots[e.index];
    if(slot){
        if(slot>m.count){m.invalid=true;return;}
        m.dirty[slot-1]=e;return; // newer generation replaces stale work
    }
    if(m.count==m.capacity){m.invalid=true;return;}
    m.dirty[m.count]=e;slot=++m.count;
}
bool mobility_flush(World &w){
    if(!w.mobility)return true;
    auto &m=*w.mobility;
    if(m.invalid)return false;
    for(uint32_t i=0;i<m.count;++i){
        const auto e=m.dirty[i];
        if(m.dirty_slots[e.index]!=i+1||!refresh(w,e)){m.invalid=true;return false;}
        m.dirty_slots[e.index]=0;
    }
    m.count=0;return true;
}
MobilityStats mobility_stats(const World &w){
    return w.mobility?MobilityStats{w.mobility->bytes,w.mobility->recomputed,w.mobility->count}:MobilityStats{};
}
float world_effective_speed(const World &w,ecs::EcsEntity e){
    const auto *motion=world_motion(w,e);if(!motion)return 0;
    if(w.mobility){
        const auto *cache=static_cast<const EffectiveMotion *>(ecs::ecs_get_const(w.ecs,e,w.effective_motion));
        if(cache)return cache->speed;
    }
    return motion->speed;
}
bool mobility_immobile(const World &w,ecs::EcsEntity e){
    if(!w.mobility)return false;
    const auto *cache=static_cast<const EffectiveMotion *>(ecs::ecs_get_const(w.ecs,e,w.effective_motion));
    return cache&&cache->speed==0;
}
}
