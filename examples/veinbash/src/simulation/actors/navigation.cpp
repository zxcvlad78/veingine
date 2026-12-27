#include "simulation/actors/navigation.hpp"
#include "simulation/world/map_detail.hpp"
#include <math.h>
#include <float.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
constexpr uint32_t none = UINT32_MAX;
constexpr uint64_t infinity = UINT64_MAX;
// Parent topology is cardinal. Before discovery its byte represents the
// clearance result; no separate passability or absolute parent array.
// For any fixed cell, cardinal neighbors in increasing absolute index
// order are north, west, east, south (width-one omits east/west).
enum ParentCell : uint8_t { PARENT_NORTH, PARENT_WEST, PARENT_EAST, PARENT_SOUTH, PARENT_ROOT, PARENT_OPEN, PARENT_BLOCKED };
constexpr size_t stride = sizeof(uint64_t) + 2 * sizeof(uint32_t) + sizeof(ParentCell);
} // namespace
struct FlowField {
    uint64_t *distance;
    uint32_t *heap, *position;
    ParentCell *parent;
    uint64_t map_id, revision;
    uint32_t capacity, count, target, heap_count, dilation;
    bool tree_ready;
    uint16_t uniform_cost;
    TerrainCellRect unreachable_bounds;
    bool uniform_bounds_ready;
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
    field->heap = reinterpret_cast<uint32_t *>(field->distance + capacity);
    field->position = field->heap + capacity;
    field->parent = reinterpret_cast<ParentCell *>(field->position + capacity);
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
// Builders call this only on an actual cardinal neighbor supplied by
// neighbors(). Vertical first makes width-one grids unambiguous.
ParentCell parent_direction(uint32_t from,uint32_t to,uint32_t columns){
    return to>from?(to-from==columns?PARENT_SOUTH:PARENT_EAST):
                   (from-to==columns?PARENT_NORTH:PARENT_WEST);
}
uint32_t parent_cell(const FlowField &f,const TerrainMap &map,uint32_t cell){
    switch(f.parent[cell]){
    case PARENT_NORTH:return cell>=map.columns?cell-map.columns:none;
    case PARENT_EAST:return cell%map.columns+1<map.columns?cell+1:none;
    case PARENT_SOUTH:return cell<map.count-map.columns?cell+map.columns:none;
    case PARENT_WEST:return cell%map.columns?cell-1:none;
    case PARENT_ROOT:return cell;
    case PARENT_OPEN:case PARENT_BLOCKED:return none;
    }
    return none;
}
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
            if(span==UINT64_MAX){field.parent[cell]=PARENT_BLOCKED;continue;}
            const uint32_t first=uint32_t(span>>32),end=uint32_t(span);
            field.parent[cell]=field.heap[end-1]==(first?field.heap[first-1]:0)?PARENT_OPEN:PARENT_BLOCKED;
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
            field.parent[i] = detail::effective_cost(map, i) ? PARENT_OPEN : PARENT_BLOCKED;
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
    // Keep one vertical accumulator per column in the unused heap scratch.
    // Row-major reads avoid striding across the entire map for every column.
    // Each sum counts distinct cells in the clipped square, at most map.count.
    memset(field.heap,0,size_t(map.columns)*sizeof(uint32_t));
    for(uint32_t z=0;z<=k;++z){
        const auto *row=field.position+z*map.columns;
        for(uint32_t x=0;x<map.columns;++x)field.heap[x]+=row[x];
    }
    for(uint32_t z=0;z<map.rows;++z){
        auto *parent=field.parent+z*map.columns;
        if(z<k||z>=map.rows-k)memset(parent,PARENT_BLOCKED,map.columns*sizeof(ParentCell));
        else{
            memset(parent,PARENT_BLOCKED,k*sizeof(ParentCell));
            for(uint32_t x=k;x<map.columns-k;++x)parent[x]=field.heap[x]?PARENT_BLOCKED:PARENT_OPEN;
            memset(parent+map.columns-k,PARENT_BLOCKED,k*sizeof(ParentCell));
        }
        if(z>=k){
            const auto *row=field.position+(z-k)*map.columns;
            for(uint32_t x=0;x<map.columns;++x)field.heap[x]-=row[x];
        }
        if(z+k+1<map.rows){
            const auto *row=field.position+(z+k+1)*map.columns;
            for(uint32_t x=0;x<map.columns;++x)field.heap[x]+=row[x];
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
            if (f.parent[cell]==PARENT_BLOCKED || f.distance[cell] != infinity)
                return;
            f.distance[cell] = candidate;
            f.parent[cell] = parent_direction(cell,current,map.columns);
            f.heap[tail++] = cell;
        });
    }
}
template<typename Decrease> void relax_weighted(FlowField &f,const TerrainMap &map,uint32_t current,Decrease update){
    // Reverse traversal: a forward step from predecessor enters current.
    // count <= UINT32_MAX-1 and uint16 cost => total path costs < 2^48.
    const uint64_t candidate=f.distance[current]+detail::effective_cost(map,current);
    neighbors(map,current,[&](uint32_t cell){
        if(f.parent[cell]==PARENT_BLOCKED)return;
        if(candidate<f.distance[cell]){
            const uint64_t previous=f.distance[cell];
            f.distance[cell]=candidate;
            f.parent[cell]=parent_direction(cell,current,map.columns);
            update(cell,previous);
        }else if(candidate==f.distance[cell]){
            // Every tied candidate is an actual cardinal neighbor with
            // a finite lower positive distance. Compare canonical directions
            // instead of decoding and bounds-checking a known parent.
            const auto direction=parent_direction(cell,current,map.columns);
            if(direction<f.parent[cell])f.parent[cell]=direction;
        }
    });
}
void dijkstra(FlowField &f, const TerrainMap &map, uint32_t target) {
    memset(f.position, 0xff, size_t(map.count) * sizeof(uint32_t));
    f.heap_count = 0;
    decrease(f, target);
    while(f.heap_count){
        const uint32_t current=pop(f);
        relax_weighted(f,map,current,[&](uint32_t cell,uint64_t){decrease(f,cell);});
    }
}
constexpr uint32_t bucket_capacity=sizeof(uint32_t)*CHAR_BIT;
uint32_t small_weight_buckets(const TerrainMap &map){
    // Dial's monotone queue scans at most C*(N-1) distance values, where
    // C is the largest effective edge cost. Use it only when this bound
    // is no worse asymptotically than the current binary heap's N log N.
    uint32_t limit=0;
    for(uint32_t n=map.count;n>1;n>>=1)++limit;
    if(!limit)return 0;
    uint32_t maximum=0;
    for(uint32_t i=0;i<map.count;++i){
        const auto cost=detail::effective_cost(map,i);
        if(cost>limit)return 0;
        if(cost>maximum)maximum=cost;
    }
    // More buckets than the maximum edge cost; power of two for exact,
    // cheap modulo. floor(log2(UINT32_MAX-1)) <= 31, so <=32 buckets.
    uint32_t buckets=1;
    while(buckets<=maximum)buckets<<=1;
    return maximum?buckets:0;
}
bool dial(FlowField &f,const TerrainMap &map,uint32_t target,uint32_t buckets){
    if(!buckets||buckets>bucket_capacity||(buckets&(buckets-1)))return false;
    const uint32_t mask=buckets-1;
    uint32_t heads[bucket_capacity];
    for(uint32_t i=0;i<buckets;++i)heads[i]=none;
    uint32_t queued=0;
    // The existing heap and position arrays become next/previous intrusive
    // links during construction. No duplicate nodes or extra per-cell
    // storage. A decrease has O(1) removal and insertion.
    auto link=[&](uint32_t cell,uint64_t distance){
        auto &head=heads[distance&mask];
        f.heap[cell]=head;f.position[cell]=none;
        if(head!=none)f.position[head]=cell;
        head=cell;++queued;
    };
    auto unlink=[&](uint32_t cell,uint64_t distance){
        const auto next=f.heap[cell],previous=f.position[cell];
        if(previous==none)heads[distance&mask]=next;
        else f.heap[previous]=next;
        if(next!=none)f.position[next]=previous;
        --queued;
    };
    link(target,0);
    uint64_t current_distance=0;
    while(queued){
        while(heads[current_distance&mask]==none)++current_distance;
        const uint32_t current=heads[current_distance&mask];
        // Positive edges and buckets > C prove every pending distance is
        // in [current_distance,current_distance+C]. The matching bucket
        // therefore has exactly the current key, never a later wrap.
        if(f.distance[current]!=current_distance)return false;
        unlink(current,current_distance);
        relax_weighted(f,map,current,[&](uint32_t cell,uint64_t previous){
            // A finite key which decreases was still queued: a settled
            // key cannot be improved by a positive outgoing edge.
            if(previous!=infinity)unlink(cell,previous);
            link(cell,f.distance[cell]);
        });
    }
    // Pop order within an equal-distance bucket need not match heap order.
    // Every optimal parent has strictly smaller distance and all equal
    // parent candidates are still resolved by their absolute cell index.
    return true;
}
} // namespace
bool flow_build(FlowField *field, const TerrainMap *map, uint32_t target, float radius) {
    if (!field)
        return false;
    field->map_id = 0;
    field->tree_ready=false;
    field->uniform_bounds_ready=false;
    if (!map || map->count > field->capacity || target >= map->count || !clearance(*field, *map, radius) ||
        field->parent[target]==PARENT_BLOCKED)
        return false;
    memset(field->distance, 0xff, size_t(map->count) * sizeof(uint64_t));
    field->uniform_cost=detail::effective_cost(*map,0);
    for(uint32_t i=1;field->uniform_cost&&i<map->count;++i)
        if(detail::effective_cost(*map,i)!=field->uniform_cost)field->uniform_cost=0;
    field->distance[target] = 0;
    field->parent[target] = PARENT_ROOT;
    if(map->weighted_count){
        const uint32_t buckets=small_weight_buckets(*map);
        if(buckets){if(!dial(*field,*map,target,buckets))return false;}
        else dijkstra(*field,*map,target);
    }else breadth_first(*field,*map,target);
    // The existing uniform-map optimization is global. One isolated
    // building can disable it for every distant actor. On an unweighted
    // zero-dilation graph, all cells outside the conservative rectangle
    // below are guaranteed reachable and have effective cost one.
    // Keep only four derived bounds, not a second per-cell index.
    uint64_t key{};
    const bool integral=flow_clearance_key(map,radius,&key)&&!(key>>32);
    field->dilation=integral?uint32_t(key):none;
    if(!field->uniform_cost&&!map->weighted_count&&integral&&key==0){
        TerrainCellRect bounds{map->columns,map->rows,0,0};
        for(uint32_t z=0;z<map->rows;++z)for(uint32_t x=0;x<map->columns;++x){
            if(field->distance[x+z*map->columns]!=infinity)continue;
            if(x<bounds.x0)bounds.x0=x;
            if(z<bounds.z0)bounds.z0=z;
            if(x+1>bounds.x1)bounds.x1=x+1;
            if(z+1>bounds.z1)bounds.z1=z+1;
        }
        field->unreachable_bounds=bounds;field->uniform_bounds_ready=true;
    }
    field->count = map->count;
    field->target = target;
    field->revision = map->revision;
    field->map_id = map->identity;
    return true;
}
namespace {
bool current_field(const FlowField *f,const TerrainMap *map){
    return f&&map&&f->map_id&&f->map_id==map->identity&&f->revision==map->revision&&f->count==map->count;
}
FlowStatus source_status(const FlowField *field,const TerrainMap *map,uint32_t from){
    if(!field||!map||!field->map_id||from>=map->count)return FlowStatus::invalid;
    if(!current_field(field,map))return FlowStatus::stale;
    if(field->distance[from]==infinity)return FlowStatus::unreachable;
    // The published field guarantees each finite distance has an assigned
    // cardinal parent or root. The actual absolute edge is decoded and
    // bounds-checked only by callers requesting that edge.
    if(field->parent[from]>PARENT_ROOT)return FlowStatus::invalid;
    return from==field->target?FlowStatus::reached:FlowStatus::step;
}
}
FlowStatus flow_next(const FlowField *field, const TerrainMap *map, uint32_t from, uint32_t *next,
                     uint64_t *distance) {
    if(!next)return FlowStatus::invalid;
    const auto status=source_status(field,map,from);
    if(status!=FlowStatus::step&&status!=FlowStatus::reached)return status;
    const uint32_t parent=parent_cell(*field,*map,from);
    if(parent==none)return FlowStatus::invalid;
    *next=parent;
    if(distance)*distance=field->distance[from];
    return status;
}
namespace {
uint16_t reachable_cost(const FlowField &f,const TerrainMap &map,uint32_t cell){
    return f.distance[cell]==infinity?0:detail::effective_cost(map,cell);
}
bool swept_bounds(const FlowField &f,const TerrainMap &map,uint32_t x,uint32_t z,
                  double half_w,double half_d,double left,double bottom,double right,double top){
    // On the exact binary grid, a reachable center already proved its
    // complete dilation square clear, including the map boundary. Actual
    // rounded endpoints and radius may differ from the nominal graph.
    const uint32_t k=f.dilation;
    if(k!=none&&k&&left<right&&bottom<top){
        const double size=map.cell_size;
        if(left>=double(x-k)*size-half_w&&right<=double(x+k+1)*size-half_w&&
           bottom>=double(z-k)*size-half_d&&top<=double(z+k+1)*size-half_d)return true;
    }
    return map_bounds_clear(&map,left,bottom,right,top);
}
}
bool flow_swept_cell_cost(const FlowField *f,const TerrainMap *map,uint32_t crossed,
                          double left,double bottom,double right,double top,uint16_t *cost){
    if(!cost||!current_field(f,map)||crossed>=map->count)return false;
    const auto weight=reachable_cost(*f,*map,crossed);
    if(!weight||!swept_bounds(*f,*map,crossed%map->columns,crossed/map->columns,
        double(map->columns)*map->cell_size*.5,double(map->rows)*map->cell_size*.5,left,bottom,right,top))return false;
    *cost=weight;return true;
}
bool flow_line_cost(const FlowField *f,const TerrainMap *map,float radius,float ax,float az,float bx,float bz,double *out){
    if(!out||!current_field(f,map)||!isfinite(radius)||radius<0)return false;
    const double dx=double(bx)-ax,dz=double(bz)-az,cell=map->cell_size;
    const double distance=sqrt(dx*dx+dz*dz)/cell;
    if(!isfinite(distance))return false;
    uint32_t first{},last{},parent{};
    if(!map_world_to_cell(map,ax,az,&first)||!map_world_to_cell(map,bx,bz,&last))return false;
    const auto a=flow_next(f,map,first,&parent),b=flow_next(f,map,last,&parent);
    if((a!=FlowStatus::step&&a!=FlowStatus::reached)||(b!=FlowStatus::step&&b!=FlowStatus::reached))return false;
    // Reuse the published, immutable field for the whole traversal. Each
    // crossed cell still needs its exact reachability and swept footprint;
    // the DDA already knows its integer coordinates and need not divide
    // the absolute index or repeat map identity/revision checks per portion.
    const uint32_t columns=map->columns,rows=map->rows;
    const double half_w=double(columns)*cell*.5,half_d=double(rows)*cell*.5;
    const double gx=double(ax)/cell+columns*.5,gz=double(az)/cell+rows*.5;
    const double vx=dx/cell,vz=dz/cell;
    const int64_t sx=vx>0?1:vx<0?-1:0,sz=vz>0?1:vz<0?-1:0;
    int64_t x=first%columns,z=first/columns;
    double tx=sx?(double(x+(sx>0))-gx)/vx:INFINITY;
    double tz=sz?(double(z+(sz>0))-gz)/vz:INFINITY;
    const double step_x=sx?fabs(1/vx):INFINITY,step_z=sz?fabs(1/vz):INFINITY;
    double t=0,cost=0;float px=ax,pz=az;
    const uint64_t limit=uint64_t(columns)+rows+1;
    for(uint64_t i=0;i<limit;++i){
        if(x<0||x>=columns||z<0||z>=rows)return false;
        // Finite binary32 endpoints, positive finite cell size, and
        // finite nonzero DDA divisors (or +infinity for a stationary axis)
        // prove no NaN in these comparisons. Preserve the same split order.
        const double crossing=tx<tz?tx:tz;
        const double end=crossing>=1?1:crossing>t?crossing:t;
        if(end>t||end==1){
            const uint32_t cx=uint32_t(x),cz=uint32_t(z),crossed=cx+cz*columns;
            const auto weight=reachable_cost(*f,*map,crossed);
            if(!weight)return false;
            const float qx=end==1?bx:float(double(ax)+dx*end),qz=end==1?bz:float(double(az)+dz*end);
            if(!swept_bounds(*f,*map,cx,cz,half_w,half_d,
                double(px<qx?px:qx)-radius,double(pz<qz?pz:qz)-radius,
                double(px>qx?px:qx)+radius,double(pz>qz?pz:qz)+radius))return false;
            cost+=(end-t)*distance*weight;
            px=qx;pz=qz;t=end;
        }
        if(end==1){*out=cost;return true;}
        const bool horizontal=tx<=tz,vertical=tz<=tx;
        if(horizontal){x+=sx;tx+=step_x;}
        if(vertical){z+=sz;tz+=step_z;}
    }
    return false;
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
        const auto parent=parent_cell(*f,*map,current);
        if(parent==none)return false;
        const bool entering=previous==none||previous==parent;
        if(entering){
            if(visited==f->count)return false;
            f->heap[current]=visited++;
        }
        uint32_t child=none;bool past=entering;
        neighbors(*map,current,[&](uint32_t cell){
            // Both indices come from neighbors(), so no absolute decode
            // is needed to compare this exact cardinal edge.
            if(child==none&&past&&f->parent[cell]==parent_direction(cell,current,map->columns))child=cell;
            if(cell==previous)past=true;
        });
        if(child!=none){previous=current;current=child;continue;}
        f->position[current]=visited;
        if(current==f->target)break;
        previous=current;current=parent;
    }
    f->tree_ready=true;
    return true;
}
namespace {
FlowStatus check_route(const FlowField *f,const TerrainMap *map,uint32_t from,uint32_t destination,
                       uint64_t *progress,bool *outward){
    const auto status=source_status(f,map,from);
    if(status!=FlowStatus::step&&status!=FlowStatus::reached)return status;
    if(destination==f->target){
        if(progress)*progress=f->distance[from];
        if(outward)*outward=false;
        return status;
    }
    if(destination>=f->count||!f->tree_ready)return FlowStatus::invalid;
    if(f->distance[destination]==infinity)return FlowStatus::unreachable;
    if(from==destination){if(progress)*progress=0;if(outward)*outward=false;return FlowStatus::reached;}
    // Only rank or an actual next edge needs the ancestry test. Both use
    // the same DFS intervals and the same monotone rank definition.
    if(progress||outward){
        const bool descending=subtree(*f,from,destination);
        if(outward)*outward=descending;
        // Pre-branch phase ranks above every outward-descending tree edge.
        // Root distances are < 2^48 for the uint16 cost/uint32 cell domain.
        if(progress)*progress=descending?f->distance[destination]-f->distance[from]:
                                        (UINT64_C(1)<<63)|f->distance[from];
    }
    return FlowStatus::step;
}
}
FlowStatus flow_check_to(const FlowField *f,const TerrainMap *map,uint32_t from,uint32_t destination,uint64_t *progress){
    return check_route(f,map,from,destination,progress,nullptr);
}
FlowStatus flow_step_to(const FlowField *f,const TerrainMap *map,uint32_t from,uint32_t destination,
                        uint32_t *next,uint64_t *progress){
    if(!f||!next)return FlowStatus::invalid;
    // Ordinary exact-point orders need no tree preparation, and retain the
    // previous optimal scalar cost.
    if(destination==f->target)return flow_next(f,map,from,next,progress);
    uint64_t rank{};bool outward=false;
    const auto status=check_route(f,map,from,destination,progress?&rank:nullptr,&outward);
    if(status!=FlowStatus::step&&status!=FlowStatus::reached)return status;
    uint32_t edge=from;
    if(status==FlowStatus::step){
        if(outward){
            edge=none;
            neighbors(*map,from,[&](uint32_t cell){
                if(f->parent[cell]==parent_direction(cell,from,map->columns)&&subtree(*f,cell,destination))edge=cell;
            });
        }else edge=parent_cell(*f,*map,from);
        if(edge==none)return FlowStatus::invalid;
    }
    *next=edge;
    if(progress)*progress=rank;
    return status;
}
bool flow_path_cost(const FlowField *f,const TerrainMap *map,uint32_t from,uint32_t destination,uint64_t *cost){
    if(!cost)return false;
    const auto status=flow_check_to(f,map,from,destination);
    if(status!=FlowStatus::step&&status!=FlowStatus::reached)return false;
    const uint64_t from_cost=f->distance[from];
    if(destination==f->target){*cost=from_cost;return true;}
    // Climb from the nearer-to-root endpoint, usually the access slot.
    // DFS intervals test ancestry in O(1), so a near-anchor slot does not
    // require scanning the entire long route from the actor.
    uint32_t ancestor=from,other=destination;
    if(f->distance[destination]<f->distance[from]){ancestor=destination;other=from;}
    while(!subtree(*f,ancestor,other)){
        const auto parent=parent_cell(*f,*map,ancestor);
        if(parent==none||parent==ancestor)return false;
        ancestor=parent;
    }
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
    if(!current_field(f,map))return 0;
    return f->uniform_cost;
}
namespace {
bool uniform_rect(const FlowField *f,const TerrainMap *map,double left,double bottom,double right,double top,TerrainCellRect *rect){
    return current_field(f,map)&&f->uniform_bounds_ready&&
        detail::axis_cells(map->columns,map->cell_size,left,right,&rect->x0,&rect->x1)&&
        detail::axis_cells(map->rows,map->cell_size,bottom,top,&rect->z0,&rect->z1);
}
bool outside(const TerrainCellRect &rect,const TerrainCellRect &blocked){
    return rect.x1<=blocked.x0||rect.x0>=blocked.x1||rect.z1<=blocked.z0||rect.z0>=blocked.z1;
}
}
bool flow_uniform_bounds(const FlowField *f,const TerrainMap *map,double left,double bottom,double right,double top){
    TerrainCellRect rect{};
    return uniform_rect(f,map,left,bottom,right,top,&rect)&&outside(rect,f->unreachable_bounds);
}
bool flow_uniform_segment(const FlowField *f,const TerrainMap *map,float ax,float az,float bx,float bz,float radius){
    if(!f||!map||!f->uniform_bounds_ready||!isfinite(radius)||radius<0||
       !isfinite(ax)||!isfinite(az)||!isfinite(bx)||!isfinite(bz))return false;
    TerrainCellRect rect{};
    if(!uniform_rect(f,map,fmin(double(ax),bx)-radius,fmin(double(az),bz)-radius,
                     fmax(double(ax),bx)+radius,fmax(double(az),bz)+radius,&rect))return false;
    const auto &blocked=f->unreachable_bounds;
    if(outside(rect,blocked))return true;

    // DDA splits the segment at every crossed cell edge. Its per-portion
    // conservative AABB can extend at most one cell from the mathematical
    // segment in either axis, plus binary32 endpoint rounding. Map axis
    // limits (terrain_dimensions) bound that rounding by less than one cell.
    // Two cells of padding therefore conservatively cover every swept DDA
    // footprint, including touching boundaries. Test separation from the
    // entire enlarged rectangle; uncertainty falls back to native DDA.
    const double size=map->cell_size,pad=double(radius)+2*size;
    const double half_w=double(map->columns)*size*.5,half_d=double(map->rows)*size*.5;
    const double x0=double(blocked.x0)*size-half_w-pad,x1=double(blocked.x1)*size-half_w+pad;
    const double z0=double(blocked.z0)*size-half_d-pad,z1=double(blocked.z1)*size-half_d+pad;
    const double dx=double(bx)-ax,dz=double(bz)-az;
    // Signed area extrema of the expanded rectangle relative to the line.
    // No divide, no approximation of a successful path's weighted cost.
    const double lo=dx*((dx>=0?z0:z1)-az)-dz*((dz>=0?x1:x0)-ax);
    const double hi=dx*((dx>=0?z1:z0)-az)-dz*((dz>=0?x0:x1)-ax);
    const double scale=fabs(dx)*fmax(fabs(z0-az),fabs(z1-az))+
        fabs(dz)*fmax(fabs(x0-ax),fabs(x1-ax));
    const double guard=8*DBL_EPSILON*scale;
    return lo>guard||hi< -guard;
}
} // namespace veingine::examples::veinbash
