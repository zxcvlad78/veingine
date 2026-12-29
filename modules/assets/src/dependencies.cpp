#include "veingine/memory/checked_size.hpp"
#include "internal.hpp"
#include "dependency_internal.hpp"
#include "veingine/algorithm/mix64.hpp"
#include <stdlib.h>

namespace veingine::assets {
namespace detail {
namespace {
uint32_t home(const DependencyState &s,uint32_t slot) {
    return uint32_t(algorithm::splitmix64_finalize(slot))&(s.index_capacity-1);
}
uint32_t bucket(const DependencyState &s,uint32_t slot) {
    uint32_t key=home(s,slot);
    while(s.index[key]&&s.edges[s.index[key]-1].slot!=slot)
        key=(key+1)&(s.index_capacity-1);
    return key;
}
void remove_bucket(DependencyState &s,uint32_t key) {
    index_remove(s.index,s.index_capacity-1,key,[&](uint32_t edge){return home(s,s.edges[edge].slot);});
}
uint32_t find_edge(const DependencyState &s,uint32_t key,uint32_t group) {
    uint32_t asset_edge=s.index[key]?s.index[key]-1:none;
    uint32_t group_edge=s.groups[group].first;
    if(asset_edge==none||group_edge==none)return none;
    const uint32_t slot=s.edges[asset_edge].slot;
    // Search the shorter incidence list without storing degree counters
    // or a second per-edge index. Distinct slots in a large group and
    // one shared asset across many groups both admit in constant time.
    while(asset_edge!=none&&group_edge!=none){
        if(s.edges[asset_edge].group==group)return asset_edge;
        if(s.edges[group_edge].slot==slot)return group_edge;
        asset_edge=s.edges[asset_edge].next_asset;
        group_edge=s.edges[group_edge].next_group;
    }
    return none;
}
const DependencyGroupRecord *lookup_group(const AssetServer *s,AssetDependencyGroup h) {
    if(!s||!s->dependencies||h.owner!=s->owner||!h.generation||
       h.slot>=s->dependencies->max_groups)return nullptr;
    const auto &g=s->dependencies->groups[h.slot];
    return g.active&&g.generation==h.generation?&g:nullptr;
}
void unlink_edge(DependencyState &s,uint32_t i) {
    auto &e=s.edges[i];
    if(e.slot!=none){
        if(e.prev_asset!=none)s.edges[e.prev_asset].next_asset=e.next_asset;
        else {
            const uint32_t key=bucket(s,e.slot);
            if(e.next_asset!=none)s.index[key]=e.next_asset+1;
            else remove_bucket(s,key);
        }
        if(e.next_asset!=none)s.edges[e.next_asset].prev_asset=e.prev_asset;
    }
    e={none,none,s.free_edge,none,none};
    s.free_edge=i;--s.edge_count;
}
}
void dependency_destroy(DependencyState *s) {
    if(!s)return;
    free(s->index);free(s->edges);free(s->groups);free(s);
}
void dependency_changed(AssetServer *server,uint32_t slot,bool retired) {
    auto *s=server->dependencies;
    if(!s)return;
    const uint32_t key=bucket(*s,slot);
    uint32_t i=s->index[key]?s->index[key]-1:none;
    if(i==none)return;
    if(retired)remove_bucket(*s,key);
    while(i!=none){
        auto &e=s->edges[i];auto &g=s->groups[e.group];
        const uint32_t next=e.next_asset;
        if(retired){
            // Preserve group ownership of the edge until explicit release,
            // but detach from this slot BEFORE its generation is reused.
            g.revision=0;e.slot=e.next_asset=e.prev_asset=none;
        }else if(g.revision)++g.revision;
        i=next;
    }
}
}
AssetStatus asset_dependency_enable(AssetServer *server,uint32_t groups,uint32_t edges) {
    if(!server||!groups||groups==UINT32_MAX||!edges)return ASSET_INVALID;
    if(!detail::owner(server)||server->stopping)return ASSET_BUSY;
    if(server->dependencies)return ASSET_INVALID;
    const uint32_t capacity=detail::index_capacity(edges);
    size_t bytes=server->metadata_bytes;
    if(!capacity||!memory::account_bytes(bytes,1,sizeof(detail::DependencyState))||
       !memory::account_bytes(bytes,groups,sizeof(detail::DependencyGroupRecord))||
       !memory::account_bytes(bytes,edges,sizeof(detail::DependencyEdge))||
       !memory::account_bytes(bytes,capacity,sizeof(uint32_t)))return ASSET_LIMIT;
    auto *s=static_cast<detail::DependencyState *>(calloc(1,sizeof(detail::DependencyState)));
    if(!s)return ASSET_MEMORY;
    s->groups=static_cast<detail::DependencyGroupRecord *>(calloc(groups,sizeof(*s->groups)));
    s->edges=static_cast<detail::DependencyEdge *>(calloc(edges,sizeof(*s->edges)));
    s->index=static_cast<uint32_t *>(calloc(capacity,sizeof(uint32_t)));
    if(!s->groups||!s->edges||!s->index){detail::dependency_destroy(s);return ASSET_MEMORY;}
    s->max_groups=groups;s->max_edges=edges;s->index_capacity=capacity;
    for(uint32_t i=0;i<groups;++i){
        s->groups[i].generation=1;
        s->groups[i].first=i+1<groups?i+1:detail::none;
    }
    for(uint32_t i=0;i<edges;++i)
        s->edges[i].next_group=i+1<edges?i+1:detail::none;
    server->dependencies=s;server->metadata_bytes=bytes;return ASSET_OK;
}
AssetStatus asset_dependency_group_create(AssetServer *server,AssetDependencyGroup *out) {
    if(!server||!out)return ASSET_INVALID;
    if(!detail::owner(server)||server->stopping)return ASSET_BUSY;
    auto *s=server->dependencies;if(!s)return ASSET_INVALID;
    const auto i=s->free_group;if(i==detail::none)return ASSET_LIMIT;
    auto &g=s->groups[i];s->free_group=g.first;
    g.first=detail::none;g.active=true;g.revision=1;++s->group_count;
    *out={server->owner,i,g.generation};return ASSET_OK;
}
AssetStatus asset_dependency_group_add(AssetServer *server,AssetDependencyGroup group,AssetHandle handle) {
    if(!server)return ASSET_INVALID;
    if(!detail::owner(server)||server->stopping)return ASSET_BUSY;
    const auto *existing=detail::lookup_group(server,group);
    const auto *slot=detail::lookup(server,handle);
    if(!existing||!existing->revision||!slot)return ASSET_STALE;
    if(slot->state!=ASSET_READY||!slot->value||!slot->revision)return ASSET_INVALID;
    auto &s=*server->dependencies;auto &g=s.groups[group.slot];
    const uint32_t key=detail::bucket(s,handle.slot);
    if(detail::find_edge(s,key,group.slot)!=detail::none)return ASSET_OK;
    const uint32_t i=s.free_edge;
    if(i==detail::none||g.revision==UINT64_MAX)return ASSET_LIMIT;
    auto &e=s.edges[i];s.free_edge=e.next_group;
    const uint32_t head=s.index[key]?s.index[key]-1:detail::none;
    e={handle.slot,group.slot,g.first,head,detail::none};
    if(head!=detail::none)s.edges[head].prev_asset=i;
    s.index[key]=i+1;g.first=i;++s.edge_count;++g.revision;
    return ASSET_OK;
}
AssetStatus asset_dependency_group_release(AssetServer *server,AssetDependencyGroup group) {
    if(!server)return ASSET_INVALID;
    if(!detail::owner(server))return ASSET_BUSY;
    if(!detail::lookup_group(server,group))return ASSET_STALE;
    auto &s=*server->dependencies;auto &g=s.groups[group.slot];
    uint32_t i=g.first;
    while(i!=detail::none){
        const uint32_t next=s.edges[i].next_group;
        detail::unlink_edge(s,i);i=next;
    }
    g.revision=0;g.active=false;--s.group_count;
    if(++g.generation){g.first=s.free_group;s.free_group=group.slot;}
    else g.first=detail::none;
    return ASSET_OK;
}
uint64_t asset_dependency_group_revision(const AssetServer *server,AssetDependencyGroup group) {
    const auto *g=detail::lookup_group(server,group);return g?g->revision:0;
}
bool asset_dependency_group_contains(const AssetServer *server,AssetDependencyGroup group,AssetHandle handle) {
    if(!asset_dependency_group_revision(server,group))return false;
    const auto *slot=detail::lookup(server,handle);
    if(!slot||slot->state!=ASSET_READY||!slot->revision)return false;
    const auto &s=*server->dependencies;
    return detail::find_edge(s,detail::bucket(s,handle.slot),group.slot)!=detail::none;
}
AssetDependencyStats asset_dependency_stats(const AssetServer *server) {
    const auto *s=server?server->dependencies:nullptr;
    return s?AssetDependencyStats{s->group_count,s->edge_count,s->max_groups,s->max_edges}:AssetDependencyStats{};
}
}
