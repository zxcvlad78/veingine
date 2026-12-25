#include "content/session_catalog.hpp"
#include "content/content.hpp"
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
    uint64_t original{},changed{};check(v::session_source_fingerprint(initial,bytes,&original)&&v::session_schema_fingerprint(original,nullptr,0,&changed)&&changed==original,"root-entrypoint byte fingerprint and unchanged legacy no-schema hash");
    const v::SessionMap *generated=nullptr;
    for(uint32_t i=0;i<actual->map_count;++i)if(actual->maps[i].generation_version)generated=actual->maps+i;
    v::SessionResolved seeded{};uint64_t seed_a{},seed_b{};
    check(generated&&v::session_resolve(*actual,generated->key,nullptr,0,nullptr,nullptr,nullptr,0,&seeded)==v::SESSION_RESOLVE_OK&&
          v::session_set_seed(seeded,0)&&v::session_source_fingerprint(seeded,bytes,&seed_a)&&
          v::session_set_seed(seeded,UINT32_MAX)&&v::session_source_fingerprint(seeded,bytes,&seed_b)&&seed_a!=seed_b&&
          v::session_set_seed(seeded,0)&&v::session_source_fingerprint(seeded,bytes,&changed)&&changed==seed_a&&
          !v::session_set_seed(initial,42),"generator version/seed + identical root source bytes fingerprint");
    uint32_t parsed=17;
    check(v::parse_map_seed("4294967295",&parsed)&&parsed==UINT32_MAX&&
          !v::parse_map_seed("4294967296",&parsed)&&parsed==UINT32_MAX&&!v::parse_map_seed("-1",&parsed)&&
          !v::parse_map_seed("1x",&parsed)&&!v::parse_map_seed("",&parsed),"decimal seed boundaries");
    const uint8_t different[]{1,2,3};bytes[0].bytes=different;bytes[0].size=sizeof(different);
    check(v::session_source_fingerprint(initial,bytes,&changed)&&original!=changed,"source bytes, not only path strings");
    bytes[0].path="../outside";check(!v::session_source_fingerprint(initial,bytes,&changed),"source role path mismatch");
    constexpr char fixture[]=R"LUA(
local ver={major=1,minor=0,patch=0}
local function mod(key, deps, conflicts, overrides, schemas)
 return {key=key,name=key,version=ver,dependencies=deps,conflicts=conflicts,overrides=overrides,schemas=schemas}
end
session_catalog {version=1,maps={{key="test",name="Test",schemas={"schema/map.schema"},sources={scenario="a.lua",match="b.lua",economy="c.lua",visuals="d.lua",environment="e.lua",client="f.lua",audio="g.lua",impact_fx="h.lua"}},
 {key="z_other_map",name="Other map",schemas={"schema/map.schema"},sources={scenario="other.lua",match="b.lua",economy="c.lua",visuals="d.lua",environment="e.lua",client="f.lua",audio="g.lua",impact_fx="h.lua"}}},mods={
 mod("z_feature",{{key="core",version=ver}},{},{visuals="mods/feature/visuals.lua"},{"schema/z.feature.schema"}),
 mod("core",{},{},{economy="mods/core/economy.lua"},{"schema/a.core.schema"}),
 mod("schema_collision",{},{},{},{"schema/a.core.schema"}),
 mod("bad_version",{{key="core",version={major=2,minor=0,patch=0}}},{},{}),
 mod("missing",{{key="absent",version=ver}},{},{}),
 mod("cycle1",{{key="cycle2",version=ver}},{},{}),
 mod("cycle2",{{key="cycle1",version=ver}},{},{}),
 mod("conflict",{},{"core"},{}),
 mod("other",{},{},{economy="mods/other/economy.lua"})
}}
)LUA";
    a::AssetHandle h{};check(a::asset_request_memory(server,catalog_type,"fixture.lua",0,fixture,sizeof(fixture)-1,&h)==a::ASSET_OK&&ready(h),"restricted manifest fixture");
    const auto *c=static_cast<const v::SessionCatalog *>(a::asset_get(server,h,catalog_type));check(c&&c->mod_count==9,"parsed stable keys");
    uint8_t states[9]{};uint32_t remaining[9]{};const v::SessionMod *order[9]{};v::SessionResolved result{};
    auto resolve=[&](const char *const *selected,uint32_t count){return v::session_resolve(*c,"test",selected,count,states,remaining,order,9,&result);};
    const char *feature[]{"z_feature"};check(resolve(feature,1)==v::SESSION_RESOLVE_OK&&result.mod_count==2&&
        !strcmp(result.mods[0]->key,"core")&&!strcmp(result.mods[1]->key,"z_feature")&&
        !strcmp(result.sources.paths[v::SESSION_ECONOMY],"mods/core/economy.lua")&&!strcmp(result.sources.paths[v::SESSION_VISUALS],"mods/feature/visuals.lua"),"dependencies automatically precede dependent with real role paths");
    const uint64_t fingerprint=v::session_selection_fingerprint(result);
    const char *keys[v::session_schema_file_limit]{};uint32_t schema_count{};
    check(v::session_schema_keys(result,keys,v::session_schema_file_limit,&schema_count)==v::SESSION_RESOLVE_OK&&schema_count==3&&
          !strcmp(keys[0],"schema/a.core.schema")&&!strcmp(keys[1],"schema/map.schema")&&!strcmp(keys[2],"schema/z.feature.schema")&&
          v::session_schema_keys(result,keys,2,&schema_count)==v::SESSION_RESOLVE_LIMIT,"canonical map + dependency schema union, bounded capacity");
    const uint8_t exact[]{1,2,3},altered[]{1,2,4};
    const v::SessionSourceBytes schema_sources[]{{"schema/a.core.schema",exact,sizeof(exact)},{"schema/map.schema",exact,sizeof(exact)},{"schema/z.feature.schema",exact,sizeof(exact)}};
    v::SessionSourceBytes new_sources[3];memcpy(new_sources,schema_sources,sizeof(new_sources));new_sources[2].bytes=altered;
    uint64_t first_hash{},second_hash{};
    check(v::session_schema_fingerprint(fingerprint,schema_sources,3,&first_hash)&&v::session_schema_fingerprint(fingerprint,new_sources,3,&second_hash)&&
          first_hash!=second_hash&&!v::session_source_fingerprint(result,bytes,&second_hash),"exact schema bytes influence session identity, role-only helper refuses partial closure");
    const v::SessionSourceBytes repeated[]{schema_sources[0],schema_sources[0]};
    check(!v::session_schema_fingerprint(fingerprint,repeated,2,&second_hash),"duplicate source hash refused");
    const char *schema_collision[]{"core","schema_collision"};
    check(resolve(schema_collision,2)==v::SESSION_RESOLVE_ROLE_CONFLICT,"same schema file across selected mods rejected");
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
    ui_client::SessionSelection retry{};
    check(ui_client::session_selection_open(retry,*c)&&ui_client::session_selection_restore(retry,launch,options)&&
          retry.map_index==alternate&&ui_client::session_selection_choice(retry,feature_index)==ui_client::SessionModChoice::explicit_enabled&&
          ui_client::session_selection_choice(retry,core_index)==ui_client::SessionModChoice::dependency,
          "failed save load retries exact selected mod closure and map");
    ui_client::session_selection_close(retry);ui_client::session_selection_close(ui);
    check(a::asset_release(server,h)==a::ASSET_OK&&!strcmp(options.scenario,"other.lua")&&
          !strcmp(options.economy,"mods/core/economy.lua")&&!strcmp(options.visuals,"mods/feature/visuals.lua")&&
          options.scenario==launch.paths[v::SESSION_SCENARIO]&&options.view==launch.paths[v::SESSION_CLIENT]&&
          options.schema_count==3&&options.schema_keys==launch.schema_keys&&!strcmp(options.schema_keys[0],"schema/a.core.schema")&&
          !strcmp(options.schema_keys[2],"schema/z.feature.schema"),
          "all launch paths own storage independently of destroyed catalog lease");
    ui_client::session_launch_close(launch);
    // Explicit native inventory profile selection is catalog data, not a
    // particular map/mod name. Legacy mode has exactly the old hash domain.
    constexpr char profiles[]=R"LUA(
local source={scenario="a",match="b",economy="c",visuals="d",environment="e",client="f",audio="g",impact_fx="h"}
session_catalog{version=1,maps={{key="base",name="Base",sources=source},{key="modern",name="Modern",sources=source,inventory_profile="grid"}},
mods={{key="carry",name="Carry",version={major=1,minor=0,patch=0},dependencies={},conflicts={},overrides={scenario="physical.lua"},inventory_profile="physical"},
{key="pockets",name="Pockets",version={major=1,minor=0,patch=0},dependencies={},conflicts={},overrides={scenario="grid.lua"},inventory_profile="grid"}}})LUA";
    a::AssetHandle profile_handle{};check(a::asset_request_memory(server,catalog_type,"profiles.lua",0,profiles,sizeof(profiles)-1,&profile_handle)==a::ASSET_OK&&ready(profile_handle),"actual profile catalog parse");
    const auto *pc=static_cast<const v::SessionCatalog *>(a::asset_get(server,profile_handle,catalog_type));
    uint8_t ps[2]{};uint32_t pr[2]{};const v::SessionMod *po[2]{};v::SessionResolved profile{};
    check(pc&&v::session_resolve(*pc,"base",nullptr,0,ps,pr,po,2,&profile)==v::SESSION_RESOLVE_OK&&profile.inventory_profile==v::SessionInventoryProfile::legacy,"legacy map profile default");
    const auto base_hash=v::session_selection_fingerprint(profile);auto changed_profile=profile;changed_profile.inventory_profile=v::SessionInventoryProfile::grid;
    check(base_hash&&v::session_selection_fingerprint(changed_profile)!=base_hash,"same sources with different profile have different fingerprint");
    const char *carry[]={"carry"},*pockets[]={"pockets"};
    check(v::session_resolve(*pc,"modern",carry,1,ps,pr,po,2,&profile)==v::SESSION_RESOLVE_ROLE_CONFLICT&&
          v::session_resolve(*pc,"base",pockets,1,ps,pr,po,2,&profile)==v::SESSION_RESOLVE_OK&&profile.inventory_profile==v::SessionInventoryProfile::grid&&
          v::session_resolve(*pc,"base",carry,1,ps,pr,po,2,&profile)==v::SESSION_RESOLVE_OK&&profile.inventory_profile==v::SessionInventoryProfile::physical,"profile conflict and explicit override");
    v::ContentLimits limits{};
    check(v::session_inventory_limits(profile.inventory_profile,limits)&&limits.physical_inventory_profile&&!limits.storage_grid_profile&&
          v::session_inventory_limits(v::SessionInventoryProfile::grid,limits)&&limits.physical_inventory_profile&&limits.storage_grid_profile&&
          !v::session_inventory_limits(static_cast<v::SessionInventoryProfile>(255),limits)&&limits.storage_grid_profile&&
          v::session_inventory_limits(v::SessionInventoryProfile::legacy,limits)&&!limits.physical_inventory_profile&&!limits.storage_grid_profile,"profile changes only native loader flags and rejects unknown");
    ui_client::SessionSelection profile_ui{};ui_client::SessionLaunchPaths profile_launch{};ui_client::RunOptions profile_options{};
    check(ui_client::session_selection_open(profile_ui,*pc)&&ui_client::session_selection_map(profile_ui,1)==v::SESSION_RESOLVE_OK&&
          ui_client::session_selection_launch(profile_ui,profile_launch,profile_options)&&profile_options.inventory_profile==v::SessionInventoryProfile::grid&&
          ui_client::session_selection_map(profile_ui,0)==v::SESSION_RESOLVE_OK&&ui_client::session_selection_launch(profile_ui,profile_launch,profile_options)&&
          profile_options.inventory_profile==v::SessionInventoryProfile::legacy,"actual launch selection applies and resets profile");
    ui_client::session_selection_close(profile_ui);ui_client::session_launch_close(profile_launch);check(a::asset_release(server,profile_handle)==a::ASSET_OK,"profile lease released");
    constexpr char invalid[]=R"LUA(session_catalog{version=1,maps={{key=7,name="bad",sources={}}},mods={}})LUA";
    constexpr char traversal[]=R"LUA(session_catalog{version=1,maps={{key="bad",name="bad",sources={scenario="../bad.lua",match="x",economy="x",visuals="x",environment="x",client="x",audio="x",impact_fx="x"}}},mods={}})LUA";
    constexpr char bad_schema_path[]=R"LUA(session_catalog{version=1,maps={{key="bad",name="Bad",sources={scenario="a",match="b",economy="c",visuals="d",environment="e",client="f",audio="g",impact_fx="h"},schemas={"../bad.schema"}}},mods={}})LUA";
    constexpr char duplicate_schema[]=R"LUA(session_catalog{version=1,maps={{key="bad",name="Bad",sources={scenario="a",match="b",economy="c",visuals="d",environment="e",client="f",audio="g",impact_fx="h"},schemas={"bad.schema","bad.schema"}}},mods={}})LUA";
    constexpr char too_many_schemas[]=R"LUA(local files={} for i=1,257 do files[i]="schema/"..i..".schema" end session_catalog{version=1,maps={{key="bad",name="Bad",sources={scenario="a",match="b",economy="c",visuals="d",environment="e",client="f",audio="g",impact_fx="h"},schemas=files}},mods={}})LUA";
    constexpr char invalid_profile[]=R"LUA(session_catalog{version=1,maps={{key="bad",name="Bad",sources={scenario="a",match="b",economy="c",visuals="d",environment="e",client="f",audio="g",impact_fx="h"},inventory_profile="invented"}},mods={}})LUA";
    constexpr char implicit_profile[]=R"LUA(session_catalog{version=1,maps={{key="base",name="Base",sources={scenario="a",match="b",economy="c",visuals="d",environment="e",client="f",audio="g",impact_fx="h"}}},mods={{key="bad",name="Bad",version={major=1,minor=0,patch=0},dependencies={},conflicts={},overrides={},inventory_profile="grid"}}})LUA";
    const char *invalids[]{invalid,traversal,bad_schema_path,duplicate_schema,too_many_schemas,invalid_profile,implicit_profile};
    for(uint32_t i=0;i<sizeof(invalids)/sizeof(*invalids);++i){a::AssetHandle rejected{};check(a::asset_request_memory(server,catalog_type,"reject.lua",i,invalids[i],strlen(invalids[i]),&rejected)==a::ASSET_OK&&!ready(rejected),"manifest strict type/path rejection");}
    a::asset_server_destroy(server);puts("Session catalog: confined authored map, stable mod closure, exact version/conflict and root bytes PASS");
}
