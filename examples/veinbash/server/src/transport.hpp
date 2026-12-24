#pragma once
#include "protocol.hpp"
namespace veingine::examples::veinbash::server {
struct LocalTransport;
struct TransportStats {
    uint64_t connected{},accepted{},rejected{},malformed{},rate_limited{},reply_failures{},admission_deferred{},auth_accepted{},auth_denied{},auth_timeout{};
};
struct LocalTransportConfig {uint16_t port;const char *const *seats;uint32_t seat_count;uint64_t authority_fingerprint;net::NetSecurity security{};
    const char *admission_file{};uint32_t admission_pending{};uint64_t admission_timeout_ms{};
    ProjectionLimits projection_limits{};size_t projection_pending_bytes{};const char *bind_address{net::loopback_ipv4};};
LocalTransport *transport_open(MatchRuntime *,LocalTransportConfig,uint16_t *bound_port);
// Defaults to loopback. A non-loopback listener requires TLS and a validated
// private admission roster. Explicit loopback development mode may instead
// omit authentication and assign the first free configured seat.
// All requests are pumped in one fixed-tick owner thread before match_tick.
bool transport_tick(LocalTransport *,uint64_t monotonic_ms);
TransportStats transport_stats(const LocalTransport *);
void transport_close(LocalTransport *);
} // namespace veingine::examples::veinbash::server
