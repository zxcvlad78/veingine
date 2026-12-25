#include "simulation/actors/mobility.hpp"
#include "simulation/match/match_save.hpp"
#include "simulation/match/match_world_checkpoint.hpp"
#include "simulation/surface/stain_checkpoint.hpp"
#include "simulation/surface/stain_runtime.hpp"
#include "simulation/economy/inventory_checkpoint.hpp"
#include "simulation/economy/logistics_checkpoint.hpp"
#include "simulation/economy/construction_checkpoint.hpp"
#include "simulation/economy/recruitment_checkpoint.hpp"
#include "simulation/actors/movement_checkpoint.hpp"
#include "simulation/order_checkpoint.hpp"
#include "simulation/combat_checkpoint.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/content.hpp"
#include "veingine/assets/binary.hpp"
#include "veingine/assets/file.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/ecs/query.hpp"
#include "veingine/ecs/component.hpp"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
namespace veingine::examples::veinbash {
namespace {
constexpr uint8_t magic[]{'V','N','G','M','A','T','C','H'};
constexpr uint32_t legacy_version=1,stain_version=2,physical_version=3,grid_version=4;
constexpr size_t header_size=48,section_size=24;
enum Section:uint32_t { HEADER,PLAYERS,WORLD,ENTITIES,LINKS,COSTS,INVENTORY,MOVEMENT,LOGISTICS,RECIPES,CONSTRUCTION,RECRUITMENT,COMBAT,ORDERS,ENVIRONMENT,FOG_ROWS,FOG_BITS,COUNTERS,STAIN_CLOCK,STAIN_ROWS,SECTION_COUNT };
constexpr uint32_t legacy_sections=STAIN_CLOCK,stain_sections=SECTION_COUNT; // exact previous v1 IDs and bytes
struct Counters {uint64_t issued{},appearance{},ticket{},logistics_tick{};uint32_t remaining{};};
using schema::Property;using schema::PropertyType;
#define FIELD(n,t) {#n,#n,PropertyType::t,offsetof(Counters,n),0}
constexpr Property counter_fields[]{FIELD(issued,u64),FIELD(appearance,u64),FIELD(ticket,u64),FIELD(logistics_tick,u64),FIELD(remaining,u32)};
#undef FIELD
const schema::Schema counter_schema{"veinbash.save.counters","Authoritative cursors",counter_fields,nullptr,{sizeof(Counters),alignof(Counters),ecs::ECS_ARCHETYPE},5,false};
const schema::Schema *const schemas[SECTION_COUNT]{&match_checkpoint_header_schema,&match_checkpoint_player_schema,nullptr,&match_world_entity_schema,&world_save_link_schema,nullptr,&inventory_checkpoint_schema,&movement_checkpoint_schema,&logistics_checkpoint_schema,&recipe_checkpoint_schema,&construction_checkpoint_schema,&recruitment_checkpoint_schema,&combat_checkpoint_schema,&order_checkpoint_schema,&environment_checkpoint_schema,&fog_checkpoint_schema,nullptr,&counter_schema,&stain_clock_schema,&stain_record_schema};
using assets::read_u32_le;using assets::write_u32_le;
uint64_t u64(const uint8_t *p){return uint64_t(read_u32_le(p))|(uint64_t(read_u32_le(p+4))<<32);}
void put64(uint8_t *p,uint64_t v){write_u32_le(p,uint32_t(v));write_u32_le(p+4,uint32_t(v>>32));}
const schema::Schema *section_schema(Section id,bool physical,uint32_t count,bool grid=false){
    if(grid&&id==INVENTORY)return &grid_inventory_checkpoint_schema;
    if(physical&&id==INVENTORY)return &physical_inventory_checkpoint_schema;
    if(physical&&id==LOGISTICS&&count)return &physical_logistics_checkpoint_schema;
    return schemas[id];
}
struct Buffer {uint8_t *data{};size_t size{},capacity{};bool physical{},grid{};};
struct Scratch {uint8_t *data{};size_t used{},capacity{};};
template<class T> T *allocate(Scratch &s,size_t count){
    const size_t padding=(alignof(T)-s.used%alignof(T))%alignof(T);
    if(padding>s.capacity-s.used||count>(s.capacity-s.used-padding)/sizeof(T))return nullptr;
    auto *v=reinterpret_cast<T *>(s.data+s.used+padding);s.used+=padding+count*sizeof(T);
    for(size_t i=0;i<count;++i)v[i]=T{};
    return v;
}
uint8_t *reserve(Buffer &b,size_t n){
    if(n>b.capacity-b.size)return nullptr;
    auto *p=b.data+b.size;b.size+=n;return p;
}
bool begin(Buffer &b,Section id,uint32_t count,size_t bytes,uint8_t **out){
    auto *h=reserve(b,section_size);if(!h)return false;
    const auto *descriptor=section_schema(id,b.physical,count,b.grid);
    write_u32_le(h,id);write_u32_le(h+4,count);put64(h+8,descriptor?schema::schema_wire_signature(*descriptor):0);put64(h+16,bytes);
    *out=reserve(b,bytes);return *out!=nullptr;
}
template<class T> bool emit(Buffer &b,Section id,const T *rows,uint32_t n){
    const auto &s=*section_schema(id,b.physical,n,b.grid);size_t width{};uint8_t *p{};
    if(!schema::schema_wire_size(s,&width)||(!width)||n>SIZE_MAX/width||!begin(b,id,n,size_t(n)*width,&p))return false;
    for(uint32_t i=0;i<n;++i)if(!schema::schema_value_valid(s,rows+i)||!schema::schema_wire_encode(s,rows+i,p+size_t(i)*width,width))return false;
    return true;
}
struct Slice {const uint8_t *data{};size_t bytes{};uint32_t count{};};
bool parse(const Buffer &b,Slice (&out)[SECTION_COUNT],uint32_t limit,uint32_t sections){
    if(sections!=legacy_sections&&sections!=SECTION_COUNT)return false;
    size_t cursor=header_size;
    for(uint32_t i=0;i<sections;++i){
        if(section_size>b.size-cursor)return false;
        const auto *h=b.data+cursor;cursor+=section_size;
        const uint32_t n=read_u32_le(h+4);const uint64_t len=u64(h+16);
        const auto *descriptor=section_schema(Section(i),b.physical,n,b.grid);
        if(read_u32_le(h)!=i||u64(h+8)!=(descriptor?schema::schema_wire_signature(*descriptor):0)||len>b.size-cursor||n>limit)return false;
        if(descriptor){size_t width{};if(!schema::schema_wire_size(*descriptor,&width)||!width||n>SIZE_MAX/width||len!=size_t(n)*width)return false;}
        out[i]={b.data+cursor,size_t(len),n};cursor+=size_t(len);
    }
    return cursor==b.size&&out[HEADER].count==1&&out[COUNTERS].count==1&&out[ENVIRONMENT].count==1&&
        out[WORLD].count==out[ENTITIES].count&&uint64_t(out[COSTS].count)*2<=SIZE_MAX&&out[COSTS].bytes==size_t(out[COSTS].count)*2&&out[FOG_BITS].count==out[FOG_ROWS].count&&
        (sections==legacy_sections||out[STAIN_CLOCK].count==1||(b.physical&&!out[STAIN_CLOCK].count&&!out[STAIN_ROWS].count));
}
template<class T> T *decode(Scratch &s,Section id,const Slice &v,bool physical=false,bool grid=false){
    auto *rows=allocate<T>(s,v.count);if(!rows)return nullptr;
    size_t width{};const auto &sc=*section_schema(id,physical,v.count,grid);
    if(!schema::schema_wire_size(sc,&width))return nullptr;
    for(uint32_t i=0;i<v.count;++i)if(!schema::schema_wire_decode(sc,v.data+size_t(i)*width,width,rows+i)||!schema::schema_value_valid(sc,rows+i))return nullptr;
    return rows;
}
uint32_t cap(uint64_t n,MatchSaveLimits l){return n>l.rows?l.rows:uint32_t(n);}
bool capture(const MatchRuntime &m,Buffer &b,Scratch &s,MatchSaveLimits l,uint64_t fingerprint){
    MatchCheckpointHeader h{};Counters c{};
    const uint32_t n=ecs::ecs_entity_count(m.world.ecs),entities=cap(n,l),cells=map_cell_count(m.world.map);
    auto *players=allocate<MatchCheckpointPlayer>(s,m.player_count);
    if(!players||m.player_count>l.rows||cells>l.rows||uint64_t(cells)*2>SIZE_MAX||n>l.rows||!match_checkpoint_collect(m,&h,players,m.player_count)||
       !emit(b,HEADER,&h,1)||!emit(b,PLAYERS,players,m.player_count))return false;
    s.used=0;
    auto *meta=allocate<MatchWorldEntityRow>(s,entities);auto *ids=allocate<ecsdb::SnapshotEntity>(s,entities);auto *cost=allocate<uint16_t>(s,cells);
    if(!meta||!ids||!cost||b.capacity-b.size<section_size)return false;
    auto *wh=reserve(b,section_size);uint32_t actual{};size_t written{};
    if(!match_world_checkpoint_capture(m,fingerprint,meta,ids,entities,&actual,&c.issued,cost,cells,b.data+b.size,b.capacity-b.size,&written,s.capacity-s.used))return false;
    write_u32_le(wh,WORLD);write_u32_le(wh+4,actual);put64(wh+8,0);put64(wh+16,written);b.size+=written;
    if(!emit(b,ENTITIES,meta,actual))return false;
    auto *links=allocate<WorldSaveLink>(s,entities);uint32_t lc{};
    if(!links||!world_save_links_collect(m.world,links,entities,&lc)||!emit(b,LINKS,links,lc))return false;
    uint8_t *cost_wire{};if(!begin(b,COSTS,cells,size_t(cells)*2,&cost_wire))return false;
    for(uint32_t i=0;i<cells;++i){const uint16_t v=cost[i];cost_wire[2*size_t(i)]=uint8_t(v);cost_wire[2*size_t(i)+1]=uint8_t(v>>8);}
    s.used=0;uint32_t count{};
    const auto *ledger=logistics_inventory(m.logistics);const auto stats=inventory_stats(ledger);
    const uint32_t ic=cap(uint64_t(n)*2+stats.used_stacks+stats.used_equipment+stats.used_instances+(b.physical?stats.used_ground_stacks:0)+(b.grid?1u:0u),l);
    auto *inventory=allocate<InventoryCheckpointRow>(s,ic);
    if(!inventory||!inventory_checkpoint_collect(ledger,m.world,inventory,ic,&count)||!emit(b,INVENTORY,inventory,count))return false;
#define CAPTURE(T,id,fn,...) do{s.used=0;auto *r=allocate<T>(s,entities);if(!r||!fn(__VA_ARGS__,r,entities,&count)||!emit(b,id,r,count))return false;}while(0)
    s.used=0;auto *movement=allocate<MovementCheckpointRow>(s,entities);
    if(!movement||!movement_checkpoint_collect(m.actors,movement,entities,&count,&c.appearance)||!emit(b,MOVEMENT,movement,count))return false;
    s.used=0;uint32_t tc{},rc{};
    if(!logistics_checkpoint_size(m.logistics,&tc,&rc)||tc>l.rows||rc>l.rows)return false;
    auto *tasks=allocate<LogisticsCheckpointRow>(s,tc);auto *recipes=allocate<RecipeCheckpointRow>(s,rc);uint32_t captured_recipes{};
    if(!tasks||!recipes||!logistics_checkpoint_collect(m.logistics,tasks,tc,&count,recipes,rc,&captured_recipes,&c.logistics_tick)||
       count!=tc||captured_recipes!=rc||c.logistics_tick!=h.tick||!emit(b,LOGISTICS,tasks,count)||!emit(b,RECIPES,recipes,rc))return false;
    s.used=0;auto *sites=allocate<ConstructionCheckpointRow>(s,entities);
    if(!sites||!construction_checkpoint_collect(m.construction,sites,entities,&count,&c.remaining)||!emit(b,CONSTRUCTION,sites,count))return false;
    CAPTURE(RecruitmentCheckpointRow,RECRUITMENT,recruitment_checkpoint_collect,m.recruitment);
    CAPTURE(CombatCheckpointRow,COMBAT,combat_checkpoint_collect,m.combat);
#undef CAPTURE
    s.used=0;uint32_t oc{};if(!order_checkpoint_size(m.orders,&oc)||oc>l.rows)return false;
    auto *orders=allocate<OrderCheckpointRow>(s,oc);
    if(!orders||!order_checkpoint_collect(m.orders,orders,oc,&count,&c.ticket)||!emit(b,ORDERS,orders,count))return false;
    EnvironmentState env{};if(!environment_checkpoint_capture(m.environment,&env)||!emit(b,ENVIRONMENT,&env,1))return false;
    s.used=0;size_t fog_bytes{};uint32_t fog_count{};
    if(!fog_checkpoint_size(m.fog,&fog_count,&fog_bytes)||fog_count>l.rows)return false;
    auto *fog=allocate<FogCheckpointRow>(s,fog_count);auto *bits=allocate<uint8_t>(s,fog_bytes);
    if(!fog||!bits||!fog_checkpoint_capture(m.fog,m.world,fog,fog_count,bits,fog_bytes)||!emit(b,FOG_ROWS,fog,fog_count))return false;
    uint8_t *bit_wire{};if(!begin(b,FOG_BITS,fog_count,fog_bytes,&bit_wire))return false;
    memcpy(bit_wire,bits,fog_bytes);if(!emit(b,COUNTERS,&c,1))return false;
    if(!m.stains){
        // V3 explicitly includes empty stain sections if unconfigured.
        // V1 retains its exact previous section sequence and bytes.
        return !b.physical||(emit<StainClockRow>(b,STAIN_CLOCK,nullptr,0)&&emit<surface::StainRecord>(b,STAIN_ROWS,nullptr,0));
    }
    s.used=0;uint32_t stain_count{};surface::StainClock clock{};
    const auto *state=stain_runtime_state(m.stains);
    if(!stain_runtime_clock_matches(m.stains,m.tick,m.step_ns)||!surface::stain_valid(state)||
       !surface::stain_capture(state,nullptr,0,&stain_count,&clock)||stain_count>l.rows)return false;
    auto *marks=allocate<surface::StainRecord>(s,stain_count);
    if(!marks||!surface::stain_capture(state,marks,stain_count,&count,&clock)||count!=stain_count)return false;
    const auto encoded_clock=stain_clock_row(clock);
    return emit(b,STAIN_CLOCK,&encoded_clock,1)&&emit(b,STAIN_ROWS,marks,stain_count);
}
bool physical_checkpoint_boundary(const MatchRuntime &m){
    if(!logistics_checkpoint_physical_boundary(m.logistics))return false;
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus rc{};
    if(ecs::ecs_query_begin(m.world.ecs,{&m.world.motion,1},{&m.world.corpse,1},&q)!=ecs::ECS_OK)return false;
    while((rc=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK)for(uint32_t i=0;i<b.count;++i){
        const auto actor=b.entities[i];LogisticsTask task{};OrderView order{};
        if(!world_physical_inventory(m.world,actor))continue;
        const auto *move=static_cast<const MoveOrder *>(ecs::ecs_get_const(m.world.ecs,actor,m.world.movement));
        if(!move)return false;
        const bool active=orders_view(m.orders,actor,&order)&&order.active;
        if(active&&order.kind==ORDER_CONSTRUCT){
            if(!orders_active_construction(m.orders,actor,world_owner(m.world,actor)))return false;
        }else if(active&&order.kind!=ORDER_GATHER&&order.kind!=ORDER_HAUL&&order.kind!=ORDER_MOVE&&order.kind!=ORDER_STORAGE_MOVE)return false;
        if(!active&&move->route.generation)return false;
        if(logistics_task(m.logistics,actor,&task)&&
           (task.release_pending||(task.phase!=LOGISTICS_PAUSED&&task.phase!=LOGISTICS_COMPLETE))&&
           (!active||order.kind!=(task.kind==LOGISTICS_HAUL?ORDER_HAUL:ORDER_GATHER)))return false;
    }
    return rc==ecs::ECS_END;
}
bool restore(MatchRuntime &m,const Slice (&v)[SECTION_COUNT],Scratch &s,uint64_t fingerprint,size_t fog_budget){
    auto *h=decode<MatchCheckpointHeader>(s,HEADER,v[HEADER]);auto *c=decode<Counters>(s,COUNTERS,v[COUNTERS]);
    auto *players=decode<MatchCheckpointPlayer>(s,PLAYERS,v[PLAYERS]);
    if(!h||!c||!players||h->tick!=c->logistics_tick||h->player_count!=v[PLAYERS].count||v[COSTS].count!=map_cell_count(m.world.map))return false;
    const size_t persistent=s.used;
    auto *meta=decode<MatchWorldEntityRow>(s,ENTITIES,v[ENTITIES]);auto *links=decode<WorldSaveLink>(s,LINKS,v[LINKS]);auto *cost=allocate<uint16_t>(s,v[COSTS].count);
    if(!meta||!links||!cost)return false;
    for(uint32_t i=0;i<v[COSTS].count;++i)cost[i]=uint16_t(v[COSTS].data[2*i])|(uint16_t(v[COSTS].data[2*i+1])<<8);
    if(!match_world_checkpoint_restore(m,fingerprint,h->tick,meta,v[ENTITIES].count,c->issued,links,v[LINKS].count,players,v[PLAYERS].count,cost,v[COSTS].count,v[WORLD].data,v[WORLD].bytes,s.capacity-s.used))return false;
    // Attach every owned native capacity independently of the untrusted
    // ledger rows. Omitting an empty container from the file is corruption,
    // not permission to remove its actual inventory capability.
    const bool physical=m.world.content->physical_inventory_profile;
    for(uint32_t i=0;i<v[ENTITIES].count;++i){
        const auto e=world_resolve_identity(m.world,meta[i].id);
        if(physical&&!match_world_physical_authoring(m.world,e))return false;
        if(world_owner(m.world,e).generation&&(world_inventory_capacity(m.world,e)||(physical&&world_physical_inventory(m.world,e)))){
            if(logistics_checkpoint_attach_inventory(m.logistics,e)!=INVENTORY_OK)return false;
        }else if(physical&&ecs::ecs_has(m.world.ecs,e,m.world.instance_item)&&world_inventory_capacity(m.world,e)){
            if(!inventory_checkpoint_attach_bag(logistics_inventory(m.logistics),m.world,e))return false;
        }
    }
    s.used=persistent;auto *inv=decode<InventoryCheckpointRow>(s,INVENTORY,v[INVENTORY],physical,m.world.content->storage_grid_profile);if(!inv)return false;
    if(!inventory_checkpoint_restore(logistics_inventory(m.logistics),m.world,inv,v[INVENTORY].count,s.capacity-s.used)||!mobility_flush(m.world))return false;
    s.used=persistent;auto *movement=decode<MovementCheckpointRow>(s,MOVEMENT,v[MOVEMENT]);
    if(!movement||!movement_checkpoint_restore(m.actors,movement,v[MOVEMENT].count,c->appearance,s.capacity-s.used))return false;
    s.used=persistent;
    // Physical actor commands are mutually exclusive across native subsystems.
    auto *busy=allocate<uint8_t>(s,m.world.max_entities);if(!busy)return false;
    const size_t task_base=s.used;
    auto mark=[&](uint64_t id){auto e=world_resolve_identity(m.world,id);if(!e.generation||e.index>=m.world.max_entities||busy[e.index])return false;busy[e.index]=1;return true;};
    auto *tasks=decode<LogisticsCheckpointRow>(s,LOGISTICS,v[LOGISTICS],physical);auto *recipes=decode<RecipeCheckpointRow>(s,RECIPES,v[RECIPES]);if(!tasks||!recipes)return false;
    for(uint32_t i=0;i<v[LOGISTICS].count;++i)if(tasks[i].tool_id>c->issued||tasks[i].ground_id>c->issued||((tasks[i].release_pending||(tasks[i].phase!=LOGISTICS_COMPLETE&&tasks[i].phase!=LOGISTICS_PAUSED))&&!mark(tasks[i].actor)))return false;
    if(!logistics_checkpoint_restore(m.logistics,tasks,v[LOGISTICS].count,recipes,v[RECIPES].count,c->logistics_tick,s.capacity-s.used))return false;
    s.used=task_base;auto *sites=decode<ConstructionCheckpointRow>(s,CONSTRUCTION,v[CONSTRUCTION]);if(!sites)return false;
    for(uint32_t i=0;i<v[CONSTRUCTION].count;++i)if((sites[i].phase==CONSTRUCTION_TO_SITE||sites[i].phase==CONSTRUCTION_WORKING)&&!mark(sites[i].worker))return false;
    if(!construction_checkpoint_restore(m.construction,sites,v[CONSTRUCTION].count,c->remaining,s.capacity-s.used))return false;
    s.used=task_base;auto *combat=decode<CombatCheckpointRow>(s,COMBAT,v[COMBAT]);if(!combat)return false;
    for(uint32_t i=0;i<v[COMBAT].count;++i)if(combat[i].phase!=COMBAT_COMPLETE&&combat[i].phase!=COMBAT_PAUSED&&!mark(combat[i].actor))return false;
    if(!combat_checkpoint_restore(m.combat,combat,v[COMBAT].count,s.capacity-s.used))return false;
    s.used=persistent;
    auto *recruit=decode<RecruitmentCheckpointRow>(s,RECRUITMENT,v[RECRUITMENT]);
    if(!recruit||!recruitment_checkpoint_restore(m.recruitment,recruit,v[RECRUITMENT].count,s.capacity-s.used))return false;
    s.used=persistent;auto *orders=decode<OrderCheckpointRow>(s,ORDERS,v[ORDERS]);
    if(!orders||!order_checkpoint_restore(m.orders,orders,v[ORDERS].count,c->ticket,s.capacity-s.used))return false;
    s.used=persistent;auto *env=decode<EnvironmentState>(s,ENVIRONMENT,v[ENVIRONMENT]);if(!env||!environment_checkpoint_restore(m.environment,*env))return false;
    s.used=persistent;if(!match_checkpoint_restore_metadata(m,*h,players,v[PLAYERS].count,fog_budget,s.capacity-s.used))return false;
    auto *fog=decode<FogCheckpointRow>(s,FOG_ROWS,v[FOG_ROWS]);const auto *sample=environment_sample(m.environment);
    if(!fog||!sample||!fog_checkpoint_restore(m.fog,m.world,sample->tone.sight,fog,v[FOG_ROWS].count,v[FOG_BITS].data,v[FOG_BITS].bytes))return false;
    if(physical&&!physical_checkpoint_boundary(m))return false;
    if(!m.stains)return true;
    s.used=persistent;auto *clock_row=decode<StainClockRow>(s,STAIN_CLOCK,v[STAIN_CLOCK]);
    auto *marks=decode<surface::StainRecord>(s,STAIN_ROWS,v[STAIN_ROWS]);surface::StainClock clock{};
    return clock_row&&marks&&stain_clock_native(*clock_row,&clock)&&
        stain_runtime_restore(m.stains,h->tick,h->step_ns,clock,marks,v[STAIN_ROWS].count);
}
bool limits_valid(MatchSaveLimits l){return l.file_bytes>=header_size&&l.scratch_bytes&&l.rows;}
bool write_buffer(FILE *f,void *opaque){const auto &b=*static_cast<const Buffer *>(opaque);return fwrite(b.data,1,b.size,f)==b.size;}
bool same_stat(const struct stat &a,const struct stat &b){return a.st_dev==b.st_dev&&a.st_ino==b.st_ino&&a.st_size==b.st_size&&a.st_mtim.tv_sec==b.st_mtim.tv_sec&&a.st_mtim.tv_nsec==b.st_mtim.tv_nsec&&a.st_ctim.tv_sec==b.st_ctim.tv_sec&&a.st_ctim.tv_nsec==b.st_ctim.tv_nsec;}
MatchSaveStatus read_buffer(const char *path,Buffer &b,MatchSaveLimits l){
    const int fd=assets::open_regular_readonly(path);if(fd<0)return MATCH_SAVE_IO;
    struct stat before{},after{};MatchSaveStatus status=MATCH_SAVE_IO;
    if(fstat(fd,&before)==0&&before.st_size>=0){
        if(uintmax_t(before.st_size)>l.file_bytes)status=MATCH_SAVE_LIMIT;
        else if(size_t(before.st_size)<header_size)status=MATCH_SAVE_INVALID;
        else{
            b.size=b.capacity=size_t(before.st_size);b.data=static_cast<uint8_t *>(malloc(b.size));
            if(!b.data)status=MATCH_SAVE_LIMIT;
            else{size_t read_bytes=0;while(read_bytes<b.size){const ssize_t got=read(fd,b.data+read_bytes,b.size-read_bytes);if(got<0&&errno==EINTR)continue;if(got<=0)break;read_bytes+=size_t(got);}
                if(read_bytes==b.size&&fstat(fd,&after)==0&&same_stat(before,after))status=MATCH_SAVE_OK;}
        }
    }
    close(fd);return status;
}
}
const char *match_save_status_name(MatchSaveStatus s){
    switch(s){case MATCH_SAVE_OK:return "Save complete";case MATCH_SAVE_INVALID:return "Invalid or incompatible save";
        case MATCH_SAVE_LIMIT:return "Save budget exceeded";case MATCH_SAVE_IO:return "Save file I/O failed";
        case MATCH_SAVE_UNSUPPORTED:return "Unsupported authoritative state";}
    return "Unknown save result";
}
MatchSaveStatus match_save_file(const MatchRuntime &m,const char *path,uint64_t fingerprint,MatchSaveLimits l,bool create_only){
    if(!path||!*path||!fingerprint||!limits_valid(l)||!m.world.content||m.failed||m.restoring)return MATCH_SAVE_INVALID;
    const bool physical=m.world.content->physical_inventory_profile,grid=m.world.content->storage_grid_profile;
    if(physical&&!physical_checkpoint_boundary(m))return MATCH_SAVE_UNSUPPORTED;
    Buffer b{static_cast<uint8_t *>(malloc(l.file_bytes)),header_size,l.file_bytes,physical,grid};
    Scratch s{static_cast<uint8_t *>(malloc(l.scratch_bytes)),0,l.scratch_bytes};
    MatchSaveStatus status=MATCH_SAVE_LIMIT;
    if(b.data&&s.data){
        status=MATCH_SAVE_UNSUPPORTED;
        if(capture(m,b,s,l,fingerprint)){
            auto *h=b.data;memcpy(h,magic,sizeof(magic));write_u32_le(h+8,grid?grid_version:physical?physical_version:m.stains?stain_version:legacy_version);write_u32_le(h+12,(physical||m.stains)?stain_sections:legacy_sections);put64(h+16,fingerprint);
            const auto &content=*m.world.content;write_u32_le(h+24,content.generation_version);write_u32_le(h+28,content.generation_seed);write_u32_le(h+32,content.generation_slot_cells);
            write_u32_le(h+36,assets::crc32c(h+header_size,b.size-header_size));put64(h+40,b.size);
            status=assets::write_file_atomic(path,create_only,write_buffer,&b)?MATCH_SAVE_OK:MATCH_SAVE_IO;
        }
    }
    free(s.data);free(b.data);return status;
}
MatchSaveStatus match_load_file(MatchRuntime **slot,const char *path,uint64_t fingerprint,MatchSaveLimits l,const Content *content,const EconomyContent *economy,const EnvironmentConfig *environment,const MatchConfig &config,MatchObservation observation){
    if(!slot||!path||!*path||!fingerprint||!limits_valid(l)||!content)return MATCH_SAVE_INVALID;
    const bool physical=content->physical_inventory_profile,grid=content->storage_grid_profile;
    Buffer b{};b.physical=physical;b.grid=grid;auto status=read_buffer(path,b,l);
    if(status!=MATCH_SAVE_OK){free(b.data);return status;}
    const auto *h=b.data;Slice slices[SECTION_COUNT]{};
    const uint32_t expected_version=grid?grid_version:physical?physical_version:config.stains.fluid_count?stain_version:legacy_version;
    const uint32_t sections=physical||config.stains.fluid_count?stain_sections:legacy_sections;
    if(memcmp(h,magic,sizeof(magic))||read_u32_le(h+8)!=expected_version||read_u32_le(h+12)!=sections||u64(h+16)!=fingerprint||
       read_u32_le(h+24)!=content->generation_version||read_u32_le(h+28)!=content->generation_seed||read_u32_le(h+32)!=content->generation_slot_cells||
       u64(h+40)!=b.size||read_u32_le(h+36)!=assets::crc32c(h+header_size,b.size-header_size)||!parse(b,slices,l.rows,sections)||
       (physical&&slices[STAIN_CLOCK].count!=(config.stains.fluid_count?1u:0u))){free(b.data);return MATCH_SAVE_INVALID;}
    Scratch s{static_cast<uint8_t *>(malloc(l.scratch_bytes)),0,l.scratch_bytes};
    if(!s.data){free(b.data);return MATCH_SAVE_LIMIT;}
    auto *candidate=match_create_checkpoint_candidate(content,economy,environment,config,observation);
    if(!candidate)status=MATCH_SAVE_UNSUPPORTED;
    else if((physical&&!inventory_checkpoint_set_revision_floor(logistics_inventory(candidate->logistics),
                *slot?inventory_checkpoint_revision_floor(logistics_inventory((*slot)->logistics)):0))||
            !restore(*candidate,slices,s,fingerprint,config.fog_bytes)){match_destroy(candidate);status=MATCH_SAVE_INVALID;}
    else{
        if(physical)match_checkpoint_refresh_observation(*candidate);
        candidate->restoring=false;auto *old=*slot;*slot=candidate;match_destroy(old);
    }
    free(s.data);free(b.data);return status;
}
}
