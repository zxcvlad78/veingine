#include "simulation/actors/navigation.hpp"
#include "simulation/world/map_detail.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
constexpr uint32_t none = UINT32_MAX;
constexpr uint64_t infinity = UINT64_MAX;
constexpr size_t stride = sizeof(uint64_t) + 3 * sizeof(uint32_t) + sizeof(uint8_t);
} // namespace
struct FlowField {
    uint64_t *distance;
    uint32_t *next, *heap, *position;
    uint8_t *passable;
    uint64_t map_id, revision;
    uint32_t capacity, count, target, heap_count;
    bool tree_ready;
    uint16_t uniform_cost;
};
FlowField *flow_create(uint32_t capacity, size_t max_bytes) {
    if (!capacity || capacity == none || max_bytes < sizeof(FlowField) ||
        size_t(capacity) > (max_bytes - sizeof(FlowField)) / stride)
        return nullptr;
    auto *field = static_cast<FlowField *>(malloc(sizeof(FlowField) + size_t(capacity) * stride));
    if (!field)
        return nullptr;
    *field = {};
    field->capacity = capacity;
    field->distance = reinterpret_cast<uint64_t *>(field + 1);
    field->next = reinterpret_cast<uint32_t *>(field->distance + capacity);
    field->heap = field->next + capacity;
    field->position = field->heap + capacity;
    field->passable = reinterpret_cast<uint8_t *>(field->position + capacity);
    return field;
}
void flow_destroy(FlowField *field) { free(field); }
size_t flow_allocated_bytes(const FlowField *field) {
    return field ? sizeof(FlowField) + size_t(field->capacity) * stride : 0;
}
bool flow_clearance_key(const TerrainMap *map,float radius,uint64_t *out){
    if(!map||!out||!isfinite(radius)||radius<0)return false;
    int exponent{};
    if(frexpf(map->cell_size,&exponent)==.5f||radius==0){
        const double extent=fmax(0.,ceil(double(radius)/map->cell_size-.5));
        if(extent>=map->columns||extent>=map->rows||extent*2+1>map->columns||extent*2+1>map->rows)return false;
        *out=uint64_t(extent);return true;
    }
    uint32_t bits{};static_assert(sizeof(bits)==sizeof(radius));memcpy(&bits,&radius,sizeof(bits));
    *out=(UINT64_C(1)<<32)|bits;return true;
}
namespace {
// Non-power-of-two grids can round binary32 actual cell centres off their
// mathematical centres. Use the same axis raster as movement at those actual
// positions. Existing scratch arrays provide O(cells) prefix windows, no heap.
bool exact_clearance(FlowField &field,const TerrainMap &map,float radius){
    auto spans=[&](uint32_t count){for(uint32_t i=0;i<count;++i){
        const float center=float((double(i)+.5-double(count)*.5)*map.cell_size);
        uint32_t first{},end{};
        field.distance[i]=detail::axis_cells(count,map.cell_size,double(center)-radius,double(center)+radius,&first,&end)?
            (uint64_t(first)<<32)|end:UINT64_MAX;
    }};
    spans(map.columns);
    for(uint32_t z=0;z<map.rows;++z){
        const auto base=z*map.columns;uint32_t sum=0;
        for(uint32_t x=0;x<map.columns;++x){sum+=!detail::effective_cost(map,base+x);field.heap[x]=sum;}
        for(uint32_t x=0;x<map.columns;++x){const auto span=field.distance[x];
            if(span==UINT64_MAX){field.position[base+x]=1;continue;}
            const uint32_t first=uint32_t(span>>32),end=uint32_t(span);
            field.position[base+x]=field.heap[end-1]-(first?field.heap[first-1]:0);
        }
    }
    spans(map.rows);
    for(uint32_t x=0;x<map.columns;++x){uint32_t sum=0;
        for(uint32_t z=0;z<map.rows;++z){sum+=field.position[x+z*map.columns];field.heap[z]=sum;}
        for(uint32_t z=0;z<map.rows;++z){const auto span=field.distance[z];const uint32_t cell=x+z*map.columns;
            if(span==UINT64_MAX){field.passable[cell]=false;continue;}
            const uint32_t first=uint32_t(span>>32),end=uint32_t(span);
            field.passable[cell]=field.heap[end-1]==(first?field.heap[first-1]:0);
        }
    }
    return true;
}
bool clearance(FlowField &field, const TerrainMap &map, float radius) {
    uint64_t key{};
    if(!flow_clearance_key(&map,radius,&key))return false;
    if(key>>32)return exact_clearance(field,map,radius);
    // Power-of-two cell sizes have exactly representable binary32 centres.
    // A neighbor cell intersects a square centered on this cell when its
    // near edge lies strictly inside the radius. Exact boundary contact is OK.
    const uint32_t k = uint32_t(key);
    if (!k) {
        for (uint32_t i = 0; i < map.count; ++i)
            field.passable[i] = detail::effective_cost(map, i) != 0;
        return true;
    }
    // Horizontal blocked-count windows, then vertical windows thereof:
    // O(cells), independent of radius. Heap position scratch is not live yet.
    for (uint32_t z = 0; z < map.rows; ++z) {
        const uint32_t base = z * map.columns;
        uint32_t sum = 0;
        for (uint32_t x = 0; x <= k; ++x)
            sum += !detail::effective_cost(map, base + x);
        for (uint32_t x = 0; x < map.columns; ++x) {
            field.position[base + x] = sum;
            if (x >= k)
                sum -= !detail::effective_cost(map, base + x - k);
            if (x + k + 1 < map.columns)
                sum += !detail::effective_cost(map, base + x + k + 1);
        }
    }
    for (uint32_t x = 0; x < map.columns; ++x) {
        uint64_t sum = 0;
        for (uint32_t z = 0; z <= k; ++z)
            sum += field.position[x + z * map.columns];
        for (uint32_t z = 0; z < map.rows; ++z) {
            const uint32_t cell = x + z * map.columns;
            field.passable[cell] = !sum && x >= k && x + k < map.columns && z >= k && z + k < map.rows;
            if (z >= k)
                sum -= field.position[x + (z - k) * map.columns];
            if (z + k + 1 < map.rows)
                sum += field.position[x + (z + k + 1) * map.columns];
        }
    }
    return true;
}
template <typename F> void neighbors(const TerrainMap &map, uint32_t cell, F visit) {
    const uint32_t x = cell % map.columns;
    // Fixed order and no diagonals through corners.
    if (cell >= map.columns)
        visit(cell - map.columns);
    if (x + 1 < map.columns)
        visit(cell + 1);
    if (cell < map.count - map.columns)
        visit(cell + map.columns);
    if (x)
        visit(cell - 1);
}
bool less(const FlowField &f, uint32_t a, uint32_t b) {
    return f.distance[a] != f.distance[b] ? f.distance[a] < f.distance[b] : a < b;
}
void swap_heap(FlowField &f, uint32_t a, uint32_t b) {
    const uint32_t v = f.heap[a];
    f.heap[a] = f.heap[b];
    f.heap[b] = v;
    f.position[f.heap[a]] = a;
    f.position[f.heap[b]] = b;
}
void decrease(FlowField &f, uint32_t cell) {
    uint32_t at = f.position[cell];
    if (at == none) {
        at = f.heap_count++;
        f.heap[at] = cell;
        f.position[cell] = at;
    }
    while (at) {
        const uint32_t parent = (at - 1) / 2;
        if (!less(f, f.heap[at], f.heap[parent]))
            break;
        swap_heap(f, at, parent);
        at = parent;
    }
}
uint32_t pop(FlowField &f) {
    const uint32_t cell = f.heap[0];
    f.position[cell] = none;
    if (--f.heap_count) {
        f.heap[0] = f.heap[f.heap_count];
        f.position[f.heap[0]] = 0;
        uint32_t at = 0;
        while (at < f.heap_count / 2) {
            uint32_t child = at * 2 + 1;
            if (child + 1 < f.heap_count && less(f, f.heap[child + 1], f.heap[child]))
                ++child;
            if (!less(f, f.heap[child], f.heap[at]))
                break;
            swap_heap(f, at, child);
            at = child;
        }
    }
    return cell;
}
void breadth_first(FlowField &f, const TerrainMap &map, uint32_t target) {
    uint32_t head = 0, tail = 0;
    f.heap[tail++] = target;
    while (head < tail) {
        const uint32_t current = f.heap[head++];
        const uint64_t candidate = f.distance[current] + 1;
        neighbors(map, current, [&](uint32_t cell) {
            if (!f.passable[cell] || f.distance[cell] != infinity)
                return;
            f.distance[cell] = candidate;
            f.next[cell] = current;
            f.heap[tail++] = cell;
        });
    }
}
void dijkstra(FlowField &f, const TerrainMap &map, uint32_t target) {
    memset(f.position, 0xff, size_t(map.count) * sizeof(uint32_t));
    f.heap_count = 0;
    decrease(f, target);
    while (f.heap_count) {
        const uint32_t current = pop(f);
        // Reverse traversal: a forward step from predecessor enters current.
        // count <= UINT32_MAX-1 and uint16 cost => total path costs < 2^48.
        const uint64_t candidate = f.distance[current] + detail::effective_cost(map, current);
        neighbors(map, current, [&](uint32_t cell) {
            if (!f.passable[cell])
                return;
            if (candidate < f.distance[cell]) {
                f.distance[cell] = candidate;
                f.next[cell] = current;
                decrease(f, cell);
            } else if (candidate == f.distance[cell] && current < f.next[cell])
                f.next[cell] = current;
        });
    }
}
} // namespace
bool flow_build(FlowField *field, const TerrainMap *map, uint32_t target, float radius) {
    if (!field)
        return false;
    field->map_id = 0;
    field->tree_ready=false;
    if (!map || map->count > field->capacity || target >= map->count || !clearance(*field, *map, radius) ||
        !field->passable[target])
        return false;
    memset(field->distance, 0xff, size_t(map->count) * sizeof(uint64_t));
    memset(field->next, 0xff, size_t(map->count) * sizeof(uint32_t));
    field->uniform_cost=detail::effective_cost(*map,0);
    for(uint32_t i=1;field->uniform_cost&&i<map->count;++i)
        if(detail::effective_cost(*map,i)!=field->uniform_cost)field->uniform_cost=0;
    field->distance[target] = 0;
    field->next[target] = target;
    if (map->weighted_count)
        dijkstra(*field, *map, target);
    else
        breadth_first(*field, *map, target);
    field->count = map->count;
    field->target = target;
    field->revision = map->revision;
    field->map_id = map->identity;
    return true;
}
FlowStatus flow_next(const FlowField *field, const TerrainMap *map, uint32_t from, uint32_t *next,
                     uint64_t *distance) {
    if (!field || !map || !next || !field->map_id || from >= map->count)
        return FlowStatus::invalid;
    if (field->map_id != map->identity || field->revision != map->revision || field->count != map->count)
        return FlowStatus::stale;
    if (field->distance[from] == infinity)
        return FlowStatus::unreachable;
    *next = field->next[from];
    if (distance)
        *distance = field->distance[from];
    return from == field->target ? FlowStatus::reached : FlowStatus::step;
}
namespace {
bool subtree(const FlowField &f,uint32_t ancestor,uint32_t cell){
    // heap and position are now DFS entry and exclusive exit indices.
    return f.heap[ancestor]<=f.heap[cell]&&f.heap[cell]<f.position[ancestor];
}
}
bool flow_prepare_tree(FlowField *f,const TerrainMap *map){
    uint32_t ignored{};
    if(!f||flow_next(f,map,f->target,&ignored)!=FlowStatus::reached)return false;
    if(f->tree_ready)return true;
    // Iterative DFS needs neither stack nor child array: each cardinal child
    // is a neighbor whose existing parent is this node. On returning from a
    // child, resume at the next child in stable cardinal order.
    uint32_t current=f->target,previous=none,visited=0;
    for(;;){
        const bool entering=previous==none||previous==f->next[current];
        if(entering){
            if(visited==f->count)return false;
            f->heap[current]=visited++;
        }
        uint32_t child=none;bool past=entering;
        neighbors(*map,current,[&](uint32_t cell){
            if(child==none&&past&&f->next[cell]==current)child=cell;
            if(cell==previous)past=true;
        });
        if(child!=none){previous=current;current=child;continue;}
        f->position[current]=visited;
        if(current==f->target)break;
        previous=current;current=f->next[current];
    }
    f->tree_ready=true;
    return true;
}
FlowStatus flow_step_to(const FlowField *f,const TerrainMap *map,uint32_t from,uint32_t destination,
                        uint32_t *next,uint64_t *progress){
    if(!f||!next)return FlowStatus::invalid;
    // Ordinary exact-point orders need no tree preparation, and retain the
    // previous optimal scalar cost.
    if(destination==f->target)return flow_next(f,map,from,next,progress);
    uint32_t parent{};
    const auto status=flow_next(f,map,from,&parent);
    if(status!=FlowStatus::step&&status!=FlowStatus::reached)return status;
    if(destination>=f->count||!f->tree_ready)return FlowStatus::invalid;
    if(f->distance[destination]==infinity)return FlowStatus::unreachable;
    if(from==destination){*next=from;if(progress)*progress=0;return FlowStatus::reached;}
    if(subtree(*f,from,destination)){
        uint32_t child=none;
        neighbors(*map,from,[&](uint32_t cell){
            if(f->next[cell]==from&&subtree(*f,cell,destination))child=cell;
        });
        if(child==none)return FlowStatus::invalid;
        *next=child;
        if(progress)*progress=f->distance[destination]-f->distance[from];
    }else{
        *next=parent;
        // Pre-branch phase ranks above every outward-descending tree edge.
        // Root distances are < 2^48 for the uint16 cost/uint32 cell domain.
        // This bit is a routing phase, not a content or gameplay constant.
        if(progress)*progress=(UINT64_C(1)<<63)|f->distance[from];
    }
    return FlowStatus::step;
}
bool flow_path_cost(const FlowField *f,const TerrainMap *map,uint32_t from,uint32_t destination,uint64_t *cost){
    if(!f||!cost)return false;
    uint32_t next{};uint64_t from_cost{};
    const auto status=flow_next(f,map,from,&next,&from_cost);
    if(status!=FlowStatus::step&&status!=FlowStatus::reached)return false;
    if(destination==f->target){*cost=from_cost;return true;}
    if(destination>=f->count||!f->tree_ready||f->distance[destination]==infinity)return false;
    // Climb from the nearer-to-root endpoint, usually the access slot.
    // DFS intervals test ancestry in O(1), so a near-anchor slot does not
    // require scanning the entire long route from the actor.
    uint32_t ancestor=from,other=destination;
    if(f->distance[destination]<f->distance[from]){ancestor=destination;other=from;}
    while(!subtree(*f,ancestor,other))ancestor=f->next[ancestor];
    const uint64_t inbound=from_cost-f->distance[ancestor];
    uint64_t outbound=f->distance[destination]-f->distance[ancestor];
    if(destination!=ancestor){
        // Stored reverse traversal counts parents; forward outward traversal
        // enters children. Exchange the end cell cost exactly.
        outbound=outbound-detail::effective_cost(*map,ancestor)+detail::effective_cost(*map,destination);
    }
    *cost=inbound+outbound;return true;
}
uint16_t flow_uniform_cost(const FlowField *f,const TerrainMap *map){
    if(!f||!map||f->map_id!=map->identity||f->revision!=map->revision||f->count!=map->count)return 0;
    return f->uniform_cost;
}
} // namespace veingine::examples::veinbash
