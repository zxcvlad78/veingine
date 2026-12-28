#include "veingine/algorithm/mix64.hpp"
#include "simulation/anatomy.hpp"
#include "simulation/actors/mobility.hpp"
#include "content/content.hpp"
#include "content/stain_content.hpp"
#include "content/economy_content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include <stdlib.h>
#include <string.h>
#include <math.h>
namespace veingine::examples::veinbash {
namespace {
struct Part {
    size_t offset,joint_offset{SIZE_MAX};double capacity,hit_weight,attack_weight,joint_capacity;
    uint32_t parent{UINT32_MAX};float threshold;bool loss,fatal_detach,fatal_function;
    uint32_t fluid{UINT32_MAX};double ul_per_tissue{};uint32_t cut_ul{};
    double locomotion_weight{};uint32_t depth{};
};
struct Support {uint32_t prefab,part,slot,resource;float floor;bool replacement;};
struct SlotRule {uint32_t prefab,slot,part;};
struct Layout {const schema::Schema *schema;ecs::EcsComponent component;uint32_t first,count,version;double hit_total,attack_total,locomotion_total{};};
struct GaitPart {float function;bool present;};
float condition(const void *payload,size_t offset){float value;memcpy(&value,static_cast<const uint8_t *>(payload)+offset,sizeof(value));return value;}
bool normalized(float value){return isfinite(value)&&value>=0&&value<=1;}
bool part_valid(const Part &p,const void *payload){
    const float v=condition(payload,p.offset);
    if(!normalized(v))return false;
    if(p.joint_offset!=SIZE_MAX)return normalized(condition(payload,p.joint_offset));
    return !p.loss||v==0||v>p.threshold;
}
bool direct_cut(const Part &p,const void *payload){
    return p.loss&&condition(payload,p.joint_offset==SIZE_MAX?p.offset:p.joint_offset)==0;
}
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
}
struct Anatomy {
    Layout *layouts;Part *parts;uint32_t *by_prefab;Support *supports;SlotRule *rules;uint64_t *mapped_items;
    uint32_t count,support_count,rule_count;InventoryLedger *inventory;
    uint8_t *scratch{};size_t scratch_bytes{};
    uint32_t *gait_order{};GaitPart *gait_scratch{};
    uint64_t serial{},active{};ecs::EcsEntity subject{};
    uint32_t plan_prefab{},plan_layout{};bool prepared{},releasing{},physical_release{};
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
    for(uint32_t i=0;i<layout.count;++i)if(!part_valid(a.parts[layout.first+i],payload))return false;
    return true;
}
bool region_state(const Anatomy &a,const Layout &layout,const void *payload,uint32_t index,AnatomyRegionState *out){
    if(!payload||!out||index>=layout.count)return false;
    const auto &self=a.parts[layout.first+index];
    if(!part_valid(self,payload))return false;
    uint32_t depth=0;
    for(uint32_t parent=self.parent;parent!=UINT32_MAX;){
        if(parent>=layout.count||++depth>=layout.count)return false;
        const auto &p=a.parts[layout.first+parent];
        if(!part_valid(p,payload))return false;
        if(direct_cut(p,payload)){*out=ANATOMY_ANCESTOR_MISSING;return true;}
        parent=p.parent;
    }
    *out=direct_cut(self,payload)?ANATOMY_CUT_BOUNDARY:ANATOMY_PRESENT;return true;
}
bool fatal_payload(const Anatomy &a,const Layout &layout,const void *payload,bool *out){
    if(!out)return false;
    *out=false;
    for(uint32_t i=0;i<layout.count;++i){
        const auto &p=a.parts[layout.first+i];if(!p.fatal_detach&&!p.fatal_function)continue;
        AnatomyRegionState state{};if(!region_state(a,layout,payload,i,&state))return false;
        if((p.fatal_detach&&state!=ANATOMY_PRESENT)||
           (p.fatal_function&&(state!=ANATOMY_PRESENT||condition(payload,p.offset)==0)))*out=true;
    }
    return true;
}
bool field_valid(const schema::Schema &s,const schema::Property *field){
    return field&&field->type==schema::PropertyType::f32&&field->offset%alignof(float)==0&&
           field->offset<=s.storage.size&&sizeof(float)<=s.storage.size-field->offset&&
           s.storage.alignment>=alignof(float);
}
uint32_t support_begin(const Anatomy &a,uint32_t prefab){
    uint32_t lo=0,hi=a.support_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(a.supports[mid].prefab<prefab)lo=mid+1;else hi=mid;}
    return lo;
}
uint32_t rule_lower_bound(const Anatomy &a,uint32_t prefab,uint32_t slot){
    uint32_t lo=0,hi=a.rule_count;while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;const auto &r=a.rules[mid];
        if(r.prefab<prefab||(r.prefab==prefab&&r.slot<slot))lo=mid+1;else hi=mid;}
    return lo;
}
const SlotRule *slot_rule(const Anatomy &a,uint32_t prefab,uint32_t slot){
    const auto lo=rule_lower_bound(a,prefab,slot);
    return lo<a.rule_count&&a.rules[lo].prefab==prefab&&a.rules[lo].slot==slot?a.rules+lo:nullptr;
}
uint32_t named_slot(const EconomyPrefab &gear,const char *name){
    if(!name||!gear.slots||!gear.slot_count)return UINT32_MAX;
    for(uint32_t i=0;i<gear.slot_count;++i)if(!strcmp(gear.slots[i].id,name))return i;
    return UINT32_MAX;
}
struct ReleaseContext {const Anatomy *anatomy;uint32_t prefab;const Layout *layout;const void *before,*after;};
bool release_dependent(void *opaque,uint32_t slot){
    const auto &c=*static_cast<const ReleaseContext *>(opaque);const auto *rule=slot_rule(*c.anatomy,c.prefab,slot);
    if(!rule)return false;
    AnatomyRegionState before{},after{};
    return region_state(*c.anatomy,*c.layout,c.before,rule->part,&before)&&
           region_state(*c.anatomy,*c.layout,c.after,rule->part,&after)&&before!=after&&after!=ANATOMY_PRESENT;
}
bool plan_matches(const World &w,const AnatomyImpactPlan &plan){
    return w.anatomy&&plan.owner==w.anatomy&&plan.token&&w.anatomy->active==plan.token&&w.anatomy->subject==plan.actor;
}
void close_plan(Anatomy &a){a.active=0;a.subject={};a.prepared=a.releasing=a.physical_release=false;}

}
void anatomy_destroy(Anatomy *a){if(a){free(a->layouts);free(a->parts);free(a->by_prefab);free(a->supports);free(a->rules);free(a->mapped_items);free(a->scratch);free(a->gait_order);free(a->gait_scratch);free(a);}}
bool anatomy_configure(World &w,const AnatomyConfig &cfg,const EconomyDefinitions &economy,const StainContent *stains){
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
    uint32_t first=0,max_gait_parts=0;size_t max_payload=0;
    for(uint32_t i=0;i<cfg.count;++i){
        const auto &def=cfg.layouts[i];auto &layout=a->layouts[i];
        const auto *bind=ecsdb::database_find(w.prefab_database,def.component);
        if(!bind||!data_schema(bind->schema)||(def.version!=1&&def.version!=2))return fail();
        uint64_t fields=def.count;
        for(uint32_t j=0;j<def.count;++j)fields+=def.parts[j].loss.connection_field!=nullptr;
        if(fields!=bind->schema->property_count)return fail();
        for(uint32_t j=0;j<i;++j)if(a->layouts[j].component==bind->component)return fail();
        layout={bind->schema,bind->component,first,def.count,def.version,0,0};
        if(bind->schema->storage.size>max_payload)max_payload=bind->schema->storage.size;
        for(uint32_t j=0;j<def.count;++j){
            const auto &p=def.parts[j];const auto *field=find_field(*bind->schema,p.field);
            const auto &loss=p.loss;const bool joint=loss.connection_field!=nullptr;
            uint32_t fluid=UINT32_MAX;const auto &f=p.fluid;
            if(f.key){if(def.version!=2||!stains||!stain_fluid_find(*stains,f.key,&fluid)||
                !isfinite(f.ul_per_tissue)||f.ul_per_tissue<0||f.ul_per_tissue>UINT32_MAX||
                (!f.ul_per_tissue&&!f.cut_ul)||(f.cut_ul&&!joint))return fail();}
            else if(f.ul_per_tissue||f.cut_ul)return fail();
            if(bool(p.supports)!=bool(p.support_count)||bool(p.replacements)!=bool(p.replacement_count)||
                ((p.support_count||p.replacement_count)&&!(p.attack_weight>0||p.locomotion_weight>0))||
                bool(loss.slots)!=bool(loss.count)||(!loss.enabled&&(loss.count||loss.threshold||p.replacement_count||joint||loss.connection_capacity))||
                (loss.enabled&&(!isfinite(loss.threshold)||loss.threshold<0||loss.threshold>=1))||
                (def.version==1&&(joint||loss.connection_capacity||p.parent||p.fatal_on_detach||p.fatal_on_function_loss||p.locomotion_weight!=0))||
                (def.version==2&&(loss.enabled!=joint||loss.threshold||(!joint&&loss.connection_capacity)))||
                (joint&&(!p.parent||!isfinite(loss.connection_capacity)||loss.connection_capacity<=0)))return fail();
            const auto *connection=joint?find_field(*bind->schema,loss.connection_field):nullptr;
            if(!field_valid(*bind->schema,field)||(joint&&(!field_valid(*bind->schema,connection)||field->offset==connection->offset))||
               !isfinite(p.capacity)||p.capacity<=0||!isfinite(p.hit_weight)||p.hit_weight<=0||
               !isfinite(p.attack_weight)||p.attack_weight<0||!isfinite(p.locomotion_weight)||p.locomotion_weight<0)return fail();
            const size_t joint_offset=joint?connection->offset:SIZE_MAX;
            for(uint32_t k=0;k<j;++k){
                const auto &old=a->parts[first+k];
                if(old.offset==field->offset||old.joint_offset==field->offset||
                   (joint&&(old.offset==joint_offset||old.joint_offset==joint_offset)))return fail();
            }
            uint32_t parent=UINT32_MAX;
            if(p.parent){
                for(uint32_t k=0;k<def.count;++k)if(def.parts[k].field&&!strcmp(def.parts[k].field,p.parent)){parent=k;break;}
                if(parent==UINT32_MAX||parent==j)return fail();
            }
            const double before=layout.hit_total;layout.hit_total+=p.hit_weight;layout.attack_total+=p.attack_weight;layout.locomotion_total+=p.locomotion_weight;
            if(!(layout.hit_total>before)||!isfinite(layout.hit_total)||!isfinite(layout.attack_total)||!isfinite(layout.locomotion_total))return fail();
            a->parts[first+j]={field->offset,joint_offset,p.capacity,p.hit_weight,p.attack_weight,loss.connection_capacity,
                              parent,loss.threshold,loss.enabled,p.fatal_on_detach,p.fatal_on_function_loss,fluid,f.ul_per_tissue,f.cut_ul,p.locomotion_weight,0};
        }
        // Cold parent-chain validation; no recursion or arbitrary body count.
        for(uint32_t j=0;j<def.count;++j){
            auto &p=a->parts[first+j];bool detachable=p.loss;uint32_t depth=0;
            for(uint32_t k=p.parent;k!=UINT32_MAX;k=a->parts[first+k].parent){
                if(k>=def.count||++depth>=def.count)return fail();
                detachable|=a->parts[first+k].loss;
            }
            if(p.fatal_detach&&!detachable)return fail();
            p.depth=depth;
        }
        bool used=false;
        for(uint32_t j=0;j<w.content->prefab_count;++j){
            const auto &p=w.content->prefabs[j];const auto *value=prefab_component(p,*bind->schema);
            if(!value)continue;
            bool fatal{};
            if(a->by_prefab[j]||!prefab_health(p)||!prefab_motion(p)||!payload_valid(*a,layout,value)||
               !fatal_payload(*a,layout,value,&fatal)||fatal)return fail();
            a->by_prefab[j]=i+1;used=true;
        }
        if(!used)return fail();
        if(layout.locomotion_total>0&&layout.count>max_gait_parts)max_gait_parts=layout.count;
        first+=def.count;
    }
    if(!max_payload||max_payload>left/2)return fail();
    a->scratch=static_cast<uint8_t *>(malloc(max_payload*2));if(!a->scratch)return fail();
    a->scratch_bytes=max_payload;left-=max_payload*2;
    if(max_gait_parts){
        if(parts>left/sizeof(uint32_t))return fail();
        left-=size_t(parts)*sizeof(uint32_t);
        if(max_gait_parts>left/sizeof(GaitPart))return fail();
        left-=size_t(max_gait_parts)*sizeof(GaitPart);
        a->gait_order=static_cast<uint32_t *>(malloc(size_t(parts)*sizeof(uint32_t)));
        a->gait_scratch=static_cast<GaitPart *>(malloc(size_t(max_gait_parts)*sizeof(GaitPart)));
        if(!a->gait_order||!a->gait_scratch)return fail();
        for(uint32_t i=0;i<a->count;++i){
            const auto &layout=a->layouts[i];if(!layout.locomotion_total)continue;
            auto *order=a->gait_order+layout.first;
            for(uint32_t j=0;j<layout.count;++j)order[j]=j;
            algorithm::heap_sort(order,layout.count,[&](uint32_t x,uint32_t y){
                const auto dx=a->parts[layout.first+x].depth,dy=a->parts[layout.first+y].depth;
                return dx<dy||(dx==dy&&x<y);
            });
        }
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
                       !rule(j,slot))return false;
                    // Legacy commodity mappings retain their original semantics.
                    // V2 gait-support instances must carry actual durability;
                    // a worn broken piece does not produce functional support.
                    const auto &item=*w.content->resources[resource];
                    if(prefab_instance_item(item)&&(def.version!=2||!(part.locomotion_weight>0)||!prefab_durability(item)))return false;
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
namespace {
bool detachable_part(const Anatomy &a,const Layout &layout,uint32_t part){
    // Validated authored ancestry, independent of present tissue/function.
    for(uint32_t i=part;i!=UINT32_MAX;i=a.parts[layout.first+i].parent)
        if(a.parts[layout.first+i].loss)return true;
    return false;
}
}
bool anatomy_bind_inventory(World &w,InventoryLedger *stock,const EconomyDefinitions &economy){
    if(!w.anatomy||!w.anatomy->rule_count)return true;
    auto &a=*w.anatomy;
    if(!stock||a.inventory||economy.content!=w.content)return false;
    uint32_t max_slots=0;
    for(uint32_t begin=0;begin<a.rule_count;){
        const uint32_t prefab=a.rules[begin].prefab;
        uint32_t end=begin+1;while(end<a.rule_count&&a.rules[end].prefab==prefab)++end;
        if(prefab_physical_inventory(w.content->prefabs[prefab])){
            const auto &layout=a.layouts[a.by_prefab[prefab]-1];
            const auto &gear=economy.prefabs[prefab];uint32_t slots=0;
            for(uint32_t i=begin;i<end;++i){
                const auto &rule=a.rules[i];
                if(!detachable_part(a,layout,rule.part))continue;
                ++slots;
                const auto &slot=gear.slots[rule.slot];
                for(uint32_t j=0;j<slot.allowed_count;++j)
                    if(!inventory_reserve_ground_resource(stock,slot.allowed[j]))return false;
            }
            if(slots>max_slots)max_slots=slots;
        }
        begin=end;
    }
    if(max_slots&&!inventory_reserve_release_workspace(stock,max_slots))return false;
    a.inventory=stock;return true;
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
        if(part.offset==p->offset){*out={&a,encoded-1,i};return true;}
    }
    return false;
}
bool anatomy_region_state(const World &w,ecs::EcsEntity actor,AnatomyRegionRef ref,AnatomyRegionState *out){
    if(!out||!w.anatomy||ref.owner!=w.anatomy||ref.layout>=w.anatomy->count)return false;
    const auto *layout=layout_for(w,actor);
    if(!layout||layout!=w.anatomy->layouts+ref.layout||ref.part>=layout->count)return false;
    return region_state(*w.anatomy,*layout,ecs::ecs_get_const(w.ecs,actor,layout->component),ref.part,out);
}
bool anatomy_armor_anchor(const World &w,uint32_t actor_definition,AnatomyRegionRef ref,uint32_t slot,uint32_t resource){
    if(!w.anatomy||!w.content||ref.owner!=w.anatomy||ref.layout>=w.anatomy->count||actor_definition>=w.content->actor_count||resource>=w.content->resource_count)return false;
    const auto &a=*w.anatomy;const auto &layout=a.layouts[ref.layout];
    const uint32_t prefab=uint32_t(w.content->actors[actor_definition]-w.content->prefabs);
    if(layout.version!=2||prefab>=w.content->prefab_count||a.by_prefab[prefab]!=ref.layout+1||ref.part>=layout.count||
       (a.mapped_items&&(a.mapped_items[resource/64]&(UINT64_C(1)<<(resource%64)))))return false;
    const auto *rule=slot_rule(a,prefab,slot);
    if(!detachable_part(a,layout,ref.part))return !rule;
    // Legacy stock has no physical ground release. A detachable armor item
    // must use the exact slot released by the authoritative anatomy plan.
    return prefab_physical_inventory(w.content->prefabs[prefab])&&rule&&rule->part==ref.part;
}
bool anatomy_region_info(const World &w,AnatomyRegionRef ref,AnatomyRegionInfo *out){
    if(!out||!w.anatomy||ref.owner!=w.anatomy||ref.layout>=w.anatomy->count)return false;
    const auto &layout=w.anatomy->layouts[ref.layout];if(ref.part>=layout.count)return false;
    *out={layout.version,w.anatomy->parts[layout.first+ref.part].loss};return true;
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
namespace {
bool functional_support(const World &w,const Anatomy &a,ecs::EcsEntity actor,const Support &s,bool *active){
    uint32_t item{};*active=false;
    if(!a.inventory||!inventory_slot_resource(a.inventory,actor,s.slot,&item))return false;
    if(item!=s.resource)return true;
    if(!prefab_instance_item(*w.content->resources[item])){*active=true;return true;}
    ecs::EcsEntity exact{};ItemInstanceView view{};
    if(!inventory_slot_instance(a.inventory,actor,s.slot,&exact)||!exact.generation||
       !inventory_instance_view(a.inventory,exact,&view)||view.container!=actor||view.slot!=s.slot||
       view.resource!=item||!view.maximum)return false;
    *active=view.durability>0;return true;
}
uint32_t part_support_begin(const Anatomy &a,uint32_t prefab,uint32_t part){
    uint32_t lo=0,hi=a.support_count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;const auto &s=a.supports[mid];
        if(s.prefab<prefab||(s.prefab==prefab&&s.part<part))lo=mid+1;else hi=mid;}
    return lo;
}
}
bool anatomy_locomotion_authored(const World &w,const PrefabDefinition &prefab){
    if(!w.anatomy||!w.content)return false;
    const auto index=uint32_t(&prefab-w.content->prefabs);
    if(index>=w.content->prefab_count)return false;
    const uint32_t binding=w.anatomy->by_prefab[index];
    return binding&&w.anatomy->layouts[binding-1].locomotion_total>0;
}
double anatomy_locomotion_scale(const World &w,ecs::EcsEntity actor){
    uint32_t prefab{};const auto *layout=layout_for(w,actor,&prefab);
    if(!layout||!layout->locomotion_total)return 1;
    auto &a=*w.anatomy;const auto *payload=ecs::ecs_get_const(w.ecs,actor,layout->component);
    if(!payload||!a.gait_order||!a.gait_scratch)return NAN;
    auto *gait=a.gait_scratch;
    // Cold topological ordering visits each dependency once. The raw
    // attachment remains absent even if a replacement supports that cut;
    // a child of a removed parent is never silently resurrected.
    for(uint32_t n=0;n<layout->count;++n){
        const auto i=a.gait_order[layout->first+n];const auto &p=a.parts[layout->first+i];
        if(!part_valid(p,payload))return NAN;
        const bool ancestor=p.parent==UINT32_MAX||gait[p.parent].present;
        const bool cut=direct_cut(p,payload);auto &result=gait[i];result.present=ancestor&&!cut;result.function=0;
        if(!ancestor)continue;
        float value=cut?0:condition(payload,p.offset);
        if(!cut&&p.joint_offset!=SIZE_MAX)value=fminf(value,condition(payload,p.joint_offset));
        for(uint32_t at=part_support_begin(a,prefab,i);at<a.support_count&&a.supports[at].prefab==prefab&&a.supports[at].part==i;++at){
            const auto &support=a.supports[at];if(support.floor<=value||support.replacement!=cut)continue;
            bool active{};if(!functional_support(w,a,actor,support,&active))return NAN;
            if(active)value=support.floor;
        }
        if(p.parent!=UINT32_MAX)value=fminf(value,gait[p.parent].function);
        result.function=value;
    }
    double sum=0;
    for(uint32_t i=0;i<layout->count;++i)sum+=a.parts[layout->first+i].locomotion_weight*gait[i].function;
    return fmin(1.0,sum/layout->locomotion_total);
}
double anatomy_attack_scale(const World &w,ecs::EcsEntity actor){
    uint32_t prefab{};const auto *layout=layout_for(w,actor,&prefab);if(!layout)return 1;
    const auto &a=*w.anatomy;const auto *payload=ecs::ecs_get_const(w.ecs,actor,layout->component);if(!payload)return NAN;
    uint32_t support=support_begin(a,prefab);
    double sum=0;
    for(uint32_t i=0;i<layout->count;++i){
        const auto &p=a.parts[layout->first+i];float v=condition(payload,p.offset);
        AnatomyRegionState state{};if(!region_state(a,*layout,payload,i,&state))return NAN;
        if(state!=ANATOMY_PRESENT)v=0;
        // Only consult the actual ledger if an equipped support could improve
        // this damaged region, never for a healthy region or unrelated slot.
        while(support<a.support_count&&a.supports[support].prefab==prefab&&a.supports[support].part==i){
            const auto &s=a.supports[support++];if(s.floor<=v||!p.attack_weight||state==ANATOMY_ANCESTOR_MISSING||s.replacement!=(state==ANATOMY_CUT_BOUNDARY))continue;
            bool active{};if(!functional_support(w,a,actor,s,&active))return NAN;
            if(active)v=s.floor;
        }
        sum+=p.attack_weight*v;
    }
    return layout->attack_total>0?fmin(1.0,sum/layout->attack_total):1.0;
}
bool anatomy_slot_detachable(const World &w,ecs::EcsEntity actor,uint32_t slot){
    uint32_t prefab{};const auto *layout=layout_for(w,actor,&prefab);
    if(!layout)return false;
    const auto &a=*w.anatomy;const auto *rule=slot_rule(a,prefab,slot);
    if(!rule)return false;
    return detachable_part(a,*layout,rule->part);
}
bool anatomy_slot_functional(const World &w,ecs::EcsEntity actor,uint32_t slot){
    uint32_t prefab{};const auto *layout=layout_for(w,actor,&prefab);
    if(!layout)return true;
    const auto &a=*w.anatomy;const auto *rule=slot_rule(a,prefab,slot);
    const auto *payload=ecs::ecs_get_const(w.ecs,actor,layout->component);
    if(!rule||!payload)return false;
    // Do not infer a hand from a name or from a passive compatible slot.
    // The full authored chain must retain function; braces can support
    // present tissue but a cut ancestor cannot secretly regain a child.
    for(uint32_t i=rule->part,depth=0;i!=UINT32_MAX;){
        if(i>=layout->count||depth++>=layout->count)return false;
        const auto &p=a.parts[layout->first+i];
        if(!part_valid(p,payload)||direct_cut(p,payload))return false;
        float value=condition(payload,p.offset);
        if(p.joint_offset!=SIZE_MAX)value=fminf(value,condition(payload,p.joint_offset));
        for(uint32_t at=part_support_begin(a,prefab,i);at<a.support_count&&a.supports[at].prefab==prefab&&a.supports[at].part==i;++at){
            const auto &support=a.supports[at];if(support.replacement||support.floor<=value)continue;
            bool active{};if(!functional_support(w,a,actor,support,&active))return false;
            if(active)value=support.floor;
        }
        if(!(value>0))return false;
        i=p.parent;
    }
    return true;
}
bool anatomy_slot_accepts(const World &w,ecs::EcsEntity actor,uint32_t slot,uint32_t resource){
    if(!w.anatomy)return true;
    const auto &a=*w.anatomy;
    if(resource>=w.content->resource_count)return false;
    const bool restricted=a.mapped_items&&(a.mapped_items[resource/64]&(UINT64_C(1)<<(resource%64)));
    uint32_t prefab{};const auto *layout=layout_for(w,actor,&prefab);if(!layout)return !restricted;
    const auto *rule=slot_rule(a,prefab,slot);if(!rule)return !restricted;
    const auto *payload=ecs::ecs_get_const(w.ecs,actor,layout->component);if(!payload)return false;
    AnatomyRegionState state{};if(!region_state(a,*layout,payload,rule->part,&state))return false;
    for(uint32_t i=support_begin(a,prefab);i<a.support_count&&a.supports[i].prefab==prefab;++i){
        const auto &s=a.supports[i];if(s.slot==slot&&s.resource==resource)return state!=ANATOMY_ANCESTOR_MISSING&&s.replacement==(state==ANATOMY_CUT_BOUNDARY);
    }
    // Ordinary gear never becomes a replacement by sharing a slot.
    return state==ANATOMY_PRESENT&&!restricted;
}
bool anatomy_plan_begin(World &w,ecs::EcsEntity actor,AnatomyImpactPlan *out){
    if(!out)return false;
    uint32_t prefab{};const auto *layout=layout_for(w,actor,&prefab);
    if(!layout){*out={};return true;}
    auto &a=*w.anatomy;const auto *payload=ecs::ecs_get_const(w.ecs,actor,layout->component);
    if(a.active||a.serial==UINT64_MAX||!payload_valid(a,*layout,payload)||layout->schema->storage.size>a.scratch_bytes)return false;
    const size_t bytes=layout->schema->storage.size;
    memcpy(a.scratch,payload,bytes);memcpy(a.scratch+a.scratch_bytes,payload,bytes);
    a.active=++a.serial;a.subject=actor;a.plan_prefab=prefab;a.plan_layout=uint32_t(layout-a.layouts);
    a.prepared=a.releasing=false;*out={&a,actor,a.active};return true;
}
bool anatomy_plan_region_state(const World &w,const AnatomyImpactPlan &plan,AnatomyRegionRef ref,AnatomyRegionState *out){
    if(!out||!plan_matches(w,plan)||ref.owner!=w.anatomy)return false;
    const auto &a=*w.anatomy;const auto &layout=a.layouts[a.plan_layout];
    return ref.layout==a.plan_layout&&ref.part<layout.count&&region_state(a,layout,a.scratch+a.scratch_bytes,ref.part,out);
}
bool anatomy_plan_select(const World &w,const AnatomyImpactPlan &plan,uint64_t attacker,uint64_t target,uint64_t tick,AnatomyRegionRef *out){
    if(!out||!attacker||!target||!tick||!plan_matches(w,plan))return false;
    const auto &a=*w.anatomy;const auto &layout=a.layouts[a.plan_layout];const auto *payload=a.scratch+a.scratch_bytes;
    double total=0;uint32_t last=UINT32_MAX;
    for(uint32_t i=0;i<layout.count;++i){
        AnatomyRegionState state{};if(!region_state(a,layout,payload,i,&state))return false;
        if(state==ANATOMY_PRESENT){total+=a.parts[layout.first+i].hit_weight;last=i;}
    }
    if(last==UINT32_MAX){*out={};return true;}
    if(!isfinite(total)||!(total>0))return false;
    const uint64_t mixed_target=algorithm::splitmix64_finalize(target);
    const uint64_t bits=algorithm::splitmix64_finalize(algorithm::splitmix64_finalize(attacker)^((mixed_target<<1)|(mixed_target>>63))^algorithm::splitmix64_finalize(tick));
    const double sample=double(bits>>11)*0x1.0p-53*total;
    double accumulated=0;
    for(uint32_t i=0;i<layout.count;++i){
        AnatomyRegionState state{};if(!region_state(a,layout,payload,i,&state))return false;
        if(state!=ANATOMY_PRESENT)continue;
        accumulated+=a.parts[layout.first+i].hit_weight;
        if(sample<accumulated){*out={&a,a.plan_layout,i};return true;}
    }
    *out={&a,a.plan_layout,last};return true;
}
bool anatomy_plan_injure(World &w,const AnatomyImpactPlan &plan,AnatomyRegionRef ref,double tissue,double joint,AnatomyInjury *out){
    if(!plan_matches(w,plan)||!isfinite(tissue)||tissue<0||!isfinite(joint)||joint<0)return false;
    auto &a=*w.anatomy;auto &layout=a.layouts[a.plan_layout];auto *payload=a.scratch+a.scratch_bytes;
    if(a.prepared)return false;
    if(!ref.owner){if(tissue||joint)return false;if(out)*out={};return true;} // no phantom absent target
    if(ref.owner!=&a||ref.layout!=a.plan_layout||ref.part>=layout.count)return false;
    AnatomyRegionState state{};if(!region_state(a,layout,payload,ref.part,&state)||state!=ANATOMY_PRESENT)return false;
    const auto &p=a.parts[layout.first+ref.part];const float old=condition(payload,p.offset);
    float next=float(fmax(0.0,double(old)-tissue/p.capacity));
    // V1 explicitly used its tissue threshold for loss; V2 only a distinct
    // mechanical joint can be severed. Untyped damage supplies joint=0.
    if(p.joint_offset==SIZE_MAX&&p.loss&&next<=p.threshold)next=0;
    memcpy(payload+p.offset,&next,sizeof(next));
    bool cut=false;
    if(p.joint_offset!=SIZE_MAX){
        const float before=condition(payload,p.joint_offset);
        const float integrity=float(fmax(0.0,double(before)-joint/p.joint_capacity));
        cut=before>0&&integrity==0;memcpy(payload+p.joint_offset,&integrity,sizeof(integrity));
    }
    if(out)*out={p.fluid,fmin(tissue,(double(old)-next)*p.capacity),p.ul_per_tissue,p.cut_ul,cut};
    return true;
}
bool anatomy_plan_preflight(World &w,const AnatomyImpactPlan &plan,bool *fatal){
    if(!fatal||!plan_matches(w,plan))return false;
    auto &a=*w.anatomy;
    if(a.physical_release&&!inventory_abort_physical_release(a.inventory))return false;
    a.prepared=a.releasing=a.physical_release=false;
    const auto &layout=a.layouts[a.plan_layout];const auto *next=a.scratch+a.scratch_bytes;
    const auto *current=ecs::ecs_get_const(w.ecs,plan.actor,layout.component);
    uint32_t prefab{};bool death{};
    if(layout_for(w,plan.actor,&prefab)!=&layout||prefab!=a.plan_prefab||!current||
       memcmp(current,a.scratch,layout.schema->storage.size)||!payload_valid(a,layout,next)||!fatal_payload(a,layout,next,&death))return false;
    ReleaseContext c{&a,prefab,&layout,a.scratch,next};
    bool release=false;
    for(uint32_t i=rule_lower_bound(a,prefab,0);i<a.rule_count&&a.rules[i].prefab==prefab&&!release;++i)
        release=release_dependent(&c,a.rules[i].slot);
    if(release){
        if(!a.inventory)return false;
        const bool physical=world_physical_inventory(w,plan.actor);
        const auto owner=world_owner(w,plan.actor);
        bool staged=false;
        const auto rc=physical?inventory_stage_physical_release(a.inventory,owner,plan.actor,release_dependent,&c,&staged):
            inventory_preflight_release_matching_slots(a.inventory,owner,plan.actor,release_dependent,&c);
        // Only a plan actually owned by this impact may be rolled back.
        // On failed rollback the staging API still reports its ownership.
        a.physical_release=staged;
        if(rc!=INVENTORY_OK)return false;
        if(physical)release=staged;
    }
    a.prepared=true;a.releasing=release;*fatal=death;return true;
}
bool anatomy_plan_commit(World &w,const AnatomyImpactPlan &plan){
    if(!plan_matches(w,plan))return false;
    auto &a=*w.anatomy;if(!a.prepared)return false;
    const auto &layout=a.layouts[a.plan_layout];const auto *next=a.scratch+a.scratch_bytes;
    auto *current=ecs::ecs_get(w.ecs,plan.actor,layout.component);uint32_t prefab{};
    if(layout_for(w,plan.actor,&prefab)!=&layout||prefab!=a.plan_prefab||!current||
       memcmp(current,a.scratch,layout.schema->storage.size))return false;
    ReleaseContext c{&a,prefab,&layout,a.scratch,next};
    if(a.releasing){
        const auto owner=world_owner(w,plan.actor);
        const auto rc=a.physical_release?inventory_commit_physical_release(a.inventory,owner,plan.actor):
            inventory_release_matching_slots(a.inventory,owner,plan.actor,release_dependent,&c);
        if(rc!=INVENTORY_OK)return false;
    }
    // The ledger commit changes only existing reservations; no structural
    // operation or fallible work remains before publication of this payload.
    const bool changed=memcmp(current,next,layout.schema->storage.size)!=0;
    memcpy(current,next,layout.schema->storage.size);close_plan(a);
    if(changed)mobility_mark_dirty(w,plan.actor);
    return true;
}
bool anatomy_plan_abort(World &w,const AnatomyImpactPlan &plan){
    if(!plan_matches(w,plan))return false;
    auto &a=*w.anatomy;
    if(a.physical_release&&!inventory_abort_physical_release(a.inventory))return false;
    close_plan(a);return true;
}
bool anatomy_impact(World &w,ecs::EcsEntity actor,double damage,uint64_t attacker,uint64_t target,uint64_t tick){
    if(!isfinite(damage)||damage<=0||!attacker||!target||!tick)return false;
    AnatomyImpactPlan plan{};if(!anatomy_plan_begin(w,actor,&plan))return false;
    if(!plan.owner)return true;
    AnatomyRegionRef region{};bool fatal{};
    const bool ok=anatomy_plan_select(w,plan,attacker,target,tick,&region)&&
        (!region.owner||anatomy_plan_injure(w,plan,region,damage,0))&&
        anatomy_plan_preflight(w,plan,&fatal)&&!fatal&&anatomy_plan_commit(w,plan);
    if(!ok)anatomy_plan_abort(w,plan);
    return ok;
}
bool anatomy_entity_valid(const World &w,ecs::EcsEntity actor){
    if(!w.anatomy)return true;
    const auto *expected=layout_for(w,actor);
    for(uint32_t i=0;i<w.anatomy->count;++i){
        const auto &layout=w.anatomy->layouts[i];const auto *data=ecs::ecs_get_const(w.ecs,actor,layout.component);
        if(&layout==expected){
            bool fatal{};
            if(!payload_valid(*w.anatomy,layout,data)||!fatal_payload(*w.anatomy,layout,data,&fatal)||
               (fatal&&world_health(w,actor)>0))return false;
        }
        else if(data)return false;
    }
    return true;
}
}
