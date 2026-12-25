#include "remote_assets.hpp"
#include "client/assets/startup.hpp"
#include "veingine/assets/raw_bytes.hpp"
#include <string.h>
#include <stdlib.h>
namespace veingine::examples::veinbash::remote {
bool connection_options_valid(const Options &o){
    net::NetAddress address{};
    return net::net_tcp_endpoint(&address,o.address,o.port,false).status==net::net_ok&&
        bool(o.tls_trust)==bool(o.tls_name)&&bool(o.principal)==bool(o.ticket_file)&&
        (!o.principal||o.tls_trust)&&(net::net_address_is_loopback(&address)||o.principal);
}
bool parse(int argc,const char *const *argv,Options *out){
    if(!out||argc<1||!argv)return false;
    Options o{};bool address_present=false;
    for(int i=1;i<argc;++i){
        const auto *key=argv[i];
        if(!strcmp(key,"--smoke")&&!o.smoke){o.smoke=true;continue;}
        if(!strcmp(key,"--environment-smoke")&&!o.smoke){o.smoke=true;o.environment_smoke=true;continue;}
        if(!strcmp(key,"--work-smoke")&&!o.smoke){o.smoke=true;o.work_smoke=true;continue;}
        if(!strcmp(key,"--mobility-work-smoke")&&!o.smoke){o.smoke=o.work_smoke=o.mobility_smoke=true;continue;}
        if(!strcmp(key,"--service-stall-smoke")&&!o.smoke){o.smoke=o.service_stall_smoke=true;continue;}
        if(i+1>=argc||!argv[i+1]||!*argv[i+1])return false;
        const auto *value=argv[++i];
        if(!strcmp(key,"--assets")&&!o.root&&!o.pack)o.root=value;
        else if(!strcmp(key,"--asset-pack")&&!o.root&&!o.pack)o.pack=value;
        else if(!strcmp(key,"--catalog"))o.catalog=value;
        else if(!strcmp(key,"--map")&&!o.map)o.map=value;
        else if(!strcmp(key,"--view"))o.view=value;
        else if(!strcmp(key,"--capture")&&!o.capture)o.capture=value;
        else if(!strcmp(key,"--tls-ca")&&!o.tls_trust)o.tls_trust=value;
        else if(!strcmp(key,"--tls-host")&&!o.tls_name)o.tls_name=value;
        else if(!strcmp(key,"--principal")&&!o.principal)o.principal=value;
        else if(!strcmp(key,"--ticket-file")&&!o.ticket_file)o.ticket_file=value;
        else if(!strcmp(key,"--address")&&!address_present){o.address=value;address_present=true;}
        else if(!strcmp(key,"--port")&&!o.port){uint32_t port{};if(!parse_map_seed(value,&port)||!port||port>UINT16_MAX)return false;o.port=uint16_t(port);}
        else if(!strcmp(key,"--map-seed")&&!o.seed_override){if(!parse_map_seed(value,&o.seed))return false;o.seed_override=true;}
        else return false;
    }
    if((!o.root&&!o.pack)||(o.root&&o.pack)||!o.map||!connection_options_valid(o)||((o.environment_smoke||o.work_smoke)&&!o.capture))return false;
    *out=o;return true;
}
bool assets_open(Assets *out,const Options &o){
    if(!out)return false;
    auto &a=out->client;
    if(!client_assets_open(&a,o.root,o.view,o.pack)||!client_assets_load_catalog(a,o.catalog))return false;
    const auto *cat=client_session_catalog(a);
    if(!cat)return false;
    const auto count=cat->mod_count;
    auto *states=static_cast<uint8_t *>(calloc(count,1));auto *remaining=static_cast<uint32_t *>(calloc(count,sizeof(uint32_t)));
    auto **ordered=static_cast<const SessionMod **>(calloc(count,sizeof(SessionMod *)));
    if(count&&(!states||!remaining||!ordered)){free(states);free(remaining);free(ordered);return false;}
    SessionResolved selection{};
    const auto resolved=session_resolve(*cat,o.map,nullptr,0,states,remaining,ordered,count,&selection);
    free(states);free(remaining);free(ordered); // no selected mods, no borrowed ordered entries
    if(resolved!=SESSION_RESOLVE_OK||selection.inventory_profile!=SessionInventoryProfile::legacy)return false;
    if(o.seed_override&&!session_set_seed(selection,o.seed))return false;
    if(strcmp(selection.sources.paths[SESSION_CLIENT],o.view))return false;
    const auto generation=selection.map->generation_version;
    const auto seed=selection.seed;
    const auto selection_hash=session_selection_fingerprint(selection);
    char paths[SESSION_ROLE_COUNT][startup_path_bytes]{};
    for(uint32_t i=0;i<SESSION_ROLE_COUNT;++i){
        const auto *p=selection.sources.paths[i];if(!p||strlen(p)>=sizeof(paths[i]))return false;strcpy(paths[i],p);
    }
    OwnedSessionSchemaKeys schema_keys{};if(!session_schema_keys_copy(selection,&schema_keys))return false;
    const auto *cfg=client_config(a);
    if(!cfg||!platform::window_open(&out->window,{cfg->title,int(cfg->window_width),int(cfg->window_height),3,3,0,o.smoke,true},&out->error)||
       !client_assets_preload_ui(&a)){session_schema_keys_destroy(&schema_keys);return false;}
    assets::AssetHandle leases[SESSION_ROLE_COUNT]{};SessionPaths authority_paths{};
    for(auto role:session_authority_roles)authority_paths.paths[role]=paths[role];
    const bool authority=client_authority_sources(a,authority_paths,selection_hash,leases,&out->authority_signature,schema_keys.keys,schema_keys.count);
    session_schema_keys_destroy(&schema_keys);if(!authority)return false;
    a.limits.has_seed_override=generation!=0;a.limits.seed_override=seed;
    a.limits.generation_version_override=generation?generation:map_generation_version;
    const bool ready=client_assets_preload(&a,paths[SESSION_SCENARIO],paths[SESSION_MATCH],paths[SESSION_ECONOMY],paths[SESSION_VISUALS],paths[SESSION_ENVIRONMENT],leases);
    client_authority_release(a,leases);if(!ready)return false;
    const auto *loaded=client_content(a);
    return loaded&&loaded->generation_version==generation&&loaded->generation_seed==seed;
}
void assets_close(Assets *a){if(a){client_assets_destroy(&a->client);platform::window_close(&a->window);}}
}
