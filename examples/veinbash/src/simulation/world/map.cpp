#include "simulation/world/map_detail.hpp"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash {
namespace {
uint64_t next_identity;
uint64_t identity() {
    uint64_t current = __atomic_load_n(&next_identity, __ATOMIC_RELAXED);
    while (current != UINT64_MAX)
        if (__atomic_compare_exchange_n(&next_identity, &current, current + 1, false, __ATOMIC_RELAXED,
                                        __ATOMIC_RELAXED))
            return current + 1;
    return 0;
}
using CellRect=TerrainCellRect;
bool bounds_rectangle(uint32_t columns,uint32_t rows,float size,double left,double bottom,double right,double top,CellRect *out){
    CellRect rect{};
    if(!detail::axis_cells(columns,size,left,right,&rect.x0,&rect.x1)||!detail::axis_cells(rows,size,bottom,top,&rect.z0,&rect.z1))return false;
    *out=rect;return true;
}
bool rectangle(uint32_t columns,uint32_t rows,float size,float x,float z,float width,float depth,CellRect *out){
    if(!isfinite(x)||!isfinite(z)||!isfinite(width)||!isfinite(depth)||width<=0||depth<=0)return false;
    return bounds_rectangle(columns,rows,size,double(x)-double(width)*.5,double(z)-double(depth)*.5,
                            double(x)+double(width)*.5,double(z)+double(depth)*.5,out);
}
bool clear(const uint16_t *costs, const uint16_t *overlay, uint32_t columns, CellRect rect) {
    for (uint32_t z = rect.z0; z < rect.z1; ++z)
        for (uint32_t x = rect.x0; x < rect.x1; ++x) {
            const uint32_t cell = x + z * columns;
            if (!costs[cell] || (overlay && overlay[cell]))
                return false;
        }
    return true;
}
} // namespace

bool detail::axis_cells(uint32_t count,float size,double low,double high,uint32_t *first,uint32_t *end){
    if(!count||!first||!end||!isfinite(size)||!(size>0)||!isfinite(low)||!isfinite(high)||!(low<high))return false;
    const double half=double(count)*size*.5;
    if(low< -half||high>half)return false;
    // Divide only to estimate the cell, then compare with the exact grid
    // edges. Integer axis count and binary32 cell size fit binary64 products;
    // no epsilon/nextafter inflation at a mathematically touching boundary.
    auto edge=[&](uint32_t i){return double(i)*size-half;};
    uint32_t lo=uint32_t(fmax(0.,fmin(double(count),floor((low+half)/size))));
    uint32_t hi=uint32_t(fmax(0.,fmin(double(count),ceil((high+half)/size))));
    if(lo&&low<edge(lo))--lo;
    else if(lo<count&&low>=edge(lo+1))++lo;
    if(hi<count&&high>edge(hi))++hi;
    else if(hi&&high<=edge(hi-1))--hi;
    if(lo>=hi||hi>count)return false;
    *first=lo;*end=hi;return true;
}
bool terrain_dimensions(uint32_t columns, uint32_t rows, float cell_size, uint32_t *count, float *width,
                        float *depth) {
    // World positions are binary32. Bound axis counts to leave at least one
    // mantissa bit for center coordinates within a cell even near the edge.
    constexpr uint32_t coordinate_limit = UINT32_C(1) << (FLT_MANT_DIG - 1);
    if (!columns || !rows || columns > coordinate_limit || rows > coordinate_limit || !isfinite(cell_size) ||
        cell_size < FLT_MIN || uint64_t(columns) * rows >= UINT32_MAX)
        return false;
    const double w = double(columns) * cell_size, d = double(rows) * cell_size;
    if (w > FLT_MAX || d > FLT_MAX)
        return false;
    if (count)
        *count = columns * rows;
    if (width)
        *width = float(w);
    if (depth)
        *depth = float(d);
    return true;
}
bool terrain_footprint_cells(const TerrainDefinition &def,float x,float z,float width,float depth,TerrainCellRect *out){
    return out&&terrain_dimensions(def.columns,def.rows,def.cell_size,nullptr,nullptr,nullptr)&&
        rectangle(def.columns,def.rows,def.cell_size,x,z,width,depth,out);
}
bool terrain_vertex_count(const TerrainDefinition &def, uint32_t *count) {
    if (!count || !terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr))
        return false;
    const uint64_t vertices = (uint64_t(def.columns) + 1) * (uint64_t(def.rows) + 1);
    if (vertices > UINT32_MAX)
        return false;
    *count = uint32_t(vertices);
    return true;
}
bool terrain_vertex_height(const TerrainDefinition &def, uint32_t x, uint32_t z, float *height) {
    if (!height || x > def.columns || z > def.rows ||
        !terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr))
        return false;
    const float h = def.heights ? def.heights[size_t(z) * (size_t(def.columns) + 1) + x] : 0;
    if (!isfinite(h))
        return false;
    *height = h;
    return true;
}
namespace {
struct Heights {
    double a, b, c, d; // (0,0), (0,1), (1,1), (1,0)
};
Heights corners(const TerrainDefinition &def, uint32_t cell) {
    if (!def.heights)
        return {};
    const uint32_t x = cell % def.columns, z = cell / def.columns;
    const size_t stride = size_t(def.columns) + 1;
    const float *p = def.heights + size_t(z) * stride + x;
    return {p[0], p[stride], p[stride + 1], p[1]};
}
bool gradient(Heights h, bool upper, double size, double *dx, double *dz) {
    *dx = (upper ? h.c - h.b : h.d - h.a) / size;
    *dz = (upper ? h.b - h.a : h.c - h.d) / size;
    return isfinite(*dx) && isfinite(*dz);
}
bool normal_for(Heights h, bool upper, double size, float normal[3]) {
    double dx{}, dz{};
    if (!gradient(h, upper, size, &dx, &dz))
        return false;
    const double inv = 1. / sqrt(1. + dx * dx + dz * dz);
    normal[0] = float(-dx * inv); normal[1] = float(inv); normal[2] = float(-dz * inv);
    return true;
}
TerrainDefinition definition(const TerrainMap *m) {
    return {m->columns, m->rows, m->cell_size, m->base, m->heights, m->max_gradient,
            m->water_enabled,m->water_level};
}
bool slope_walkable(const TerrainDefinition &def, uint32_t cell) {
    if (!def.heights)
        return true;
    const Heights h = corners(def, cell);
    double dx{}, dz{};
    const double limit = double(def.max_gradient) * def.max_gradient;
    return gradient(h, true, def.cell_size, &dx, &dz) && dx * dx + dz * dz <= limit &&
        gradient(h, false, def.cell_size, &dx, &dz) && dx * dx + dz * dz <= limit;
}
bool flooded(const TerrainDefinition &def, uint32_t cell) {
    if (!def.water_enabled)
        return false;
    const auto h = corners(def,cell);
    return h.a < def.water_level || h.b < def.water_level || h.c < def.water_level || h.d < def.water_level;
}
bool ground_walkable(const TerrainDefinition &def,uint32_t cell) {
    return !flooded(def,cell) && slope_walkable(def,cell);
}
bool bridge_shape(const TerrainDefinition &def,const BridgeDef &b) {
    return b.x0 < b.x1 && b.z0 < b.z1 && b.x1 <= def.columns && b.z1 <= def.rows &&
        isfinite(b.height) && b.cost;
}
const BridgeDef *bridge_at(const TerrainDefinition &def,uint32_t cell) {
    const uint32_t x=cell%def.columns,z=cell/def.columns;
    for(uint32_t i=0;i<def.bridge_count;++i) {
        const auto &b=def.bridges[i];
        if(x>=b.x0&&x<b.x1&&z>=b.z0&&z<b.z1) return &b;
    }
    return nullptr;
}
bool bridge_edge_matches(const TerrainDefinition &def,uint32_t x,uint32_t z,uint32_t nx,uint32_t nz,float height) {
    const size_t stride=size_t(def.columns)+1;
    const float h0=def.heights?def.heights[size_t(z)*stride+x]:0;
    const float h1=def.heights?def.heights[size_t(nz)*stride+nx]:0;
    return h0==height&&h1==height;
}
bool bridge_boundary(const TerrainDefinition &def,const BridgeDef &b,bool along_x,bool high) {
    const uint32_t extent=along_x?def.columns:def.rows;
    const uint32_t boundary=along_x?(high?b.x1:b.x0):(high?b.z1:b.z0);
    const bool approach=b.along_x==along_x;
    if((!high&&boundary==0)||(high&&boundary==extent)) return !approach;
    const uint32_t neighbor=high?boundary:boundary-1;
    const uint32_t first=along_x?b.z0:b.x0,last=along_x?b.z1:b.x1;
    for(uint32_t i=first;i<last;++i) {
        const uint32_t cell=along_x?neighbor+i*def.columns:i+neighbor*def.columns;
        const bool accessible=def.costs[cell]&&ground_walkable(def,cell);
        if(approach&&!accessible) return false;
        // Every traversable departure must be physically continuous, including
        // the sides. Otherwise units could step off a raised deck into air.
        if(accessible && !(along_x?
                bridge_edge_matches(def,boundary,i,boundary,i+1,b.height):
                bridge_edge_matches(def,i,boundary,i+1,boundary,b.height))) return false;
    }
    return true;
}
bool bridges_valid(const TerrainDefinition &def,uint32_t count) {
    if((def.bridge_count&&!def.bridges)||def.bridge_count>count ||
       size_t(def.bridge_count)>size_t(PTRDIFF_MAX)/sizeof(BridgeDef)) return false;
    for(uint32_t i=0;i<def.bridge_count;++i) {
        const auto &b=def.bridges[i];
        if(!bridge_shape(def,b)||(def.water_enabled&&b.height<=def.water_level)) return false;
        // No overlapping or touching deck rectangles (including corners).
        // Adjacent decks of different elevation would permit discontinuous steps.
        for(uint32_t j=0;j<i;++j) {
            const auto &other=def.bridges[j];
            if(b.x0<=other.x1&&other.x0<=b.x1&&b.z0<=other.z1&&other.z0<=b.z1) return false;
        }
        for(uint32_t z=b.z0;z<b.z1;++z)
            for(uint32_t x=b.x0;x<b.x1;++x) {
                const uint32_t cell=x+z*def.columns;
                const auto h=corners(def,cell);
                // A bridge cannot reopen a separately authored obstruction or
                // intersect the terrain above its deck.
                if(!def.costs[cell]||h.a>b.height||h.b>b.height||h.c>b.height||h.d>b.height)
                    return false;
            }
        if(!bridge_boundary(def,b,true,false)||!bridge_boundary(def,b,true,true)||
           !bridge_boundary(def,b,false,false)||!bridge_boundary(def,b,false,true)) return false;
    }
    return true;
}
bool surface_valid(const TerrainDefinition &def,uint32_t *count) {
    if(!def.costs||!terrain_dimensions(def.columns,def.rows,def.cell_size,count,nullptr,nullptr) ||
       !isfinite(def.water_level)||(!def.water_enabled&&def.water_level!=0)) return false;
    if(def.heights) {
        uint32_t vertices{};
        if(!isfinite(def.max_gradient)||def.max_gradient<=0||!terrain_vertex_count(def,&vertices)) return false;
        for(uint32_t i=0;i<vertices;++i) if(!isfinite(def.heights[i])) return false;
    } else if(def.max_gradient!=0) return false;
    return bridges_valid(def,*count);
}
void write_surface_costs(const TerrainDefinition &def,uint32_t count,uint16_t *out) {
    for(uint32_t i=0;i<count;++i) out[i]=ground_walkable(def,i)?def.costs[i]:0;
    for(uint32_t i=0;i<def.bridge_count;++i){
        const auto &b=def.bridges[i];
        for(uint32_t z=b.z0;z<b.z1;++z)
            for(uint32_t x=b.x0;x<b.x1;++x) out[x+z*def.columns]=b.cost;
    }
}
// Runtime cost changes may close a bridge/approach but cannot reopen a
// previously blocked side of a raised deck into a discontinuous edge.
bool deck_neighbors_continuous(const TerrainMap &m,uint32_t cell) {
    if(!m.decks)return true;
    const auto def=definition(&m);
    const uint32_t x=cell%m.columns,z=cell/m.columns;
    if(x&&isfinite(m.decks[cell-1])&&!bridge_edge_matches(def,x,z,x,z+1,m.decks[cell-1]))return false;
    if(x+1<m.columns&&isfinite(m.decks[cell+1])&&!bridge_edge_matches(def,x+1,z,x+1,z+1,m.decks[cell+1]))return false;
    if(z&&isfinite(m.decks[cell-m.columns])&&!bridge_edge_matches(def,x,z,x+1,z,m.decks[cell-m.columns]))return false;
    if(z+1<m.rows&&isfinite(m.decks[cell+m.columns])&&!bridge_edge_matches(def,x,z+1,x+1,z+1,m.decks[cell+m.columns]))return false;
    return true;
}
double interpolate(Heights h, double u, double v) {
    return v >= u ? h.a + v*(h.b-h.a) + u*(h.c-h.b) : h.a + u*(h.d-h.a) + v*(h.c-h.d);
}
bool sample(const TerrainDefinition &def, float x, float z, float *height, float normal[3],const float *decks=nullptr) {
    if (!height || !isfinite(x) || !isfinite(z))
        return false;
    const double size = def.cell_size, hw = double(def.columns) * size / 2, hd = double(def.rows) * size / 2;
    if (double(x) < -hw || double(x) >= hw || double(z) < -hd || double(z) >= hd)
        return false;
    if (!def.heights && !decks) {
        *height = 0;
        if (normal) { normal[0] = normal[2] = 0; normal[1] = 1; }
        return true;
    }
    const double fx = (double(x) + hw) / size, fz = (double(z) + hd) / size;
    const double col = floor(fx), row = floor(fz);
    if (col < 0 || row < 0 || col >= def.columns || row >= def.rows)
        return false;
    const uint32_t cell=uint32_t(col)+uint32_t(row)*def.columns;
    if(decks&&isfinite(decks[cell])) {
        *height=decks[cell];
        if(normal){normal[0]=normal[2]=0;normal[1]=1;}
        return true;
    }
    const double u = fx - col, v = fz - row;
    const bool upper = v >= u;
    const auto h = corners(def, cell);
    const double y = interpolate(h, u, v);
    if (!isfinite(y) || fabs(y) > FLT_MAX || (normal && !normal_for(h, upper, size, normal)))
        return false;
    *height = float(y);
    return true;
}
}
bool terrain_triangle_normal(const TerrainDefinition &def, uint32_t cell, bool upper, float normal[3]) {
    uint32_t count{};
    return normal && terrain_dimensions(def.columns, def.rows, def.cell_size, &count, nullptr, nullptr) &&
        cell < count && normal_for(corners(def, cell), upper, def.cell_size, normal);
}
bool terrain_cell_flooded(const TerrainDefinition &def,uint32_t cell) {
    uint32_t count{};
    return terrain_dimensions(def.columns,def.rows,def.cell_size,&count,nullptr,nullptr)&&
        cell<count&&isfinite(def.water_level)&&flooded(def,cell);
}
bool terrain_bridge_rect(const TerrainDefinition &def,const BridgeDef &b,float *x0,float *z0,float *x1,float *z1) {
    if(!x0||!z0||!x1||!z1||!terrain_dimensions(def.columns,def.rows,def.cell_size,nullptr,nullptr,nullptr)||
       !bridge_shape(def,b)) return false;
    const double size=def.cell_size,hc=double(def.columns)*.5,hr=double(def.rows)*.5;
    *x0=float((b.x0-hc)*size);*z0=float((b.z0-hr)*size);
    *x1=float((b.x1-hc)*size);*z1=float((b.z1-hr)*size);
    return true;
}
bool terrain_cell_walkable(const TerrainDefinition &def, uint32_t cell) {
    uint32_t count{};
    return terrain_dimensions(def.columns, def.rows, def.cell_size, &count, nullptr, nullptr) && cell < count &&
        (!def.heights || (isfinite(def.max_gradient) && def.max_gradient > 0)) &&
        isfinite(def.water_level)&&(!def.bridge_count||def.bridges)&&
        (bridge_at(def,cell)||ground_walkable(def,cell));
}
bool terrain_apply_surface_costs(const TerrainDefinition &def,uint16_t *out) {
    uint32_t count{};
    if(!out||!surface_valid(def,&count)) return false;
    write_surface_costs(def,count,out);
    return true;
}
bool terrain_sample(const TerrainDefinition &def, float x, float z, float *height, float normal[3]) {
    return terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr) &&
        sample(def, x, z, height, normal);
}
bool map_sample(const TerrainMap *map, float x, float z, float *height, float normal[3]) {
    return map && sample(definition(map), x, z, height, normal,map->decks);
}
bool map_sample_walkable(const TerrainMap *map,float x,float z,float *height){
    uint32_t cell{};uint16_t cost{};float y{};
    if(!height||!map_world_to_cell(map,x,z,&cell)||!map_cell_cost(map,cell,&cost)||!cost||!map_sample(map,x,z,&y)||!isfinite(y))return false;
    *height=y;return true;
}
bool terrain_foundation_clear(const TerrainDefinition &def, float x, float z, float width, float depth,
                              float max_height_delta) {
    CellRect rect{};
    if (!isfinite(max_height_delta) || max_height_delta < 0 ||
        !terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr) ||
        !rectangle(def.columns, def.rows, def.cell_size, x, z, width, depth, &rect))
        return false;
    if(!isfinite(def.water_level)||(def.bridge_count&&!def.bridges))return false;
    for(uint32_t i=0;i<def.bridge_count;++i){
        const auto &b=def.bridges[i];
        if(rect.x0<b.x1&&b.x0<rect.x1&&rect.z0<b.z1&&b.z0<rect.z1)return false;
    }
    if(def.water_enabled)
        for(uint32_t zc=rect.z0;zc<rect.z1;++zc)
            for(uint32_t xc=rect.x0;xc<rect.x1;++xc)
                if(flooded(def,xc+zc*def.columns))return false;
    if (!def.heights)
        return true;
    const double size = def.cell_size;
    const double left = (double(x) - double(width)/2 + double(def.columns)*size/2)/size;
    const double right = (double(x) + double(width)/2 + double(def.columns)*size/2)/size;
    const double bottom = (double(z) - double(depth)/2 + double(def.rows)*size/2)/size;
    const double top = (double(z) + double(depth)/2 + double(def.rows)*size/2)/size;
    double lo = INFINITY, hi = -INFINITY;
    for (uint32_t row = rect.z0; row < rect.z1; ++row)
        for (uint32_t col = rect.x0; col < rect.x1; ++col) {
            const auto h = corners(def, col + row * def.columns);
            const double u0 = fmax(0.,left-col), u1 = fmin(1.,right-col);
            const double v0 = fmax(0.,bottom-row), v1 = fmin(1.,top-row);
            const double diagonal0 = fmax(u0,v0), diagonal1 = fmin(u1,v1);
            // Within the clipped rectangle, extrema lie at its corners or
            // where the cell's triangle diagonal crosses its boundary.
            const double values[]{interpolate(h,u0,v0),interpolate(h,u0,v1),
                interpolate(h,u1,v0),interpolate(h,u1,v1),
                interpolate(h, diagonal0 <= diagonal1 ? diagonal0 : u0,
                               diagonal0 <= diagonal1 ? diagonal0 : v0),
                interpolate(h, diagonal0 <= diagonal1 ? diagonal1 : u1,
                               diagonal0 <= diagonal1 ? diagonal1 : v1)};
            for (double value : values) {
                if (!isfinite(value)) return false;
                lo = fmin(lo,value); hi = fmax(hi,value);
            }
            if (hi-lo > max_height_delta)
                return false;
        }
    return true;
}
bool map_foundation_clear(const TerrainMap *map, float x, float z, float width, float depth, float delta) {
    if(!map)return false;
    if(map->decks){
        CellRect rect{};
        if(!rectangle(map->columns,map->rows,map->cell_size,x,z,width,depth,&rect))return false;
        for(uint32_t zc=rect.z0;zc<rect.z1;++zc)
            for(uint32_t xc=rect.x0;xc<rect.x1;++xc)
                if(isfinite(map->decks[xc+zc*map->columns]))return false;
    }
    return terrain_foundation_clear(definition(map), x, z, width, depth, delta);
}
bool terrain_footprint_clear(const TerrainDefinition &def, float x, float z, float width, float depth) {
    CellRect rect{};
    if (!def.costs || !terrain_dimensions(def.columns, def.rows, def.cell_size, nullptr, nullptr, nullptr) ||
        !rectangle(def.columns, def.rows, def.cell_size, x, z, width, depth, &rect) ||
        !clear(def.costs, nullptr, def.columns, rect))
        return false;
    if (def.heights||def.water_enabled||def.bridge_count)
        for (uint32_t zc = rect.z0; zc < rect.z1; ++zc)
            for (uint32_t xc = rect.x0; xc < rect.x1; ++xc)
                if (!terrain_cell_walkable(def, xc + zc * def.columns))
                    return false;
    return true;
}
TerrainMap *map_create(const TerrainDefinition &def, size_t max_bytes) {
    uint32_t count{}, vertices{};
    if (!def.costs || !terrain_dimensions(def.columns, def.rows, def.cell_size, &count, nullptr, nullptr) ||
        max_bytes < sizeof(TerrainMap) ||
        size_t(count) > (max_bytes - sizeof(TerrainMap)) / (2 * sizeof(uint16_t)))
        return nullptr;
    size_t bytes = sizeof(TerrainMap) + size_t(count) * 2 * sizeof(uint16_t);
    if (def.heights) {
        if (!isfinite(def.max_gradient) || def.max_gradient <= 0 ||
            !terrain_vertex_count(def, &vertices) || size_t(vertices) > (max_bytes - bytes) / sizeof(float))
            return nullptr;
        bytes += size_t(vertices) * sizeof(float);
    } else if (def.max_gradient != 0)
        return nullptr;
    if(def.bridge_count) {
        if(size_t(count)>(max_bytes-bytes)/sizeof(float))return nullptr;
        bytes+=size_t(count)*sizeof(float);
    }
    if(!surface_valid(def,&count))return nullptr;
    static_assert(sizeof(TerrainMap) % alignof(float) == 0 && 2 * sizeof(uint16_t) % alignof(float) == 0);
    auto *map = static_cast<TerrainMap *>(malloc(bytes));
    if (!map)
        return nullptr;
    *map = {def.columns, def.rows, count, 0, def.cell_size, identity(), 1,1, nullptr, nullptr, nullptr,
            def.max_gradient, vertices,def.water_enabled,def.water_level,nullptr};
    if (!map->identity) {
        free(map);
        return nullptr;
    }
    map->base = reinterpret_cast<uint16_t *>(map + 1);
    map->overlay = map->base + count;
    if (vertices) {
        map->heights = reinterpret_cast<float *>(map->overlay + count);
        memcpy(map->heights, def.heights, size_t(vertices) * sizeof(float));
    }
    write_surface_costs(def,count,map->base);
    memset(map->overlay, 0, size_t(count) * sizeof(uint16_t));
    if(def.bridge_count){
        map->decks=reinterpret_cast<float *>(map->overlay+count)+vertices;
        for(uint32_t i=0;i<count;++i)map->decks[i]=NAN;
        for(uint32_t i=0;i<def.bridge_count;++i){
            const auto &b=def.bridges[i];
            for(uint32_t z=b.z0;z<b.z1;++z)
                for(uint32_t x=b.x0;x<b.x1;++x)map->decks[x+z*def.columns]=b.height;
        }
    }
    for (uint32_t i = 0; i < count; ++i)
        map->weighted_count += map->base[i] > 1;
    return map;
}
void map_destroy(TerrainMap *map) { free(map); }
size_t map_allocated_bytes(const TerrainMap *map) {
    return map ? sizeof(TerrainMap) + size_t(map->count) * 2 * sizeof(uint16_t) +
        size_t(map->vertex_count) * sizeof(float) + (map->decks?size_t(map->count)*sizeof(float):0) : 0;
}
uint32_t map_cell_count(const TerrainMap *map) { return map ? map->count : 0; }
uint32_t map_columns(const TerrainMap *map) { return map ? map->columns : 0; }
uint32_t map_rows(const TerrainMap *map) { return map ? map->rows : 0; }
float map_cell_size(const TerrainMap *map) { return map ? map->cell_size : 0; }
float map_width(const TerrainMap *map) { return map ? float(double(map->columns) * map->cell_size) : 0; }
float map_depth(const TerrainMap *map) { return map ? float(double(map->rows) * map->cell_size) : 0; }
uint64_t map_revision(const TerrainMap *map) { return map ? map->revision : 0; }
bool map_world_to_cell(const TerrainMap *map, float x, float z, uint32_t *cell) {
    if (!map || !cell || !isfinite(x) || !isfinite(z))
        return false;
    const double size = map->cell_size, half_w = double(map->columns) * size / 2,
                 half_d = double(map->rows) * size / 2;
    if (double(x) < -half_w || double(x) >= half_w || double(z) < -half_d || double(z) >= half_d)
        return false;
    const double col = floor((double(x) + half_w) / size), row = floor((double(z) + half_d) / size);
    if (col < 0 || row < 0 || col >= map->columns || row >= map->rows)
        return false;
    *cell = uint32_t(col) + uint32_t(row) * map->columns;
    return true;
}
bool map_cell_center(const TerrainMap *map, uint32_t cell, float *x, float *z) {
    if (!map || !x || !z || cell >= map->count)
        return false;
    const double size = map->cell_size;
    *x = float((double(cell % map->columns) + .5 - double(map->columns) / 2) * size);
    *z = float((double(cell / map->columns) + .5 - double(map->rows) / 2) * size);
    return true;
}
bool map_cell_cost(const TerrainMap *map, uint32_t cell, uint16_t *cost) {
    if (!map || !cost || cell >= map->count)
        return false;
    *cost = detail::effective_cost(*map, cell);
    return true;
}
bool map_base_cost(const TerrainMap *map, uint32_t cell, uint16_t *cost) {
    if (!map || !cost || cell >= map->count)
        return false;
    *cost = map->base[cell];
    return true;
}
bool map_set_cost(TerrainMap *map, uint32_t cell, uint16_t cost) {
    if (!map || cell >= map->count || (cost && !(map->decks&&isfinite(map->decks[cell])) &&
         (!ground_walkable(definition(map), cell)||!deck_neighbors_continuous(*map,cell))))
        return false;
    const uint16_t before = map->base[cell];
    if (before == cost)
        return true;
    if (map->revision == UINT64_MAX)
        return false;
    map->weighted_count -= before > 1;
    map->weighted_count += cost > 1;
    map->base[cell] = cost;
    ++map->revision;
    return true;
}
bool map_bounds_clear(const TerrainMap *map,double left,double bottom,double right,double top){
    CellRect rect{};return map&&bounds_rectangle(map->columns,map->rows,map->cell_size,left,bottom,right,top,&rect)&&
        clear(map->base,map->overlay,map->columns,rect);
}
bool map_footprint_clear(const TerrainMap *map, float x, float z, float width, float depth) {
    CellRect rect{};
    return map && rectangle(map->columns, map->rows, map->cell_size, x, z, width, depth, &rect) &&
           clear(map->base, map->overlay, map->columns, rect);
}
bool map_footprints_share_cells(const TerrainMap *map, float ax, float az, float aw, float ad, float bx,
                                float bz, float bw, float bd) {
    CellRect a{}, b{};
    return map && rectangle(map->columns, map->rows, map->cell_size, ax, az, aw, ad, &a) &&
           rectangle(map->columns, map->rows, map->cell_size, bx, bz, bw, bd, &b) && a.x0 < b.x1 &&
           b.x0 < a.x1 && a.z0 < b.z1 && b.z0 < a.z1;
}
bool map_footprint_cells(const TerrainMap *map,float x,float z,float width,float depth,TerrainCellRect *out){
    return map&&out&&rectangle(map->columns,map->rows,map->cell_size,x,z,width,depth,out);
}
bool map_occupancy_count(const TerrainMap *map,uint32_t cell,uint16_t *out){
    if(!map||!out||cell>=map->count)return false;
    *out=map->overlay[cell];return true;
}
namespace {
bool valid_rect(const TerrainMap &m,const TerrainCellRect &r){
    return r.x0<r.x1&&r.z0<r.z1&&r.x1<=m.columns&&r.z1<=m.rows;
}
bool inside_rect(const TerrainCellRect &r,uint32_t x,uint32_t z){
    return x>=r.x0&&x<r.x1&&z>=r.z0&&z<r.z1;
}
void apply_occupancy(TerrainMap &m,const MapOccupancyChange &change){
    if(!change.changed)return;
    if(change.had_previous){const auto &r=change.previous;
        for(uint32_t z=r.z0;z<r.z1;++z)for(uint32_t x=r.x0;x<r.x1;++x)
            if(!change.has_next||!inside_rect(change.next,x,z))--m.overlay[x+z*m.columns];}
    if(change.has_next){const auto &r=change.next;
        for(uint32_t z=r.z0;z<r.z1;++z)for(uint32_t x=r.x0;x<r.x1;++x)
            if(!change.had_previous||!inside_rect(change.previous,x,z))++m.overlay[x+z*m.columns];}
    ++m.occupancy_revision;
    if(change.effective_changed)++m.revision;
}
}
bool map_prepare_occupancy_change(const TerrainMap *map,const TerrainCellRect *previous,
                                  const TerrainCellRect *next,MapOccupancyChange *out){
    if(!map||!out||(previous&&!valid_rect(*map,*previous))||(next&&!valid_rect(*map,*next)))return false;
    MapOccupancyChange change{};
    change.had_previous=previous!=nullptr;change.has_next=next!=nullptr;
    if(previous)change.previous=*previous;
    if(next)change.next=*next;
    change.map_identity=map->identity;change.terrain_revision=map->revision;change.occupancy_revision=map->occupancy_revision;
    // Validate every old contribution including the unchanged intersection.
    // Visits are O(area old + area new), not the union's bounding rectangle.
    if(previous)for(uint32_t z=previous->z0;z<previous->z1;++z)for(uint32_t x=previous->x0;x<previous->x1;++x){
        const uint32_t cell=x+z*map->columns;const uint16_t count=map->overlay[cell];
        if(!count)return false;
        if(next&&inside_rect(*next,x,z))continue;
        change.changed=true;change.effective_changed|=count==1&&map->base[cell]!=0;
    }
    if(next)for(uint32_t z=next->z0;z<next->z1;++z)for(uint32_t x=next->x0;x<next->x1;++x){
        if(previous&&inside_rect(*previous,x,z))continue;
        const uint32_t cell=x+z*map->columns;const uint16_t count=map->overlay[cell];
        if(count==UINT16_MAX)return false;
        change.changed=true;change.effective_changed|=count==0&&map->base[cell]!=0;
    }
    if((change.changed&&map->occupancy_revision==UINT64_MAX)||(change.effective_changed&&map->revision==UINT64_MAX))return false;
    *out=change;return true;
}
bool map_commit_occupancy_change(TerrainMap *map,const MapOccupancyChange &prepared){
    if(!map||prepared.map_identity!=map->identity||prepared.terrain_revision!=map->revision||
       prepared.occupancy_revision!=map->occupancy_revision)return false;
    // Revalidate public POD token fields as fail-closed native input. Under
    // the owner-thread contract, successful preparation followed by no map
    // mutation guarantees this bounded check cannot fail.
    MapOccupancyChange checked{};
    if(!map_prepare_occupancy_change(map,prepared.had_previous?&prepared.previous:nullptr,
       prepared.has_next?&prepared.next:nullptr,&checked)||checked.changed!=prepared.changed||
       checked.effective_changed!=prepared.effective_changed)return false;
    apply_occupancy(*map,checked);return true;
}
bool map_replace_occupancy(TerrainMap *map,const TerrainCellRect *previous,const TerrainCellRect *next){
    MapOccupancyChange change{};
    if(!map_prepare_occupancy_change(map,previous,next,&change))return false;
    apply_occupancy(*map,change);return true;
}
bool map_block_footprint(TerrainMap *map,float x,float z,float width,float depth,bool blocked){
    TerrainCellRect rect{};
    return map_footprint_cells(map,x,z,width,depth,&rect)&&map_replace_occupancy(map,blocked?nullptr:&rect,blocked?&rect:nullptr);
}
} // namespace veingine::examples::veinbash
