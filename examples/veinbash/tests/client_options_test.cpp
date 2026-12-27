#include "client/app/options.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
namespace c=veingine::examples::veinbash::client;
static void check(bool valid,const char *label){if(!valid){fprintf(stderr,"Client options: %s\n",label);exit(1);}}
template<size_t N>static bool parse(c::RunOptions &out,const char *const (&args)[N]){
    return c::parse_options(int(N),args,&out);
}
int main(){
    c::RunOptions o{};
    const char *defaults[]{"veinbash"};
    check(parse(o,defaults)&&!o.smoke&&!o.root&&!strcmp(o.scenario,"veinbash.lua")&&
          !strcmp(o.view,"client.lua")&&!strcmp(o.economy,"economy.lua")&&!strcmp(o.visuals,"visuals.lua")&&
          !strcmp(o.environment,"environment.lua")&&!strcmp(o.audio,"audio.lua"),"authored defaults and ordinary launch");
    const char *full[]{"veinbash","--smoke","--recruitment-smoke","--profile","--ui-capture","ui.bmp",
                       "--cargo-capture","cargo.bmp","--capture-height","30","--capture","final.bmp"};
    check(parse(o,full)&&o.smoke&&o.production_smoke&&o.recruitment_smoke&&o.profile&&o.capture_height==30&&
          !strcmp(o.ui_capture,"ui.bmp")&&!strcmp(o.cargo_capture,"cargo.bmp")&&!strcmp(o.capture_path,"final.bmp"),"existing production diagnostics");
    const char *queue[]{"veinbash","--smoke","--orders-smoke","--orders-capture","queue.bmp","--assets","data",
                        "--scenario","scenario.lua","--view","view.lua","--economy","econ.lua","--visuals","vis.lua","--environment","env.lua","--audio","mix.lua"};
    check(parse(o,queue)&&o.orders_smoke&&!o.production_smoke&&!strcmp(o.orders_capture,"queue.bmp")&&
          !strcmp(o.root,"data")&&!strcmp(o.scenario,"scenario.lua")&&!strcmp(o.view,"view.lua")&&
          !strcmp(o.economy,"econ.lua")&&!strcmp(o.visuals,"vis.lua")&&
          !strcmp(o.environment,"env.lua")&&!strcmp(o.audio,"mix.lua"),"queue diagnostic and custom content entrypoints");
    const char *conflict[]{"veinbash","--smoke","--orders-smoke","--combat-smoke"};
    check(!parse(o,conflict)&&o.orders_smoke&&!o.combat_smoke,"conflicting diagnostics fail without publishing partial options");
    const char *environment[]{"veinbash","--smoke","--environment-smoke","--environment-capture-prefix","weather"};
    check(parse(o,environment)&&o.environment_smoke&&!strcmp(o.environment_capture,"weather"),"environment diagnostic");
    const char *orphan[]{"veinbash","--smoke","--orders-capture","queue.bmp"};
    const char *no_smoke[]{"veinbash","--production-smoke"};
    const char *no_value[]{"veinbash","--capture-height"};
    const char *nan[]{"veinbash","--smoke","--capture-height","nan"};
    const char *unknown[]{"veinbash","--unknown"};
    check(!parse(o,orphan)&&!parse(o,no_smoke)&&!parse(o,no_value)&&!parse(o,nan)&&!parse(o,unknown)&&
          !c::parse_options(1,nullptr,&o),"invalid flags rejected before window creation");
    const char *menu_start[]{"veinbash","--menu-smoke-start"};
    const char *menu_exit[]{"veinbash","--menu-smoke-exit"};
    const char *keyboard_capture[]{"veinbash","--menu-smoke-exit","--menu-keyboard-capture","focus.ppm"};
    const char *keyboard_orphan[]{"veinbash","--menu-keyboard-capture","focus.ppm"};
    const char *keyboard_wrong[]{"veinbash","--menu-smoke-start","--menu-keyboard-capture","focus.ppm"};
    const char *keyboard_empty[]{"veinbash","--menu-smoke-exit","--menu-keyboard-capture",""};
    const char *keyboard_duplicate[]{"veinbash","--menu-smoke-exit","--menu-keyboard-capture","a","--menu-keyboard-capture","b"};
    check(parse(o,keyboard_capture)&&!strcmp(o.menu_keyboard_capture,"focus.ppm")&&
          !parse(o,keyboard_orphan)&&!parse(o,keyboard_wrong)&&!parse(o,keyboard_empty)&&!parse(o,keyboard_duplicate)&&
          !strcmp(o.menu_keyboard_capture,"focus.ppm"),"keyboard capture tied to exact diagnostic and transactional parse");
    const char *menu_settings[]{"veinbash","--menu-smoke-settings","--settings-path","prefs.vbs"};
    const char *menu_settings_missing[]{"veinbash","--menu-smoke-settings"};
    check(parse(o,menu_settings)&&o.menu_smoke==c::MenuSmoke::settings&&!strcmp(o.settings_path,"prefs.vbs")&&!parse(o,menu_settings_missing),"settings smoke uses explicit isolated profile");
    const char *connect_smoke[]{"veinbash","--menu-smoke-connect-port","65535"};
    const char *connect_refusal[]{"veinbash","--menu-smoke-connect-refusal-port","2222"};
    const char *connect_zero[]{"veinbash","--menu-smoke-connect-port","0"};
    const char *connect_overflow[]{"veinbash","--menu-smoke-connect-port","65536"};
    const char *connect_duplicate[]{"veinbash","--menu-smoke-connect-port","1234","--menu-smoke-connect-port","5678"};
    check(parse(o,connect_smoke)&&o.menu_smoke==c::MenuSmoke::connect&&o.remote_port==65535&&
          !parse(o,connect_zero)&&!parse(o,connect_overflow)&&!parse(o,connect_duplicate)&&
          parse(o,connect_refusal)&&o.menu_smoke==c::MenuSmoke::connect_refusal&&o.remote_port==2222,"strict Connect diagnostic port");
    const char *endpoint[]{"veinbash","--menu-smoke-connect-port","1234","--menu-smoke-connect-address","::1"};
    const char *endpoint_uri[]{"veinbash","--menu-smoke-connect-port","1234","--menu-smoke-connect-address","tcp://127.0.0.1"};
    const char *endpoint_orphan[]{"veinbash","--menu-smoke-connect-address","127.0.0.2"};
    check(parse(o,endpoint)&&!strcmp(o.remote_address,"::1")&&!parse(o,endpoint_uri)&&!parse(o,endpoint_orphan),"strict explicit Connect address diagnostic");
    const char *tls[]{ "veinbash","--tls-ca","ca.pem","--tls-host","localhost" };
    const char *tls_missing[]{ "veinbash","--tls-ca","ca.pem" };
    const char *tls_duplicate[]{ "veinbash","--tls-ca","ca.pem","--tls-ca","other.pem","--tls-host","localhost" };
    check(parse(o,tls)&&!strcmp(o.tls_trust,"ca.pem")&&!strcmp(o.tls_name,"localhost")&&
          !parse(o,tls_missing)&&!parse(o,tls_duplicate),"explicit paired TLS path and reference name");
    const char *auth[]{"veinbash","--tls-ca","ca.pem","--tls-host","localhost","--principal","test-principal","--ticket-file","ticket"};
    const char *auth_plain[]{"veinbash","--principal","test-principal","--ticket-file","ticket"};
    const char *auth_missing[]{"veinbash","--tls-ca","ca.pem","--tls-host","localhost","--principal","test-principal"};
    check(parse(o,auth)&&!strcmp(o.principal,"test-principal")&&!strcmp(o.ticket_file,"ticket")&&
          !parse(o,auth_plain)&&!parse(o,auth_missing),"authentication config requires explicit TLS and ticket path");
    const char *menu_conflict[]{"veinbash","--menu-smoke-start","--smoke"};
    const char *menu_session[]{"veinbash","--menu-smoke-session","--catalog","fixture.lua","--capture","session.bmp"};
    check(parse(o,menu_session)&&o.menu_smoke==c::MenuSmoke::session&&!strcmp(o.catalog,"fixture.lua")&&!strcmp(o.capture_path,"session.bmp"),"session diagnostic uses actual selected catalog and capture path");
    check(parse(o,menu_start)&&!o.smoke&&o.menu_smoke==c::MenuSmoke::start&&
          parse(o,menu_exit)&&o.menu_smoke==c::MenuSmoke::exit&&!parse(o,menu_conflict),"independent menu diagnostic modes");
    const char *equipment[]{"veinbash","--menu-smoke-session","--menu-equipment-capture","brace"};
    const char *equipment_orphan[]{"veinbash","--menu-equipment-capture","brace"};
    const char *equipment_empty[]{"veinbash","--menu-smoke-session","--menu-equipment-capture",""};
    const char *equipment_duplicate[]{"veinbash","--menu-smoke-session","--menu-equipment-capture","a","--menu-equipment-capture","b"};
    const char *equipment_load[]{"veinbash","--menu-smoke-load","--save-dir","fixture","--menu-equipment-capture","restored"};
    const char *equipment_load_missing[]{"veinbash","--menu-smoke-load","--menu-equipment-capture","restored"};
    check(parse(o,equipment)&&!strcmp(o.equipment_capture,"brace")&&!parse(o,equipment_orphan)&&
          !parse(o,equipment_empty)&&!parse(o,equipment_duplicate)&&parse(o,equipment_load)&&o.menu_smoke==c::MenuSmoke::load&&
          !parse(o,equipment_load_missing),"equipment/frame diagnostic explicit and isolated");
    const char *pack[]{"veinbash","--asset-pack","game.vngpck","--menu-smoke-session"};
    const char *sources_conflict[]{"veinbash","--assets","dir","--asset-pack","game.vngpck"};
    const char *reverse_conflict[]{"veinbash","--asset-pack","game.vngpck","--assets","dir"};
    const char *empty_pack[]{"veinbash","--asset-pack",""};
    const char *missing_pack[]{"veinbash","--asset-pack"};
    check(parse(o,pack)&&!o.root&&!strcmp(o.asset_pack,"game.vngpck")&&o.menu_smoke==c::MenuSmoke::session,"packed runtime source");
    check(!parse(o,sources_conflict)&&!parse(o,reverse_conflict)&&!parse(o,empty_pack)&&!parse(o,missing_pack)&&!strcmp(o.asset_pack,"game.vngpck"),"source exclusivity and transactional parse");
    puts("Client options: public CLI, conflicting modes, invalid arguments and transactional parse PASS");
}
