#pragma once
#include "simulation/match/match_save.hpp"
#include "projection.hpp"
#include "veingine/net/socket.hpp"
namespace veingine::examples::veinbash::server {
struct Options {
    const char *root{},*catalog{},*map{};
    const char **mods{},**seats{}; // two caller-owned argc-entry arrays
    uint32_t mod_count{},seat_count{};
    uint16_t port{};bool listening{},loopback_only{};
    const char *bind_address{net::loopback_ipv4};
    const char *tls_cert{},*tls_key{},*admission_file{};
    uint32_t admission_pending{};uint64_t admission_timeout_ms{};
    bool has_map_seed{};uint32_t map_seed{};
    uint64_t ticks{}; // additional ticks from the initial or restored tick; zero = until signal
    const char *load_save{},*save_on_stop{};
    bool replace_save{};
    // Technical memory/row budgets, independently configurable by operator.
    ProjectionLimits projection_limits{};size_t projection_pending_bytes{};
    MatchSaveLimits save_limits{64u<<20,64u<<20,1u<<20};
};
// scratch has capacity 2*argc pointers.
bool options_parse(int argc,const char *const *argv,const char **scratch,Options *out);
} // namespace veingine::examples::veinbash::server
