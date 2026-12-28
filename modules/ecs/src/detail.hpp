#pragma once
#include "veingine/ecs/access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/sparse_view.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/memory/aligned.hpp"
#include <stdlib.h>
#include <string.h>


namespace veingine::ecs {

inline constexpr uint32_t none = UINT32_MAX;
// 4 KiB sparse index pages; only touched pages are committed.
inline constexpr uint32_t page_rows = 4096 / sizeof(uint32_t);
inline constexpr uint32_t page_shift = []{
    uint32_t shift=0;
    for(uint32_t n=page_rows;n>1;n>>=1)++shift;
    return shift;
}();
static_assert((uint32_t(1)<<page_shift)==page_rows);

struct Location {
    uint32_t generation, table, row; // row doubles as free-list next when table == none.
};
struct Dense {
    EcsEntity *entities;
    uint32_t count, capacity;
};
struct Table {
    Dense dense;
    EcsComponent *ids;
    void **columns;
    uint32_t count;
    uint64_t hash;
};
struct Pool {
    Dense dense;
    uint32_t **pages; // Null for small pools; otherwise dense row + 1, zero absent.
    uint32_t active_slot;
    size_t index_bytes;
    void *values;
};
struct Requirement {
    EcsComponent type;
    const void *value; // owned copy for a direct edge, borrowed for traversal
};
struct Component {
    EcsComponentDesc desc;
    size_t stride;
    Pool sparse;
    Requirement *requirements;
    uint32_t requirement_count;
    bool used;
};
struct EcsWorld {
    EcsConfig config;
    uint64_t version;
    uint32_t live, free_count, free_head, component_count, table_count;
    uint32_t active_count, component_capacity;
    EcsComponent *active_sparse, *scratch;
    Location *locations;
    Table *tables;
    uint32_t *table_hash; // Table ID + 1; zero means absent.
    size_t hash_capacity;
    Component *components;
    Requirement *require_queue;
    uint32_t *require_marks;
    uint32_t require_capacity, require_count;
    bool structure_locked, read_locked;
};

inline bool phase_allows(const EcsWorld *w,EcsAccessMode mode){
    return mode==EcsAccessMode::Read||(w&&!w->read_locked);
}

#ifdef VEINGINE_ECS_CHECK_ACCESS
// Inline checks retain the existing checked hot-path cost; release erases them.
extern constinit thread_local EcsAccessScope *access_scope;
inline bool violation(){access_scope->violated=true;return false;}
inline bool allowed_world(const EcsWorld *w){
    return !access_scope||access_scope->world==w||violation();
}
inline bool allowed(const EcsWorld *w,EcsComponent c,EcsAccessMode mode){
    if(!access_scope)return phase_allows(w,mode);
    if(!allowed_world(w))return false;
    if(!phase_allows(w,mode))return violation();
    const auto *a=access_scope->access;uint32_t lo=0,hi=access_scope->count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(a[mid].component<c)lo=mid+1;else hi=mid;}
    return (lo<access_scope->count&&a[lo].component==c&&a[lo].mode>=mode)||violation();
}
inline bool allowed_types(const EcsWorld *w,EcsTypes types){
    if(!access_scope)return true;
    if(!allowed_world(w))return false;
    for(uint32_t i=0;i<types.count;++i)if(!allowed(w,types.ids[i],EcsAccessMode::Read))return false;
    return true;
}
inline bool allowed_barrier(){return !access_scope||violation();}
#else
inline constexpr bool allowed_world(const EcsWorld *){return true;}
inline bool allowed(const EcsWorld *w,EcsComponent,EcsAccessMode mode){
    return phase_allows(w,mode);
}
inline constexpr bool allowed_types(const EcsWorld *,EcsTypes){return true;}
inline constexpr bool allowed_barrier(){return true;}
#endif

inline bool multiply(size_t a, size_t b, size_t *out) {
    if (b && a > SIZE_MAX / b)
        return false;
    *out = a * b;
    return true;
}
inline void *array_allocate(size_t count, size_t size, bool zero) {
    size_t bytes{};
    if (!multiply(count, size, &bytes) || !bytes)
        return nullptr;
    return zero ? calloc(count, size) : malloc(bytes);
}
inline void *column_allocate(uint32_t capacity, const Component &component) {
    size_t bytes{};
    if(!multiply(capacity,component.stride,&bytes))return nullptr;
    return memory::allocate_aligned(bytes,component.desc.alignment);
}
inline void *at(void *data, size_t stride, uint32_t row) {
    return stride ? static_cast<unsigned char *>(data) + stride * row : nullptr;
}
inline const void *at_const(const void *data, size_t stride, uint32_t row) {
    return stride ? static_cast<const unsigned char *>(data) + stride * row : nullptr;
}
inline void copy_row(void *dst, uint32_t d, const void *src, uint32_t s, size_t stride) {
    if (stride)
        memcpy(at(dst, stride, d), at_const(src, stride, s), stride);
}
inline void initialize_row(void *data, const Component &c, uint32_t row, const void *value) {
    if (!c.stride)
        return;
    void *target = at(data, c.stride, row);
    if (!value) {
        memset(target, 0, c.stride);
        return;
    }
    memcpy(target, value, c.desc.size);
    // Keep deterministic padding without writing the payload twice.
    if (c.stride != c.desc.size)
        memset(static_cast<unsigned char *>(target) + c.desc.size, 0, c.stride - c.desc.size);
}
inline uint32_t column_slot(const Table &t, EcsComponent id) {
    // Small archetypes dominate; a short linear scan avoids binary branches.
    uint32_t lo = 0, hi = t.count;
    while (hi - lo > 8) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (t.ids[mid] < id)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (; lo < t.count && lo <= hi; ++lo) {
        if (t.ids[lo] == id)
            return lo;
        if (t.ids[lo] > id)
            break;
    }
    return none;
}
inline uint32_t grow(uint32_t current, uint32_t need, uint32_t limit) {
    uint32_t capacity = current ? current : 1;
    while (capacity < need)
        capacity = capacity > limit / 2 ? limit : capacity * 2;
    return capacity;
}
inline bool valid_types(const EcsWorld *w, EcsTypes types) {
    if (types.count > w->component_count || (types.count && !types.ids))
        return false;
    for (uint32_t i = 0; i < types.count; ++i) {
        auto id = types.ids[i];
        if (id >= w->component_count || (i && types.ids[i - 1] >= id))
            return false;
    }
    return true;
}
inline size_t page_count(const EcsWorld *w) { return (size_t(w->config.max_entities) - 1) / page_rows + 1; }
inline uint32_t sparse_index(const Pool &p, uint32_t id) {
    return detail::sparse_index_at(p.pages,p.dense.entities,p.dense.count,id,page_shift,page_rows-1);
}
// Pool ownership is generation-qualified even when caller already knows
// the component storage kind. Zero remains the missing-row sentinel.
inline uint32_t sparse_entry(const Pool &p,EcsEntity e){
    const uint32_t index=sparse_index(p,e.index);
    return index&&p.dense.entities[index-1].generation==e.generation?index:0;
}
inline uint32_t &index_ref(Pool &p, uint32_t id) { return p.pages[id / page_rows][id % page_rows]; }
inline bool mutable_world(const EcsWorld *w) { return allowed_world(w)&&!w->structure_locked&&w->version!=UINT64_MAX; }
inline const void *get_data(const EcsWorld *w, EcsEntity e, EcsComponent component) {
    if (!w || !e.generation || e.index >= w->config.max_entities || component >= w->component_count)
        return nullptr;
    const auto &c = w->components[component];
    if (!c.stride)
        return nullptr;
    if (c.desc.storage == ECS_SPARSE) {
        const uint32_t index=sparse_entry(c.sparse,e);
        if (!index)
            return nullptr;
        return at_const(c.sparse.values, c.stride, index - 1);
    }
    const auto &l = w->locations[e.index];
    if (l.generation != e.generation || l.table == none)
        return nullptr;
    const auto &table = w->tables[l.table];
    uint32_t slot = column_slot(table, component);
    return slot != none ? at_const(table.columns[slot], c.stride, l.row) : nullptr;
}

// Cold structural helpers shared by storage and entity transactions.
uint64_t hash_types(EcsTypes types);
size_t hash_slot(const EcsWorld *w,EcsTypes types,uint64_t hash);
void release_table(Table &t);
EcsStatus ensure_table(EcsWorld *w,EcsTypes types,uint32_t additional,uint32_t reserve,uint32_t *out,bool *changed);
void erase_table_row(EcsWorld *w,Table &table,uint32_t row);
void move_table_row(EcsWorld *w,EcsEntity e,uint32_t dest_index,const void *initial,bool requirements);
void release_sparse_pages(uint32_t **pages,size_t count);
EcsStatus prepare_sparse(EcsWorld *w,EcsComponent type,uint32_t capacity,EcsEntity entity,uint32_t spawn_count,bool &changed);
void insert_prepared_sparse(EcsWorld *w,EcsComponent type,EcsEntity e,const void *value);
void erase_sparse(EcsWorld *w,EcsComponent type,uint32_t id);
bool expands(const EcsWorld *w,EcsTypes types);
bool collect_requirements(EcsWorld *w,EcsTypes roots,const void *single_initial,uint32_t *count,const void *const *values=nullptr);
EcsTypes required_table(EcsWorld *w,const Table *existing=nullptr);
const void *required_value(const EcsWorld *w,EcsComponent id);

} // namespace veingine::ecs
