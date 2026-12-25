#include "presentation/surface/stain_view.hpp"
#include "presentation/surface/stain_geometry.hpp"
#include "simulation/world/world.hpp"
#include "content/content.hpp"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
namespace v=veingine::examples::veinbash;namespace f=v::surface;namespace assets=veingine::assets;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Stain view: %s\n",label);exit(1);}}
static uint32_t rng=0x9e3779b9;
static uint32_t random_value(){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
static void check(bool valid,const char *label,uint32_t step){if(!valid){fprintf(stderr,"Stain differential %u: %s\n",step,label);exit(1);}}
static bool same(const f::StainRecord &a,const f::StainRecord &b){
    return a.key.cell==b.key.cell&&a.key.subcell==b.key.subcell&&a.key.fluid==b.key.fluid&&a.surface==b.surface&&a.volume_ul==b.volume_ul&&a.wet_ul==b.wet_ul;
}
static void differential(){
    constexpr uint32_t cells=32,cap=7,marks=32,steps=4000;
    uint16_t costs[cells]{};for(auto &cost:costs)cost=1;
    v::Content content{};content.terrain={8,4,1,costs};v::World world{};world.content=&content;world.map=v::map_create(content.terrain,1<<20);check(world.map,"terrain",0);
    const v::StainKeyDef fluids[]{{"fixture"}},surfaces[]{{"soil"}};const f::StainRule rules[]{{0,0,100,10,20}};
    v::StainContent catalog{fluids,surfaces,1,1,0,0,0,2,marks,128u<<10,rules,1};
    auto *runtime=v::stain_runtime_create(catalog,world,8);check(runtime,"runtime",0);
    auto *view=v::stain_view_create(runtime,catalog,cells,{cap,3,32768});check(view,"view",0);
    bool visible[cells]{};
    for(uint32_t step=0;step<steps;++step){
        const uint32_t changes=random_value()%7;
        for(uint32_t i=0;i<changes;++i){const auto cell=random_value()%cells;visible[cell]=!visible[cell];check(v::stain_view_visibility(view,cell,visible[cell]),"visibility",step);}
        const uint32_t events=random_value()%9;
        for(uint32_t i=0;i<events;++i){
            const auto cell=random_value()%cells,sub=random_value()%4;float x{},z{};
            check(v::map_cell_center(world.map,cell,&x,&z)&&v::stain_runtime_stage(runtime,x+(sub%2?.2f:-.2f),z+(sub/2?.2f:-.2f),0,1+random_value()%100),"stage",step);
        }
        check(v::stain_runtime_commit(runtime,1+random_value()%100,float(random_value()%3)*.5f),"commit",step);
        check(v::stain_view_refresh(view),"refresh",step);
        f::StainRecord oracle[marks]{};uint32_t count{},found{};f::StainClock clock{};
        check(f::stain_capture(v::stain_runtime_state(runtime),oracle,marks,&count,&clock)&&f::stain_valid(v::stain_runtime_state(runtime)),"canonical capture/index",step);
        const auto *actual=v::stain_view_rows(view,&found);uint32_t expected=0;
        for(uint32_t i=0;i<count&&expected<cap;++i)if(visible[oracle[i].key.cell]){
            check(expected<found&&same(oracle[i],actual[expected]),"canonical visible prefix",step);++expected;
        }
        check(found==expected,"exact visible count",step);
        const auto before=v::stain_view_stats(view);check(v::stain_view_refresh(view),"idle refresh",step);
        const auto after=v::stain_view_stats(view);
        check(before.cell_reads==after.cell_reads&&before.due_reads==after.due_reads&&before.revision==after.revision,"idle no scan",step);
    }
    const auto stats=v::stain_view_stats(view);printf("Stain view differential: %u random real commits, visibility toggles and dirty overflow, exact canonical capped rows; %llu rebuilds, zero idle scan PASS\n",steps,(unsigned long long)stats.rebuilds);
    v::stain_view_destroy(view);v::stain_runtime_destroy(runtime);v::map_destroy(world.map);
}

int main(){
    uint16_t costs[32]{};float heights[45]{};for(auto &cost:costs)cost=1;
    for(uint32_t z=0;z<5;++z)for(uint32_t x=0;x<9;++x)heights[x+9*z]=float(x)*.1f+float(z)*.03f;
    v::Content content{};content.terrain={8,4,1,costs,heights,1};v::World world{};world.content=&content;world.map=v::map_create(content.terrain,1<<20);check(world.map,"actual terrain");
    const v::StainKeyDef fluids[]{{"fixture"}},surfaces[]{{"soil"}};const f::StainRule rules[]{{0,0,100,10,10}};
    v::StainContent catalog{fluids,surfaces,1,1,0,0,0,2,16,128u<<10,rules,1};
    auto *runtime=v::stain_runtime_create(catalog,world,8);check(runtime&&!f::stain_observer_bytes(v::stain_runtime_state(runtime)),"dedicated has no view index");
    auto stage=[&](uint32_t cell,uint32_t volume){float x{},z{};return v::map_cell_center(world.map,cell,&x,&z)&&v::stain_runtime_stage(runtime,x-.1f,z-.1f,0,volume);};
    check(stage(0,40)&&stage(3,10)&&stage(5,60)&&stage(6,70)&&v::stain_runtime_commit(runtime,1,0),"actual retained candidate events");
    auto *view=v::stain_view_create(runtime,catalog,32,{2,2,32768});check(view&&f::stain_observer_bytes(v::stain_runtime_state(runtime))>0,"optional observer attaches existing rows");
    check(!v::stain_view_create(runtime,catalog,32,{2,2,1})&&f::stain_observer_bytes(v::stain_runtime_state(runtime)),"failed view budget preserves existing observer");
    auto expect=[&](uint32_t first,uint32_t second){uint32_t count{};const auto *rows=v::stain_view_rows(view,&count);return count==2&&rows[0].key.cell==first&&rows[1].key.cell==second;};
    check(v::stain_view_visibility(view,3,true)&&v::stain_view_visibility(view,5,true)&&v::stain_view_visibility(view,6,true)&&v::stain_view_refresh(view)&&expect(3,5),"canonical visible cap excludes hidden cell0 and later6");
    const auto idle=v::stain_view_stats(view);for(uint32_t i=0;i<1000;++i)check(v::stain_view_refresh(view),"unchanged draw state");
    const auto after=v::stain_view_stats(view);check(idle.cell_reads==after.cell_reads&&idle.due_reads==after.due_reads&&idle.revision==after.revision,"zero traversal or upload revision on idle frames");
    check(v::stain_view_visibility(view,0,true)&&v::stain_view_refresh(view)&&expect(0,3),"fog reveal reads actual current marks");
    check(v::stain_view_visibility(view,0,false)&&v::stain_view_refresh(view)&&expect(3,5),"hide suppresses earlier mark and refills canonical suffix");
    check(v::stain_view_visibility(view,7,true)&&stage(7,80)&&v::stain_runtime_commit(runtime,100,1)&&v::stain_view_refresh(view)&&expect(5,6),"same-tick removal and later insertion cannot bypass previously omitted cell6");
    check(f::stain_valid(v::stain_runtime_state(runtime)),"observer index after dense swap removal");
    uint32_t count{};const auto *rows=v::stain_view_rows(view,&count);assets::TexturedMeshVertex vertices[6]{};
    check(rows&&count==2&&v::stain_geometry(content.terrain,catalog,rows[0],100,vertices),"real sloped ground geometry");
    for(const auto &vertex:vertices){float y{};check(v::terrain_sample(content.terrain,vertex.vertex.position[0],vertex.vertex.position[2],&y)&&fabsf(y-vertex.vertex.position[1])<1e-6f,"all vertices lie on actual terrain triangles");}
    check(v::stain_runtime_commit(runtime,1000,1)&&v::stain_view_refresh(view)&&v::stain_view_stats(view).count==0&&f::stain_valid(v::stain_runtime_state(runtime)),"actual wash removes rendered rows and indexed marks");
    v::stain_view_destroy(view);check(!f::stain_observer_bytes(v::stain_runtime_state(runtime)),"observer resources released");
    v::stain_runtime_destroy(runtime);v::map_destroy(world.map);differential();puts("Bounded stain observation, fog, canonical overflow refill, idle no-work, terrain and wash PASS");return 0;
}
