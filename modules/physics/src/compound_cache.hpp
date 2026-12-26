#pragma once
#include "veingine/physics/compound.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/algorithm/heap_sort.hpp"
#include "pair_history.hpp"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
namespace veingine::physics::detail {
inline bool compound_config_valid(const CompoundConfig &c,uint32_t bodies){
    return c.max_compounds?c.max_compounds<=bodies&&c.max_compounds<=UINT32_MAX/4&&c.max_children&&c.max_children<=UINT32_MAX/4&&
        c.max_children_per_body&&c.max_children_per_body<=c.max_children&&c.max_children_per_body<=uint32_t(INT_MAX):
        !c.max_children&&!c.max_children_per_body;
}
struct CompoundGroup {ecs::EcsEntity parent{};uint32_t begin{},count{},cursor{};};
template<class Child>struct CompoundSet {
    Child *children{};
    CompoundGroup *groups{};
    uint32_t *order{},*map{};
    uint32_t map_size{},count{},group_count{},orphaned{};
};
template<class Child> uint32_t home(const CompoundSet<Child> &s,ecs::EcsEntity parent){
    const uint32_t mask=s.map_size-1;
    uint32_t i=(parent.index*2654435761u)&mask;
    while(s.map[i]&&s.groups[s.map[i]-1].parent!=parent)i=(i+1)&mask;
    return i;
}
template<class Child> const CompoundGroup *find(const CompoundSet<Child> &s,ecs::EcsEntity parent){
    const uint32_t entry=s.map[home(s,parent)];
    return entry?s.groups+entry-1:nullptr;
}
template<class Child> bool assign_group(CompoundSet<Child> &s,const CompoundConfig &cfg,ecs::EcsEntity parent,uint32_t i,uint32_t *index){
    if(!s.map[i]){
        if(s.group_count==cfg.max_compounds)return false;
        s.groups[s.group_count]={parent,0,0,0};s.map[i]=++s.group_count;
    }
    *index=s.map[i]-1;
    auto &g=s.groups[*index];
    if(g.count==cfg.max_children_per_body)return false;
    ++g.count;return true;
}
template<class Child> void group_children(CompoundSet<Child> &s){
    // Linear counting/scatter by parent, then canonical entity order only
    // inside each group. Move indices, not collider/pose records.
    uint32_t begin=0;
    for(uint32_t i=0;i<s.group_count;++i){auto &g=s.groups[i];g.begin=begin;g.cursor=begin;begin+=g.count;}
    for(uint32_t i=0;i<s.count;++i)s.order[s.groups[s.children[i].group].cursor++]=i;
    for(uint32_t i=0;i<s.group_count;++i){
        const auto &g=s.groups[i];
        algorithm::heap_sort(s.order+g.begin,g.count,[&](uint32_t a,uint32_t b){
            return entity_less(s.children[a].entity,s.children[b].entity);
        });
    }
}
template<class Child> const Child &ordered(const CompoundSet<Child> &s,const CompoundGroup &g,uint32_t i){return s.children[s.order[g.begin+i]];}

template<class Child,class Native>struct CompoundCache {
    CompoundSet<Child> active{},staged{};
    Native *scratch{}; // bounded, synchronous native descriptor creation
};
template<class Child>void compound_set_destroy(CompoundSet<Child> &s){
    free(s.children);free(s.groups);free(s.map);free(s.order);
}
template<class Child,class Native>void compound_cache_destroy(CompoundCache<Child,Native> *s){
    if(!s)return;
    free(s->scratch);compound_set_destroy(s->active);compound_set_destroy(s->staged);free(s);
}
template<class Child>bool compound_set_create(CompoundSet<Child> &s,const CompoundConfig &c,uint32_t map_size){
    s.children=static_cast<Child *>(calloc(c.max_children,sizeof(Child)));
    s.groups=static_cast<CompoundGroup *>(calloc(c.max_compounds,sizeof(CompoundGroup)));
    s.map_size=map_size;s.map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    s.order=static_cast<uint32_t *>(calloc(c.max_children,sizeof(uint32_t)));
    return s.children&&s.groups&&s.map&&s.order;
}
template<class W,class Child,class Native>bool compound_cache_create(W &w,CompoundCache<Child,Native> **out){
    const auto &c=w.config.compounds;if(!c.max_compounds)return true;
    uint32_t map_size=2;while(map_size<c.max_compounds*2u)map_size*=2u;
    const uint64_t bytes=sizeof(CompoundCache<Child,Native>)+uint64_t(c.max_children)*2*(sizeof(Child)+sizeof(uint32_t))+
        uint64_t(c.max_compounds)*2*sizeof(CompoundGroup)+uint64_t(map_size)*2*sizeof(uint32_t)+uint64_t(c.max_children_per_body)*sizeof(Native);
    if(bytes>SIZE_MAX-w.bytes)return false;
    auto *s=static_cast<CompoundCache<Child,Native> *>(calloc(1,sizeof(CompoundCache<Child,Native>)));if(!s)return false;*out=s;
    if(!compound_set_create(s->active,c,map_size)||!compound_set_create(s->staged,c,map_size))return false;
    s->scratch=static_cast<Native *>(calloc(c.max_children_per_body,sizeof(Native)));if(!s->scratch)return false;
    w.bytes+=size_t(bytes);return true;
}
template<class Child>void reset_compound_set(CompoundSet<Child> &s){
    s.count=s.group_count=s.orphaned=0;
    memset(s.map,0,size_t(s.map_size)*sizeof(uint32_t));
}
template<class Child,class Native,class Stats>void compound_cache_stats(const CompoundCache<Child,Native> *s,const CompoundConfig &c,Stats *out){
    if(!s)return;
    out->compounds=s->active.group_count;out->compound_children=s->active.count;out->orphaned_compound_children=s->active.orphaned;
    out->compound_capacity=c.max_compounds;out->compound_child_capacity=c.max_children;
}
template<class Child,class Native>void compound_cache_commit(CompoundCache<Child,Native> *s){
    if(s){const auto old=s->active;s->active=s->staged;s->staged=old;}
}
} // namespace veingine::physics::detail
