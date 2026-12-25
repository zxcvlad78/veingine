#pragma once
#include "client/assets/assets.hpp"
#include "veingine/platform/window.hpp"
#include "veingine/net/socket.hpp"
namespace veingine::examples::veinbash::remote {
struct Assets {
    ClientAssets client;
    platform::Window window;
    platform::WindowError error;
    uint64_t authority_signature;
};
struct Options {
    const char *root{},*pack{},*catalog{"session_catalog.lua"},*map{},*view{"client.lua"},*capture{};
    const char *tls_trust{},*tls_name{},*principal{},*ticket_file{};
    const char *address{veingine::net::loopback_ipv4};
    uint16_t port{};bool seed_override{},smoke{};uint32_t seed{},foreground{},background{};bool environment_smoke{},work_smoke{},mobility_smoke{},service_stall_smoke{};
};
bool parse(int,const char *const *,Options *);
bool connection_options_valid(const Options &);
bool assets_open(Assets *,const Options &);
void assets_close(Assets *);
}
