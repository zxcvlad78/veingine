#include "detail.hpp"

namespace veingine::ecs {

// One preflight for explicit and resolved required values. This runs before
// any table/sparse reservation or entity publication; a callback exception
// means the proposed composition is invalid, just like a false return.
static bool initial_values_valid(const EcsWorld *w,EcsTypes types,const void *const *values,
                                 uint32_t resolved,EcsInitialCheck check,void *context) noexcept{
    if(!check)return true;
    try{
        if(resolved){
            for(uint32_t i=0;i<resolved;++i){
                const auto &r=w->require_queue[i];
                if(!check(r.type,r.value,context))return false;
            }
        }else for(uint32_t i=0;i<types.count;++i)
            if(!check(types.ids[i],values?values[i]:nullptr,context))return false;
    }catch(...){return false;}
    return true;
}

EcsStatus ecs_reserve_values(EcsWorld *w,EcsTypes types,const void *const *values,uint32_t capacity,EcsInitialCheck check,void *context) {
    if (!w || !valid_types(w, types))
        return ECS_INVALID;
    if (!mutable_world(w) || capacity > w->config.max_entities)
        return ECS_LIMIT;
    bool changed{};
    uint32_t index{}, n{};
    EcsStatus status = ECS_OK;
    const bool expanded=expands(w,types);
    if(expanded&&!collect_requirements(w,types,nullptr,&n,values))return ECS_MEMORY;
    if(!initial_values_valid(w,types,values,n,check,context))return ECS_INVALID;
    if(expanded){
        types = required_table(w);
        for (uint32_t i = 0; i < n && status == ECS_OK; ++i) {
            const auto id = w->require_queue[i].type;
            if (w->components[id].desc.storage == ECS_SPARSE)
                status = prepare_sparse(w, id, capacity, {}, 0, changed);
        }
    }
    if (status == ECS_OK)
        status = ensure_table(w, types, 0, capacity, &index, &changed);
    if (changed)
        ++w->version;
    return status;
}
EcsStatus ecs_reserve(EcsWorld *w,EcsTypes types,uint32_t capacity){return ecs_reserve_values(w,types,nullptr,capacity);}
bool ecs_alive(const EcsWorld *w, EcsEntity e) {
    if (!w || !allowed_world(w)|| !e.generation || e.index >= w->config.max_entities)
        return false;
    const auto &l = w->locations[e.index];
    return l.generation == e.generation && l.table != none;
}
EcsStatus ecs_entity_components(const EcsWorld *w,EcsEntity e,EcsComponent *scratch,
                                uint32_t capacity,uint32_t max_candidates,uint32_t *count){
    if(!count)return ECS_INVALID;
    *count=0;
    if((capacity&&!scratch)||!ecs_alive(w,e))return ECS_INVALID;
#ifdef VEINGINE_ECS_CHECK_ACCESS
    // Enumerating every type would inspect undeclared component membership.
    // The calling codec can fall back to ordinary checked queries.
    if(access_scope)return ECS_LIMIT;
#endif
    const auto &table=w->tables[w->locations[e.index].table];
    if(table.count>capacity||table.count>max_candidates||
       w->active_count>max_candidates-table.count)return ECS_LIMIT;
    if(table.count)memcpy(scratch,table.ids,size_t(table.count)*sizeof(*scratch));
    uint32_t n=table.count;
    for(uint32_t i=0;i<w->active_count;++i){
        const auto id=w->active_sparse[i];
        if(!sparse_entry(w->components[id].sparse,e))continue;
        if(n==capacity)return ECS_LIMIT;
        scratch[n++]=id;
    }
    *count=n;return ECS_OK;
}
bool ecs_has(const EcsWorld *w, EcsEntity e, EcsComponent component) {
    if (!w || !allowed(w,component,EcsAccessMode::Read)|| !e.generation || e.index >= w->config.max_entities || component >= w->component_count)
        return false;
    const auto &c = w->components[component];
    if (c.desc.storage == ECS_SPARSE) {
        // Membership owns a live generational handle in the dense pool.
        // Do not fetch the separate location array on a sparse-only check.
        return sparse_entry(c.sparse,e)!=0;
    }
    const auto &l = w->locations[e.index];
    return l.generation == e.generation && l.table != none &&
           column_slot(w->tables[l.table], component) != none;
}
// Called after entity and type validation; lookup once even for zero-byte tags.
static bool lookup(const EcsWorld *w, EcsEntity e, EcsComponent type, const void **data) {
    const auto &c = w->components[type];
    if (c.desc.storage == ECS_SPARSE) {
        uint32_t index = sparse_index(c.sparse, e.index);
        if (!index)
            return false;
        *data = at_const(c.sparse.values, c.stride, index - 1);
        return true;
    }
    const auto &l = w->locations[e.index];
    const auto &table = w->tables[l.table];
    uint32_t slot = column_slot(table, type);
    if (slot == none)
        return false;
    *data = at_const(table.columns[slot], c.stride, l.row);
    return true;
}
const void *ecs_get_const(const EcsWorld *w,EcsEntity e,EcsComponent component){
    return allowed(w,component,EcsAccessMode::Read)?get_data(w,e,component):nullptr;
}
void *ecs_get(EcsWorld *w, EcsEntity e, EcsComponent component) {
    return allowed(w,component,EcsAccessMode::Write)?const_cast<void *>(get_data(w,e,component)):nullptr;
}
EcsStatus ecs_set(EcsWorld *w, EcsEntity e, EcsComponent component, const void *value) {
    if (!allowed(w,component,EcsAccessMode::Write)||!ecs_alive(w, e) || component >= w->component_count)
        return ECS_INVALID;
    const void *data{};
    if (!lookup(w, e, component, &data))
        return ECS_NOT_FOUND;
    size_t size = w->components[component].desc.size;
    if (size) {
        void *target = const_cast<void *>(data);
        if (value)
            memmove(target, value, size);
        else
            memset(target, 0, size);
    }
    return ECS_OK;
}

EcsStatus ecs_spawn_many_values(EcsWorld *w,EcsTypes types,const void *const *values,uint32_t count,EcsEntity *out,EcsInitialCheck check,void *context) {
    if (!w || !valid_types(w, types) || (count && !out))
        return ECS_INVALID;
    if (!count)
        return ECS_OK;
    if (!mutable_world(w) || count > w->free_count)
        return ECS_LIMIT;
    uint32_t index{}, n{};
    bool changed{};
    EcsStatus status = ECS_OK;
    const bool expanded=expands(w,types);
    if(expanded&&!collect_requirements(w,types,nullptr,&n,values))return ECS_MEMORY;
    if(!initial_values_valid(w,types,values,n,check,context))return ECS_INVALID;
    if(expanded){
        types = required_table(w);
        for (uint32_t i = 0; i < n && status == ECS_OK; ++i) {
            const auto id = w->require_queue[i].type;
            const auto &c = w->components[id];
            if (c.desc.storage == ECS_SPARSE)
                status = prepare_sparse(w, id, c.sparse.dense.count + count, {}, count, changed);
        }
    }
    if (status == ECS_OK)
        status = ensure_table(w, types, count, 0, &index, &changed);
    if (status != ECS_OK) {
        if (changed)
            ++w->version;
        return status;
    }
    auto &table = w->tables[index];
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t id = w->free_head;
        auto &l = w->locations[id];
        w->free_head = l.row;
        EcsEntity e{id, l.generation};
        uint32_t row = table.dense.count++;
        table.dense.entities[row] = e;
        l.table = index;
        l.row = row;
        out[i] = e;
    }
    for (uint32_t i = 0; i < table.count; ++i) {
        auto id = table.ids[i];
        auto &c = w->components[id];
        c.used = true;
        const void *value=n?required_value(w,id):values?values[i]:nullptr;
        if (c.stride && value) {
            for (uint32_t row = table.dense.count - count; row < table.dense.count; ++row)
                initialize_row(table.columns[i], c, row, value);
        } else if (c.stride)
            memset(at(table.columns[i], c.stride, table.dense.count - count), 0, c.stride * count);
    }
    for (uint32_t i = 0; i < n; ++i) {
        const auto edge = w->require_queue[i];
        if (w->components[edge.type].desc.storage == ECS_SPARSE)
            for (uint32_t j = 0; j < count; ++j)
                insert_prepared_sparse(w, edge.type, out[j], edge.value);
    }
    w->live += count;
    w->free_count -= count;
    ++w->version;
    return ECS_OK;
}
EcsStatus ecs_spawn_many(EcsWorld *w,EcsTypes types,uint32_t count,EcsEntity *out){return ecs_spawn_many_values(w,types,nullptr,count,out);}
EcsStatus ecs_spawn(EcsWorld *w, EcsTypes types, EcsEntity *out) { return ecs_spawn_many(w, types, 1, out); }

EcsStatus ecs_despawn(EcsWorld *w, EcsEntity e) {
    if (!ecs_alive(w, e))
        return ECS_INVALID;
    if (!mutable_world(w))
        return ECS_LIMIT;
    auto &l = w->locations[e.index];
    for (uint32_t i = 0; i < w->active_count;) {
        auto type = w->active_sparse[i];
        if (sparse_index(w->components[type].sparse, e.index)) {
            erase_sparse(w, type, e.index);
            if (!w->components[type].sparse.dense.count)
                continue;
        }
        ++i;
    }
    erase_table_row(w, w->tables[l.table], l.row);
    l.table = none;
    if (l.generation != UINT32_MAX) {
        ++l.generation;
        l.row = w->free_head;
        w->free_head = e.index;
        ++w->free_count;
    }
    --w->live;
    ++w->version;
    return ECS_OK;
}

static EcsStatus migrate(EcsWorld *w, EcsEntity e, EcsComponent type, bool adding, const void *initial) {
    auto &l = w->locations[e.index];
    auto &source = w->tables[l.table];
    uint32_t n = 0;
    bool inserted = false;
    for (uint32_t i = 0; i < source.count; ++i) {
        auto id = source.ids[i];
        if (adding && !inserted && type < id) {
            w->scratch[n++] = type;
            inserted = true;
        }
        if (adding || id != type)
            w->scratch[n++] = id;
    }
    if (adding && !inserted)
        w->scratch[n++] = type;
    EcsTypes types{w->scratch, n};
    uint32_t dest_index{};
    bool changed{};
    EcsStatus status = ensure_table(w, types, 1, 0, &dest_index, &changed);
    if (status != ECS_OK)
        return status;
    move_table_row(w, e, dest_index, initial, false);
    ++w->version;
    return ECS_OK;
}

static EcsStatus exchange_components(EcsWorld *w,EcsEntity e,EcsTypes removed,EcsComponent added,const void *initial,bool reserve_only=false);
EcsStatus ecs_add(EcsWorld *w, EcsEntity e, EcsComponent component, const void *initial) {
    if (!ecs_alive(w, e) || component >= w->component_count)
        return ECS_INVALID;
    if (ecs_has(w, e, component))
        return ECS_EXISTS;
    if (!mutable_world(w))
        return ECS_LIMIT;
    auto &c = w->components[component];
    if (c.requirement_count)
        return exchange_components(w,e,{},component,initial);
    if (c.desc.storage == ECS_ARCHETYPE)
        return migrate(w, e, component, true, initial);
    bool changed{};
    auto status = prepare_sparse(w, component, c.sparse.dense.count + 1, e, 0, changed);
    if (status == ECS_OK)
        insert_prepared_sparse(w, component, e, initial);
    if (changed || status == ECS_OK)
        ++w->version;
    return status;
}
EcsStatus ecs_remove(EcsWorld *w, EcsEntity e, EcsComponent component) {
    if (!ecs_alive(w, e) || component >= w->component_count)
        return ECS_INVALID;
    if (!ecs_has(w, e, component))
        return ECS_NOT_FOUND;
    if (!mutable_world(w))
        return ECS_LIMIT;
    auto &c = w->components[component];
    if (c.desc.storage == ECS_ARCHETYPE)
        return migrate(w, e, component, false, nullptr);
    erase_sparse(w, component, e.index);
    ++w->version;
    return ECS_OK;
}

// Cold exact structural transaction: prepare the complete final table and
// all new sparse storage before changing a single membership. Retained
// components keep their original bytes; both directions share removal rules.
static EcsStatus exchange_components(EcsWorld *w,EcsEntity e,EcsTypes removed,EcsComponent added,const void *initial,bool reserve_only){
    if(!ecs_alive(w,e)||!valid_types(w,removed))return ECS_INVALID;
    if(added!=none&&added>=w->component_count)return ECS_INVALID;
    if(!removed.count&&added==none)return ECS_OK;
    if(!mutable_world(w))return ECS_LIMIT;
    if(added!=none&&ecs_has(w,e,added))return ECS_EXISTS;
    for(uint32_t i=0;i<removed.count;++i)
        if(!ecs_has(w,e,removed.ids[i]))return ECS_NOT_FOUND;
    auto requested=[&](EcsComponent id){
        uint32_t lo=0,hi=removed.count;
        while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(removed.ids[mid]<id)lo=mid+1;else hi=mid;}
        return lo<removed.count&&removed.ids[lo]==id;
    };
    const auto source_index=w->locations[e.index].table;
    const auto &source=w->tables[source_index];
    // Existing insertion-time relations are not cascaded. Only components
    // actually retained by the entity can forbid removal. Use its exact
    // archetype signature and the existing active sparse-pool index rather
    // than walking every registered (possibly unused mod) component type.
    if(removed.count){
        auto conflict=[&](EcsComponent id,bool sparse){
            const auto &c=w->components[id];
            if(!c.requirement_count)return false;
            if((sparse&&!sparse_entry(c.sparse,e))||requested(id))return false;
            for(uint32_t j=0;j<c.requirement_count;++j)
                if(requested(c.requirements[j].type))return true;
            return false;
        };
        for(uint32_t i=0;i<source.count;++i)
            if(conflict(source.ids[i],false))return ECS_INVALID;
        for(uint32_t i=0;i<w->active_count;++i)
            if(conflict(w->active_sparse[i],true))return ECS_INVALID;
    }
    uint32_t closure=0;
    if(added!=none){
        if(!collect_requirements(w,{&added,1},initial,&closure))return ECS_MEMORY;
        for(uint32_t i=0;i<closure;++i)if(requested(w->require_queue[i].type))return ECS_INVALID;
    }
    const EcsTypes combined=closure?required_table(w,&source):EcsTypes{source.ids,source.count};
    uint32_t n=0;
    for(uint32_t i=0;i<combined.count;++i)if(!requested(combined.ids[i]))w->scratch[n++]=combined.ids[i];
    const bool same=n==source.count&&(!n||!memcmp(w->scratch,source.ids,size_t(n)*sizeof(EcsComponent)));
    uint32_t dest=source_index;
    bool changed=false;
    EcsStatus rc=ECS_OK;
    for(uint32_t i=0;i<closure&&rc==ECS_OK;++i){
        const auto id=w->require_queue[i].type;auto &c=w->components[id];
        if(c.desc.storage==ECS_SPARSE&&!ecs_has(w,e,id))rc=prepare_sparse(w,id,c.sparse.dense.count+1,e,0,changed);
    }
    if(rc==ECS_OK&&!same)rc=ensure_table(w,{w->scratch,n},1,0,&dest,&changed);
    if(rc!=ECS_OK||reserve_only){if(changed)++w->version;return rc;}
    // All possible allocations have completed. Exactly one table migration
    // and only infallible sparse operations remain.
    if(dest!=source_index)move_table_row(w,e,dest,nullptr,closure!=0);
    for(uint32_t i=0;i<removed.count;++i){
        const auto id=removed.ids[i];
        if(w->components[id].desc.storage==ECS_SPARSE)erase_sparse(w,id,e.index);
    }
    for(uint32_t i=0;i<closure;++i){
        const auto edge=w->require_queue[i];
        if(w->components[edge.type].desc.storage==ECS_SPARSE&&!ecs_has(w,e,edge.type))
            insert_prepared_sparse(w,edge.type,e,edge.value);
    }
    ++w->version;return ECS_OK;
}
EcsStatus ecs_remove_many(EcsWorld *w,EcsEntity e,EcsTypes removed){
    return exchange_components(w,e,removed,none,nullptr);
}
EcsStatus ecs_exchange(EcsWorld *w,EcsEntity e,EcsTypes removed,EcsComponent added,const void *initial){
    if(added==none)return ECS_INVALID;
    return exchange_components(w,e,removed,added,initial);
}
EcsStatus ecs_reserve_exchange(EcsWorld *w,EcsEntity e,EcsTypes removed,EcsComponent added){
    if(added==none)return ECS_INVALID;
    return exchange_components(w,e,removed,added,nullptr,true);
}

} // namespace veingine::ecs
