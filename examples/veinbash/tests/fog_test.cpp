#include "simulation/world/fog.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/content.hpp"
#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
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
static void checkpoint(){
    namespace schema=veingine::schema;
    uint16_t costs[9*7];for(auto &cost:costs)cost=1;
    const v::Vision sight{1.1f};const v::Motion motion{1,.2f};const v::Footprint shape{1,1,0};const v::Health hp{100};
    const v::PrefabComponent unit_components[]{{&v::vision_schema,&sight},{&v::motion_schema,&motion},{&v::health_schema,&hp}},
        building_components[]{{&v::footprint_schema,&shape},{&v::health_schema,&hp}};
    const v::PrefabDefinition unit{"unit",unit_components,3},building{"hq",building_components,2};
    const v::PrefabDefinition *units[]{&unit},*buildings[]{&building};
    v::Content c{};c.actors=units;c.actor_count=1;c.buildings=buildings;c.building_count=1;
    c.terrain={9,7,1,costs};c.map_width=9;c.map_depth=7;
    const v::WorldConfig cfg{{16,64,96},1<<20,1<<20};
    v::World source{},target{};check(v::world_create(&source,&c,cfg)&&v::world_create(&target,&c,cfg),"checkpoint actual worlds");
    e::EcsEntity a[2]{},b[2]{},noise{};
    check(e::ecs_spawn(target.ecs,{&target.scene.local,1},&noise)==e::ECS_OK,"candidate unaddressed allocation noise");
    for(uint32_t p=0;p<2;++p)check(v::world_add_player(&source,0,a+p)==e::ECS_OK&&
        v::world_add_player(&target,0,b+p)==e::ECS_OK&&a[p]!=b[p]&&
        v::world_identity(source,a[p])==v::world_identity(target,b[p]),"same portable owner IDs different handles");
    const e::EcsEntity reverse[]{b[1],b[0]};
    veingine::jobs::JobPool restore_pool{};check(veingine::jobs::job_pool_open(&restore_pool,{1,4,1,1,1}).status==veingine::jobs::job_ok,"checkpoint parallel pool");
    auto *f=v::fog_create(source,a,2,1<<20),*g=v::fog_create(target,reverse,2,1<<20,&restore_pool);
    check(f&&g,"reversed candidate player row order");
    auto make=[&](v::World &w,e::EcsEntity owner,float x,float z){
        e::EcsEntity out{};check(v::world_identity_prepare(w,1)&&v::world_spawn_prefab(w,unit,{&w.owner,1},1,&out)==e::ECS_OK,"actual vision prefab");
        v::Owner o{owner};s::Transform t{};t.translation={x,0,z};
        check(e::ecs_set(w.ecs,out,w.owner,&o)==e::ECS_OK&&e::ecs_set(w.ecs,out,w.scene.local,&t)==e::ECS_OK&&
              v::world_identity_publish(w,&out,1),"actual owned actor identity");return out;
    };
    auto move=[](v::World &w,e::EcsEntity actor,float x,float z){auto *t=static_cast<s::Transform *>(e::ecs_get(w.ecs,actor,w.scene.local));t->translation={x,0,z};};
    const auto a0=make(source,a[0],-3,0),a1=make(source,a[1],3,0);
    const auto b0=make(target,b[0],0,0),b1=make(target,b[1],1,2);
    check(v::fog_update(f,source),"historical exploration");
    move(source,a0,-1,-2);move(source,a1,1,2);
    check(v::fog_update(f,source)&&v::fog_update(g,target),"different current visibility");
    check(v::fog_point(f,source,0,-3,0)==v::FOG_EXPLORED&&v::fog_point(f,source,0,-1,-2)==v::FOG_VISIBLE&&
          v::fog_point(f,source,1,-3,0)==v::FOG_UNKNOWN,"history/privacy fixture");
    uint32_t count{};size_t bytes{};
    check(v::fog_checkpoint_size(f,&count,&bytes)&&count==2&&bytes==16,"63 cells use eight bytes per player");
    v::FogCheckpointRow rows[2]{},decoded[2]{};uint8_t bits[16]{};
    check(v::fog_checkpoint_capture(f,source,rows,count,bits,bytes)&&rows[0].player<rows[1].player,"canonical sorted history");
    size_t wire_size{};check(schema::schema_valid(v::fog_checkpoint_schema)&&schema::schema_wire_size(v::fog_checkpoint_schema,&wire_size)&&wire_size==16,"portable metadata schema");
    uint8_t wire[16]{};
    for(uint32_t i=0;i<count;++i)check(schema::schema_wire_encode(v::fog_checkpoint_schema,rows+i,wire,wire_size)&&
        schema::schema_wire_decode(v::fog_checkpoint_schema,wire,wire_size,decoded+i),"metadata shared codec");
    uint8_t before[2][63]{};uint64_t revision[2]{};
    for(uint32_t p=0;p<2;++p){memcpy(before[p],v::fog_cells(g,p),63);revision[p]=v::fog_revision(g,p);}
    auto unchanged=[&]{for(uint32_t p=0;p<2;++p)check(!memcmp(before[p],v::fog_cells(g,p),63)&&revision[p]==v::fog_revision(g,p),"invalid input leaves history/cache revision untouched");};
    check(!v::fog_checkpoint_restore(g,target,1,decoded,1,bits,bytes),"incomplete players rejected");unchanged();
    auto old=decoded[1];decoded[1].player=decoded[0].player;
    check(!v::fog_checkpoint_restore(g,target,1,decoded,count,bits,bytes),"duplicate player rejected");unchanged();
    decoded[1]=old;decoded[1].player=UINT64_MAX;
    check(!v::fog_checkpoint_restore(g,target,1,decoded,count,bits,bytes),"unknown player rejected");unchanged();
    decoded[1]=old;decoded[1].columns=8;
    check(!v::fog_checkpoint_restore(g,target,1,decoded,count,bits,bytes),"wrong dimensions rejected");unchanged();decoded[1]=old;
    bits[7]|=0x80;
    check(!v::fog_checkpoint_restore(g,target,1,decoded,count,bits,bytes),"noncanonical tail bits rejected");unchanged();bits[7]&=0x7f;
    check(!v::fog_checkpoint_restore(g,target,1,decoded,count,bits,bytes-1),"truncated packed history rejected");unchanged();
    check(!v::fog_checkpoint_restore(g,target,NAN,decoded,count,bits,bytes),"invalid actual sight rejected");unchanged();
    check(v::fog_checkpoint_restore(g,target,1,decoded,count,bits,bytes)&&
          v::fog_point(g,target,1,-3,0)==v::FOG_EXPLORED&&v::fog_point(g,target,1,-1,-2)==v::FOG_EXPLORED&&
          v::fog_point(g,target,1,0,0)==v::FOG_VISIBLE&&v::fog_point(g,target,0,-3,0)==v::FOG_UNKNOWN,
          "visible recomputed from actual different candidate actors, historical privacy preserved");
    move(target,b0,-1,-2);
    check(v::fog_checkpoint_restore(g,target,1,decoded,count,bits,bytes),"restore same current actor positions");
    for(uint32_t p=0;p<2;++p)check(!memcmp(v::fog_cells(f,p),v::fog_cells(g,1-p),63),"identical actual per-player history and visibility despite different order");
    v::FogCheckpointRow again[2]{};uint8_t packed[16]{};
    check(v::fog_checkpoint_capture(g,target,again,count,packed,bytes)&&!memcmp(bits,packed,bytes)&&
          rows[0].player==again[0].player&&rows[1].player==again[1].player,"canonical packed roundtrip identical");
    move(source,a0,0,-2);move(target,b0,0,-2);
    check(e::ecs_lock_read(source.ecs),"read-only ECS fog phase");
    check(v::fog_update(f,source,.5f),"actual next sight/weather tick in read-only ECS phase");
    e::ecs_unlock_read(source.ecs);
    check(v::fog_update(g,target,.5f),"actual next sight/weather tick");
    for(uint32_t p=0;p<2;++p)check(!memcmp(v::fog_cells(f,p),v::fog_cells(g,1-p),63),"next visibility and history identical");
    v::fog_destroy(g);v::fog_destroy(f);check(veingine::jobs::job_pool_close(&restore_pool).status==veingine::jobs::job_ok,"checkpoint pool close");v::world_destroy(&target);v::world_destroy(&source);
    (void)b1;puts("Fog checkpoint: packed canonical explored bits, reversed stable player order, recomputed visibility, transactional malformed history rejection PASS");
}
static void parallel_fog(){
    namespace j=veingine::jobs;
    constexpr uint32_t cols=48,rows=36,n=8;
    uint16_t costs[cols*rows];for(auto &cost:costs)cost=1;
    const v::Vision sight{2};const v::Motion motion{1,.2f};const v::Health hp{100};const v::Footprint shape{1,1,0};
    const v::PrefabComponent unit_components[]{{&v::vision_schema,&sight},{&v::motion_schema,&motion},{&v::health_schema,&hp}},
        building_components[]{{&v::footprint_schema,&shape},{&v::health_schema,&hp}};
    const v::PrefabDefinition unit{"unit",unit_components,3},building{"hq",building_components,2};
    const v::PrefabDefinition *units[]{&unit},*buildings[]{&building};
    v::Content c{};c.actors=units;c.actor_count=1;c.buildings=buildings;c.building_count=1;
    c.terrain={cols,rows,1,costs};c.map_width=cols;c.map_depth=rows;
    v::World w{};check(v::world_create(&w,&c,{{32,32,32},1<<20}),"parallel fog world");
    e::EcsEntity owners[2]{},actors[n]{};
    for(auto &owner:owners)check(v::world_add_player(&w,0,&owner)==e::ECS_OK,"parallel owner");
    check(v::world_spawn_prefab(w,unit,{&w.owner,1},n,actors)==e::ECS_OK,"parallel actual emitters");
    for(uint32_t i=0;i<n;++i){const v::Owner data{owners[i&1]};check(e::ecs_set(w.ecs,actors[i],w.owner,&data)==e::ECS_OK,"parallel owner attachment");}
    j::JobPool pool{};check(j::job_pool_open(&pool,{3,16,4,8,128}).status==j::job_ok,"parallel job pool");
    auto *serial=v::fog_create(w,owners,2,1<<20),*parallel=v::fog_create(w,owners,2,1<<20,&pool);
    check(serial&&parallel&&v::fog_bytes(parallel)>v::fog_bytes(serial),"parallel scratch accounted");
    auto *fallback=v::fog_create(w,owners,2,v::fog_bytes(serial),&pool);
    check(fallback&&v::fog_bytes(fallback)==v::fog_bytes(serial),"exact serial budget fallback");
    auto equal=[&](){for(uint32_t i=0;i<2;++i){
        check(!memcmp(v::fog_cells(serial,i),v::fog_cells(parallel,i),cols*rows)&&
              !memcmp(v::fog_cells(serial,i),v::fog_cells(fallback,i),cols*rows)&&
              v::fog_revision(serial,i)==v::fog_revision(parallel,i)&&
              v::fog_revision(serial,i)==v::fog_revision(fallback,i),"bit identical state and revision");
    }};
    const size_t memory=v::fog_bytes(parallel);uint32_t rng=111;
    auto next=[&](){rng=rng*1664525u+1013904223u;return rng;};
    auto update=[&](float scale){
        const bool ok=v::fog_update(serial,w,scale);
        check(v::fog_update(parallel,w,scale)==ok&&v::fog_update(fallback,w,scale)==ok,"parallel return status");
        equal();
    };
    for(unsigned step=0;step<80;++step){
        for(uint32_t i=0;i<n;++i){
            auto *pose=static_cast<s::Transform *>(e::ecs_get(w.ecs,actors[i],w.scene.local));
            pose->translation={float(next()%cols)-cols*.5f+.5f,0,float(next()%rows)-rows*.5f+.5f};
            const float scales[]{.001f,1.f,2.25f,22.f,1e30f};
            const v::Vision range{scales[next()%5]};
            check(e::ecs_set(w.ecs,actors[i],w.vision,&range)==e::ECS_OK,"parallel changing radius");
        }
        update(step%4==0?0.f:step%4==1?.5f:1.f);
        const uint64_t before[]{v::fog_revision(serial,0),v::fog_revision(serial,1)};
        update(step%4==0?0.f:step%4==1?.5f:1.f);
        check(v::fog_revision(serial,0)==before[0]&&v::fog_revision(serial,1)==before[1],"unchanged revision in all modes");
    }
    update(NAN);
    check(e::ecs_despawn(w.ecs,owners[1])==e::ECS_OK,"remove player");update(1);
    check(v::fog_bytes(parallel)==memory,"no per-update scratch allocation");
    // Closing a borrowed pool between updates is serial fallback; the
    // stable pool object itself still outlives all Fog instances.
    check(j::job_pool_close(&pool).status==j::job_ok,"parallel pool close");
    update(.5f);
    v::fog_destroy(fallback);v::fog_destroy(parallel);v::fog_destroy(serial);
    // Reopening the same pool with more participants than allocated scratch
    // must not enter parallel dispatch or wait on unavailable slots.
    check(j::job_pool_open(&pool,{1,8,4,8,128}).status==j::job_ok,"small borrowed pool");
    serial=v::fog_create(w,owners,1,1<<20);parallel=v::fog_create(w,owners,1,1<<20,&pool);
    check(serial&&parallel&&v::fog_bytes(parallel)>v::fog_bytes(serial),"small scratch allocation");
    check(j::job_pool_close(&pool).status==j::job_ok&&j::job_pool_open(&pool,{3,16,4,8,128}).status==j::job_ok,"larger same borrowed pool");
    check(v::fog_update(serial,w)&&v::fog_update(parallel,w)&&
          !memcmp(v::fog_cells(serial,0),v::fog_cells(parallel,0),cols*rows)&&
          v::fog_revision(serial,0)==v::fog_revision(parallel,0),"larger pool exact serial fallback");
    v::fog_destroy(parallel);v::fog_destroy(serial);
    check(j::job_pool_close(&pool).status==j::job_ok,"larger pool close");v::world_destroy(&w);
    puts("Fog parallel rows/columns: bit-identical serial and insufficient-budget fallback, variable and extreme radii, revisions/owner lifetime PASS");
}
// Independent raster on a non-square fractional-cell map. The visible
// rectangle shifts to the opposite corner, collapses to no emitters, then
// covers the entire map. Verify every cell and revision in serial and jobs.
static void bounded_fog_differential(){
    namespace j=veingine::jobs;
    constexpr uint32_t cols=97,rows=61,cells=cols*rows,n=6;
    constexpr float size=.3f;
    uint16_t costs[cells];for(auto &cost:costs)cost=1;
    const v::Vision sight{size};const v::Motion motion{1,.2f};const v::Health hp{100};const v::Footprint shape{1,1,0};
    const v::PrefabComponent unit_components[]{{&v::vision_schema,&sight},{&v::motion_schema,&motion},{&v::health_schema,&hp}},building_components[]{{&v::footprint_schema,&shape},{&v::health_schema,&hp}};
    const v::PrefabDefinition unit{"unit",unit_components,3},building{"hq",building_components,2};
    const v::PrefabDefinition *units[]{&unit},*buildings[]{&building};
    v::Content c{};c.actors=units;c.actor_count=1;c.buildings=buildings;c.building_count=1;c.terrain={cols,rows,size,costs};c.map_width=cols*size;c.map_depth=rows*size;
    v::World w{};check(v::world_create(&w,&c,{{32,32,32},1<<20}),"bounded fog world");
    e::EcsEntity owners[2]{},actors[n]{};for(auto &owner:owners)check(v::world_add_player(&w,0,&owner)==e::ECS_OK,"bounded player");
    check(v::world_spawn_prefab(w,unit,{&w.owner,1},n,actors)==e::ECS_OK,"bounded emitters");
    j::JobPool pool{};check(j::job_pool_open(&pool,{1,8,2,2,1}).status==j::job_ok,"bounded pool");
    auto *serial=v::fog_create(w,owners,2,1<<20),*parallel=v::fog_create(w,owners,2,1<<20,&pool);
    check(serial&&parallel,"bounded instances");const auto bytes=v::fog_bytes(parallel);
    uint8_t expected[2][cells]{};uint64_t revision[]{1,1};uint32_t rng=UINT32_C(0xb7e913a5);uint64_t comparisons=0;
    auto next=[&](){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;};
    const float radii[]{size*.001f,size,nextafterf(size,0),nextafterf(size,INFINITY),size*2.5f,size*9,1e30f};
    for(uint32_t step=0;step<120;++step){
        uint32_t location[n]{},owner_index[n]{};float effective[n]{};bool active[n]{};
        const float weather=step%7==0?0.f:step%7==1?.5f:1.f;
        // Each side alternates between separated small boxes, broad scatter
        // and giant sight. Include overlapping unequal-radius sources.
        for(uint32_t i=0;i<n;++i){
            owner_index[i]=(i+step/12)&1u;const v::Owner data{owners[owner_index[i]]};
            const uint32_t dx=next()%9,dz=next()%7;
            const bool corner=(step/4+owner_index[i])&1u;
            uint32_t x=corner?cols-1-dx:dx,z=corner?rows-1-dz:dz;
            if(step%5==4){x=next()%cols;z=next()%rows;}
            if(i%3==0){x=corner?cols-1:0;z=corner?rows-1:0;}
            location[i]=z*cols+x;float px{},pz{};check(v::map_cell_center(w.map,location[i],&px,&pz),"bounded physical center");
            if(step%13==3&&i==0)px=c.map_width; // outside map: no vision
            s::Transform t{};t.translation={px,0,pz};
            const v::Vision range{radii[(step+next()%6)%7]};const v::Health life{float((step%11==3&&i%2)?0:100)};
            check(e::ecs_set(w.ecs,actors[i],w.owner,&data)==e::ECS_OK&&e::ecs_set(w.ecs,actors[i],w.scene.local,&t)==e::ECS_OK&&
                  e::ecs_set(w.ecs,actors[i],w.vision,&range)==e::ECS_OK&&e::ecs_set(w.ecs,actors[i],w.health,&life)==e::ECS_OK,"bounded mutations");
            active[i]=life.hp>0&&weather>0&&v::map_world_to_cell(w.map,px,pz,location+i);
            effective[i]=float(fmin(double(range.sight)*weather/size,hypot(double(cols),double(rows))));
        }
        if(step==110)check(e::ecs_despawn(w.ecs,owners[1])==e::ECS_OK,"bounded owner removal");
        check(v::fog_update(serial,w,weather)&&v::fog_update(parallel,w,weather),"bounded update");
        for(uint32_t p=0;p<2;++p){bool changed=false;
            for(uint32_t cell=0;cell<cells;++cell){bool visible=false;
                for(uint32_t i=0;i<n;++i)if(active[i]&&owner_index[i]==p&&(p==0||step<110)){
                    const double dx=double(cell%cols)-double(location[i]%cols),dz=double(cell/cols)-double(location[i]/cols),r=effective[i];
                    visible|=dx*dx+dz*dz<=r*r;
                }
                const uint8_t next_state=visible?v::FOG_VISIBLE:expected[p][cell]==v::FOG_UNKNOWN?v::FOG_UNKNOWN:v::FOG_EXPLORED;
                changed|=expected[p][cell]!=next_state;expected[p][cell]=next_state;
                check(v::fog_at(serial,p,cell)==next_state&&v::fog_at(parallel,p,cell)==next_state,"bounded visibility equals independent full raster");++comparisons;
            }
            revision[p]+=changed;check(v::fog_revision(serial,p)==revision[p]&&v::fog_revision(parallel,p)==revision[p],"bounded revision exact");
        }
    }
    check(v::fog_bytes(parallel)==bytes,"bounded unchanged memory");v::fog_destroy(parallel);v::fog_destroy(serial);check(j::job_pool_close(&pool).status==j::job_ok,"bounded pool close");v::world_destroy(&w);
    printf("Fog bounded rectangle: %llu independent serial/parallel cell comparisons, exact revisions\n",(unsigned long long)comparisons);
}
int main(int argc,char **argv){
    if(argc==2&&!strcmp(argv[1],"--scale")){scale();return 0;}
    checkpoint();parallel_fog();bounded_fog_differential();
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
