#include "detail.hpp"

namespace veingine::ecs {

bool ecs_sparse_read_begin(const EcsWorld *w,EcsComponent type,EcsSparseReadView *out){
    if(!out)return false;
    *out={};
    if(!w||!allowed(w,type,EcsAccessMode::Read)||type>=w->component_count||
       w->components[type].desc.storage!=ECS_SPARSE)return false;
    const auto &c=w->components[type];
    const auto &p=c.sparse;
    *out={p.pages,p.dense.entities,static_cast<const unsigned char *>(p.values),c.stride,w->version,
          w->config.max_entities,p.dense.count,page_shift,page_rows-1};
    return true;
}


static EcsStatus resize_pool(Component &c, uint32_t capacity) {
    auto &p = c.sparse;
    if (capacity <= p.dense.capacity)
        return ECS_OK;
    auto *entities = static_cast<EcsEntity *>(array_allocate(capacity, sizeof(EcsEntity), false));
    if (!entities)
        return ECS_MEMORY;
    void *values = column_allocate(capacity, c);
    if (c.stride && !values) {
        free(entities);
        return ECS_MEMORY;
    }
    if (p.dense.count) {
        memcpy(entities, p.dense.entities, sizeof(EcsEntity) * p.dense.count);
        if (c.stride)
            memcpy(values, p.values, c.stride * p.dense.count);
    }
    free(p.dense.entities);
    memory::free_aligned(p.values);
    p.dense.entities = entities;
    p.values = values;
    p.dense.capacity = capacity;
    return ECS_OK;
}

// Four dense handles occupy 32 bytes; avoid an index directory/page for
// these rare memberships. Grow once, never demote on removal.
static constexpr uint32_t small_sparse_rows=4;

void release_sparse_pages(uint32_t **pages,size_t count){
    if(!pages)return;
    for(size_t i=0;i<count;++i)free(pages[i]);
    free(pages);
}

static bool ensure_page(const EcsWorld *w,uint32_t *&slot,size_t page,size_t &bytes){
    if(slot)return true;
    const size_t remaining=size_t(w->config.max_entities)-page*page_rows;
    const size_t rows=remaining<page_rows?remaining:page_rows;
    slot=static_cast<uint32_t *>(array_allocate(rows,sizeof(uint32_t),true));
    if(!slot)return false;
    bytes+=rows*sizeof(uint32_t);
    return true;
}

// Stage all existing rows before a directory can replace a small index.
static uint32_t **stage_directory(const EcsWorld *w,const Pool &p,size_t &bytes){
    auto **directory=static_cast<uint32_t **>(array_allocate(page_count(w),sizeof(uint32_t *),true));
    if(!directory)return nullptr;
    for(uint32_t row=0;row<p.dense.count;++row){
        const uint32_t id=p.dense.entities[row].index;
        auto &page=directory[id/page_rows];
        if(!ensure_page(w,page,id/page_rows,bytes)){
            release_sparse_pages(directory,page_count(w));
            return nullptr;
        }
        page[id%page_rows]=row+1;
    }
    return directory;
}

// Prepare sparse storage without publishing membership. Any successful capacity
// change invalidates borrowed columns even if a later preflight operation fails.
EcsStatus prepare_sparse(EcsWorld *w, EcsComponent type, uint32_t capacity, EcsEntity entity,
                                uint32_t spawn_count, bool &changed) {
    auto &c = w->components[type];
    auto &p = c.sparse;
    if (capacity > p.dense.capacity) {
        auto status = resize_pool(c, grow(p.dense.capacity, capacity, w->config.max_entities));
        if (status != ECS_OK)
            return status;
        changed = true;
    }
    if (!entity.generation && !spawn_count)
        return ECS_OK; // reserve only dense storage
    if (!p.pages) {
        if(capacity<=small_sparse_rows)return ECS_OK;
        size_t bytes{};
        auto **directory=stage_directory(w,p,bytes);
        if(!directory)return ECS_MEMORY;
        p.pages=directory;
        p.index_bytes=bytes;
        changed=true;
    }
    uint32_t id = entity.generation ? entity.index : w->free_head;
    const uint32_t count = entity.generation ? 1 : spawn_count;
    for (uint32_t i = 0; i < count; ++i) {
        const size_t page=id/page_rows;
        if(!p.pages[page]){
            if(!ensure_page(w,p.pages[page],page,p.index_bytes))return ECS_MEMORY;
            changed=true;
        }
        if (!entity.generation)
            id = w->locations[id].row;
    }
    return ECS_OK;
}
void insert_prepared_sparse(EcsWorld *w, EcsComponent type, EcsEntity e, const void *value) {
    auto &c = w->components[type];
    auto &p = c.sparse;
    if (!p.dense.count) {
        p.active_slot = w->active_count;
        w->active_sparse[w->active_count++] = type;
    }
    uint32_t row = p.dense.count++;
    p.dense.entities[row] = e;
    if(p.pages)index_ref(p,e.index)=row+1;
    initialize_row(p.values, c, row, value);
    c.used = true;
}
EcsStatus ecs_reserve_sparse(EcsWorld *w, EcsComponent component, uint32_t capacity) {
    if (!w || component >= w->component_count || w->components[component].desc.storage != ECS_SPARSE)
        return ECS_INVALID;
    if (!mutable_world(w) || capacity > w->config.max_entities)
        return ECS_LIMIT;
    auto &c = w->components[component];
    if (capacity <= c.sparse.dense.capacity)
        return ECS_OK;
    EcsStatus status = resize_pool(c, capacity);
    if (status == ECS_OK)
        ++w->version;
    return status;
}

EcsStatus ecs_reserve_sparse_range(EcsWorld *w, EcsComponent component, uint32_t first, uint32_t count) {
    if (!w || component >= w->component_count || w->components[component].desc.storage != ECS_SPARSE)
        return ECS_INVALID;
    if (first > w->config.max_entities || count > w->config.max_entities - first || !mutable_world(w))
        return ECS_LIMIT;
    if (!count)
        return ECS_OK;
    auto &p = w->components[component].sparse;
    const size_t begin = first / page_rows, end = size_t(first + count - 1) / page_rows + 1;
    bool missing = !p.pages;
    for (size_t i = begin; !missing && i < end; ++i)
        missing = !p.pages[i];
    if (!missing)
        return ECS_OK;
    size_t bytes{};
    if(!p.pages){
        auto **directory=stage_directory(w,p,bytes);
        if(!directory)return ECS_MEMORY;
        for(size_t i=begin;i<end;++i){
            if(!ensure_page(w,directory[i],i,bytes)){
                release_sparse_pages(directory,page_count(w));
                return ECS_MEMORY;
            }
        }
        p.pages=directory;
    }else{
        // Already published directory: stage only missing range pages.
        auto **staged=static_cast<uint32_t **>(array_allocate(end-begin,sizeof(uint32_t *),true));
        if(!staged)return ECS_MEMORY;
        for(size_t i=begin;i<end;++i){
            if(!p.pages[i]&&!ensure_page(w,staged[i-begin],i,bytes)){
                release_sparse_pages(staged,end-begin);
                return ECS_MEMORY;
            }
        }
        for(size_t i=begin;i<end;++i)
            if(staged[i-begin])p.pages[i]=staged[i-begin];
        free(staged);
    }
    p.index_bytes+=bytes;
    ++w->version;
    return ECS_OK;
}

void erase_sparse(EcsWorld *w, EcsComponent type, uint32_t id) {
    auto &component = w->components[type];
    auto &p = component.sparse;
    uint32_t row = sparse_index(p, id) - 1;
    uint32_t last = --p.dense.count;
    if(p.pages)index_ref(p,id)=0;
    if (!p.dense.count) {
        auto moved_type = w->active_sparse[--w->active_count];
        w->active_sparse[p.active_slot] = moved_type;
        w->components[moved_type].sparse.active_slot = p.active_slot;
    }
    if (row == last)
        return;
    EcsEntity moved = p.dense.entities[last];
    p.dense.entities[row] = moved;
    if(p.pages)index_ref(p,moved.index)=row+1;
    copy_row(p.values, row, p.values, last, component.stride);
}

} // namespace veingine::ecs
