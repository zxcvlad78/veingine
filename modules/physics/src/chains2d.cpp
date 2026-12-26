#include "world2d_internal.hpp"
#include "ecs_access.hpp"
#include "sparse_source_map.hpp"
#include "veingine/assets/server.hpp"
#include <stdlib.h>
#include <string.h>
#include <limits.h>

namespace veingine::physics::detail {
namespace {
struct ActiveChain {ecs::EcsEntity entity{};assets::AssetHandle handle{};uint64_t revision{};};
struct StagedChain {ecs::EcsEntity entity{};assets::AssetHandle handle{};uint64_t revision{};const assets::ChainData2D *data{};bool changed{};};
bool same_handle(assets::AssetHandle a,assets::AssetHandle b){
    return a.owner==b.owner&&a.slot==b.slot&&a.generation==b.generation;
}
}
struct ChainState2D {
    ActiveChain *active{};StagedChain *staged{};uint32_t *map{};
    uint32_t map_size{},count{},staged_count{},segments{},staged_segments{};bool map_is_staged{};
};
bool chain_config_valid2(const ChainConfig2D &c,uint32_t max_bodies){
    if(!c.max_chains)return !c.server&&!c.type.owner&&!c.type.index&&!c.max_vertices&&!c.max_segments;
    return c.max_chains<=max_bodies&&c.max_vertices>=2&&c.max_vertices<uint32_t(INT_MAX)&&c.max_segments>=c.max_chains&&
        c.max_segments<=uint32_t(INT_MAX)/2&&assets::asset_type_matches(c.server,c.type,assets::chain2d_source_tag());
}
bool chain_state_create2(PhysicsWorld2D &w){
    const auto cap=w.config.chains.max_chains;if(!cap)return true;
    const auto map_size=slot_map_size(cap);
    const uint64_t bytes=sizeof(ChainState2D)+uint64_t(cap)*(sizeof(ActiveChain)+sizeof(StagedChain))+uint64_t(map_size)*sizeof(uint32_t);
    if(bytes>SIZE_MAX-w.bytes)return false;
    auto *s=static_cast<ChainState2D *>(calloc(1,sizeof(ChainState2D)));if(!s)return false;w.chains=s;s->map_size=map_size;
    s->active=static_cast<ActiveChain *>(calloc(cap,sizeof(ActiveChain)));s->staged=static_cast<StagedChain *>(calloc(cap,sizeof(StagedChain)));
    s->map=static_cast<uint32_t *>(calloc(map_size,sizeof(uint32_t)));
    if(!s->active||!s->staged||!s->map)return false;
    w.bytes+=size_t(bytes);return true;
}
void chain_state_destroy2(ChainState2D *s){if(s){free(s->active);free(s->staged);free(s->map);free(s);}}
void chain_state_stats2(const PhysicsWorld2D &w,PhysicsStats2D *out){
    if(w.chains){out->chains=w.chains->count;out->chain_segments=w.chains->segments;out->chain_capacity=w.config.chains.max_chains;out->chain_segment_capacity=w.config.chains.max_segments;}
}
PhysicsResult gather_chains2(PhysicsWorld2D &w){
    ecs::EcsQuery q{};ecs::EcsBatch b{};
    if(ecs::ecs_query_begin(w.ecs,{&w.ids.chain_source2d,1},{},&q)!=ecs::ECS_OK)return {PhysicsStatus::invalid,{}};
    const auto status=ecs::ecs_query_next(&q,&b);if(status!=ecs::ECS_OK&&status!=ecs::ECS_END)return {PhysicsStatus::invalid,{}};
    auto *s=w.chains;const auto &cfg=w.config.chains;
    if(s){s->staged_count=0;s->staged_segments=0;}
    bool same_order=true;
    if(status==ecs::ECS_OK){
        const auto *sources=read_column<ChainColliderSource2D>(b,w.ids.chain_source2d);if(!sources)return {PhysicsStatus::invalid,{}};
        for(uint32_t i=0;i<b.count;++i){
            const auto ent=b.entities[i];const auto &source=sources[i];const PhysicsResult invalid{PhysicsStatus::invalid_chain,ent};
            if(ecs::ecs_has(w.ecs,ent,w.ids.compound_child2d))return invalid; // root-only, no fake compound edge
            if(!ecs::ecs_has(w.ecs,ent,w.ids.body2d))continue;
            if(!s)return {PhysicsStatus::unsupported,ent};
            const auto *c=static_cast<const Collider2D *>(ecs::ecs_get_const(w.ecs,ent,w.ids.collider2d));
            if(!c||c->shape!=Shape2D::chain||!collider2d_valid(*c))return invalid;
            if(s->staged_count==cfg.max_chains)return {PhysicsStatus::chain_capacity,ent};
            const auto *end=static_cast<const char *>(memchr(source.path,0,sizeof(source.path)));
            if(!end||end==source.path||!assets::asset_matches_key(cfg.server,source.handle,cfg.type,source.path,size_t(end-source.path),source.variant))return invalid;
            assets::AssetInfo info{};
            if(assets::asset_info(cfg.server,source.handle,&info)!=assets::ASSET_OK||info.state!=assets::ASSET_READY||!info.revision)return invalid;
            const auto *data=static_cast<const assets::ChainData2D *>(assets::asset_get(cfg.server,source.handle,cfg.type));
            if(!data||!data->vertices||data->count<2||
                (data->kind!=assets::ChainKind2D::open&&data->kind!=assets::ChainKind2D::loop)||
                (data->kind==assets::ChainKind2D::loop&&data->count<3))return invalid;
            if(data->count>cfg.max_vertices)return {PhysicsStatus::chain_capacity,ent};
            const uint32_t segments=data->count-(data->kind==assets::ChainKind2D::open?1u:0u);
            if(segments>cfg.max_segments-s->staged_segments)return {PhysicsStatus::chain_capacity,ent};
            const auto &l=w.config.limits;
            if(!isfinite(data->min_edge_squared)||!isfinite(data->radius_squared)||data->min_edge_squared<=fmax(double(l.min_extent)*l.min_extent,double(l.min_extent*l.min_extent))||
                data->radius_squared>double(l.max_extent)*l.max_extent)return invalid;
            auto &row=s->staged[s->staged_count++]={ent,source.handle,info.revision,data,false};
            s->staged_segments+=segments;
            const auto *prior=map_row(*s,s->active,ent);
            if(prior!=s->active+(s->staged_count-1))same_order=false;
            row.changed=!prior||!same_handle(row.handle,prior->handle)||row.revision!=prior->revision;
        }
    }
    if(s){if(!same_order||s->count!=s->staged_count)rebuild_map(*s,s->staged,s->staged_count);s->map_is_staged=true;}
    return {};
}
const assets::ChainData2D *chain_stage2(const PhysicsWorld2D &w,ecs::EcsEntity ent){
    const auto *s=w.chains;const auto *row=s&&s->map_is_staged?map_row(*s,s->staged,ent):nullptr;
    return row?row->data:nullptr;
}
bool chain_matches2(const PhysicsWorld2D &w,ecs::EcsEntity ent){
    const auto *s=w.chains;const auto *row=s&&s->map_is_staged?map_row(*s,s->staged,ent):nullptr;
    return row&&!row->changed;
}
void commit_chains2(PhysicsWorld2D &w){
    auto *s=w.chains;if(!s)return;
    for(uint32_t i=0;i<s->staged_count;++i){auto &row=s->staged[i];if(i>=s->count||s->active[i].entity!=row.entity||row.changed)s->active[i]={row.entity,row.handle,row.revision};row.data=nullptr;}
    s->count=s->staged_count;s->segments=s->staged_segments;s->map_is_staged=false;
}
void discard_chains2(PhysicsWorld2D &w){
    auto *s=w.chains;if(!s)return;
    for(uint32_t i=0;i<s->staged_count;++i)s->staged[i].data=nullptr;
    if(s->map_is_staged){rebuild_map(*s,s->active,s->count);s->map_is_staged=false;}
}
} // namespace veingine::physics::detail
