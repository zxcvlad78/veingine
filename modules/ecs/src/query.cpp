#include "detail.hpp"
#include <limits.h>

namespace veingine::ecs {

static bool table_matches(const EcsWorld *w, const EcsQuery &q, const Table &t) {
    for (uint32_t i = 0; i < q.required.count; ++i) {
        auto id = q.required.ids[i];
        if (w->components[id].desc.storage == ECS_ARCHETYPE && column_slot(t, id) == none)
            return false;
    }
    for (uint32_t i = 0; i < q.excluded.count; ++i) {
        auto id = q.excluded.ids[i];
        if (w->components[id].desc.storage == ECS_ARCHETYPE && column_slot(t, id) != none)
            return false;
    }
    return true;
}
static void cache_sparse_table_match(const EcsWorld *w,EcsQuery &q,uint32_t table) {
    q.cached_table=table;
    // The mask is indexed directly by a world-local table ID; no hashing,
    // aliases or allocations. Larger IDs retain the last-table fast path.
    if(table<sizeof(q.checked_tables)*CHAR_BIT){
        const uint32_t bit=uint32_t(1)<<table;
        if(q.checked_tables&bit){
            q.cached_match=(q.matching_tables&bit)!=0;
            return;
        }
        q.cached_match=table_matches(w,q,w->tables[table]);
        q.checked_tables|=bit;
        if(q.cached_match)q.matching_tables|=bit;
    }else q.cached_match=table_matches(w,q,w->tables[table]);
}
static bool sparse_matches(const EcsWorld *w,const EcsQuery &q,EcsEntity e){
    // Native component IDs are resolved once per cursor, not by inspecting
    // every archetype term for every entity. Independent bounded caches;
    // arbitrary longer sparse lists keep the exact original path/order.
    if(q.sparse_required_count<=query_inline_sparse_terms){
        for(uint32_t i=0;i<q.sparse_required_count;++i)
            if(!sparse_index(w->components[q.sparse_required_ids[i]].sparse,e.index))return false;
    }else{
        for(uint32_t i=0;i<q.required.count;++i){
            const auto id=q.required.ids[i];
            if(id!=q.sparse_driver&&w->components[id].desc.storage==ECS_SPARSE&&
               !sparse_index(w->components[id].sparse,e.index))return false;
        }
    }
    if(q.sparse_excluded_count<=query_inline_sparse_terms){
        for(uint32_t i=0;i<q.sparse_excluded_count;++i)
            if(sparse_index(w->components[q.sparse_excluded_ids[i]].sparse,e.index))return false;
    }else{
        for(uint32_t i=0;i<q.excluded.count;++i){
            const auto id=q.excluded.ids[i];
            if(w->components[id].desc.storage==ECS_SPARSE&&
               sparse_index(w->components[id].sparse,e.index))return false;
        }
    }
    return true;
}
EcsStatus ecs_query_begin(EcsWorld *w, EcsTypes required, EcsTypes excluded, EcsQuery *out) {
    if (!w || !out || !allowed_world(w)||!valid_types(w, required) || !valid_types(w, excluded)||
        !allowed_types(w,required)||!allowed_types(w,excluded))
        return ECS_INVALID;
    for (uint32_t i = 0, j = 0; i < required.count && j < excluded.count;) {
        if (required.ids[i] == excluded.ids[j])
            return ECS_INVALID;
        if (required.ids[i] < excluded.ids[j])
            ++i;
        else
            ++j;
    }
    EcsQuery q{};q.world=w;q.version=w->version;q.required=required;q.excluded=excluded;
    q.sparse_driver=none;q.cached_table=none;
    uint32_t shortest=UINT32_MAX,sparse_required=0;
    EcsComponent candidates[query_inline_sparse_terms+1];
    for (uint32_t i = 0; i < required.count; ++i) {
        auto id = required.ids[i];
        if (w->components[id].desc.storage != ECS_SPARSE)
            continue;
        if(sparse_required<query_inline_sparse_terms+1)candidates[sparse_required]=id;
        ++sparse_required;
        uint32_t count = w->components[id].sparse.dense.count;
        if (q.sparse_driver == none || count < shortest) {
            q.sparse_driver = id;
            shortest = count;
        }
    }
    if(sparse_required){
        const uint32_t other=sparse_required-1;
        if(other>query_inline_sparse_terms)q.sparse_required_count=query_inline_sparse_terms+1;
        else for(uint32_t i=0;i<sparse_required;++i)
            if(candidates[i]!=q.sparse_driver)q.sparse_required_ids[q.sparse_required_count++]=candidates[i];
    }
    for(uint32_t i=0;i<excluded.count;++i){
        const auto id=excluded.ids[i];
        const auto &component=w->components[id];
        // An empty sparse pool cannot acquire a member without invalidating
        // this versioned cursor. Keep the declared list for checked access
        // and table filtering; only omit the inactive membership predicate.
        if(component.desc.storage!=ECS_SPARSE||!component.sparse.dense.count)continue;
        if(q.sparse_excluded_count<query_inline_sparse_terms)
            q.sparse_excluded_ids[q.sparse_excluded_count]=id;
        if(q.sparse_excluded_count<=query_inline_sparse_terms)++q.sparse_excluded_count;
    }
    if(q.sparse_driver!=none){q.checked_tables=0;q.matching_tables=0;}
    *out = q;
    return ECS_OK;
}
static void batch(EcsQuery &q, EcsBatch *out, uint32_t table, uint32_t row, uint32_t count) {
    *out = {q.world->tables[table].dense.entities + row, count, q.world, q.version, table, row, none};
}
EcsStatus ecs_query_next(EcsQuery *query, EcsBatch *out) {
    if (!query || !query->world || !out)
        return ECS_INVALID;
    auto &q = *query;
    auto *w = q.world;
    if(!allowed_world(w)){*out={};return ECS_INVALID;}
    if (q.version != w->version) {
        *out = {};
        return ECS_STALE;
    }
    if(!allowed_types(w,q.required)||!allowed_types(w,q.excluded)){*out={};return ECS_INVALID;}
    if (q.sparse_driver != none) {
        const auto &pool = w->components[q.sparse_driver].sparse.dense;
        if (q.required.count == 1 && !q.excluded.count) {
            if (q.offset >= pool.count) {
                *out = {};
                return ECS_END;
            }
            const uint32_t row = q.offset;
            q.offset = pool.count;
            *out = {pool.entities + row, pool.count - row, w, q.version, none, row, q.sparse_driver};
            return ECS_OK;
        }
        while (q.offset < pool.count) {
            EcsEntity e = pool.entities[q.offset++];
            const auto &l = w->locations[e.index];
            if(q.cached_table!=l.table)cache_sparse_table_match(w,q,l.table);
            if (q.cached_match &&
                ((!q.sparse_required_count && !q.sparse_excluded_count) || sparse_matches(w, q, e))) {
                batch(q, out, l.table, l.row, 1);
                return ECS_OK;
            }
        }
        *out = {};
        return ECS_END;
    }
    const bool filtered=q.sparse_excluded_count!=0;
    while (q.archetype < w->table_count) {
        const auto &t = w->tables[q.archetype];
        if (q.cached_table != q.archetype) {
            q.cached_table = q.archetype;
            q.cached_match = t.dense.count && table_matches(w, q, t);
        }
        if (q.row >= t.dense.count || !q.cached_match) {
            ++q.archetype;
            q.row = 0;
            continue;
        }
        if (!filtered) {
            uint32_t row = q.row;
            q.row = t.dense.count;
            batch(q, out, q.archetype, row, t.dense.count - row);
            return ECS_OK;
        }
        while(q.row<t.dense.count){
            const uint32_t begin=q.row++;
            if(!sparse_matches(w,q,t.dense.entities[begin]))continue;
            // The first accepted row is already tested; consume the first
            // rejected boundary as well. Alternating sparse exclusions no
            // longer perform the same membership lookup twice per row.
            while(q.row<t.dense.count){
                const uint32_t row=q.row++;
                if(!sparse_matches(w,q,t.dense.entities[row])){
                    batch(q,out,q.archetype,begin,row-begin);return ECS_OK;
                }
            }
            batch(q,out,q.archetype,begin,q.row-begin);return ECS_OK;
        }
    }
    *out = {};
    return ECS_END;
}
static const void *batch_column(const EcsBatch *b,EcsComponent c,size_t *stride,EcsAccessMode mode) {
    if (stride)
        *stride = 0;
    if (!b || !b->world || !b->count)
        return nullptr;
    auto *w = b->world;
    if (!allowed(w,c,mode)||b->version != w->version || c >= w->component_count)
        return nullptr;
    if (b->sparse_driver != none) {
        if (b->archetype != none || b->sparse_driver != c || w->components[c].desc.storage != ECS_SPARSE)
            return nullptr;
        const auto &component = w->components[c];
        const auto &pool = component.sparse;
        if (!component.stride || b->row >= pool.dense.count || b->count > pool.dense.count - b->row ||
            b->entities != pool.dense.entities + b->row)
            return nullptr;
        if (stride)
            *stride = component.stride;
        return at(pool.values, component.stride, b->row);
    }
    if (b->archetype >= w->table_count)
        return nullptr;
    auto &t = w->tables[b->archetype];
    if (b->row >= t.dense.count || b->count > t.dense.count - b->row ||
        b->entities != t.dense.entities + b->row)
        return nullptr;
    const auto &component = w->components[c];
    if (!component.stride)
        return nullptr;
    if (component.desc.storage == ECS_SPARSE) {
        if (b->count != 1)
            return nullptr;
        const void *value = get_data(w, b->entities[0], c);
        if (value && stride)
            *stride = component.stride;
        return value;
    }
    uint32_t slot = column_slot(t, c);
    if (slot == none)
        return nullptr;
    if (stride)
        *stride = component.stride;
    return at(t.columns[slot], component.stride, b->row);
}
const void *ecs_batch_column_const(const EcsBatch *b,EcsComponent c,size_t *stride){
    return batch_column(b,c,stride,EcsAccessMode::Read);
}
void *ecs_batch_column(const EcsBatch *b,EcsComponent c,size_t *stride){
    return const_cast<void *>(batch_column(b,c,stride,EcsAccessMode::Write));
}

} // namespace veingine::ecs
