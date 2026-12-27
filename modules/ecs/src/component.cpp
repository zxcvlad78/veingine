#include "detail.hpp"

namespace veingine::ecs {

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
        for(uint32_t j=0;j<c.requirement_count;++j)memory::free_aligned(const_cast<void *>(c.requirements[j].value));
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
            copy=memory::allocate_aligned(desc.size,desc.alignment);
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
bool expands(const EcsWorld *w, EcsTypes types) {
    for (uint32_t i = 0; i < types.count; ++i) {
        const auto &c = w->components[types.ids[i]];
        if (c.requirement_count || c.desc.storage == ECS_SPARSE)
            return true;
    }
    return false;
}
bool collect_requirements(EcsWorld *w, EcsTypes roots, const void *single_initial, uint32_t *count,const void *const *values) {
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
        copy=memory::allocate_aligned(desc.size,desc.alignment);
        if(!copy)return ECS_MEMORY;
        memcpy(copy,value,desc.size);
    }
    const size_t n = size_t(source.requirement_count) + 1;
    auto *edges = static_cast<Requirement *>(array_allocate(n, sizeof(Requirement), false));
    if (!edges) {
        memory::free_aligned(copy);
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
EcsTypes required_table(EcsWorld *w, const Table *existing) {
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
const void *required_value(const EcsWorld *w, EcsComponent id) {
    const auto mark = w->require_marks[id];
    return mark ? w->require_queue[mark - 1].value : nullptr;
}

} // namespace veingine::ecs
