#include "simulation/surface/stain_runtime.hpp"
#include "simulation/world/world.hpp"
#include "content/content.hpp"
#include <math.h>
#include <stdlib.h>
namespace veingine::examples::veinbash {
struct StainRuntime {
    const World *world;StainContent config;surface::StainState *state;
    surface::StainEvent *pending;uint32_t count,capacity;
};
namespace {
surface::StainConfig state_config(const StainRuntime &r){
    const auto &c=r.config;const auto &w=*r.world;
    return {map_columns(w.map),map_rows(w.map),c.subcells,c.fluid_count,c.surface_count,c.max_marks,
        c.budget-sizeof(StainRuntime)-size_t(r.capacity)*sizeof(surface::StainEvent),c.rules,c.rule_count};
}
bool fixed_clock(const surface::StainClock &c,uint64_t tick,uint64_t step){
    return step&&tick<=UINT64_MAX/step&&c.simulation_ns==tick*step&&
        (tick?(c.has_batch&&c.last_batch_ns==c.simulation_ns):(!c.has_batch&&!c.last_batch_ns));
}
bool material_at(const StainRuntime &r,uint32_t cell,uint32_t subcell,uint32_t *out){
    StainSurfaceLocation location{};if(!out||!stain_surface_location(r.world->content->terrain,r.config,cell,subcell,&location))return false;
    *out=location.surface;return true;
}
}
bool stain_surface_location(const TerrainDefinition &terrain,const StainContent &c,uint32_t cell,uint32_t subcell,StainSurfaceLocation *out){
    const uint32_t n=c.subcells;const double size=terrain.cell_size;
    if(!out||!n||!terrain.columns||!terrain.rows||cell>=uint64_t(terrain.columns)*terrain.rows||subcell>=uint64_t(n)*n||!isfinite(size)||size<=0)return false;
    const uint32_t column=cell%terrain.columns,row=cell/terrain.columns;
    // Same centered binary32 cell center as map_cell_center, followed by the
    // existing v2 subcell representative. All consumers share this function.
    const float cx=float((double(column)+.5-double(terrain.columns)/2)*size),cz=float((double(row)+.5-double(terrain.rows)/2)*size);
    const double x=cx+((double(subcell%n)+.5)/n-.5)*size,z=cz+((double(subcell/n)+.5)/n-.5)*size;
    float h{};if(!terrain_sample(terrain,float(x),float(z),&h))return false;
    for(uint32_t i=0;i<terrain.bridge_count;++i){const auto &b=terrain.bridges[i];if(column>=b.x0&&column<b.x1&&row>=b.z0&&row<b.z1){*out={x,z,b.height,c.deck,true};return true;}}
    const bool water=terrain.water_enabled&&h<terrain.water_level;
    *out={x,z,water?terrain.water_level:h,water?c.water:c.ground,water};return true;
}
StainRuntime *stain_runtime_create(const StainContent &c,const World &w,uint32_t capacity){
    if(!stain_content_valid(c)||!c.fluid_count||!w.content||!w.map||!capacity||c.budget<sizeof(StainRuntime)||capacity>(c.budget-sizeof(StainRuntime))/sizeof(surface::StainEvent))return nullptr;
    auto *r=static_cast<StainRuntime *>(calloc(1,sizeof(StainRuntime)));if(!r)return nullptr;
    r->world=&w;r->config=c;r->capacity=capacity;
    r->pending=static_cast<surface::StainEvent *>(malloc(size_t(capacity)*sizeof(surface::StainEvent)));
    r->state=surface::stain_create(state_config(*r));if(!r->pending||!r->state){stain_runtime_destroy(r);return nullptr;}return r;
}
void stain_runtime_destroy(StainRuntime *r){if(r){surface::stain_destroy(r->state);free(r->pending);free(r);}}
bool stain_runtime_stage(StainRuntime *r,float x,float z,uint32_t fluid,uint32_t volume){
    if(!r||!volume||fluid==surface::no_fluid)return true;
    if(fluid>=r->config.fluid_count||r->count>=r->capacity)return false;
    const auto &w=*r->world;uint32_t cell{};float h{},cx{},cz{};
    if(!map_world_to_cell(w.map,x,z,&cell)||!map_sample(w.map,x,z,&h)||!map_cell_center(w.map,cell,&cx,&cz))return false;
    const uint32_t n=r->config.subcells;const double size=map_cell_size(w.map);
    const auto sub=[&](float value,float center){return uint32_t(fmin(n-1,fmax(0,floor(((double(value)-center)/size+.5)*n))));};
    const uint32_t subcell=sub(x,cx)+sub(z,cz)*n;uint32_t material{};
    if(!material_at(*r,cell,subcell,&material))return false;
    r->pending[r->count++]={{cell,subcell,fluid},material,volume};return true;
}
bool stain_runtime_commit(StainRuntime *r,uint64_t dt,float rain){
    if(!r)return true;
    uint16_t intensity{};
    if(!dt||!surface::stain_rain_quantize(rain,&intensity)||!surface::stain_advance(r->state,dt,intensity)||!surface::stain_apply(r->state,r->pending,r->count))return false;
    r->count=0;return true;
}
bool stain_runtime_clock_matches(const StainRuntime *r,uint64_t tick,uint64_t step){
    return r&&r->state&&!r->count&&fixed_clock(surface::stain_clock(r->state),tick,step);
}
bool stain_runtime_restore(StainRuntime *r,uint64_t tick,uint64_t step,const surface::StainClock &clock,const surface::StainRecord *rows,uint32_t count){
    if(!r||!r->state||r->count||!stain_runtime_clock_matches(r,0,step)||surface::stain_count(r->state)||
       !fixed_clock(clock,tick,step)||count>r->config.max_marks||(count&&!rows)||(!tick&&count))return false;
    for(uint32_t i=0;i<count;++i){uint32_t material{};
        if(!material_at(*r,rows[i].key.cell,rows[i].key.subcell,&material)||material!=rows[i].surface)return false;
    }
    // Only the unpublished empty candidate may enter here. Its original
    // empty state is discarded before allocating restored state, respecting
    // the same budget rather than keeping two full reserved sparse pools.
    surface::stain_destroy(r->state);r->state=surface::stain_restore(state_config(*r),clock,rows,count);
    return r->state!=nullptr;
}
bool stain_runtime_observe(StainRuntime *r,size_t bytes,surface::StainChanged changed,void *context){return r&&surface::stain_observe(r->state,bytes,changed,context);}
void stain_runtime_unobserve(StainRuntime *r){if(r)surface::stain_unobserve(r->state);}
const surface::StainState *stain_runtime_state(const StainRuntime *r){return r?r->state:nullptr;}
}
