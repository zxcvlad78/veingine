#pragma once
#include "veingine/assets/dependencies.hpp"

namespace veingine::assets::detail {
struct DependencyGroupRecord {
    uint64_t revision;
    uint32_t generation,first; // free list uses first while not active
    bool active;
};
struct DependencyEdge {
    uint32_t slot,group,next_group,next_asset,prev_asset;
};
struct DependencyState {
    DependencyGroupRecord *groups;
    DependencyEdge *edges;
    uint32_t *index; // sparse asset slot -> first edge ordinal + 1
    uint32_t max_groups,max_edges,index_capacity,free_group,free_edge,group_count,edge_count;
};
void dependency_destroy(DependencyState *);
void dependency_changed(AssetServer *,uint32_t slot,bool retired);
}
