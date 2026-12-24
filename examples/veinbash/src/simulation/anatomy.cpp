#include "simulation/anatomy.hpp"
#include "content/content.hpp"
#include "content/economy_content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <stdlib.h>
#include <string.h>
#include <math.h>
namespace veingine::examples::veinbash {
namespace {
struct Part {size_t offset;double capacity,hit_end,attack_weight;float threshold;bool loss;};
struct Support {uint32_t prefab,part,slot,resource;float floor;bool replacement;};
struct SlotRule {uint32_t prefab,slot,part;};
struct Layout {const schema::Schema *schema;ecs::EcsComponent component;uint32_t first,count;double hit_total,attack_total;};
float condition(const void *payload,size_t offset){float value;memcpy(&value,static_cast<const uint8_t *>(payload)+offset,sizeof(value));return value;}
bool missing(const Part &p,float value){return p.loss&&value==0;}
bool condition_valid(const Part &p,float value){return isfinite(value)&&value>=0&&value<=1&&(!p.loss||value==0||value>p.threshold);}
const schema::Property *find_field(const schema::Schema &s,const char *key){
    if(!key)return nullptr;
    for(uint32_t i=0;i<s.property_count;++i)if(!strcmp(s.properties[i].key,key))return s.properties+i;
    return nullptr;
}
bool data_schema(const schema::Schema *s){
    uint32_t n{};const auto *native=prefab_schemas(&n);
    for(uint32_t i=0;i<n;++i)if(native[i]==s)return false;
    return s&&s->storage.size&&s->property_count;
}
// SplitMix64 finalizer: stable numeric arbitration, not a random stream or
// network identity. The match tick is restored by MatchSave.
uint64_t mix(uint64_t x){x=(x^(x>>30))*UINT64_C(0xbf58476d1ce4e5b9);x=(x^(x>>27))*UINT64_C(0x94d049bb133111eb);return x^(x>>31);}
}
struct Anatomy {
    Layout *layouts;Part *parts;uint32_t *by_prefab;Support *supports;SlotRule *rules;uint64_t *mapped_items;
    uint32_t count,support_count,rule_count;InventoryLedger *inventory;
};
namespace {
const Layout *layout_for(const World &w,ecs::EcsEntity e,uint32_t *prefab_index=nullptr){
    if(!w.anatomy)return nullptr;
    const auto *p=world_prefab(w,e);if(!p)return nullptr;
    // PrefabRef always borrows one of the immutable Content definitions.
    const auto index=uint32_t(p-w.content->prefabs);
    if(index>=w.content->prefab_count)return nullptr;
    if(prefab_index)*prefab_index=index;
    const uint32_t binding=w.anatomy->by_prefab[index];
    return binding?w.anatomy->layouts+binding-1:nullptr;
}
bool payload_valid(const Anatomy &a,const Layout &layout,const void *payload){
    if(!payload)return false;
    for(uint32_t i=0;i<layout.count;++i){const auto &p=a.parts[layout.first+i];if(!condition_valid(p,condition(payload,p.offset)))return false;}
    return true;
}
uint32_t support_begin(const Anatomy &a,uint32_t prefab){
    uint32_t lo=0,hi=a.support_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(a.supports[mid].prefab<prefab)lo=mid+1;else hi=mid;}
    return lo;
}
const SlotRule *slot_rule(const Anatomy &a,uint32_t prefab,uint32_t slot){
    uint32_t lo=0,hi=a.rule_count;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;const auto &r=a.rules[mid];
        if(r.prefab<prefab||(r.prefab==prefab&&r.slot<slot))lo=mid+1;else hi=mid;}
    return lo<a.rule_count&&a.rules[lo].prefab==prefab&&a.rules[lo].slot==slot?a.rules+lo:nullptr;
}
uint32_t named_slot(const EconomyPrefab &gear,const char *name){
    if(!name||!gear.capacity||!gear.slots)return UINT32_MAX;
    for(uint32_t i=0;i<gear.slot_count;++i)if(!strcmp(gear.slots[i].id,name))return i;
    return UINT32_MAX;
}
struct ReleaseContext {const Anatomy *anatomy;uint32_t prefab,part;};
bool release_dependent(void *opaque,uint32_t slot){
    const auto &c=*static_cast<const ReleaseContext *>(opaque);const auto *rule=slot_rule(*c.anatomy,c.prefab,slot);
    return rule&&rule->part==c.part;
}
}
void anatomy_destroy(Anatomy *a){if(a){free(a->layouts);free(a->parts);free(a->by_prefab);free(a->supports);free(a->rules);free(a->mapped_items);free(a);}}
bool anatomy_configure(World &w,const AnatomyConfig &cfg,const EconomyDefinitions &economy){
    if(w.anatomy||!w.content||!w.prefab_database)return false;
    if(!cfg.count)return !cfg.layouts&&!cfg.budget;
    if(!cfg.layouts||economy.content!=w.content||economy.prefab_count!=w.content->prefab_count||!economy.prefabs||cfg.budget<sizeof(Anatomy))return false;
    size_t left=cfg.budget-sizeof(Anatomy);
    if(cfg.count>left/sizeof(Layout))return false;
    left-=size_t(cfg.count)*sizeof(Layout);
    if(w.content->prefab_count>left/sizeof(uint32_t))return false;
    left-=size_t(w.content->prefab_count)*sizeof(uint32_t);
    uint32_t parts=0;
    for(uint32_t i=0;i<cfg.count;++i){
        const auto &l=cfg.layouts[i];
        if(!l.component||!l.parts||!l.count||l.count>UINT32_MAX-parts)return false;
        parts+=l.count;
    }
    if(parts>left/sizeof(Part))return false;
    left-=size_t(parts)*sizeof(Part);
    auto *a=static_cast<Anatomy *>(calloc(1,sizeof(Anatomy)));if(!a)return false;
    a->count=cfg.count;a->layouts=static_cast<Layout *>(calloc(cfg.count,sizeof(Layout)));
    a->parts=static_cast<Part *>(calloc(parts,sizeof(Part)));
    a->by_prefab=static_cast<uint32_t *>(calloc(w.content->prefab_count,sizeof(uint32_t)));
    auto fail=[&](){anatomy_destroy(a);return false;};
    if(!a->layouts||!a->parts||!a->by_prefab)return fail();
    uint32_t first=0;
    for(uint32_t i=0;i<cfg.count;++i){
        const auto &def=cfg.layouts[i];auto &layout=a->layouts[i];
        const auto *bind=ecsdb::database_find(w.prefab_database,def.component);
        if(!bind||!data_schema(bind->schema)||bind->schema->property_count!=def.count)return fail();
        for(uint32_t j=0;j<i;++j)if(a->layouts[j].component==bind->component)return fail();
        layout={bind->schema,bind->component,first,def.count,0,0};
        for(uint32_t j=0;j<def.count;++j){
            const auto &p=def.parts[j];const auto *field=find_field(*bind->schema,p.field);
            if(bool(p.supports)!=bool(p.support_count)||bool(p.replacements)!=bool(p.replacement_count)||
                ((p.support_count||p.replacement_count)&&!(p.attack_weight>0))||
                bool(p.loss.slots)!=bool(p.loss.count)||(!p.loss.enabled&&(p.loss.count||p.loss.threshold||p.replacement_count))||
                (p.loss.enabled&&(!isfinite(p.loss.threshold)||p.loss.threshold<0||p.loss.threshold>=1)))return fail();
            if(!field||field->type!=schema::PropertyType::f32||field->offset%alignof(float)||
                field->offset>bind->schema->storage.size||sizeof(float)>bind->schema->storage.size-field->offset||
                bind->schema->storage.alignment<alignof(float)||!isfinite(p.capacity)||p.capacity<=0||
                !isfinite(p.hit_weight)||p.hit_weight<=0||!isfinite(p.attack_weight)||p.attack_weight<0)return fail();
            for(uint32_t k=0;k<j;++k)if(a->parts[first+k].offset==field->offset)return fail();
            const double before=layout.hit_total;layout.hit_total+=p.hit_weight;layout.attack_total+=p.attack_weight;
            if(!(layout.hit_total>before)||!isfinite(layout.hit_total)||!isfinite(layout.attack_total))return fail();
            a->parts[first+j]={field->offset,p.capacity,layout.hit_total,p.attack_weight,p.loss.threshold,p.loss.enabled};
        }
        bool used=false;
        for(uint32_t j=0;j<w.content->prefab_count;++j){
            const auto &p=w.content->prefabs[j];const auto *value=prefab_component(p,*bind->schema);
            if(!value)continue;
            if(a->by_prefab[j]||!prefab_health(p)||!prefab_motion(p)||!payload_valid(*a,layout,value))return fail();
            a->by_prefab[j]=i+1;used=true;
        }
        if(!used)return fail();
        first+=def.count;
    }
    // One cold map of real item effects and slot/region dependencies. Slots
    // are indexed independently of the effect table so ordinary gear shares
    // the same capability gate and loss release (no per-actor metadata).
    uint32_t support_count=0,rule_capacity=0;
    for(uint32_t i=0;i<w.content->prefab_count;++i)if(a->by_prefab[i]){
        const auto &def=cfg.layouts[a->by_prefab[i]-1];
        for(uint32_t j=0;j<def.count;++j){
            const auto &p=def.parts[j];const uint64_t effects=uint64_t(p.support_count)+p.replacement_count;
            if(effects>UINT32_MAX-support_count||effects+p.loss.count>UINT32_MAX-rule_capacity)return fail();
            support_count+=uint32_t(effects);rule_capacity+=uint32_t(effects+p.loss.count);
        }
    }
    if(support_count>left/sizeof(Support))return fail();
    left-=size_t(support_count)*sizeof(Support);
    if(rule_capacity>left/sizeof(SlotRule))return fail();
    left-=size_t(rule_capacity)*sizeof(SlotRule);
    const size_t resource_words=support_count?size_t(w.content->resource_count)/64+(w.content->resource_count%64!=0):0;
    if(resource_words>left/sizeof(uint64_t))return fail();
    if(support_count){
        a->supports=static_cast<Support *>(calloc(support_count,sizeof(Support)));
        a->mapped_items=static_cast<uint64_t *>(calloc(resource_words,sizeof(uint64_t)));
        if(!a->supports||!a->mapped_items)return fail();
    }
    if(rule_capacity){a->rules=static_cast<SlotRule *>(calloc(rule_capacity,sizeof(SlotRule)));if(!a->rules)return fail();}
    for(uint32_t i=0;i<w.content->prefab_count;++i)if(a->by_prefab[i]){
        const auto &def=cfg.layouts[a->by_prefab[i]-1];const auto &gear=economy.prefabs[i];
        const uint32_t begin=a->support_count,rule_begin=a->rule_count;
        auto rule=[&](uint32_t part,uint32_t slot){
            if(slot==UINT32_MAX)return false;
            for(uint32_t n=rule_begin;n<a->rule_count;++n)if(a->rules[n].slot==slot)return a->rules[n].part==part;
            if(a->rule_count>=rule_capacity)return false;
            a->rules[a->rule_count++]={i,slot,part};return true;
        };
        for(uint32_t j=0;j<def.count;++j){
            const auto &part=def.parts[j];
            for(uint32_t k=0;k<part.loss.count;++k){
                const auto slot=named_slot(gear,part.loss.slots[k]);
                for(uint32_t n=0;n<k;++n)if(named_slot(gear,part.loss.slots[n])==slot)return fail();
                if(!rule(j,slot))return fail();
            }
            auto effects=[&](const AnatomySupportDef *list,uint32_t count,bool replacement){
                for(uint32_t k=0;k<count;++k){
                    const auto &s=list[k];uint32_t resource{};
                    const auto slot=named_slot(gear,s.slot);
                    if(!s.resource||!isfinite(s.floor)||s.floor<=0||s.floor>1||slot==UINT32_MAX||
                       !content_find_resource(*w.content,s.resource,&resource)||
                       prefab_instance_item(*w.content->resources[resource])||!rule(j,slot))return false;
                    const auto &allowed=gear.slots[slot];bool compatible=false;
                    for(uint32_t n=0;n<allowed.allowed_count;++n)compatible|=allowed.allowed[n]==resource;
                    if(!compatible)return false;
                    for(uint32_t n=begin;n<a->support_count;++n)
                        if(a->supports[n].slot==slot&&a->supports[n].resource==resource)return false;
                    a->supports[a->support_count++]={i,j,slot,resource,s.floor,replacement};
                    a->mapped_items[resource/64]|=UINT64_C(1)<<(resource%64);
                }
                return true;
            };
            if(!effects(part.supports,part.support_count,false)||!effects(part.replacements,part.replacement_count,true))return fail();
        }
    }
    if(a->support_count!=support_count)return fail();
    algorithm::heap_sort(a->rules,a->rule_count,[](const SlotRule &x,const SlotRule &y){return x.prefab<y.prefab||(x.prefab==y.prefab&&x.slot<y.slot);});
    w.anatomy=a;return true;
}
bool anatomy_bind_inventory(World &w,InventoryLedger *stock){
    if(!w.anatomy||!w.anatomy->rule_count)return true;
    if(!stock||w.anatomy->inventory)return false;
    w.anatomy->inventory=stock;return true;
}
bool anatomy_region_resolve(const World &w,uint32_t actor_definition,const char *component,const char *field,AnatomyRegionRef *out){
    if(!out||!w.anatomy||!w.content||!component||!field||actor_definition>=w.content->actor_count)return false;
    const auto *prefab=w.content->actors[actor_definition];
    if(!prefab)return false;
    const uint32_t index=uint32_t(prefab-w.content->prefabs);
    if(index>=w.content->prefab_count)return false;
    const auto &a=*w.anatomy;const uint32_t encoded=a.by_prefab[index];
    const auto *binding=ecsdb::database_find(w.prefab_database,component);
    if(!encoded||encoded>a.count||!binding)return false;
    const auto &layout=a.layouts[encoded-1];
    if(layout.schema!=binding->schema||layout.component!=binding->component)return false;
    const auto *p=find_field(*layout.schema,field);
    if(!p)return false;
    for(uint32_t i=0;i<layout.count;++i){
        const auto &part=a.parts[layout.first+i];
        if(part.offset==p->offset&&part.loss){*out={&a,encoded-1,i};return true;}
    }
    return false;
}
bool anatomy_region_missing(const World &w,ecs::EcsEntity actor,AnatomyRegionRef ref,bool *out){
    if(!out||!w.anatomy||ref.owner!=w.anatomy||ref.layout>=w.anatomy->count)return false;
    const auto *layout=layout_for(w,actor);
    if(!layout||layout!=w.anatomy->layouts+ref.layout||ref.part>=layout->count)return false;
    const auto *payload=ecs::ecs_get_const(w.ecs,actor,layout->component);if(!payload)return false;
    const auto &part=w.anatomy->parts[layout->first+ref.part];const float v=condition(payload,part.offset);
    if(!part.loss||!condition_valid(part,v))return false;
    *out=missing(part,v);return true;
}
bool anatomy_region_replacement(const World &w,uint32_t actor_definition,AnatomyRegionRef ref,uint32_t slot,uint32_t resource){
    if(!w.anatomy||ref.owner!=w.anatomy||ref.layout>=w.anatomy->count||!w.content||actor_definition>=w.content->actor_count)return false;
    const auto *prefab=w.content->actors[actor_definition];if(!prefab)return false;
    const uint32_t index=uint32_t(prefab-w.content->prefabs);
    const auto &a=*w.anatomy;
    if(index>=w.content->prefab_count||a.by_prefab[index]!=ref.layout+1||ref.part>=a.layouts[ref.layout].count)return false;
    for(uint32_t i=support_begin(a,index);i<a.support_count&&a.supports[i].prefab==index;++i){
        const auto &s=a.supports[i];if(s.part==ref.part&&s.slot==slot&&s.resource==resource)return s.replacement;
    }
    return false;
}
double anatomy_attack_scale(const World &w,ecs::EcsEntity actor){
    uint32_t prefab{};const auto *layout=layout_for(w,actor,&prefab);if(!layout)return 1;
    const auto &a=*w.anatomy;const auto *payload=ecs::ecs_get_const(w.ecs,actor,layout->component);if(!payload)return NAN;
    uint32_t support=support_begin(a,prefab);
    double sum=0;
    for(uint32_t i=0;i<layout->count;++i){
        const auto &p=a.parts[layout->first+i];float v=condition(payload,p.offset);
        if(!condition_valid(p,v))return NAN;
        const bool lost=missing(p,v);
        // Only consult the actual ledger if an equipped support could improve
        // this damaged region, never for a healthy region or unrelated slot.
        while(support<a.support_count&&a.supports[support].prefab==prefab&&a.supports[support].part==i){
            const auto &s=a.supports[support++];if(s.floor<=v||!p.attack_weight||s.replacement!=lost)continue;
            uint32_t item{};if(!a.inventory||!inventory_slot_resource(a.inventory,actor,s.slot,&item))return NAN;
            if(item==s.resource)v=s.floor;
        }
        sum+=p.attack_weight*v;
    }
    return layout->attack_total>0?fmin(1.0,sum/layout->attack_total):1.0;
}
bool anatomy_slot_accepts(const World &w,ecs::EcsEntity actor,uint32_t slot,uint32_t resource){
    if(!w.anatomy)return true;
    const auto &a=*w.anatomy;
    if(resource>=w.content->resource_count)return false;
    const bool restricted=a.mapped_items&&(a.mapped_items[resource/64]&(UINT64_C(1)<<(resource%64)));
    uint32_t prefab{};const auto *layout=layout_for(w,actor,&prefab);if(!layout)return !restricted;
    const auto *rule=slot_rule(a,prefab,slot);if(!rule)return !restricted;
    const auto *payload=ecs::ecs_get_const(w.ecs,actor,layout->component);if(!payload)return false;
    const auto &p=a.parts[layout->first+rule->part];const float v=condition(payload,p.offset);
    if(!condition_valid(p,v))return false;
    const bool lost=missing(p,v);
    for(uint32_t i=support_begin(a,prefab);i<a.support_count&&a.supports[i].prefab==prefab;++i){
        const auto &s=a.supports[i];if(s.slot==slot&&s.resource==resource)return s.replacement==lost;
    }
    // Ordinary gear never becomes a replacement by sharing a slot.
    return !lost&&!restricted;
}
bool anatomy_impact(World &w,ecs::EcsEntity actor,double damage,uint64_t attacker,uint64_t target,uint64_t tick){
    uint32_t prefab{};const auto *layout=layout_for(w,actor,&prefab);if(!layout)return true;
    if(!isfinite(damage)||damage<=0||!attacker||!target||!tick)return false;
    auto *payload=ecs::ecs_get(w.ecs,actor,layout->component);if(!payload)return false;
    // Use 53 high bits, exactly representable in binary64, to sample [0,1).
    const uint64_t mixed_target=mix(target);
    const uint64_t bits=mix(mix(attacker)^((mixed_target<<1)|(mixed_target>>63))^mix(tick));
    const double sample=double(bits>>11)*0x1.0p-53*layout->hit_total;
    uint32_t lo=0,hi=layout->count;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;
        if(sample<w.anatomy->parts[layout->first+mid].hit_end)hi=mid;else lo=mid+1;}
    // Multiplication can round to hit_total at the representational boundary.
    const uint32_t part=lo<layout->count?lo:layout->count-1;
    auto &a=*w.anatomy;const auto &p=a.parts[layout->first+part];
    const float old=condition(payload,p.offset);if(!condition_valid(p,old))return false;
    float next=float(fmax(0.0,double(old)-damage/p.capacity));
    if(p.loss&&next<=p.threshold){
        next=0;
        if(old>0){
            uint32_t begin=0,end=a.rule_count;
            while(begin<end){const uint32_t mid=begin+(end-begin)/2;if(a.rules[mid].prefab<prefab)begin=mid+1;else end=mid;}
            bool dependent=false;
            for(uint32_t i=begin;i<a.rule_count&&a.rules[i].prefab==prefab&&!dependent;++i)dependent=a.rules[i].part==part;
            if(dependent){
                ReleaseContext c{&a,prefab,part};
                if(!a.inventory||inventory_release_matching_slots(a.inventory,world_owner(w,actor),actor,release_dependent,&c)!=INVENTORY_OK)return false;
            }
        }
    }
    // All equipment release checks/commits completed without structural ECS
    // mutation; publish canonical missing condition only now.
    memcpy(static_cast<uint8_t *>(payload)+p.offset,&next,sizeof(next));return true;
}
bool anatomy_entity_valid(const World &w,ecs::EcsEntity actor){
    if(!w.anatomy)return true;
    const auto *expected=layout_for(w,actor);
    for(uint32_t i=0;i<w.anatomy->count;++i){
        const auto &layout=w.anatomy->layouts[i];const auto *data=ecs::ecs_get_const(w.ecs,actor,layout.component);
        if(&layout==expected){if(!payload_valid(*w.anatomy,layout,data))return false;}
        else if(data)return false;
    }
    return true;
}
}
