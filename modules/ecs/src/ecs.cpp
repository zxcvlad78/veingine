#include "veingine/ecs/access.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/world.hpp"
#include <stdlib.h>
#include <string.h>

namespace veingine::ecs {

static constexpr uint32_t none = UINT32_MAX;
// 4 KiB sparse index pages; only touched pages are committed.
static constexpr uint32_t page_rows = 4096 / sizeof(uint32_t);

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
    uint32_t **pages; // Dense row + 1; zero means absent.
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
    bool structure_locked;
};

#ifdef VEINGINE_ECS_CHECK_ACCESS
static thread_local EcsAccessScope *access_scope;
static bool violation(){access_scope->violated=true;return false;}
bool ecs_access_begin(EcsAccessScope *scope,EcsWorld *w,const EcsAccess *access,uint32_t count){
    if(access_scope)return violation();
    if(!scope||!w||!w->structure_locked||(count&&!access))return false;
    for(uint32_t i=0;i<count;++i)
        if(access[i].component>=w->component_count||access[i].mode>EcsAccessMode::Write||
           (i&&access[i-1].component>=access[i].component))return false;
    *scope={w,access,count,false};access_scope=scope;return true;
}
bool ecs_access_end(EcsAccessScope *scope){
    if(!access_scope)return false;
    if(access_scope!=scope)return violation();
    const bool ok=!scope->violated;access_scope=nullptr;*scope={};return ok;
}
static bool allowed_world(const EcsWorld *w){
    return !access_scope||access_scope->world==w||violation();
}
static bool allowed(const EcsWorld *w,EcsComponent c,EcsAccessMode mode){
    if(!access_scope)return true;
    if(!allowed_world(w))return false;
    const auto *a=access_scope->access;uint32_t lo=0,hi=access_scope->count;
    while(lo<hi){const uint32_t mid=lo+(hi-lo)/2;if(a[mid].component<c)lo=mid+1;else hi=mid;}
    return (lo<access_scope->count&&a[lo].component==c&&a[lo].mode>=mode)||violation();
}
static bool allowed_types(const EcsWorld *w,EcsTypes types){
    if(!access_scope)return true;
    if(!allowed_world(w))return false;
    for(uint32_t i=0;i<types.count;++i)if(!allowed(w,types.ids[i],EcsAccessMode::Read))return false;
    return true;
}
static bool allowed_barrier(){return !access_scope||violation();}
#else
static constexpr bool allowed_world(const EcsWorld *){return true;}
static constexpr bool allowed(const EcsWorld *,EcsComponent,EcsAccessMode){return true;}
static constexpr bool allowed_types(const EcsWorld *,EcsTypes){return true;}
static constexpr bool allowed_barrier(){return true;}
#endif

static bool multiply(size_t a, size_t b, size_t *out) {
    if (b && a > SIZE_MAX / b)
        return false;
    *out = a * b;
    return true;
}
static void *array_allocate(size_t count, size_t size, bool zero) {
    size_t bytes{};
    if (!multiply(count, size, &bytes) || !bytes)
        return nullptr;
    return zero ? calloc(count, size) : malloc(bytes);
}
static void *allocate_aligned(size_t bytes,size_t alignment){
    if(!bytes)return nullptr;
    if(alignment<sizeof(void *))alignment=sizeof(void *);
    void *result{};
    return posix_memalign(&result,alignment,bytes)==0?result:nullptr;
}
static void *column_allocate(uint32_t capacity, const Component &component) {
    size_t bytes{};
    if(!multiply(capacity,component.stride,&bytes))return nullptr;
    return allocate_aligned(bytes,component.desc.alignment);
}
static void *at(void *data, size_t stride, uint32_t row) {
    return stride ? static_cast<unsigned char *>(data) + stride * row : nullptr;
}
static const void *at_const(const void *data, size_t stride, uint32_t row) {
    return stride ? static_cast<const unsigned char *>(data) + stride * row : nullptr;
}
static void copy_row(void *dst, uint32_t d, const void *src, uint32_t s, size_t stride) {
    if (stride)
        memcpy(at(dst, stride, d), at_const(src, stride, s), stride);
}
static void initialize_row(void *data, const Component &c, uint32_t row, const void *value) {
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
static uint32_t column_slot(const Table &t, EcsComponent id) {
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
static uint64_t hash_types(EcsTypes types) {
    uint64_t h = UINT64_C(0xcbf29ce484222325);
    for (uint32_t i = 0; i < types.count; ++i) {
        h ^= types.ids[i];
        h *= UINT64_C(0x100000001b3);
    }
    // Finalize before masking the open-address hash table index.
    h ^= h >> 30;
    h *= UINT64_C(0xbf58476d1ce4e5b9);
    h ^= h >> 27;
    h *= UINT64_C(0x94d049bb133111eb);
    return h ^ (h >> 31);
}
static size_t hash_slot(const EcsWorld *w, EcsTypes types, uint64_t hash) {
    size_t i = static_cast<size_t>(hash) & (w->hash_capacity - 1);
    while (w->table_hash[i]) {
        const auto &t = w->tables[w->table_hash[i] - 1];
        if (t.hash == hash && t.count == types.count &&
            (!t.count || !memcmp(t.ids, types.ids, size_t(t.count) * sizeof(EcsComponent))))
            break;
        i = (i + 1) & (w->hash_capacity - 1);
    }
    return i;
}
static uint32_t grow(uint32_t current, uint32_t need, uint32_t limit) {
    uint32_t capacity = current ? current : 1;
    while (capacity < need)
        capacity = capacity > limit / 2 ? limit : capacity * 2;
    return capacity;
}
static bool valid_types(const EcsWorld *w, EcsTypes types) {
    if (types.count > w->component_count || (types.count && !types.ids))
        return false;
    for (uint32_t i = 0; i < types.count; ++i) {
        auto id = types.ids[i];
        if (id >= w->component_count || (i && types.ids[i - 1] >= id))
            return false;
    }
    return true;
}
static size_t page_count(const EcsWorld *w) { return (size_t(w->config.max_entities) - 1) / page_rows + 1; }
static uint32_t sparse_index(const Pool &p, uint32_t id) {
    if (!p.pages)
        return 0;
    const auto *page = p.pages[id / page_rows];
    return page ? page[id % page_rows] : 0;
}
static uint32_t &index_ref(Pool &p, uint32_t id) { return p.pages[id / page_rows][id % page_rows]; }
static bool mutable_world(const EcsWorld *w) { return allowed_world(w)&&!w->structure_locked&&w->version!=UINT64_MAX; }
bool ecs_lock_structure(EcsWorld *w) {
    if (!w || !allowed_world(w) || w->structure_locked)
        return false;
    w->structure_locked = true;
    return true;
}
void ecs_unlock_structure(EcsWorld *w) {
    if (w&&allowed_barrier())
        w->structure_locked = false;
}

EcsWorld *ecs_create(EcsConfig config) {
    if (!allowed_barrier()||!config.max_entities || !config.max_components || !config.max_archetypes)
        return nullptr;
    size_t desired{};
    if (!multiply(config.max_archetypes, 2, &desired))
        return nullptr;
    size_t hash_capacity = 1;
    while (hash_capacity < desired) {
        if (hash_capacity > SIZE_MAX / 2)
            return nullptr;
        hash_capacity *= 2;
    }
    auto *w = static_cast<EcsWorld *>(calloc(1, sizeof(EcsWorld)));
    if (!w)
        return nullptr;
    w->config = config;
    w->locations = static_cast<Location *>(array_allocate(config.max_entities, sizeof(Location), false));
    w->tables = static_cast<Table *>(array_allocate(config.max_archetypes, sizeof(Table), true));
    w->table_hash = static_cast<uint32_t *>(array_allocate(hash_capacity, sizeof(uint32_t), true));
    if (!w->locations || !w->tables || !w->table_hash) {
        ecs_destroy(w);
        return nullptr;
    }
    w->hash_capacity = hash_capacity;
    w->version = 1;
    w->free_count = config.max_entities;
    w->free_head = 0;
    for (uint32_t i = 0; i < config.max_entities; ++i)
        w->locations[i] = {1, none, i == config.max_entities - 1 ? none : i + 1};
    w->table_count = 1;
    w->tables[0].hash = hash_types({});
    w->table_hash[hash_slot(w, {}, w->tables[0].hash)] = 1;
    return w;
}

static void release_table(Table &t) {
    free(t.dense.entities);
    if (t.columns)
        for (uint32_t i = 0; i < t.count; ++i)
            free(t.columns[i]);
    free(t.columns);
    free(t.ids);
}
void ecs_destroy(EcsWorld *w) {
    if (!w||!allowed_barrier()||w->structure_locked)
        return;
    if (w->tables)
        for (uint32_t i = 0; i < w->table_count; ++i)
            release_table(w->tables[i]);
    for (uint32_t i = 0; i < w->component_count; ++i) {
        auto &component = w->components[i];
        for (uint32_t j = 0; j < component.requirement_count; ++j)
            free(const_cast<void *>(component.requirements[j].value));
        free(component.requirements);
        auto &pool = component.sparse;
        if (pool.pages) {
            for (size_t i = 0; i < page_count(w); ++i)
                free(pool.pages[i]);
            free(pool.pages);
        }
        free(pool.values);
        free(pool.dense.entities);
    }
    free(w->require_queue);
    free(w->require_marks);
    free(w->scratch);
    free(w->active_sparse);
    free(w->components);
    free(w->table_hash);
    free(w->tables);
    free(w->locations);
    free(w);
}

bool ecs_component_desc(const EcsWorld *w, EcsComponent id, EcsComponentDesc *out) {
    if (!w || !out || id >= w->component_count)
        return false;
    *out = w->components[id].desc;
    return true;
}
bool ecs_component_matches(const EcsWorld *w, EcsComponent id, EcsComponentDesc expected) {
    EcsComponentDesc actual{};
    return ecs_component_desc(w, id, &actual) && actual.size == expected.size &&
           actual.alignment == expected.alignment && actual.storage == expected.storage;
}
static bool valid_desc(EcsComponentDesc desc){
    return desc.alignment&&!(desc.alignment&(desc.alignment-1))&&
        (desc.size||desc.alignment==1)&&(desc.storage==ECS_ARCHETYPE||desc.storage==ECS_SPARSE)&&
        desc.size<=SIZE_MAX-(desc.alignment-1);
}
static Component make_component(EcsComponentDesc desc){
    Component c{};c.desc=desc;c.stride=(desc.size+desc.alignment-1)&~(desc.alignment-1);return c;
}
// Publish registry storage only after all three allocations succeed.
static EcsStatus reserve_components(EcsWorld *w,uint32_t need){
    if(need<=w->component_capacity)return ECS_OK;
    const uint32_t capacity=grow(w->component_capacity,need,w->config.max_components);
    auto *components=static_cast<Component *>(array_allocate(capacity,sizeof(Component),false));
    auto *active=static_cast<EcsComponent *>(array_allocate(capacity,sizeof(EcsComponent),false));
    auto *scratch=static_cast<EcsComponent *>(array_allocate(capacity,sizeof(EcsComponent),false));
    if(!components||!active||!scratch){free(components);free(active);free(scratch);return ECS_MEMORY;}
    if(w->component_count)memcpy(components,w->components,size_t(w->component_count)*sizeof(Component));
    if(w->active_count)memcpy(active,w->active_sparse,size_t(w->active_count)*sizeof(EcsComponent));
    free(w->components);free(w->active_sparse);free(w->scratch);
    w->components=components;w->active_sparse=active;w->scratch=scratch;w->component_capacity=capacity;
    return ECS_OK;
}
EcsStatus ecs_register(EcsWorld *w,EcsComponentDesc desc,EcsComponent *out){
    if(!w||!out||!valid_desc(desc))return ECS_INVALID;
    if(!mutable_world(w)||w->component_count==w->config.max_components)return ECS_LIMIT;
    const auto status=reserve_components(w,w->component_count+1);
    if(status!=ECS_OK)return status;
    const auto id=w->component_count++;
    w->components[id]=make_component(desc);*out=id;++w->version;return ECS_OK;
}

static void release_bundle(Component *staged,uint32_t count){
    if(!staged)return;
    for(uint32_t i=0;i<count;++i){
        auto &c=staged[i];
        if(!c.requirements)continue;
        for(uint32_t j=0;j<c.requirement_count;++j)free(const_cast<void *>(c.requirements[j].value));
        free(c.requirements);
    }
    free(staged);
}
struct BundleWalk {uint32_t node,next_edge;};
static EcsStatus bundle_cycles(const Component *staged,uint32_t count,uint32_t base){
    auto *marks=static_cast<uint8_t *>(array_allocate(count,sizeof(uint8_t),true));
    auto *stack=static_cast<BundleWalk *>(array_allocate(count,sizeof(BundleWalk),false));
    if(!marks||!stack){free(marks);free(stack);return ECS_MEMORY;}
    EcsStatus status=ECS_OK;
    for(uint32_t i=0;i<count&&status==ECS_OK;++i){
        if(marks[i])continue;
        uint32_t depth=1;marks[i]=1;stack[0]={i,0};
        while(depth){
            auto &top=stack[depth-1];const auto &c=staged[top.node];
            if(top.next_edge==c.requirement_count){marks[top.node]=2;--depth;continue;}
            const auto target=c.requirements[top.next_edge++].type;
            // Existing component edges cannot point to an unpublished ID.
            if(target<base)continue;
            const auto local=target-base;
            if(marks[local]==1){status=ECS_INVALID;break;}
            if(marks[local]==2)continue;
            marks[local]=1;stack[depth++]={local,0};
        }
    }
    free(marks);free(stack);return status;
}
EcsStatus ecs_register_bundle(EcsWorld *w,const EcsComponentDesc *descs,uint32_t count,
                             const EcsBundleRequirement *requirements,uint32_t requirement_count,
                             EcsComponent *out){
    if(!w||!count||!descs||!out||(requirement_count&&!requirements))return ECS_INVALID;
    if(!mutable_world(w)||count>w->config.max_components-w->component_count)return ECS_LIMIT;
    for(uint32_t i=0;i<count;++i)if(!valid_desc(descs[i]))return ECS_INVALID;
    const auto base=w->component_count;
    for(uint32_t i=0;i<requirement_count;++i){
        const auto &r=requirements[i];
        if(r.requiring>=count||(r.required_in_bundle?(r.required>=count||r.required==r.requiring):
             r.required>=base))return ECS_INVALID;
    }
    auto *staged=static_cast<Component *>(array_allocate(count,sizeof(Component),false));
    if(!staged)return ECS_MEMORY;
    for(uint32_t i=0;i<count;++i)staged[i]=make_component(descs[i]);
    for(uint32_t i=0;i<requirement_count;++i)++staged[requirements[i].requiring].requirement_count;
    for(uint32_t i=0;i<count;++i){
        auto &c=staged[i];const auto n=c.requirement_count;
        if(!n)continue;
        c.requirements=static_cast<Requirement *>(array_allocate(n,sizeof(Requirement),false));
        if(!c.requirements){release_bundle(staged,count);return ECS_MEMORY;}
        c.requirement_count=0; // initialized entries only, for rollback
    }
    for(uint32_t i=0;i<requirement_count;++i){
        const auto &r=requirements[i];auto &source=staged[r.requiring];
        const EcsComponent target=r.required_in_bundle?base+r.required:r.required;
        for(uint32_t j=0;j<source.requirement_count;++j)
            if(source.requirements[j].type==target){release_bundle(staged,count);return ECS_EXISTS;}
        const auto &desc=r.required_in_bundle?staged[r.required].desc:w->components[target].desc;
        void *copy=nullptr;
        if(desc.size&&r.default_value){
            copy=allocate_aligned(desc.size,desc.alignment);
            if(!copy){release_bundle(staged,count);return ECS_MEMORY;}
            memcpy(copy,r.default_value,desc.size);
        }
        source.requirements[source.requirement_count++]={target,copy};
    }
    auto status=requirement_count?bundle_cycles(staged,count,base):ECS_OK;
    if(status==ECS_OK)status=reserve_components(w,base+count);
    if(status!=ECS_OK){release_bundle(staged,count);return status;}
    memcpy(w->components+base,staged,size_t(count)*sizeof(Component));
    free(staged); // requirements are now owned by the registry
    w->component_count=base+count;
    for(uint32_t i=0;i<count;++i)out[i]=base+i;
    ++w->version;return ECS_OK;
}

// Cold structural path: one reusable BFS workspace, only allocated when needed.
static bool require_workspace(EcsWorld *w) {
    if (w->require_capacity >= w->component_count)
        return true;
    const auto cap = w->component_capacity;
    auto *queue = static_cast<Requirement *>(array_allocate(cap, sizeof(Requirement), false));
    auto *marks = static_cast<uint32_t *>(array_allocate(cap, sizeof(uint32_t), true));
    if (!queue || !marks) {
        free(queue);
        free(marks);
        return false;
    }
    free(w->require_queue);
    free(w->require_marks);
    w->require_queue = queue;
    w->require_marks = marks;
    w->require_capacity = cap;
    w->require_count = 0;
    return true;
}
static bool expands(const EcsWorld *w, EcsTypes types) {
    for (uint32_t i = 0; i < types.count; ++i) {
        const auto &c = w->components[types.ids[i]];
        if (c.requirement_count || c.desc.storage == ECS_SPARSE)
            return true;
    }
    return false;
}
static bool collect_requirements(EcsWorld *w, EcsTypes roots, const void *single_initial, uint32_t *count,const void *const *values=nullptr) {
    if (!require_workspace(w))
        return false;
    for (uint32_t i = 0; i < w->require_count; ++i)
        w->require_marks[w->require_queue[i].type] = 0;
    uint32_t n = 0;
    for (uint32_t i = 0; i < roots.count; ++i) {
        const auto id = roots.ids[i];
        w->require_queue[n++] = {id, values?values[i]:roots.count == 1 ? single_initial : nullptr};
        w->require_marks[id] = n;
    }
    // Multi-source BFS: explicit roots first, then shortest dependency path.
    // Equal-depth ties use root ID and registration order.
    for (uint32_t i = 0; i < n; ++i) {
        const auto &c = w->components[w->require_queue[i].type];
        for (uint32_t j = 0; j < c.requirement_count; ++j) {
            const auto edge = c.requirements[j];
            if (!w->require_marks[edge.type]) {
                w->require_queue[n++] = edge;
                w->require_marks[edge.type] = n;
            }
        }
    }
    w->require_count = n;
    *count = n;
    return true;
}
EcsStatus ecs_require(EcsWorld *w, EcsComponent requiring, EcsComponent required, const void *value) {
    if (!w || requiring >= w->component_count || required >= w->component_count || requiring == required)
        return ECS_INVALID;
    auto &source = w->components[requiring];
    if (source.used || !mutable_world(w))
        return ECS_LIMIT;
    for (uint32_t i = 0; i < source.requirement_count; ++i)
        if (source.requirements[i].type == required)
            return ECS_EXISTS;
    uint32_t count{};
    if (!collect_requirements(w, {&required, 1}, nullptr, &count))
        return ECS_MEMORY;
    if (w->require_marks[requiring])
        return ECS_INVALID;
    const auto &desc=w->components[required].desc;
    void *copy=nullptr;
    if(desc.size&&value){
        copy=allocate_aligned(desc.size,desc.alignment);
        if(!copy)return ECS_MEMORY;
        memcpy(copy,value,desc.size);
    }
    const size_t n = size_t(source.requirement_count) + 1;
    auto *edges = static_cast<Requirement *>(array_allocate(n, sizeof(Requirement), false));
    if (!edges) {
        free(copy);
        return ECS_MEMORY;
    }
    if (source.requirement_count)
        memcpy(edges, source.requirements, source.requirement_count * sizeof(Requirement));
    edges[n - 1] = {required, copy};
    free(source.requirements);
    source.requirements = edges;
    ++source.requirement_count;
    ++w->version;
    return ECS_OK;
}
static EcsTypes required_table(EcsWorld *w, const Table *existing = nullptr) {
    uint32_t n = existing ? existing->count : 0;
    // Small closure: merge only touched IDs. For wide bundles, a linear scan
    // of the registry avoids quadratic insertion moves.
    if (w->require_count && uint64_t(n) + w->require_count <= (w->component_count - 1) / w->require_count) {
        if (n)
            memcpy(w->scratch, existing->ids, size_t(n) * sizeof(EcsComponent));
        for (uint32_t i = 0; i < w->require_count; ++i) {
            EcsComponent id = w->require_queue[i].type;
            if (w->components[id].desc.storage != ECS_ARCHETYPE)
                continue;
            uint32_t j = 0;
            while (j < n && w->scratch[j] < id)
                ++j;
            if (j < n && w->scratch[j] == id)
                continue;
            memmove(w->scratch + j + 1, w->scratch + j, size_t(n - j) * sizeof(EcsComponent));
            w->scratch[j] = id;
            ++n;
        }
    } else {
        n = 0;
        uint32_t j = 0;
        for (uint32_t i = 0; i < w->component_count; ++i) {
            bool present = existing && j < existing->count && existing->ids[j] == i;
            if (present)
                ++j;
            if (present || (w->require_marks[i] && w->components[i].desc.storage == ECS_ARCHETYPE))
                w->scratch[n++] = i;
        }
    }
    return {w->scratch, n};
}
static const void *required_value(const EcsWorld *w, EcsComponent id) {
    const auto mark = w->require_marks[id];
    return mark ? w->require_queue[mark - 1].value : nullptr;
}

static EcsStatus resize_table(EcsWorld *w, Table &t, uint32_t capacity) {
    if (capacity <= t.dense.capacity)
        return ECS_OK;
    auto *entities = static_cast<EcsEntity *>(array_allocate(capacity, sizeof(EcsEntity), false));
    if (!entities)
        return ECS_MEMORY;
    auto **columns = t.count ? static_cast<void **>(array_allocate(t.count, sizeof(void *), true)) : nullptr;
    if (t.count && !columns) {
        free(entities);
        return ECS_MEMORY;
    }
    for (uint32_t i = 0; i < t.count; ++i) {
        const auto &component = w->components[t.ids[i]];
        if (!component.stride)
            continue;
        columns[i] = column_allocate(capacity, component);
        if (!columns[i]) {
            for (uint32_t j = 0; j < i; ++j)
                free(columns[j]);
            free(columns);
            free(entities);
            return ECS_MEMORY;
        }
        if (t.dense.count)
            memcpy(columns[i], t.columns[i], component.stride * t.dense.count);
    }
    if (t.dense.count)
        memcpy(entities, t.dense.entities, sizeof(EcsEntity) * t.dense.count);
    free(t.dense.entities);
    t.dense.entities = entities;
    if (t.columns)
        for (uint32_t i = 0; i < t.count; ++i)
            free(t.columns[i]);
    free(t.columns);
    t.columns = columns;
    t.dense.capacity = capacity;
    return ECS_OK;
}

static EcsStatus ensure_table(EcsWorld *w, EcsTypes types, uint32_t additional, uint32_t reserve,
                              uint32_t *out, bool *changed) {
    uint64_t hash = hash_types(types);
    size_t slot = hash_slot(w, types, hash);
    if (!w->table_hash[slot]) {
        if (w->table_count == w->config.max_archetypes)
            return ECS_LIMIT;
        Table fresh{};
        fresh.hash = hash;
        fresh.count = types.count;
        if (types.count) {
            fresh.ids = static_cast<EcsComponent *>(array_allocate(types.count, sizeof(EcsComponent), false));
            if (!fresh.ids)
                return ECS_MEMORY;
            memcpy(fresh.ids, types.ids, size_t(types.count) * sizeof(EcsComponent));
        }
        uint32_t capacity = reserve > additional ? reserve : additional;
        EcsStatus status = resize_table(w, fresh, capacity);
        if (status != ECS_OK) {
            free(fresh.ids);
            return status;
        }
        uint32_t index = w->table_count++;
        w->tables[index] = fresh;
        w->table_hash[slot] = index + 1;
        *out = index;
        *changed = true;
        return ECS_OK;
    }
    uint32_t index = w->table_hash[slot] - 1;
    auto &t = w->tables[index];
    if (additional > w->config.max_entities - t.dense.count)
        return ECS_LIMIT;
    uint32_t needed = t.dense.count + additional;
    uint32_t capacity = t.dense.capacity;
    if (needed > capacity)
        capacity = grow(capacity, needed, w->config.max_entities);
    if (reserve > capacity)
        capacity = reserve;
    if (capacity > t.dense.capacity) {
        EcsStatus status = resize_table(w, t, capacity);
        if (status != ECS_OK)
            return status;
        *changed = true;
    }
    *out = index;
    return ECS_OK;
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
    free(p.values);
    p.dense.entities = entities;
    p.values = values;
    p.dense.capacity = capacity;
    return ECS_OK;
}

// Prepare sparse storage without publishing membership. Any successful capacity
// change invalidates borrowed columns even if a later preflight operation fails.
static EcsStatus prepare_sparse(EcsWorld *w, EcsComponent type, uint32_t capacity, EcsEntity entity,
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
        p.pages = static_cast<uint32_t **>(array_allocate(page_count(w), sizeof(uint32_t *), true));
        if (!p.pages)
            return ECS_MEMORY;
        changed = true;
    }
    uint32_t id = entity.generation ? entity.index : w->free_head;
    const uint32_t count = entity.generation ? 1 : spawn_count;
    for (uint32_t i = 0; i < count; ++i) {
        size_t page = id / page_rows;
        if (!p.pages[page]) {
            size_t remaining = size_t(w->config.max_entities) - page * page_rows;
            size_t rows = remaining < page_rows ? remaining : page_rows;
            p.pages[page] = static_cast<uint32_t *>(array_allocate(rows, sizeof(uint32_t), true));
            if (!p.pages[page])
                return ECS_MEMORY;
            p.index_bytes += rows * sizeof(uint32_t);
            changed = true;
        }
        if (!entity.generation)
            id = w->locations[id].row;
    }
    return ECS_OK;
}
static void insert_prepared_sparse(EcsWorld *w, EcsComponent type, EcsEntity e, const void *value) {
    auto &c = w->components[type];
    auto &p = c.sparse;
    if (!p.dense.count) {
        p.active_slot = w->active_count;
        w->active_sparse[w->active_count++] = type;
    }
    uint32_t row = p.dense.count++;
    p.dense.entities[row] = e;
    index_ref(p, e.index) = row + 1;
    initialize_row(p.values, c, row, value);
    c.used = true;
}
EcsStatus ecs_reserve(EcsWorld *w, EcsTypes types, uint32_t capacity) {
    if (!w || !valid_types(w, types))
        return ECS_INVALID;
    if (!mutable_world(w) || capacity > w->config.max_entities)
        return ECS_LIMIT;
    bool changed{};
    uint32_t index{}, n{};
    EcsStatus status = ECS_OK;
    if (expands(w, types)) {
        if (!collect_requirements(w, types, nullptr, &n))
            return ECS_MEMORY;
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
    auto **directory = p.pages;
    if (!directory)
        directory = static_cast<uint32_t **>(array_allocate(page_count(w), sizeof(uint32_t *), true));
    if (!directory)
        return ECS_MEMORY;
    auto **staged = static_cast<uint32_t **>(array_allocate(end - begin, sizeof(uint32_t *), true));
    if (!staged) {
        if (!p.pages)
            free(directory);
        return ECS_MEMORY;
    }
    size_t bytes = 0;
    for (size_t i = begin; i < end; ++i) {
        if (directory[i])
            continue;
        size_t remaining = size_t(w->config.max_entities) - i * page_rows;
        size_t rows = remaining < page_rows ? remaining : page_rows;
        staged[i - begin] = static_cast<uint32_t *>(array_allocate(rows, sizeof(uint32_t), true));
        if (!staged[i - begin]) {
            for (size_t j = begin; j < i; ++j)
                free(staged[j - begin]);
            free(staged);
            if (!p.pages)
                free(directory);
            return ECS_MEMORY;
        }
        bytes += rows * sizeof(uint32_t);
    }
    for (size_t i = begin; i < end; ++i)
        if (staged[i - begin])
            directory[i] = staged[i - begin];
    free(staged);
    p.pages = directory;
    p.index_bytes += bytes;
    ++w->version;
    return ECS_OK;
}

bool ecs_alive(const EcsWorld *w, EcsEntity e) {
    if (!w || !allowed_world(w)|| !e.generation || e.index >= w->config.max_entities)
        return false;
    const auto &l = w->locations[e.index];
    return l.generation == e.generation && l.table != none;
}
bool ecs_has(const EcsWorld *w, EcsEntity e, EcsComponent component) {
    if (!w || !allowed(w,component,EcsAccessMode::Read)|| !e.generation || e.index >= w->config.max_entities || component >= w->component_count)
        return false;
    const auto &c = w->components[component];
    if (c.desc.storage == ECS_SPARSE) {
        // Membership owns a live generational handle in the dense pool.
        // Do not fetch the separate location array on a sparse-only check.
        const uint32_t index = sparse_index(c.sparse, e.index);
        return index && c.sparse.dense.entities[index - 1].generation == e.generation;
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
static const void *get_data(const EcsWorld *w, EcsEntity e, EcsComponent component) {
    if (!w || !e.generation || e.index >= w->config.max_entities || component >= w->component_count)
        return nullptr;
    const auto &c = w->components[component];
    if (!c.stride)
        return nullptr;
    if (c.desc.storage == ECS_SPARSE) {
        uint32_t index = sparse_index(c.sparse, e.index);
        if (!index || c.sparse.dense.entities[index - 1].generation != e.generation)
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
    if (expands(w, types)) {
        if (!collect_requirements(w,types,nullptr,&n,values))
            return ECS_MEMORY;
        if(check)for(uint32_t i=0;i<n;++i)if(!check(w->require_queue[i].type,w->require_queue[i].value,context))return ECS_INVALID;
        types = required_table(w);
        for (uint32_t i = 0; i < n && status == ECS_OK; ++i) {
            const auto id = w->require_queue[i].type;
            const auto &c = w->components[id];
            if (c.desc.storage == ECS_SPARSE)
                status = prepare_sparse(w, id, c.sparse.dense.count + count, {}, count, changed);
        }
    }else if(check)for(uint32_t i=0;i<types.count;++i)if(!check(types.ids[i],values?values[i]:nullptr,context))return ECS_INVALID;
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

static void erase_table_row(EcsWorld *w, Table &table, uint32_t row) {
    uint32_t last = --table.dense.count;
    if (row == last)
        return;
    EcsEntity moved = table.dense.entities[last];
    table.dense.entities[row] = moved;
    w->locations[moved.index].row = row;
    for (uint32_t i = 0; i < table.count; ++i)
        copy_row(table.columns[i], row, table.columns[i], last, w->components[table.ids[i]].stride);
}
static void erase_sparse(EcsWorld *w, EcsComponent type, uint32_t id) {
    auto &component = w->components[type];
    auto &p = component.sparse;
    uint32_t row = sparse_index(p, id) - 1;
    uint32_t last = --p.dense.count;
    index_ref(p, id) = 0;
    if (!p.dense.count) {
        auto moved_type = w->active_sparse[--w->active_count];
        w->active_sparse[p.active_slot] = moved_type;
        w->components[moved_type].sparse.active_slot = p.active_slot;
    }
    if (row == last)
        return;
    EcsEntity moved = p.dense.entities[last];
    p.dense.entities[row] = moved;
    index_ref(p, moved.index) = row + 1;
    copy_row(p.values, row, p.values, last, component.stride);
}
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

// The destination is preflighted and differs from the source. Stream the two
// sorted signatures once for both ordinary edits and required bundles.
static void move_table_row(EcsWorld *w, EcsEntity e, uint32_t dest_index, const void *initial,
                           bool requirements) {
    auto &l = w->locations[e.index];
    auto &source = w->tables[l.table];
    auto &dest = w->tables[dest_index];
    const uint32_t row = dest.dense.count++;
    dest.dense.entities[row] = e;
    for (uint32_t i = 0, j = 0; i < dest.count; ++i) {
        const auto id = dest.ids[i];
        auto &c = w->components[id];
        while (j < source.count && source.ids[j] < id)
            ++j;
        if (j < source.count && source.ids[j] == id)
            copy_row(dest.columns[i], row, source.columns[j++], l.row, c.stride);
        else {
            initialize_row(dest.columns[i], c, row, requirements ? required_value(w, id) : initial);
            c.used = true;
        }
    }
    erase_table_row(w, source, l.row);
    l.table = dest_index;
    l.row = row;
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

// Insert the complete closure in one table migration, after reserving every
// missing sparse pool/page. Existing component bytes are never overwritten.
static EcsStatus add_required(EcsWorld *w, EcsEntity e, EcsComponent type, const void *initial) {
    uint32_t n{};
    if (!collect_requirements(w, {&type, 1}, initial, &n))
        return ECS_MEMORY;
    auto &l = w->locations[e.index];
    auto &source = w->tables[l.table];
    EcsTypes types = required_table(w, &source);
    bool changed{};
    EcsStatus status = ECS_OK;
    for (uint32_t i = 0; i < n && status == ECS_OK; ++i) {
        auto id = w->require_queue[i].type;
        auto &c = w->components[id];
        if (c.desc.storage == ECS_SPARSE && !ecs_has(w, e, id))
            status = prepare_sparse(w, id, c.sparse.dense.count + 1, e, 0, changed);
    }
    uint32_t dest_index = l.table;
    if (status == ECS_OK && types.count != source.count)
        status = ensure_table(w, types, 1, 0, &dest_index, &changed);
    if (status != ECS_OK) {
        if (changed)
            ++w->version;
        return status;
    }
    if (dest_index != l.table)
        move_table_row(w, e, dest_index, nullptr, true);
    for (uint32_t i = 0; i < n; ++i) {
        const auto edge = w->require_queue[i];
        if (w->components[edge.type].desc.storage == ECS_SPARSE && !ecs_has(w, e, edge.type))
            insert_prepared_sparse(w, edge.type, e, edge.value);
    }
    ++w->version;
    return ECS_OK;
}
EcsStatus ecs_add(EcsWorld *w, EcsEntity e, EcsComponent component, const void *initial) {
    if (!ecs_alive(w, e) || component >= w->component_count)
        return ECS_INVALID;
    if (ecs_has(w, e, component))
        return ECS_EXISTS;
    if (!mutable_world(w))
        return ECS_LIMIT;
    auto &c = w->components[component];
    if (c.requirement_count)
        return add_required(w, e, component, initial);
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
static bool sparse_matches(const EcsWorld *w, const EcsQuery &q, EcsEntity e) {
    // Archetype terms were checked once per table. In particular a broad
    // archetype query with one excluded sparse term must not walk its entire
    // required signature again for every candidate entity.
    if (q.sparse_required_multiple)
        for (uint32_t i = 0; i < q.required.count; ++i) {
            auto id = q.required.ids[i];
            if (id != q.sparse_driver && w->components[id].desc.storage == ECS_SPARSE &&
                !sparse_index(w->components[id].sparse, e.index))
                return false;
        }
    if (q.sparse_excluded)
        for (uint32_t i = 0; i < q.excluded.count; ++i) {
            auto id = q.excluded.ids[i];
            if (w->components[id].desc.storage == ECS_SPARSE &&
                sparse_index(w->components[id].sparse, e.index))
                return false;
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
    EcsQuery q{w, w->version, required, excluded, 0, 0, none, 0, none, false, false, false};
    uint32_t shortest = UINT32_MAX;
    uint32_t sparse_required = 0;
    for (uint32_t i = 0; i < required.count; ++i) {
        auto id = required.ids[i];
        if (w->components[id].desc.storage != ECS_SPARSE)
            continue;
        ++sparse_required;
        uint32_t count = w->components[id].sparse.dense.count;
        if (q.sparse_driver == none || count < shortest) {
            q.sparse_driver = id;
            shortest = count;
        }
    }
    for (uint32_t i = 0; i < excluded.count; ++i)
        q.sparse_excluded |= w->components[excluded.ids[i]].desc.storage == ECS_SPARSE;
    q.sparse_required_multiple = sparse_required > 1;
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
            if (q.cached_table != l.table) {
                q.cached_table = l.table;
                q.cached_match = table_matches(w, q, w->tables[l.table]);
            }
            if (q.cached_match &&
                ((!q.sparse_required_multiple && !q.sparse_excluded) || sparse_matches(w, q, e))) {
                batch(q, out, l.table, l.row, 1);
                return ECS_OK;
            }
        }
        *out = {};
        return ECS_END;
    }
    const bool filtered = q.sparse_excluded;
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
static void add_bytes(size_t &total, size_t count, size_t size) {
    size_t bytes{};
    if (!multiply(count, size, &bytes) || bytes > SIZE_MAX - total)
        total = SIZE_MAX;
    else
        total += bytes;
}
EcsConfig ecs_config(const EcsWorld *w) { return w ? w->config : EcsConfig{}; }
EcsStats ecs_stats(const EcsWorld *w) {
    if (!w)
        return {};
    EcsStats stats{w->live, w->component_count, w->table_count, sizeof(EcsWorld)};
    add_bytes(stats.allocated_bytes, w->config.max_entities, sizeof(Location));
    add_bytes(stats.allocated_bytes, w->config.max_archetypes, sizeof(Table));
    add_bytes(stats.allocated_bytes, w->hash_capacity, sizeof(uint32_t));
    add_bytes(stats.allocated_bytes, w->component_capacity, sizeof(Component) + 2 * sizeof(EcsComponent));
    add_bytes(stats.allocated_bytes, w->require_capacity, sizeof(Requirement) + sizeof(uint32_t));
    for (uint32_t i = 0; i < w->table_count; ++i) {
        const auto &t = w->tables[i];
        add_bytes(stats.allocated_bytes, t.count, sizeof(EcsComponent) + (t.columns ? sizeof(void *) : 0));
        add_bytes(stats.allocated_bytes, t.dense.capacity, sizeof(EcsEntity));
        for (uint32_t j = 0; j < t.count; ++j)
            add_bytes(stats.allocated_bytes, t.dense.capacity, w->components[t.ids[j]].stride);
    }
    for (uint32_t i = 0; i < w->component_count; ++i) {
        const auto &c = w->components[i];
        add_bytes(stats.allocated_bytes, c.requirement_count, sizeof(Requirement));
        for (uint32_t j = 0; j < c.requirement_count; ++j)
            if (c.requirements[j].value)
                add_bytes(stats.allocated_bytes, w->components[c.requirements[j].type].desc.size, 1);
        if (c.desc.storage != ECS_SPARSE)
            continue;
        if (c.sparse.pages)
            add_bytes(stats.allocated_bytes, page_count(w), sizeof(uint32_t *));
        add_bytes(stats.allocated_bytes, c.sparse.index_bytes, 1);
        add_bytes(stats.allocated_bytes, c.sparse.dense.capacity, sizeof(EcsEntity));
        add_bytes(stats.allocated_bytes, c.sparse.dense.capacity, c.stride);
    }
    return stats;
}
} // namespace veingine::ecs
