#include "simulation/actors/actors.hpp"
#include "simulation/actors/mobility.hpp"
#include "simulation/economy/inventory.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
namespace v=veingine::examples::veinbash;namespace e=veingine::ecs;
#define CHECK(test) do{if(!(test)){fprintf(stderr,"Mobility scale line %d: %s\n",__LINE__,#test);return 1;}}while(0)
namespace {
uint64_t clock_ns(){timespec t{};if(clock_gettime(CLOCK_MONOTONIC,&t)!=0)abort();return uint64_t(t.tv_sec)*1000000000+uint64_t(t.tv_nsec);}
}
int main(int argc,char **argv){
    CHECK(argc==2);char *end{};const unsigned long parsed=strtoul(argv[1],&end,10);
    CHECK(end&&!*end&&parsed&&parsed<=100000);const uint32_t count=uint32_t(parsed);
    // Synthetic but real authored native world, not a graphics/network claim.
    constexpr uint32_t cols=400;const uint32_t rows=(count+cols-1)/cols+4;
    char source[4096]{};
    const int bytes=snprintf(source,sizeof(source),R"lua(
local w,h=%u,%u local costs={} for i=1,w*h do costs[i]=1 end
return {version=3,prefabs={
{id="walker",components={identity={name="Walker"},motion={speed=2,radius=.35},inventory_capacity={units=4,mass_kg=4},locomotion_profile={key="load"}}},
{id="hall",components={identity={name="Hall"},footprint={width=1,depth=1}}},
{id="cargo",components={identity={name="Cargo"},item_mass={unit_mass=2}}}},
map={columns=w,rows=h,cell_size=1,costs=costs,starts={{id="home",building="hall",x=-w/2+1,z=-h/2+1}}}}
)lua",cols,rows);
    CHECK(bytes>0&&size_t(bytes)<sizeof(source));
    v::Content c{};char error[512]{};
    CHECK(v::content_load(&c,source,size_t(bytes),{1000000,64u<<20,64u<<20,sizeof(source),20000000},error,sizeof(error)));
    v::World w{};CHECK(v::world_create(&w,&c,{{count+8,64,64},16u<<20}));
    constexpr v::LocomotionPoint curve[]{{0,1},{.5f,.75f},{1,0}};
    const v::LocomotionProfileDef policy{"load",curve,3};CHECK(v::mobility_configure(w,{&policy,1,16u<<20}));
    auto *stock=v::inventory_create(w.ecs,&c,{count+1,4,32u<<20},w.owner,w.inventory_capacity,&w);
    auto *actors=v::actors_create(&w,{count,1,16u<<20,64});
    e::EcsEntity owner{};CHECK(stock&&actors&&v::mobility_bind_inventory(w,stock)&&v::world_add_player(&w,0,&owner)==e::ECS_OK);
    auto *spawns=static_cast<v::ActorSpawn *>(calloc(count,sizeof(v::ActorSpawn)));
    auto *ids=static_cast<e::EcsEntity *>(calloc(count,sizeof(e::EcsEntity)));CHECK(spawns&&ids);
    for(uint32_t i=0;i<count;++i)spawns[i]={owner,0,-float(cols)*.5f+float(i%cols)+.5f,-float(rows)*.5f+float(i/cols)+2.5f};
    CHECK(v::actors_spawn(actors,spawns,count,ids)==v::ACTORS_OK);
    uint32_t resource{};CHECK(v::content_find_resource(c,"cargo",&resource));
    for(uint32_t i=0;i<count;++i)CHECK(v::inventory_attach(stock,ids[i],owner,{4,4})==v::INVENTORY_OK&&
        v::inventory_seed(stock,owner,ids[i],{resource,1})==v::INVENTORY_OK);
    const auto before=v::mobility_stats(w);CHECK(before.dirty==count&&!before.recomputed);
    uint64_t start=clock_ns();CHECK(v::mobility_flush(w));const auto first=clock_ns()-start;
    CHECK(v::mobility_stats(w).recomputed==count&&v::mobility_stats(w).dirty==0);
    for(uint32_t i=0;i<count;++i)CHECK(v::world_effective_speed(w,ids[i])==1.5f);
    v::inventory_finish_bootstrap(stock);
    uint64_t samples[9]{};
    for(uint32_t i=0;i<9;++i){start=clock_ns();CHECK(v::actors_tick(actors,1.f/60));samples[i]=clock_ns()-start;}
    for(uint32_t i=1;i<9;++i){const auto value=samples[i];uint32_t j=i;while(j&&samples[j-1]>value){samples[j]=samples[j-1];--j;}samples[j]=value;}
    CHECK(v::mobility_stats(w).recomputed==count&&!v::mobility_stats(w).dirty);
    const v::ResourceAmount term{resource,1};
    start=clock_ns();for(uint32_t i=0;i<count;++i)CHECK(v::inventory_convert(stock,owner,ids[i],&term,1,nullptr,0)==v::INVENTORY_OK);
    const auto writes=clock_ns()-start;CHECK(v::mobility_stats(w).dirty==count);
    start=clock_ns();CHECK(v::mobility_flush(w));const auto second=clock_ns()-start;
    const auto after=v::mobility_stats(w);
    CHECK(after.recomputed==2*uint64_t(count)&&after.allocated_bytes==before.allocated_bytes&&!after.dirty);
    for(uint32_t i=0;i<count;++i)CHECK(v::world_effective_speed(w,ids[i])==2);
    CHECK(v::inventory_integrity(stock));
    printf("Mobility native %u actors: dirty bootstrap %.3f ms, %u actual inventory commits %.3f ms, dirty refresh %.3f ms, idle movement p50 %.3f ms; queue/index/profile %zu bytes, ECS cache %zu bytes; zero idle recomputes PASS\n",
        count,first/1e6,count,writes/1e6,second/1e6,samples[4]/1e6,after.allocated_bytes,size_t(count)*sizeof(v::EffectiveMotion));
    free(ids);free(spawns);v::actors_destroy(actors);v::inventory_destroy(stock);v::world_destroy(&w);v::content_destroy(&c);
}
