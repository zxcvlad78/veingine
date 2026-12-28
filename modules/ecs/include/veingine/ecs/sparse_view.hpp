#pragma once
#include "veingine/ecs/types.hpp"

namespace veingine::ecs {
// Borrow a sparse component's index and dense payload for repeated reads.
// Acquire in the declared Read/Write scope. Like a dense ECS column, the
// view must not outlive the world, scope or a structural/capacity mutation.
// Fields are read-only to callers. Existing payload writes remain visible.
struct EcsSparseReadView {
    const uint32_t *const *pages{}; // Null for empty or small dense-index pools.
    const EcsEntity *entities{};
    const unsigned char *values{};
    size_t stride{};
    uint64_t version{};
    uint32_t max_entities{},count{},page_shift{},page_mask{};
};
bool ecs_sparse_read_begin(const EcsWorld *,EcsComponent,EcsSparseReadView *);

namespace detail {
inline uint32_t sparse_index_at(const uint32_t *const *pages,const EcsEntity *entities,
                                uint32_t count,uint32_t id,uint32_t shift,uint32_t mask){
    if(pages){
        const auto *page=pages[id>>shift];
        return page?page[id&mask]:0;
    }
    for(uint32_t row=0;row<count;++row)
        if(entities[row].index==id)return row+1;
    return 0;
}
}

// Exact generational handle; a missing row or zero-sized tag has no payload.
// Acquired view is structurally immutable, so dense membership proves life.
inline const void *ecs_sparse_read_at(const EcsSparseReadView &v,EcsEntity e){
    if(!v.count||!v.stride||!e.generation||e.index>=v.max_entities)return nullptr;
    const uint32_t row=detail::sparse_index_at(v.pages,v.entities,v.count,e.index,v.page_shift,v.page_mask);
    if(!row||row>v.count)return nullptr;
    const auto live=v.entities[row-1];
    if(live.index!=e.index||live.generation!=e.generation)return nullptr;
    return v.values+size_t(row-1)*v.stride;
}
}
