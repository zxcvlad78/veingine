#include "client_selection.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
static bool same(ecs::EcsEntity a,ecs::EcsEntity b){return a.index==b.index&&a.generation==b.generation;}
void selection_destroy(Selection *s){if(!s)return;free(s->entries);free(s->groups);free(s->slots);free(s->group_sizes);*s={};}
bool selection_create(Selection *s,uint32_t cap,uint32_t entities,uint32_t groups){
    if(!s||s->entries||!cap||!entities||cap>entities||!groups||size_t(cap)>SIZE_MAX/sizeof(ecs::EcsEntity)/groups||
       size_t(entities)>SIZE_MAX/sizeof(uint32_t)||size_t(groups)>SIZE_MAX/sizeof(uint32_t))return false;
    Selection n{};n.capacity=cap;n.index_count=entities;n.group_count=groups;
    n.entries=static_cast<ecs::EcsEntity *>(calloc(cap,sizeof(ecs::EcsEntity)));
    n.groups=static_cast<ecs::EcsEntity *>(calloc(size_t(cap)*groups,sizeof(ecs::EcsEntity)));
    n.slots=static_cast<uint32_t *>(calloc(entities,sizeof(uint32_t)));
    n.group_sizes=static_cast<uint32_t *>(calloc(groups,sizeof(uint32_t)));
    if(!n.entries||!n.groups||!n.slots||!n.group_sizes){selection_destroy(&n);return false;}
    *s=n;return true;
}
void selection_clear(Selection &s){
    for(uint32_t i=0;i<s.count;++i)s.slots[s.entries[i].index]=0;
    s.count=0;
}
bool selection_contains(const Selection &s,ecs::EcsEntity e){
    if(!e.generation||e.index>=s.index_count)return false;
    const auto slot=s.slots[e.index];
    return slot&&slot<=s.count&&same(s.entries[slot-1],e);
}
bool selection_add(Selection &s,ecs::EcsEntity e){
    if(!e.generation||e.index>=s.index_count||!s.entries)return false;
    auto &slot=s.slots[e.index];
    if(slot){ // replace a stale generation in the same slot, not a second index
        if(slot>s.count)return false;
        s.entries[slot-1]=e;return true;
    }
    if(s.count>=s.capacity)return false;
    s.entries[s.count]=e;slot=++s.count;return true;
}
bool selection_remove(Selection &s,ecs::EcsEntity e){
    if(!selection_contains(s,e))return false;
    const uint32_t i=s.slots[e.index]-1;s.slots[e.index]=0;
    --s.count;
    if(i<s.count){s.entries[i]=s.entries[s.count];s.slots[s.entries[i].index]=i+1;}
    return true;
}
bool selection_promote(Selection &s,ecs::EcsEntity e){
    if(!selection_contains(s,e))return false;
    const uint32_t i=s.slots[e.index]-1;
    if(i){const auto previous=s.entries[0];s.entries[0]=e;s.entries[i]=previous;s.slots[e.index]=1;s.slots[previous.index]=i+1;}
    return true;
}
void selection_prune(Selection &s,bool (*valid)(void *,ecs::EcsEntity),void *ctx){
    if(!valid)return;
    for(uint32_t i=0;i<s.count;){const auto e=s.entries[i];if(valid(ctx,e))++i;else selection_remove(s,e);}
}
bool selection_store(Selection &s,uint32_t group){
    if(group>=s.group_count)return false;
    memcpy(s.groups+size_t(group)*s.capacity,s.entries,size_t(s.count)*sizeof(ecs::EcsEntity));s.group_sizes[group]=s.count;return true;
}
bool selection_recall(Selection &s,uint32_t group,bool additive,bool (*valid)(void *,ecs::EcsEntity),void *ctx){
    if(group>=s.group_count||!valid)return false;
    auto *entries=s.groups+size_t(group)*s.capacity;
    uint32_t live=0;
    for(uint32_t i=0;i<s.group_sizes[group];++i)if(valid(ctx,entries[i]))entries[live++]=entries[i];
    s.group_sizes[group]=live;
    if(!live)return false;
    if(additive){
        uint32_t needed=s.count;
        for(uint32_t i=0;i<live;++i)if(!s.slots[entries[i].index]){
            if(needed==s.capacity)return false;
            ++needed;
        }
    }else selection_clear(s);
    for(uint32_t i=0;i<live;++i)if(!selection_add(s,entries[i]))return false;
    return true;
}
}
