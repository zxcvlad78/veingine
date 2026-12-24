#include "simulation/match/match_checkpoint.hpp"
#include "simulation/world/world_identity.hpp"
#include "content/content.hpp"
#include "veingine/ecs/query.hpp"
#include <stdlib.h>
#include <string.h>
namespace veingine::examples::veinbash {
namespace {
using schema::Property;using schema::PropertyType;
#define FIELD(n,t) {#n,#n,PropertyType::t,offsetof(MatchCheckpointHeader,n),0}
constexpr Property header_fields[]{FIELD(tick,u64),FIELD(step_ns,u64),FIELD(player_count,u32)};
#undef FIELD
constexpr Property player_fields[]{
    {"entity","Player identity",PropertyType::u64,offsetof(MatchCheckpointPlayer,entity),0},
    {"id","Authored player",PropertyType::text,offsetof(MatchCheckpointPlayer,id),sizeof(MatchCheckpointPlayer::id)},
    {"start","Authored start",PropertyType::text,offsetof(MatchCheckpointPlayer,start),sizeof(MatchCheckpointPlayer::start)}};
bool header_valid(const void *p){const auto &r=*static_cast<const MatchCheckpointHeader *>(p);return r.step_ns&&r.player_count&&r.tick!=UINT64_MAX;}
bool player_valid(const void *p){const auto &r=*static_cast<const MatchCheckpointPlayer *>(p);return r.entity&&r.id[0]&&r.start[0];}
template<size_t N> bool copy_key(char (&out)[N],const char *v){
    if(!v||strlen(v)>=N)return false;
    strcpy(out,v);return true;
}
bool actual_players(const World &w,uint32_t expected){
    ecs::EcsQuery q{};ecs::EcsBatch b{};ecs::EcsStatus s{};uint32_t n=0;
    if(ecs::ecs_query_begin(w.ecs,{&w.player,1},{},&q)!=ecs::ECS_OK)return false;
    while((s=ecs::ecs_query_next(&q,&b))==ecs::ECS_OK){if(b.count>expected-n)return false;n+=b.count;}
    return s==ecs::ECS_END&&n==expected;
}
bool correct_start(const MatchRuntime &m,ecs::EcsEntity e,const StartSite *start){
    const auto *player=static_cast<const Player *>(ecs::ecs_get_const(m.world.ecs,e,m.world.player));
    return player&&start&&player->starting_building==start->building;
}
}
const schema::Schema match_checkpoint_header_schema{"veinbash.save.match","Match checkpoint",header_fields,nullptr,
    {sizeof(MatchCheckpointHeader),alignof(MatchCheckpointHeader),ecs::ECS_ARCHETYPE},uint32_t(sizeof(header_fields)/sizeof(*header_fields)),false,header_valid,1};
const schema::Schema match_checkpoint_player_schema{"veinbash.save.match_player","Match player checkpoint",player_fields,nullptr,
    {sizeof(MatchCheckpointPlayer),alignof(MatchCheckpointPlayer),ecs::ECS_ARCHETYPE},uint32_t(sizeof(player_fields)/sizeof(*player_fields)),false,player_valid,1};
bool match_checkpoint_collect(const MatchRuntime &m,MatchCheckpointHeader *header,MatchCheckpointPlayer *rows,uint32_t capacity){
    if(!header||!rows||m.failed||m.restoring||!m.fog||!m.players||capacity<m.player_count||
       !world_identity_enabled(m.world)||!logistics_bootstrap_finished(m.logistics)||logistics_tick_id(m.logistics)!=m.tick||
       !actual_players(m.world,m.player_count))return false;
    const MatchCheckpointHeader h{m.tick,m.step_ns,m.player_count};
    if(!schema::schema_value_valid(match_checkpoint_header_schema,&h))return false;
    for(uint32_t i=0;i<m.player_count;++i){
        const auto &p=m.players[i];auto &r=rows[i];r={};r.entity=world_identity(m.world,p.entity);uint32_t index{};
        if(!match_player_index(m,p.entity,&index)||index!=i||!correct_start(m,p.entity,p.start)||
           !copy_key(r.id,p.id)||!copy_key(r.start,p.start->id)||!schema::schema_value_valid(match_checkpoint_player_schema,&r))return false;
    }
    *header=h;return true;
}
bool match_checkpoint_restore_metadata(MatchRuntime &m,const MatchCheckpointHeader &h,const MatchCheckpointPlayer *rows,uint32_t count,
                                       size_t fog_budget,size_t budget){
    if(!m.restoring||m.failed||m.tick||m.fog||!m.players||!m.owner_index||!rows||!world_identity_enabled(m.world)||
       !schema::schema_value_valid(match_checkpoint_header_schema,&h)||h.step_ns!=m.step_ns||count!=m.player_count||count!=h.player_count||
       !logistics_bootstrap_finished(m.logistics)||logistics_tick_id(m.logistics)!=h.tick||!actual_players(m.world,count))return false;
    const size_t words=size_t(m.world.max_entities)/64+(m.world.max_entities%64!=0);
    if(words>budget/sizeof(uint64_t)||count>(budget-words*sizeof(uint64_t))/sizeof(ecs::EcsEntity))return false;
    auto *seen=static_cast<uint64_t *>(calloc(words,sizeof(uint64_t)));
    auto *owners=static_cast<ecs::EcsEntity *>(calloc(count,sizeof(ecs::EcsEntity)));
    bool ok=seen&&owners;
    for(uint32_t i=0;i<count&&ok;++i){
        const auto &r=rows[i];const auto &p=m.players[i];
        if(!schema::schema_value_valid(match_checkpoint_player_schema,&r)||!p.start||strcmp(r.id,p.id)||strcmp(r.start,p.start->id)){ok=false;break;}
        const auto e=world_resolve_identity(m.world,r.entity);
        if(!e.generation||e.index>=m.world.max_entities||!correct_start(m,e,p.start)){ok=false;break;}
        const uint64_t bit=UINT64_C(1)<<(e.index%64);
        if(seen[e.index/64]&bit){ok=false;break;}
        seen[e.index/64]|=bit;owners[i]=e;
    }
    Fog *fog=ok?fog_create(m.world,owners,count,fog_budget,&m.jobs):nullptr;
    if(!fog)ok=false;
    if(ok){
        memset(m.owner_index,0,size_t(m.world.max_entities)*sizeof(*m.owner_index));
        for(uint32_t i=0;i<count;++i){m.players[i].entity=owners[i];m.owner_index[owners[i].index]=i+1;}
        m.fog=fog;m.tick=h.tick;
    }
    free(owners);free(seen);return ok;
}
}
