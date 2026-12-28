#include "client/app/options.hpp"
#include "content/map_seed.hpp"
#include "veingine/net/socket.hpp"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::examples::veinbash::client {
bool parse_options(int argc,const char *const *argv,RunOptions *out){
    if(!out||argc<1||!argv)return false;
    for(int i=0;i<argc;++i)if(!argv[i])return false;
    RunOptions o{};bool seed_present=false,version_present=false;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--smoke"))
            o.smoke = true;
        else if(!strcmp(argv[i],"--inventory-smoke")){o.inventory_smoke=true;o.smoke=true;}
        else if(!strcmp(argv[i],"--inventory-grid-smoke")){o.inventory_smoke=true;o.smoke=true;o.inventory_profile=SessionInventoryProfile::grid;}
        else if(!strcmp(argv[i],"--debug-smoke")){o.debug_smoke=true;o.console_smoke=true;o.smoke=true;}
        else if(!strcmp(argv[i],"--console-smoke")){o.console_smoke=true;o.smoke=true;}
        else if (!strcmp(argv[i],"--menu-smoke-start")&&o.menu_smoke==MenuSmoke::none)
            o.menu_smoke=MenuSmoke::start;
        else if (!strcmp(argv[i],"--menu-smoke-exit")&&o.menu_smoke==MenuSmoke::none)
            o.menu_smoke=MenuSmoke::exit;
        else if (!strcmp(argv[i],"--menu-smoke-settings")&&o.menu_smoke==MenuSmoke::none)
            o.menu_smoke=MenuSmoke::settings;
        else if (!strcmp(argv[i],"--menu-smoke-session")&&o.menu_smoke==MenuSmoke::none)
            o.menu_smoke=MenuSmoke::session;
        else if((!strcmp(argv[i],"--menu-smoke-connect-port")||!strcmp(argv[i],"--menu-smoke-connect-refusal-port"))&&o.menu_smoke==MenuSmoke::none&&i+1<argc){
            const bool refusal=!strcmp(argv[i],"--menu-smoke-connect-refusal-port");
            uint32_t port{};if(!parse_map_seed(argv[++i],&port)||!port||port>UINT16_MAX)return false;
            o.remote_port=uint16_t(port);o.menu_smoke=refusal?MenuSmoke::connect_refusal:MenuSmoke::connect;
        }else if(!strcmp(argv[i],"--menu-smoke-connect-address")&&i+1<argc&&!*o.remote_address){
            const auto *host=argv[++i];net::NetAddress address{};
            if(strlen(host)>=sizeof(o.remote_address)||net::net_tcp_endpoint(&address,host,1,false).status!=net::net_ok)return false;
            strcpy(o.remote_address,host);
        }else if (!strcmp(argv[i],"--menu-smoke-seed")&&o.menu_smoke==MenuSmoke::none)
            o.menu_smoke=MenuSmoke::seed;
        else if((!strcmp(argv[i],"--menu-smoke-save")||!strcmp(argv[i],"--menu-smoke-load")||!strcmp(argv[i],"--menu-smoke-load-invalid"))&&o.menu_smoke==MenuSmoke::none)
            o.menu_smoke=!strcmp(argv[i],"--menu-smoke-save")?MenuSmoke::save:!strcmp(argv[i],"--menu-smoke-load")?MenuSmoke::load:MenuSmoke::load_invalid;
        else if(!strcmp(argv[i],"--tls-ca")&&i+1<argc&&!o.tls_trust){o.tls_trust=argv[++i];if(!*o.tls_trust)return false;}
        else if(!strcmp(argv[i],"--tls-host")&&i+1<argc&&!o.tls_name){o.tls_name=argv[++i];if(!*o.tls_name)return false;}
        else if(!strcmp(argv[i],"--principal")&&i+1<argc&&!o.principal){o.principal=argv[++i];if(!*o.principal)return false;}
        else if(!strcmp(argv[i],"--ticket-file")&&i+1<argc&&!o.ticket_file){o.ticket_file=argv[++i];if(!*o.ticket_file)return false;}
        else if(!strcmp(argv[i],"--save-dir")&&i+1<argc&&!o.save_dir){o.save_dir=argv[++i];if(!*o.save_dir)return false;}
        else if (!strcmp(argv[i],"--settings-path")&&i+1<argc)o.settings_path=argv[++i];
        else if (!strcmp(argv[i], "--visible-smoke"))
            o.visible_smoke = true;
        else if (!strcmp(argv[i], "--production-smoke"))
            o.production_smoke = true;
        else if (!strcmp(argv[i], "--recruitment-smoke"))
            o.recruitment_smoke=o.production_smoke=true;
        else if(!strcmp(argv[i],"--crowd-smoke"))o.crowd_smoke=true;
        else if(!strcmp(argv[i],"--combat-smoke"))o.combat_smoke=true;
        else if(!strcmp(argv[i],"--orders-smoke"))o.orders_smoke=true;
        else if(!strcmp(argv[i],"--environment-smoke"))o.environment_smoke=true;
        else if(!strcmp(argv[i],"--environment-capture-prefix")&&i+1<argc)o.environment_capture=argv[++i];
        else if(!strcmp(argv[i],"--orders-capture")&&i+1<argc)o.orders_capture=argv[++i];
        else if(!strcmp(argv[i],"--resource-capture")&&i+1<argc)o.resource_capture=argv[++i];
        else if(!strcmp(argv[i],"--selection-capture")&&i+1<argc)o.selection_capture=argv[++i];
        else if(!strcmp(argv[i],"--combat-capture")&&i+1<argc)o.combat_capture=argv[++i];
        else if (!strcmp(argv[i], "--cargo-capture")&&i+1<argc)
            o.cargo_capture=argv[++i];
        else if (!strcmp(argv[i], "--work-capture-prefix")&&i+1<argc)
            o.work_capture_prefix=argv[++i];
        else if (!strcmp(argv[i], "--ui-capture")&&i+1<argc)
            o.ui_capture=argv[++i];
        else if (!strcmp(argv[i], "--profile"))
            o.profile = true;
        else if(!strcmp(argv[i],"--capture-height")&&i+1<argc){
            char *end{};o.capture_height=strtof(argv[++i],&end);
            if(!end||*end||!isfinite(o.capture_height)||o.capture_height<=0)return false;
        }
        else if(!strcmp(argv[i],"--capture-focus"))o.capture_focus=true;
        else if(!strcmp(argv[i],"--capture-hq"))o.capture_hq=true;
        else if(!strcmp(argv[i],"--capture-motion-prefix")&&i+1<argc)o.motion_prefix=argv[++i];
        else if(!strcmp(argv[i],"--menu-keyboard-capture")&&i+1<argc&&!o.menu_keyboard_capture){o.menu_keyboard_capture=argv[++i];if(!*o.menu_keyboard_capture)return false;}
        else if(!strcmp(argv[i],"--menu-world-capture")&&i+1<argc)o.menu_world_capture=argv[++i];
        else if(!strcmp(argv[i],"--menu-equipment-capture")&&i+1<argc&&!o.equipment_capture)o.equipment_capture=argv[++i];
        else if(!strcmp(argv[i],"--menu-stain-capture")&&i+1<argc&&!o.stain_capture)o.stain_capture=argv[++i];
        else if(!strcmp(argv[i],"--menu-bridge-capture")&&i+1<argc)o.menu_bridge_capture=argv[++i];
        else if (!strcmp(argv[i], "--capture") && i + 1 < argc)
            o.capture_path = argv[++i];
        else if (!strcmp(argv[i], "--assets") && i + 1 < argc&&!o.root&&!o.asset_pack){
            o.root=argv[++i];if(!*o.root)return false;
        }else if (!strcmp(argv[i], "--asset-pack") && i + 1 < argc&&!o.root&&!o.asset_pack){
            o.asset_pack=argv[++i];if(!*o.asset_pack)return false;
        }
        else if(!strcmp(argv[i],"--map-seed")&&i+1<argc&&!seed_present){
            if(!parse_map_seed(argv[++i],&o.map_seed))return false;
            seed_present=true;if(!version_present)o.generation_version=map_generation_version;
        }
        else if(!strcmp(argv[i],"--map-generation")&&i+1<argc&&!version_present){
            if(!parse_map_seed(argv[++i],&o.generation_version)||!map_generation_supported(o.generation_version))return false;
            version_present=true;
        }
        else if(!strcmp(argv[i],"--catalog")&&i+1<argc)
            o.catalog=argv[++i];
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc)
            o.scenario = argv[++i];
        else if (!strcmp(argv[i], "--view") && i + 1 < argc)
            o.view = argv[++i];
        else if(!strcmp(argv[i],"--match")&&i+1<argc)o.match=argv[++i];
        else if(!strcmp(argv[i],"--economy")&&i+1<argc)o.economy=argv[++i];
        else if(!strcmp(argv[i],"--visuals")&&i+1<argc)o.visuals=argv[++i];
        else if(!strcmp(argv[i],"--environment")&&i+1<argc)o.environment=argv[++i];
        else if(!strcmp(argv[i],"--audio")&&i+1<argc)o.audio=argv[++i];
        else if(!strcmp(argv[i],"--impact-fx")&&i+1<argc)o.impact_fx=argv[++i];
        else
            return false;
    }
    if(*o.remote_address&&o.menu_smoke!=MenuSmoke::connect&&o.menu_smoke!=MenuSmoke::connect_refusal)return false;
    if(bool(o.tls_trust)!=bool(o.tls_name)||bool(o.principal)!=bool(o.ticket_file)||(o.principal&&!o.tls_trust))return false;
    if((o.crowd_smoke&&o.production_smoke)||(o.combat_smoke&&(o.crowd_smoke||o.production_smoke))||
       (o.orders_smoke&&(o.combat_smoke||o.crowd_smoke||o.production_smoke))||(o.orders_capture&&!o.orders_smoke)||
       (o.environment_smoke&&(o.orders_smoke||o.combat_smoke||o.crowd_smoke||o.production_smoke))||(o.environment_capture&&!o.environment_smoke))return false;
    if((o.visible_smoke||o.production_smoke||o.crowd_smoke||o.profile||o.capture_height>0||o.capture_focus||o.capture_hq||o.motion_prefix||o.cargo_capture||o.ui_capture||o.work_capture_prefix||o.resource_capture||o.selection_capture||o.combat_capture||o.combat_smoke||o.orders_smoke||o.environment_smoke)&&!o.smoke)return false;
    if(version_present&&!seed_present)return false;
    if(o.smoke&&o.menu_smoke!=MenuSmoke::none)return false;
    if((o.menu_world_capture||o.menu_bridge_capture)&&o.menu_smoke!=MenuSmoke::seed&&o.menu_smoke!=MenuSmoke::start&&o.menu_smoke!=MenuSmoke::session&&o.menu_smoke!=MenuSmoke::connect&&o.menu_smoke!=MenuSmoke::connect_refusal&&o.menu_smoke!=MenuSmoke::load)return false;
    if(o.menu_keyboard_capture&&o.menu_smoke!=MenuSmoke::exit)return false;
    if(o.stain_capture&&(o.menu_smoke!=MenuSmoke::load||!*o.stain_capture||o.equipment_capture))return false;
    if(o.equipment_capture&&((o.menu_smoke!=MenuSmoke::session&&o.menu_smoke!=MenuSmoke::load)||!*o.equipment_capture))return false;
    if(o.console_smoke&&(o.visible_smoke||o.production_smoke||o.recruitment_smoke||o.crowd_smoke||o.combat_smoke||o.orders_smoke||o.environment_smoke))return false;
    if(o.menu_smoke==MenuSmoke::settings&&!o.settings_path)return false;
    if((o.menu_smoke==MenuSmoke::save||o.menu_smoke==MenuSmoke::load||o.menu_smoke==MenuSmoke::load_invalid)&&!o.save_dir)return false;
    *out=o;return true;
}
} // namespace veingine::examples::veinbash::client
