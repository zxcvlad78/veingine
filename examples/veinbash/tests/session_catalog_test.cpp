#include "content/session_catalog.hpp"
#include "client/ui/session_selection.hpp"
#include "asset_wait.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace v=veingine::examples::veinbash;
namespace a=veingine::assets;
namespace ui_client=veingine::examples::veinbash::client;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Session catalog: %s\n",label);exit(1);}}
int main(int argc,char **argv){
    check(argc==2,"asset root");
    auto *server=a::asset_server_create({argv[1],32,2,2,1,1024,16*1024*1024,32*1024*1024,4096});
    a::AssetTypeId catalog_type{},raw_type{};
    check(server&&a::asset_register(server,v::session_catalog_loader(),&catalog_type)==a::ASSET_OK&&
          a::asset_register(server,a::raw_bytes_asset_loader(),&raw_type)==a::ASSET_OK,"registered CPU-only assets");
    auto ready=[&](a::AssetHandle h){a::AssetInfo info{};return veinbash_test::wait_asset(server,h,&info,5000)&&info.state==a::ASSET_READY;};
    a::AssetHandle shipped{};
    check(a::asset_request(server,catalog_type,"session_catalog.lua",0,&shipped)==a::ASSET_OK&&ready(shipped),"real shipped map manifest");
    const auto *actual=static_cast<const v::SessionCatalog *>(a::asset_get(server,shipped,catalog_type));v::SessionResolved initial{};
    check(actual&&actual->map_count&&v::session_resolve(*actual,actual->maps[0].key,nullptr,0,nullptr,nullptr,nullptr,0,&initial)==v::SESSION_RESOLVE_OK,"actual no-mod resolution");
    a::AssetHandle sources[v::SESSION_ROLE_COUNT]{};v::SessionSourceBytes bytes[v::SESSION_ROLE_COUNT]{};
    char paths[v::SESSION_ROLE_COUNT][1024]{};
    for(uint32_t i=0;i<v::SESSION_ROLE_COUNT;++i)snprintf(paths[i],sizeof(paths[i]),"%s",initial.sources.paths[i]);
    for(uint32_t i=0;i<v::SESSION_ROLE_COUNT;++i)check(a::asset_request(server,raw_type,paths[i],0,&sources[i])==a::ASSET_OK&&ready(sources[i]),"actual resolved source exists inside asset root");
    // All gets happen after pumping completes; no borrowed source survives a mutation.
    actual=static_cast<const v::SessionCatalog *>(a::asset_get(server,shipped,catalog_type));
    check(actual&&v::session_resolve(*actual,actual->maps[0].key,nullptr,0,nullptr,nullptr,nullptr,0,&initial)==v::SESSION_RESOLVE_OK,"resident map after source publication");
    for(uint32_t i=0;i<v::SESSION_ROLE_COUNT;++i){const auto *raw=static_cast<const a::RawBytes *>(a::asset_get(server,sources[i],raw_type));check(raw&&raw->size,"actual root typed source bytes");bytes[i]={initial.sources.paths[i],raw->bytes,raw->size};}
    uint64_t original{},changed{};check(v::session_source_fingerprint(initial,bytes,&original),"root-entrypoint byte fingerprint");
    const uint8_t different[]{1,2,3};bytes[0].bytes=different;bytes[0].size=sizeof(different);
    check(v::session_source_fingerprint(initial,bytes,&changed)&&original!=changed,"source bytes, not only path strings");
    bytes[0].path="../outside";check(!v::session_source_fingerprint(initial,bytes,&changed),"source role path mismatch");
    constexpr char fixture[]=R"LUA(
local ver={major=1,minor=0,patch=0}
local function mod(key, deps, conflicts, overrides)
 return {key=key,name=key,version=ver,dependencies=deps,conflicts=conflicts,overrides=overrides}
end
session_catalog {version=1,maps={{key="test",name="Test",sources={scenario="a.lua",match="b.lua",economy="c.lua",visuals="d.lua",environment="e.lua",client="f.lua",audio="g.lua",impact_fx="h.lua"}},
 {key="z_other_map",name="Other map",sources={scenario="other.lua",match="b.lua",economy="c.lua",visuals="d.lua",environment="e.lua",client="f.lua",audio="g.lua",impact_fx="h.lua"}}},mods={
 mod("z_feature",{{key="core",version=ver}},{},{visuals="mods/feature/visuals.lua"}),
 mod("core",{},{},{economy="mods/core/economy.lua"}),
 mod("bad_version",{{key="core",version={major=2,minor=0,patch=0}}},{},{}),
 mod("missing",{{key="absent",version=ver}},{},{}),
 mod("cycle1",{{key="cycle2",version=ver}},{},{}),
 mod("cycle2",{{key="cycle1",version=ver}},{},{}),
 mod("conflict",{},{"core"},{}),
 mod("other",{},{},{economy="mods/other/economy.lua"})
}}
)LUA";
    a::AssetHandle h{};check(a::asset_request_memory(server,catalog_type,"fixture.lua",0,fixture,sizeof(fixture)-1,&h)==a::ASSET_OK&&ready(h),"restricted manifest fixture");
    const auto *c=static_cast<const v::SessionCatalog *>(a::asset_get(server,h,catalog_type));check(c&&c->mod_count==8,"parsed stable keys");
    uint8_t states[8]{};uint32_t remaining[8]{};const v::SessionMod *order[8]{};v::SessionResolved result{};
    auto resolve=[&](const char *const *selected,uint32_t count){return v::session_resolve(*c,"test",selected,count,states,remaining,order,8,&result);};
    const char *feature[]{"z_feature"};check(resolve(feature,1)==v::SESSION_RESOLVE_OK&&result.mod_count==2&&
        !strcmp(result.mods[0]->key,"core")&&!strcmp(result.mods[1]->key,"z_feature")&&
        !strcmp(result.sources.paths[v::SESSION_ECONOMY],"mods/core/economy.lua")&&!strcmp(result.sources.paths[v::SESSION_VISUALS],"mods/feature/visuals.lua"),"dependencies automatically precede dependent with real role paths");
    const uint64_t fingerprint=v::session_selection_fingerprint(result);
    const char *reverse[]{"z_feature","core"};check(resolve(reverse,2)==v::SESSION_RESOLVE_OK&&v::session_selection_fingerprint(result)==fingerprint,"selection order irrelevant");
    const char *badver[]{"bad_version"},*missing[]{"missing"},*cycle[]{"cycle1"},*conflict[]{"conflict","core"},*collision[]{"other","z_feature"},*duplicate[]{"core","core"};
    check(resolve(badver,1)==v::SESSION_RESOLVE_VERSION&&resolve(missing,1)==v::SESSION_RESOLVE_MISSING&&
        resolve(cycle,1)==v::SESSION_RESOLVE_CYCLE&&resolve(conflict,2)==v::SESSION_RESOLVE_CONFLICT&&
        resolve(collision,2)==v::SESSION_RESOLVE_ROLE_CONFLICT&&resolve(duplicate,2)==v::SESSION_RESOLVE_INVALID&&
        v::session_resolve(*c,"test",feature,1,states,remaining,order,7,&result)==v::SESSION_RESOLVE_LIMIT,"dependency/collision/budget failure closed");
    ui_client::SessionSelection ui{};ui_client::SessionLaunchPaths launch{};ui_client::RunOptions options{};
    uint32_t alternate=UINT32_MAX,feature_index=UINT32_MAX,core_index=UINT32_MAX,collision_index=UINT32_MAX;
    for(uint32_t i=0;i<c->map_count;++i)if(!strcmp(c->maps[i].key,"z_other_map"))alternate=i;
    for(uint32_t i=0;i<c->mod_count;++i){
        if(!strcmp(c->mods[i].key,"z_feature"))feature_index=i;
        else if(!strcmp(c->mods[i].key,"core"))core_index=i;
        else if(!strcmp(c->mods[i].key,"other"))collision_index=i;
    }
    check(ui_client::session_selection_open(ui,*c)&&ui.map_index!=alternate&&ui_client::session_selection_map(ui,alternate)==v::SESSION_RESOLVE_OK&&
          ui_client::session_selection_toggle(ui,feature_index)==v::SESSION_RESOLVE_OK&&
          ui_client::session_selection_choice(ui,feature_index)==ui_client::SessionModChoice::explicit_enabled&&
          ui_client::session_selection_choice(ui,core_index)==ui_client::SessionModChoice::dependency,
          "actual page state selects authored map and explicit/auto dependency choices");
    check(ui_client::session_selection_toggle(ui,collision_index)==v::SESSION_RESOLVE_ROLE_CONFLICT&&
          ui_client::session_selection_choice(ui,collision_index)==ui_client::SessionModChoice::disabled&&
          ui_client::session_selection_choice(ui,core_index)==ui_client::SessionModChoice::dependency&&
          ui_client::session_selection_launch(ui,launch,options),"conflicting page click preserves valid launch selection");
    ui_client::session_selection_close(ui);
    check(a::asset_release(server,h)==a::ASSET_OK&&!strcmp(options.scenario,"other.lua")&&
          !strcmp(options.economy,"mods/core/economy.lua")&&!strcmp(options.visuals,"mods/feature/visuals.lua")&&
          options.scenario==launch.paths[v::SESSION_SCENARIO]&&options.view==launch.paths[v::SESSION_CLIENT],
          "all launch paths own storage independently of destroyed catalog lease");
    constexpr char invalid[]=R"LUA(session_catalog{version=1,maps={{key=7,name="bad",sources={}}},mods={}})LUA";
    constexpr char traversal[]=R"LUA(session_catalog{version=1,maps={{key="bad",name="bad",sources={scenario="../bad.lua",match="x",economy="x",visuals="x",environment="x",client="x",audio="x",impact_fx="x"}}},mods={}})LUA";
    const char *invalids[]{invalid,traversal};
    for(uint32_t i=0;i<2;++i){a::AssetHandle rejected{};check(a::asset_request_memory(server,catalog_type,"reject.lua",i,invalids[i],strlen(invalids[i]),&rejected)==a::ASSET_OK&&!ready(rejected),"manifest strict type/path rejection");}
    a::asset_server_destroy(server);puts("Session catalog: confined authored map, stable mod closure, exact version/conflict and root bytes PASS");
}
