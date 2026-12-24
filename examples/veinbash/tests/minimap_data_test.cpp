#include "client/ui/minimap_data.hpp"
#include "veingine/assets/binary.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Minimap data: %s\n",label);exit(1);}}
static uint64_t marker_clock(){timespec t{};check(clock_gettime(CLOCK_MONOTONIC,&t)==0,"clock");return uint64_t(t.tv_sec)*1000000000+t.tv_nsec;}
static void direct_marks(const v::TerrainDefinition &t,const v::MinimapMarker *records,size_t count,uint8_t *pixels,size_t bytes,const uint8_t *fog,float memory){
    memset(pixels,0,bytes);for(size_t i=0;i<count;++i){const auto &m=records[i];
        check(v::minimap_stamp(t,pixels,bytes,m.rect,m.rgb,m.priority,m.fog?fog:nullptr,memory),"direct reference stamp");}
}
static void observe(v::MinimapMarkerCache &cache,const v::MinimapMarker *records,size_t count,size_t statics,uint64_t rev,float memory){
    check(statics<=count&&v::minimap_markers_begin(&cache),"observe begin");
    for(size_t i=0;i<statics;++i)check(v::minimap_markers_add(&cache,records[i]),"observe static marker");
    check(v::minimap_markers_static_end(&cache),"static prefix boundary");
    for(size_t i=statics;i<count;++i)check(v::minimap_markers_add(&cache,records[i]),"observe dynamic marker");
    check(v::minimap_markers_end(&cache,rev,memory),"observe complete");
}
static void dirty_marker_semantics(){
    v::TerrainDefinition t{};t.columns=4;t.rows=3;t.cell_size=.7f;
    v::TerrainCellRect cell{};
    check(v::minimap_cell_rect(t,11,&cell)&&cell.x0==3&&cell.z0==2&&cell.x1==4&&cell.z1==3&&
          !v::minimap_cell_rect(t,12,&cell)&&!v::minimap_cell_rect(t,UINT32_MAX,&cell),
          "shared projection/authored cell geometry and bounds");
    check(v::minimap_entity_priority(false,false)<v::minimap_entity_priority(false,true)&&
          v::minimap_entity_priority(false,true)<v::minimap_entity_priority(true,false)&&
          v::minimap_entity_priority(true,true)==UINT8_MAX,"shared marker priority without overflow");
    v::MinimapMarkerCache cache{};check(!v::minimap_markers_init(&cache,8,1)&&v::minimap_markers_init(&cache,8,8*sizeof(v::MinimapMarker)),"explicit record budget");
    uint8_t fog[12]{v::FOG_UNKNOWN,v::FOG_EXPLORED,v::FOG_VISIBLE,v::FOG_VISIBLE,v::FOG_VISIBLE,v::FOG_VISIBLE},actual[48]{},reference[48]{};
    v::MinimapMarker records[]{{{0,0,3,1},{.2f,.4f,.1f},112,true},{{1,0,2,1},{1,.5f,0},160,true},
        {{1,0,3,2},{.1f,.2f,.8f},215,true},{{2,0,3,1},{.8f,.1f,.1f},176,true},{{2,0,3,1},{.1f,.8f,.1f},176,true},{{3,0,4,1},{.8f,.6f,.2f},216,false}};
    auto verify=[&](size_t n,size_t statics,uint64_t rev,float memory){
        observe(cache,records,n,statics,rev,memory);check(cache.dirty,"actual visual change invalidates");
        direct_marks(t,records,n,reference,sizeof(reference),fog,memory);
        check(v::minimap_markers_compose(&cache,t,actual,sizeof(actual),fog)&&!memcmp(actual,reference,sizeof(actual)),"exact bytes including equal-priority overwrite and fog");
        v::minimap_markers_accept(&cache);
    };
    verify(6,3,1,.5f);const auto allocated=cache.capacity,composed=cache.compositions;
    for(uint32_t frame=0;frame<100;++frame){observe(cache,records,6,3,1,.5f);check(!cache.dirty&&cache.compositions==composed&&cache.capacity==allocated,"idle unchanged no compose or growth");}
    // Same-priority order affects pixels; changing the input sequence cannot
    // be missed by set/hash equality even on a shared cell.
    const auto tmp=records[3];records[3]=records[4];records[4]=tmp;verify(6,3,1,.5f);
    records[5].rect={3,1,4,2};verify(6,3,1,.5f); // actor cell crossing
    records[5].rgb[0]=.2f;verify(6,3,1,.5f); // owner/tint
    fog[1]=v::FOG_VISIBLE;verify(6,3,2,.5f); // visibility revision
    verify(6,3,2,.7f); // actual memory dimming input
    for(size_t i=1;i<6;++i)records[i-1]=records[i];
    verify(5,2,2,.7f); // depleted observed footprint removal
    verify(4,2,2,.7f); // dead/despawned actor removal
    observe(cache,records,4,2,2,.7f);check(!cache.dirty,"known unchanged resource and actor records remain idle");
    // A prior pending composition is never cleared by another unchanged scan.
    records[3].priority=240;observe(cache,records,4,2,2,.7f);observe(cache,records,4,2,2,.7f);check(cache.dirty,"dirty retained until upload acknowledged");
    verify(4,2,2,.7f);
    records[0]={{0,0,1,1},{1,0,0},255,false};verify(1,1,3,.7f);
    observe(cache,records,1,1,4,.7f);check(!cache.dirty,"fog-only update irrelevant to exclusively owned marks");
    v::minimap_markers_destroy(&cache);
}
static void marker_benchmark(uint32_t markers,uint32_t columns){
    v::TerrainDefinition t{};t.columns=columns;t.rows=columns;t.cell_size=1;
    const size_t cells=size_t(columns)*columns,bytes=cells*4;
    auto *records=static_cast<v::MinimapMarker *>(malloc(size_t(markers)*sizeof(v::MinimapMarker)));
    auto *pixels=static_cast<uint8_t *>(malloc(bytes)),*previous=static_cast<uint8_t *>(malloc(bytes));
    auto *fog=static_cast<uint8_t *>(malloc(cells));check(records&&pixels&&previous&&fog,"benchmark bounded buffers");
    memset(fog,v::FOG_VISIBLE,cells);
    for(uint32_t i=0;i<markers;++i){const uint32_t x=i%columns,z=i/columns%columns;records[i]={{x,z,x+1,z+1},{.2f,.5f,.8f},176,true};}
    v::MinimapMarkerCache cache{};check(v::minimap_markers_init(&cache,markers,size_t(markers)*sizeof(v::MinimapMarker)),"benchmark record budget");
    const size_t statics=markers/8;observe(cache,records,markers,statics,1,.5f);
    check(v::minimap_markers_compose(&cache,t,previous,bytes,fog),"initial actual compose");v::minimap_markers_accept(&cache);
    constexpr uint32_t frames=32;uint64_t direct_ns=0,cached_ns=0;
    for(uint32_t frame=0;frame<frames;++frame){const auto start=marker_clock();direct_marks(t,records,markers,pixels,bytes,fog,.5f);
        check(!memcmp(pixels,previous,bytes),"direct idle image identical");direct_ns+=marker_clock()-start;
        const auto begin=marker_clock();observe(cache,records,markers,statics,1,.5f);check(!cache.dirty,"idle cached skip full compose/compare");cached_ns+=marker_clock()-begin;
    }
    check(cache.compositions==1&&cache.observed_records==uint64_t(markers)*(frames+1),"no idle recomposition or raster scan");
    printf("Minimap %u records %u² cells, %u idle frames: direct %.3fms/frame cached %.3fms/frame, full compositions %u→0 after initial, cache %zuB\n",markers,columns,frames,double(direct_ns)/frames/1e6,double(cached_ns)/frames/1e6,frames,cache.capacity*sizeof(v::MinimapMarker));
    v::minimap_markers_destroy(&cache);free(records);free(pixels);free(previous);free(fog);
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--marks-bench")){marker_benchmark(128,128);marker_benchmark(100000,512);return 0;}
    dirty_marker_semantics();
    // Rectangular fractional-metre cells catch off-by-one density rounding; the
    // minimap always shares the authoritative cell dimensions and exact roads.
    v::Content c{};uint16_t costs[12]{};for(auto &cost:costs)cost=1;
    float heights[20]{};for(unsigned z=0;z<4;++z)for(unsigned x=0;x<5;++x)heights[z*5+x]=float(x)*.125f;
    c.terrain={4,3,.7f,costs,heights,2,false,0,nullptr,0};
    check(v::terrain_dimensions(4,3,.7f,nullptr,&c.map_width,&c.map_depth),"geometry");
    v::ClientPalette p{};const float ground[]{.4f,.5f,.3f},rough[]{.5f,.4f,.3f},blocked[]{.1f,.1f,.1f},road[]{.8f,.6f,.2f},obstacle[]{.05f,.15f,.05f},water[]{.1f,.3f,.8f};
    memcpy(p.ground,ground,12);memcpy(p.rough,rough,12);memcpy(p.blocked,blocked,12);memcpy(p.map_path,road,12);memcpy(p.map_obstacle,obstacle,12);
    uint8_t *base{};size_t bytes{};
    check(v::minimap_base_data(c,p,water,56,&base,&bytes)&&bytes==56&&a::read_u32_le(base)==4&&a::read_u32_le(base+4)==3,"native exact dimensions under byte budget");
    check(base[8]<base[8+3*4],"actual heightfield elevation relief differs across equal-cost ground");
    const uint8_t old_height=base[8+3*4];free(base);base=nullptr;
    c.terrain.heights=nullptr;
    check(v::minimap_base_data(c,p,water,56,&base,&bytes)&&base[8]==base[8+3*4]&&old_height!=base[8+3*4],"flat ground removes height contrast");free(base);base=nullptr;
    // Same exact path geometry as terrain control map; objects use the actual
    // simulation footprint bounds. Finite resource excluded from static base.
    const v::MapPath path{-.9f,0,.9f,0,.7f,1};c.paths=&path;c.path_count=1;
    const v::MapObject objects[]{{"stone",-.95f,-.7f,0,1,.25f,.25f},
                                 {"tree",.95f,-.7f,0,1,.25f,.25f,"timber"}};
    c.objects=objects;c.object_count=2;
    check(v::minimap_base_data(c,p,water,56,&base,&bytes),"paths and object footprint");
    const auto *pixels=base+8;
    check(pixels[4*4]>pixels[3*4],"real capsule appears in row along road");
    check(pixels[0]==13&&pixels[1]==38,"static footprint visible");
    check(pixels[3*4]>20,"finite resource footprint excluded from immutable base");free(base);base=nullptr;
    // Real bridge cell raster supersedes flooded water.
    float flooded[20]{};for(auto &h:flooded)h=-1;
    c.objects=nullptr;c.object_count=0;c.paths=nullptr;c.path_count=0;
    c.terrain.heights=flooded;c.terrain.water_enabled=true;c.terrain.water_level=0;
    for(auto &cost:costs)cost=0;
    const v::BridgeDef bridge{1,1,3,2,.5f,1,true};c.terrain.bridges=&bridge;c.terrain.bridge_count=1;costs[5]=costs[6]=1;
    check(v::minimap_base_data(c,p,water,56,&base,&bytes),"water/deck");
    check(base[8+2]>base[8]&&base[8+5*4]>base[8+5*4+2],"water blue and deck actual path color");free(base);
    // Fog-aware live marker helper respects unknown/explored/visible and priority.
    uint8_t marks[48]{},fog[12]{};fog[1]=v::FOG_EXPLORED;fog[2]=v::FOG_VISIBLE;
    const float resource[]{1,.5f,0};v::TerrainCellRect region{0,0,3,1};
    check(v::minimap_stamp(c.terrain,marks,sizeof(marks),region,resource,160,fog,.5f)&&
          marks[3]==0&&marks[4]==128&&marks[7]==160&&marks[8]==255&&marks[11]==160,"unknown omitted; explored muted; visible exact marker");
    check(v::minimap_stamp(c.terrain,marks,sizeof(marks),region,water,100,fog,.5f)&&marks[8]==255,"lower priority never overwrites");
    check(v::minimap_stamp(c.terrain,marks,sizeof(marks),region,water,240,nullptr,.5f)&&marks[3]==240&&marks[2]==204,"owned full footprint always known");
    check(!v::minimap_stamp(c.terrain,marks,sizeof(marks)-1,region,water,240,nullptr,.5f),"reject undersized marker storage");
    puts("Minimap: real heightfield, exact path/deck/footprint, fog-aware marker priority PASS");
}
