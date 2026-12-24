#include "assets.hpp"
#include "remote_client.hpp"
#include "transport.hpp"
#include "content/session_catalog.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include "veingine/loop/clock.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace s=v::server;
namespace a=veingine::assets;
namespace l=veingine::loop;
namespace {
void require(bool ok,const char *label){if(!ok){fprintf(stderr,"Seed session: %s\n",label);exit(1);}}
uint64_t now_ms(){uint64_t ns{};require(l::loop_monotonic_now(nullptr,&ns),"monotonic");return ns/1000000;}
a::AssetHandle request(a::AssetServer *server,a::AssetTypeId type,const char *key){
    a::AssetHandle handle{};
    require(a::asset_request(server,type,key,0,&handle)==a::ASSET_OK,"independent source request");
    auto deadline=now_ms()+5000;
    while(now_ms()<deadline){
        a::asset_pump(server,1);a::AssetInfo info{};
        require(a::asset_info(server,handle,&info)==a::ASSET_OK,"source info");
        if(!info.pending){require(info.state==a::ASSET_READY,"source ready");return handle;}
    }
    require(false,"source deadline");return {};
}
bool same_map(const v::Content &x,const v::Content &y){
    const auto &a=x.terrain,&b=y.terrain;
    if(x.generation_version!=y.generation_version||x.generation_seed!=y.generation_seed||
       a.columns!=b.columns||a.rows!=b.rows||a.bridge_count!=b.bridge_count||
       x.object_count!=y.object_count||x.path_count!=y.path_count||x.start_count!=y.start_count)return false;
    uint32_t vertices{};
    if(!v::terrain_vertex_count(a,&vertices)||memcmp(a.costs,b.costs,size_t(a.columns)*a.rows*sizeof(*a.costs))||
       memcmp(a.heights,b.heights,size_t(vertices)*sizeof(*a.heights)))return false;
    for(uint32_t i=0;i<x.object_count;++i){
        const auto &p=x.objects[i],&q=y.objects[i];
        if(p.prefab!=q.prefab||p.x!=q.x||p.z!=q.z||p.yaw!=q.yaw||p.scale!=q.scale||
           p.width!=q.width||p.depth!=q.depth||bool(p.resource)!=bool(q.resource)||
           (p.resource&&strcmp(p.resource,q.resource)))return false;
    }
    for(uint32_t i=0;i<x.path_count;++i){
        const auto &p=x.paths[i],&q=y.paths[i];
        if(p.x0!=q.x0||p.z0!=q.z0||p.x1!=q.x1||p.z1!=q.z1||p.width!=q.width||p.cost!=q.cost)return false;
    }
    for(uint32_t i=0;i<x.start_count;++i){
        const auto &p=x.starts[i],&q=y.starts[i];
        if(p.x!=q.x||p.z!=q.z||strcmp(p.id,q.id))return false;
    }
    return true;
}
// Independent client bootstrap: resolved authored selection, exact raw
// role bytes, then normal content loader with selected immutable seed.
uint64_t independent(const s::Options &options,v::Content *content){
    auto *server=a::asset_server_create({options.root,8,2,2,1,1024,16u<<20,64u<<20,4096});
    a::AssetTypeId cat{},raw{};
    require(server&&a::asset_register(server,v::session_catalog_loader(),&cat)==a::ASSET_OK&&
        a::asset_register(server,a::raw_bytes_asset_loader(),&raw)==a::ASSET_OK,"independent loaders");
    const auto h=request(server,cat,options.catalog);
    const auto *catalog=static_cast<const v::SessionCatalog *>(a::asset_get(server,h,cat));
    require(catalog&&!catalog->mod_count,"test fixture empty mod list");
    v::SessionResolved resolved{};
    require(v::session_resolve(*catalog,options.map,nullptr,0,nullptr,nullptr,nullptr,0,&resolved)==v::SESSION_RESOLVE_OK,"independent selection");
    require(!options.has_map_seed||v::session_set_seed(resolved,options.map_seed),"independent override");
    v::ContentLimits limits{4096,16u<<20,16u<<20,1u<<20,8000000};
    limits.has_seed_override=resolved.map->generation_version!=0;limits.seed_override=resolved.seed;
    limits.generation_version_override=resolved.map->generation_version?resolved.map->generation_version:v::map_generation_version;
    char paths[v::SESSION_ROLE_COUNT][1024]{};
    for(auto role:v::session_authority_roles){
        require(strlen(resolved.sources.paths[role])<sizeof(paths[role]),"resolved path bound");
        strcpy(paths[role],resolved.sources.paths[role]);
    }
    auto selection=v::session_selection_fingerprint(resolved);
    v::SessionSourceBytes bytes[v::SESSION_ROLE_COUNT]{};
    for(auto role:v::session_authority_roles){
        const auto handle=request(server,raw,paths[role]);
        const auto *r=static_cast<const a::RawBytes *>(a::asset_get(server,handle,raw));
        require(r&&r->bytes&&r->size,"role source bytes");
        bytes[role]={paths[role],r->bytes,r->size};
    }
    uint64_t signature{};
    require(v::session_role_fingerprint(selection,v::session_authority_mask,bytes,&signature),"independent signature");
    const auto &scenario=bytes[v::SESSION_SCENARIO];char error[512]{};
    require(v::content_load(content,reinterpret_cast<const char *>(scenario.bytes),scenario.size,limits,error,sizeof(error)),"independent scenario");
    a::asset_server_destroy(server);return signature;
}
// Prove the selected content contract on real TCP; a rejected session never
// publishes a projection, and a matching selection receives authoritative rows.
void check_remote_signature(s::MatchSession &state,uint64_t expected,uint64_t mismatch){
    const char *seat=state.match->players[0].id;uint16_t port{};
    auto *transport=s::transport_open(state.match,{0,&seat,1,state.authority_fingerprint},&port);
    require(transport&&port,"generated loopback");
    s::RemoteConfig cfg{mismatch,50,100,2};
    auto *remote=s::remote_open(port,cfg,now_ms());require(remote,"wrong seed remote");
    auto deadline=now_ms()+5000;
    while(s::remote_state(remote)!=s::RemoteState::fault&&now_ms()<deadline){
        require(s::transport_tick(transport,now_ms())&&v::match_tick(state.match),"server tick");
        s::remote_tick(remote,now_ms());
    }
    require(s::remote_failure(remote)==s::RemoteFailure::content_mismatch&&!s::remote_projection(remote),"wrong seed rejected by actual typed session");
    s::remote_close(remote);
    cfg.authority_fingerprint=expected;remote=s::remote_open(port,cfg,now_ms());require(remote,"matching seed remote");
    deadline=now_ms()+5000;
    while(!s::remote_projection(remote)&&now_ms()<deadline){
        require(s::transport_tick(transport,now_ms())&&v::match_tick(state.match)&&s::remote_tick(remote,now_ms()),"matching seed tick");
    }
    require(s::remote_projection(remote)&&s::remote_projection(remote)->count,"matching seed remote committed real projection");
    s::remote_close(remote);s::transport_close(transport);
}

}
int main(int argc,char **argv){
    require(argc==2,"asset root");
    s::Options options{};options.root=argv[1];options.catalog="session_catalog.lua";options.map="reach_of_the_fallen";
    s::MatchSession state{};volatile sig_atomic_t stop{};
    v::Content authored{},first{},other{},fallback{};
    const auto authored_signature=independent(options,&authored);
    require(s::session_open(&state,options,&stop)&&state.authority_fingerprint==authored_signature&&same_map(authored,*state.match->world.content),"authored unchanged");
    s::session_close(&state);
    options.has_map_seed=true;options.map_seed=0;
    require(!s::session_open(&state,options,&stop)&&!state.match,"authored override rejected");
    options.map="reach_of_the_fallen_procedural";
    const auto expected=independent(options,&first);
    require(s::session_open(&state,options,&stop)&&state.authority_fingerprint==expected&&same_map(first,*state.match->world.content),"generated seed zero, exact same content and identity");
    auto changed=options;changed.map_seed=UINT32_MAX;const auto mismatch=independent(changed,&other);
    require(expected!=mismatch&&!same_map(first,other),"distinct generated seed changes fingerprint and map");
    auto defaults=options;defaults.has_map_seed=false;
    const auto default_signature=independent(defaults,&fallback);
    require(default_signature!=expected&&default_signature!=mismatch,"default seed distinct");
    check_remote_signature(state,expected,mismatch);s::session_close(&state);
    require(s::session_open(&state,defaults,&stop)&&state.authority_fingerprint==default_signature&&same_map(fallback,*state.match->world.content),"default generated seed");
    s::session_close(&state);
    require(s::session_open(&state,changed,&stop)&&state.authority_fingerprint==mismatch&&same_map(other,*state.match->world.content),"max uint32 generated seed");
    s::session_close(&state);
    auto wet=options;wet.map="reach_of_the_fallen_river";
    v::Content wet_content{};const auto wet_signature=independent(wet,&wet_content);
    require(wet_content.generation_version==v::map_generation_wet_version&&wet_content.generation_seed==options.map_seed&&
        wet_content.terrain.water_enabled&&wet_content.terrain.bridge_count&&wet_signature!=expected,
        "same seed different generation version changes map and authority fingerprint");
    require(s::session_open(&state,wet,&stop)&&state.authority_fingerprint==wet_signature&&same_map(wet_content,*state.match->world.content),
        "wet version server independent content exact");
    s::session_close(&state);v::content_destroy(&wet_content);
    auto natural=wet;natural.map="reach_of_the_fallen_riverlands";
    v::Content natural_content{};const auto natural_signature=independent(natural,&natural_content);
    require(natural_content.generation_version==v::map_generation_natural_version&&
        natural_content.generation_seed==options.map_seed&&natural_content.generation_groundcover_first<natural_content.object_count&&
        natural_signature!=wet_signature&&natural_signature!=expected,
        "v3 terrain, finite cover and distinct authority contract");
    require(s::session_open(&state,natural,&stop)&&state.authority_fingerprint==natural_signature&&
        same_map(natural_content,*state.match->world.content),"natural version server independent content exact");
    check_remote_signature(state,natural_signature,wet_signature);
    s::session_close(&state);v::content_destroy(&natural_content);
    printf("Natural v3 TCP mismatch against v2 and matching projection PASS (%llu vs %llu)\n",
        (unsigned long long)natural_signature,(unsigned long long)wet_signature);

    auto clustered=natural;clustered.map="reach_of_the_fallen_shoregroves";
    v::Content clustered_content{};const auto clustered_signature=independent(clustered,&clustered_content);
    require(clustered_content.generation_version==v::map_generation_cluster_version&&
        clustered_content.generation_seed==options.map_seed&&clustered_content.generation_groundcover_first<clustered_content.object_count&&
        clustered_signature!=natural_signature&&clustered_signature!=wet_signature,
        "v4 finite shore groves and distinct authority contract");
    require(s::session_open(&state,clustered,&stop)&&state.authority_fingerprint==clustered_signature&&
        same_map(clustered_content,*state.match->world.content),"cluster version server independent content exact");
    check_remote_signature(state,clustered_signature,natural_signature);
    s::session_close(&state);v::content_destroy(&clustered_content);
    printf("Cluster v4 TCP mismatch against v3 and matching projection PASS (%llu vs %llu)\n",
        (unsigned long long)clustered_signature,(unsigned long long)natural_signature);
    require(s::session_open(&state,s::Options{options.root,options.catalog,"reach_of_the_fallen"},&stop)&&same_map(authored,*state.match->world.content),"reused session resets seed override");
    s::session_close(&state);
    v::content_destroy(&authored);v::content_destroy(&first);v::content_destroy(&other);v::content_destroy(&fallback);
    printf("Generated map independent decode exact, authored unchanged, zero/max/default seed; TCP mismatch and match PASS (%llu vs %llu)\n",(unsigned long long)expected,(unsigned long long)mismatch);
}
