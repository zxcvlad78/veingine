#include "simulation/armor.hpp"
#include "content/content.hpp"
#include "content/economy_content.hpp"
#include "simulation/economy/inventory.hpp"
#include "simulation/world/world_identity.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <stdlib.h>
#include <assert.h>
#include <math.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
struct Coverage {AnatomyRegionRef ref;double fraction;};
struct Profile {const ArmorProfileDef *source;Coverage *regions;AnatomyRegionRef anchor;bool bound;};
struct Fit {uint32_t prefab,slot,resource,profile;};
struct Staged {ItemInstanceView before;uint64_t identity;const Profile *profile;uint32_t remaining;double wear,hit_coverage;InventoryWearWrite write;};
bool same(AnatomyRegionRef a,AnatomyRegionRef b){return a.owner==b.owner&&a.layout==b.layout&&a.part==b.part;}
bool fit_less(const Fit &a,const Fit &b){if(a.prefab!=b.prefab)return a.prefab<b.prefab;if(a.slot!=b.slot)return a.slot<b.slot;return a.resource<b.resource;}
const ArmorResponseDef *response(const ArmorProfileDef &p,uint32_t type){
    uint32_t lo=0,hi=p.response_count;while(lo<hi){const uint32_t m=lo+(hi-lo)/2;if(p.responses[m].type<type)lo=m+1;else hi=m;}
    return lo<p.response_count&&p.responses[lo].type==type?p.responses+lo:nullptr;
}
double coverage(const Profile &p,AnatomyRegionRef ref){
    for(uint32_t i=0;i<p.source->region_count;++i)if(same(p.regions[i].ref,ref))return p.regions[i].fraction;
    return 0;
}
template<typename T>T *allocate(size_t &budget,uint64_t count){
    if(!count||count>SIZE_MAX/sizeof(T)||count*sizeof(T)>budget)return nullptr;
    auto *p=static_cast<T *>(calloc(size_t(count),sizeof(T)));if(p)budget-=size_t(count)*sizeof(T);return p;
}
}
struct ArmorRuntime {
    World *world;InventoryLedger *stock;Profile *profiles;Coverage *regions;Fit *fits;Staged *staged;
    uint32_t profile_count,fit_count,capacity,count;
    ecs::EcsEntity target,owner;AnatomyRegionRef region;
    bool active,hit,prepared;
};
void armor_destroy(ArmorRuntime *a){if(a){free(a->profiles);free(a->regions);free(a->fits);free(a->staged);free(a);}}
bool armor_create(World &w,const EconomyDefinitions &economy,InventoryLedger *stock,const ArmorConfig &config,const DamageCatalog &damage,ArmorRuntime **out){
    if(!out||!w.content||!stock||economy.content!=w.content||!armor_config_valid(config,damage))return false;
    *out=nullptr;const auto &content=*w.content;bool bindings=false;
    for(uint32_t i=0;i<content.prefab_count;++i){const auto &p=content.prefabs[i];const auto *key=prefab_armor_profile(p);if(!key)continue;
        uint32_t profile{};if(!prefab_instance_item(p)||!prefab_durability(p)||!prefab_item_mass(p)||prefab_motion(p)||prefab_footprint(p)||!armor_profile_find(config,key->key,&profile))return false;
        bindings=true;}
    if(!config.count)return !bindings;
    if(!bindings||!w.anatomy||config.budget<sizeof(ArmorRuntime))return false;
    size_t budget=config.budget-sizeof(ArmorRuntime);
    auto *a=static_cast<ArmorRuntime *>(calloc(1,sizeof(ArmorRuntime)));if(!a)return false;
    a->world=&w;a->stock=stock;a->profile_count=config.count;
    auto fail=[&](){armor_destroy(a);return false;};
    uint64_t regions=0,fits=0;uint32_t maximum=0;
    for(uint32_t i=0;i<config.count;++i)regions+=config.profiles[i].region_count;
    if(regions>UINT32_MAX)return fail();
    // Count only real allowed item/profile fittings, not actor population.
    for(uint32_t i=0;i<content.actor_count;++i){const auto *e=economy.actors[i];if(!e)continue;
        uint32_t active_slots=0;
        for(uint32_t slot=0;slot<e->slot_count;++slot){bool protected_slot=false;const auto &s=e->slots[slot];
            for(uint32_t j=0;j<s.allowed_count;++j){if(s.allowed[j]>=content.resource_count)return fail();
                if(prefab_armor_profile(*content.resources[s.allowed[j]])){if(fits==UINT32_MAX)return fail();++fits;protected_slot=true;}}
            active_slots+=protected_slot;}
        if(active_slots>maximum)maximum=active_slots;
    }
    if(!fits||fits>UINT32_MAX||!maximum)return fail();
    a->profiles=allocate<Profile>(budget,config.count);a->regions=allocate<Coverage>(budget,regions);
    a->fits=allocate<Fit>(budget,fits);a->staged=allocate<Staged>(budget,maximum);a->capacity=maximum;
    if(!a->profiles||!a->regions||!a->fits||!a->staged)return fail();
    uint32_t at=0;for(uint32_t i=0;i<config.count;++i){a->profiles[i]={config.profiles+i,a->regions+at,{},false};at+=config.profiles[i].region_count;}
    for(uint32_t i=0;i<content.actor_count;++i){const auto *e=economy.actors[i];if(!e)continue;const uint32_t prefab=uint32_t(content.actors[i]-content.prefabs);
        for(uint32_t slot=0;slot<e->slot_count;++slot){const auto &s=e->slots[slot];
            for(uint32_t j=0;j<s.allowed_count;++j){const uint32_t resource=s.allowed[j];const auto *key=prefab_armor_profile(*content.resources[resource]);if(!key)continue;
                uint32_t index{};if(!armor_profile_find(config,key->key,&index))return fail();auto &profile=a->profiles[index];const auto &p=*profile.source;AnatomyRegionRef anchor{};
                if(strcmp(s.id,p.slot)||!anatomy_region_resolve(w,i,p.component,p.anchor,&anchor)||!anatomy_armor_anchor(w,i,anchor,slot,resource)||(profile.bound&&!same(profile.anchor,anchor)))return fail();
                for(uint32_t r=0;r<p.region_count;++r){AnatomyRegionRef ref{};
                    if(!anatomy_region_resolve(w,i,p.component,p.regions[r].field,&ref)||(profile.bound&&!same(profile.regions[r].ref,ref)))return fail();
                    profile.regions[r]={ref,p.regions[r].coverage};}
                profile.anchor=anchor;profile.bound=true;a->fits[a->fit_count++]={prefab,slot,resource,index};
            }}
    }
    for(uint32_t i=0;i<config.count;++i)if(!a->profiles[i].bound)return fail();
    // Reject unused declared armor items; a profile may be shared by items.
    for(uint32_t r=0;r<content.resource_count;++r)if(prefab_armor_profile(*content.resources[r])){
        bool found=false;for(uint32_t i=0;i<a->fit_count;++i)if(a->fits[i].resource==r){found=true;break;}if(!found)return fail();}
    algorithm::heap_sort(a->fits,a->fit_count,fit_less);
    // Same slot alternatives cannot coexist. Across distinct simultaneous
    // slots equal layer order with overlapping regions would be ambiguous.
    for(uint32_t i=0;i<a->fit_count;++i)for(uint32_t j=i+1;j<a->fit_count&&a->fits[i].prefab==a->fits[j].prefab;++j){
        const auto &x=a->fits[i],&y=a->fits[j];if(x.slot==y.slot)continue;
        const auto &p=a->profiles[x.profile],&q=a->profiles[y.profile];if(p.source->layer!=q.source->layer)continue;
        for(uint32_t r=0;r<p.source->region_count;++r)if(coverage(q,p.regions[r].ref)>0)return fail();
    }
    *out=a;return true;
}
void armor_abort(ArmorRuntime *a){if(a){a->count=0;a->active=a->hit=a->prepared=false;a->target=a->owner={};a->region={};}}
bool armor_begin(ArmorRuntime *a,ecs::EcsEntity target){
    if(!a)return true;
    if(a->active)return false;
    auto &w=*a->world;const auto *prefab=world_prefab(w,target);if(!prefab)return false;
    const uint32_t index=uint32_t(prefab-w.content->prefabs);if(index>=w.content->prefab_count)return false;
    a->target=target;a->owner=world_owner(w,target);a->active=true;a->count=0;
    uint32_t lo=0,hi=a->fit_count;while(lo<hi){const uint32_t m=lo+(hi-lo)/2;if(a->fits[m].prefab<index)lo=m+1;else hi=m;}
    for(uint32_t i=lo;i<a->fit_count&&a->fits[i].prefab==index;){
        const uint32_t slot=a->fits[i].slot;uint32_t end=i+1;while(end<a->fit_count&&a->fits[end].prefab==index&&a->fits[end].slot==slot)++end;
        ecs::EcsEntity item{};if(!inventory_slot_instance(a->stock,target,slot,&item)){armor_abort(a);return false;}
        if(item.generation){ItemInstanceView v{};if(!inventory_instance_view(a->stock,item,&v)||v.slot!=slot||v.container!=target){armor_abort(a);return false;}
            bool matched=false;for(uint32_t j=i;j<end;++j)if(a->fits[j].resource==v.resource){
                const uint64_t id=world_identity(w,item);if(!id||!v.maximum||v.durability>v.maximum||a->count==a->capacity){armor_abort(a);return false;}
                a->staged[a->count++]={v,id,a->profiles+a->fits[j].profile,v.durability,0,0,{}};matched=true;break;}
            if(!matched&&prefab_armor_profile(*w.content->resources[v.resource])){armor_abort(a);return false;}}
        i=end;
    }
    algorithm::heap_sort(a->staged,a->count,[](const Staged &x,const Staged &y){
        return x.profile->source->layer!=y.profile->source->layer?x.profile->source->layer<y.profile->source->layer:x.identity<y.identity;});
    return true;
}
bool armor_hit_begin(ArmorRuntime *a,AnatomyRegionRef region,const AnatomyImpactPlan *plan){
    if(!a)return true;
    if(!a->active||a->hit||a->prepared||(plan&&plan->actor!=a->target))return false;
    a->region=region;a->hit=true;
    for(uint32_t i=0;i<a->count;++i){
        auto &s=a->staged[i];s.wear=0;s.hit_coverage=coverage(*s.profile,region);
        if(!(s.hit_coverage>0))continue;
        // A previous impact in this same target transaction can sever the
        // attachment while custody is still staged. It cannot protect again.
        AnatomyRegionState state{};
        if(!(plan?anatomy_plan_region_state(*a->world,*plan,s.profile->anchor,&state):
                  anatomy_region_state(*a->world,a->target,s.profile->anchor,&state)))return false;
        if(state!=ANATOMY_PRESENT)s.hit_coverage=0;
    }
    return true;
}
bool armor_transmit(void *opaque,uint32_t type,double incident,double *out){
    auto *a=static_cast<ArmorRuntime *>(opaque);if(!out||!isfinite(incident)||incident<0)return false;
    if(!a){*out=incident;return true;}
    if(!a->active||!a->hit||a->prepared)return false;
    for(uint32_t i=0;i<a->count&&incident>0;++i){auto &s=a->staged[i];if(!s.remaining)continue;
        const auto *r=response(*s.profile->source,type);const double c=s.hit_coverage;
        const double left=double(s.remaining)-s.wear;if(!r||!(c>0)||!(left>0))continue;
        // Condition-scaled fractional absorption, bounded by the remaining
        // physical wear budget, sequential outer-to-inner authored layers.
        const double absorbed=fmin(incident*c*r->attenuation*(left/s.before.maximum),left/r->wear);
        const double wear=fmin(left,absorbed*r->wear);
        if(!isfinite(absorbed)||!isfinite(wear)||absorbed<0||absorbed>incident||wear<0)return false;
        s.wear=fmin(double(s.remaining),s.wear+wear);incident-=absorbed;
    }
    *out=incident;return true;
}
bool armor_hit_end(ArmorRuntime *a){
    if(!a)return true;
    if(!a->active||!a->hit||a->prepared)return false;
    for(uint32_t i=0;i<a->count;++i){auto &s=a->staged[i];
        // Durability's existing integer resolution: round once per actual
        // physical impact, never per damage-type term. Positive wear cannot
        // persist as a hidden fractional remainder in the old wire schema.
        if(!isfinite(s.wear)||s.wear<0||s.wear>s.remaining)return false;
        s.remaining-=uint32_t(ceil(s.wear));s.wear=0;}
    a->hit=false;a->region={};return true;
}
bool armor_preflight(ArmorRuntime *a){
    if(!a)return true;
    if(!a->active||a->hit)return false;
    auto &w=*a->world;
    if(!a->owner.generation||!ecs::ecs_alive(w.ecs,a->owner)||world_owner(w,a->target)!=a->owner)return false;
    for(uint32_t i=0;i<a->count;++i){auto &s=a->staged[i];
        if(world_identity(w,s.before.entity)!=s.identity||!inventory_preflight_wear(a->stock,a->owner,s.before,s.remaining,&s.write))return false;
    }
    a->prepared=true;return true;
}
void armor_commit(ArmorRuntime *a){
    if(!a)return;
    assert(a->active&&a->prepared&&!a->hit); // internal preflight contract
    for(uint32_t i=0;i<a->count;++i)inventory_commit_wear(a->staged[i].write);
    armor_abort(a);
}
}
