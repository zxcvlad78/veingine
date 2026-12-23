#include "simulation/world/fog.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
namespace v=veingine::examples::veinbash;
namespace e=veingine::ecs;
namespace s=veingine::scene;
static void check(bool ok,const char *label){if(!ok){fprintf(stderr,"Fog: %s\n",label);exit(1);}}
static double milliseconds(){
    timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);
    return double(t.tv_sec)*1e3+double(t.tv_nsec)*1e-6;
}
static void scale(){
    constexpr uint32_t cols=512,rows=512,n=100000;
    auto *costs=static_cast<uint16_t *>(malloc(size_t(cols)*rows*sizeof(uint16_t)));
    auto *entities=static_cast<e::EcsEntity *>(malloc(n*sizeof(e::EcsEntity)));
    check(costs&&entities,"scale arrays");for(uint32_t i=0;i<cols*rows;++i)costs[i]=1;
    const v::Vision sight{16},hq_sight{3};const v::Motion motion{1,.2f};const v::Footprint shape{1,1,0};const v::Health hp{100};
    const v::PrefabComponent unit_components[]{{&v::vision_schema,&sight},{&v::motion_schema,&motion},{&v::health_schema,&hp}},building_components[]{{&v::vision_schema,&hq_sight},{&v::footprint_schema,&shape},{&v::health_schema,&hp}};
    const v::PrefabDefinition unit{"unit",unit_components,3},building{"hq",building_components,3};
    const v::PrefabDefinition *units[]{&unit},*buildings[]{&building};
    v::Content c{};c.actors=units;c.actor_count=1;c.buildings=buildings;c.building_count=1;c.terrain={cols,rows,2,costs};
    c.map_width=cols*2;c.map_depth=rows*2;
    v::World w{};check(v::world_create(&w,&c,{{n+2,32,32},64<<20}),"scale world");
    e::EcsEntity owners[2]{};for(auto &owner:owners)check(v::world_add_player(&w,0,&owner)==e::ECS_OK,"scale owner");
    check(v::world_spawn_prefab(w,unit,{&w.owner,1},n,entities)==e::ECS_OK,"100k ECS sources");
    auto *f=v::fog_create(w,owners,2,16<<20);check(f,"scale fog");
    for(uint32_t i=0;i<n;++i){
        const uint32_t x=i%cols,z=i/cols;v::Owner a{owners[i&1]};
        s::Transform t{};t.translation={float(x*2+1)-cols,float(0),float(z*2+1)-rows};
        check(e::ecs_set(w.ecs,entities[i],w.owner,&a)==e::ECS_OK&&e::ecs_set(w.ecs,entities[i],w.scene.local,&t)==e::ECS_OK,"scale components");
    }
    const auto bytes=v::fog_bytes(f);double changed=milliseconds();check(v::fog_update(f,w),"scale first update");changed=milliseconds()-changed;
    double stable=milliseconds();for(int i=0;i<10;++i)check(v::fog_update(f,w),"stationary scale");stable=(milliseconds()-stable)/10;
    for(uint32_t i=0;i<n;++i){auto *t=static_cast<s::Transform *>(e::ecs_get(w.ecs,entities[i],w.scene.local));t->translation.z+=2;}
    double moved=milliseconds();check(v::fog_update(f,w),"scale moving");moved=milliseconds()-moved;
    uint32_t visible=0,remembered=0;
    for(uint32_t i=0;i<cols*rows;++i){const auto state=v::fog_at(f,0,i);visible+=state==v::FOG_VISIBLE;remembered+=state==v::FOG_EXPLORED;}
    check(visible>0&&v::fog_at(f,0,cols*rows-1)==v::FOG_UNKNOWN&&v::fog_bytes(f)==bytes,"scale visibility and stable memory");
    printf("Fog synthetic 100k ECS sources / 512x512 x 2 players: first %.3f ms, unchanged mean %.3f ms, moved %.3f ms, %zu bytes, player0 visible %u remembered %u\n",changed,stable,moved,bytes,visible,remembered);
    v::fog_destroy(f);v::world_destroy(&w);free(entities);free(costs);
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--scale")){scale();return 0;}
    uint16_t costs[12*8];for(auto &x:costs)x=1;
    v::Vision sight{2},scout_sight{3};const v::Vision hq_sight{3};const v::Motion motion{1,.2f};const v::Footprint shape{1,1,0};const v::Health hp{100};
    const v::PrefabComponent unit_components[]{{&v::vision_schema,&sight},{&v::motion_schema,&motion},{&v::health_schema,&hp}},scout_components[]{{&v::vision_schema,&scout_sight},{&v::motion_schema,&motion},{&v::health_schema,&hp}},building_components[]{{&v::vision_schema,&hq_sight},{&v::footprint_schema,&shape},{&v::health_schema,&hp}};
    const v::PrefabDefinition unit{"unit",unit_components,3},scout{"scout",scout_components,3},building{"hq",building_components,3};
    const v::PrefabDefinition *units[]{&unit,&scout},*buildings[]{&building};
    v::Content c{};c.actors=units;c.actor_count=2;c.buildings=buildings;c.building_count=1;c.terrain={12,8,1,costs};
    c.map_width=12;c.map_depth=8;
    v::World w{};check(v::world_create(&w,&c,{{32,32,32},1<<20}),"world");
    e::EcsEntity owners[2]{};
    for(auto &owner:owners)check(v::world_add_player(&w,0,&owner)==e::ECS_OK,"player");
    check(!v::fog_create(w,owners,2,1),"budget rejection");
    const e::EcsEntity duplicate[]{owners[0],owners[0]};check(!v::fog_create(w,duplicate,2,1<<20),"duplicate owner rejection");
    auto *fog=v::fog_create(w,owners,2,1<<20);check(fog&&v::fog_bytes(fog)>0,"fog allocation");
    auto make=[&](e::EcsEntity owner,float x,float z,uint32_t definition=0){
        e::EcsEntity a{};check(v::world_spawn_prefab(w,*units[definition],{&w.owner,1},1,&a)==e::ECS_OK,"spawn actor");
        v::Owner data{owner};s::Transform t{};t.translation={x,0,z};
        check(e::ecs_set(w.ecs,a,w.owner,&data)==e::ECS_OK&&e::ecs_set(w.ecs,a,w.scene.local,&t)==e::ECS_OK,"actor components");
        return a;
    };
    auto a=make(owners[0],-4.5f,-.5f);auto b=make(owners[1],4.5f,-.5f);
    check(v::fog_update(fog,w),"first update");
    auto at=[&](uint32_t p,float x,float z){return v::fog_point(fog,w,p,x,z);};
    check(at(0,-4.5f,-.5f)==v::FOG_VISIBLE&&at(0,-2.5f,-.5f)==v::FOG_VISIBLE&&at(0,-2.5f,1.5f)==v::FOG_UNKNOWN,"disk boundary");
    check(at(1,-4.5f,-.5f)==v::FOG_UNKNOWN&&at(0,4.5f,-.5f)==v::FOG_UNKNOWN&&at(1,4.5f,-.5f)==v::FOG_VISIBLE,"owner isolation");
    check(!v::fog_update(fog,w,NAN)&&v::fog_update(fog,w,.5f)&&
          at(0,-2.5f,-.5f)==v::FOG_EXPLORED&&at(0,-4.5f,-.5f)==v::FOG_VISIBLE,
          "weather/night shrinks authoritative sight and preserves exploration");
    check(v::fog_update(fog,w,1)&&at(0,-2.5f,-.5f)==v::FOG_VISIBLE,"clear daylight restores sight");
    const auto rev=v::fog_revision(fog,0),memory=v::fog_bytes(fog);
    check(v::fog_update(fog,w)&&v::fog_revision(fog,0)==rev,"unchanged revision");
    auto *t=static_cast<s::Transform *>(e::ecs_get(w.ecs,a,w.scene.local));t->translation.x=.5f;
    check(v::fog_update(fog,w)&&at(0,-4.5f,-.5f)==v::FOG_EXPLORED&&at(0,.5f,-.5f)==v::FOG_VISIBLE,"movement retains history");
    check(at(0,6.f,0)==v::FOG_UNKNOWN&&v::fog_bytes(fog)==memory,"bounds and stable memory");
    auto *actor=static_cast<v::Health *>(e::ecs_get(w.ecs,a,w.health));actor->hp=0;
    check(v::fog_update(fog,w)&&at(0,.5f,-.5f)==v::FOG_EXPLORED&&at(1,4.5f,-.5f)==v::FOG_VISIBLE,"dead actor ceases vision");
    e::EcsEntity h{};check(v::world_place_headquarters(&w,owners[0],-3.5f,2.5f,&h)==v::PLACEMENT_OK,"HQ");
    check(v::fog_update(fog,w)&&at(0,-3.5f,2.5f)==v::FOG_VISIBLE&&at(1,-3.5f,2.5f)==v::FOG_UNKNOWN,"finished building vision");
    auto *hq=static_cast<v::ConstructionState *>(e::ecs_get(w.ecs,h,w.construction_state));hq->finished=false;
    check(v::fog_update(fog,w)&&at(0,-3.5f,2.5f)==v::FOG_EXPLORED,"unfinished building no vision");
    // Distinct radii in the same and neighboring cells, compare every
    // cell against an independent brute-force circle raster on each move.
    static_cast<v::Health *>(e::ecs_get(w.ecs,a,w.health))->hp=10;
    auto d=make(owners[0],0.5f,0.5f,1);
    uint8_t remembered[96]{};
    for(uint32_t i=0;i<96;++i)remembered[i]=v::fog_at(fog,0,i)!=v::FOG_UNKNOWN;
    uint32_t rng=91;
    auto next=[&](){rng=rng*1664525u+1013904223u;return rng;};
    for(unsigned step=0;step<100;++step){
        const uint32_t x0=next()%12,z0=next()%8,x1=next()%12,z1=next()%8;
        auto *t0=static_cast<s::Transform *>(e::ecs_get(w.ecs,a,w.scene.local));t0->translation={float(x0)-5.5f,0,float(z0)-3.5f};
        auto *t1=static_cast<s::Transform *>(e::ecs_get(w.ecs,d,w.scene.local));t1->translation={float(x1)-5.5f,0,float(z1)-3.5f};
        sight.sight=float(next()%10+1)*.37f;scout_sight.sight=float(next()%12+1)*.29f;
        check(e::ecs_set(w.ecs,a,w.vision,&sight)==e::ECS_OK&&e::ecs_set(w.ecs,d,w.vision,&scout_sight)==e::ECS_OK,"runtime vision mutation");
        check(v::fog_update(fog,w),"randomized transform");
        for(uint32_t i=0;i<96;++i){
            const double x=i%12,z=i/12,dx0=x-x0,dz0=z-z0,dx1=x-x1,dz1=z-z1;
            const double r0=double(sight.sight)*sight.sight,r1=double(scout_sight.sight)*scout_sight.sight;
            const bool visible=dx0*dx0+dz0*dz0<=r0||dx1*dx1+dz1*dz1<=r1;
            const auto expected=visible?v::FOG_VISIBLE:remembered[i]?v::FOG_EXPLORED:v::FOG_UNKNOWN;
            check(v::fog_at(fog,0,i)==expected,"distance transform equals brute-force circles");
            remembered[i]|=visible;
        }
    }
    check(e::ecs_despawn(w.ecs,owners[1])==e::ECS_OK&&v::fog_update(fog,w)&&at(1,4.5f,-.5f)==v::FOG_EXPLORED,"removed owner ceases vision");
    (void)b;v::fog_destroy(fog);v::world_destroy(&w);
    puts("Fog visibility, exploration, ownership, budget, revision PASS");
}
