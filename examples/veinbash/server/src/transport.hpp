#pragma once
#include "protocol.hpp"
namespace veingine::examples::veinbash::server {
struct LocalTransport;
struct TransportStats {
    uint64_t connected{},accepted{},rejected{},malformed{},rate_limited{},reply_failures{},admission_deferred{},auth_accepted{},auth_denied{},auth_timeout{};
};
struct LocalTransportConfig {uint16_t port;const char *const *seats;uint32_t seat_count;uint64_t authority_fingerprint;net::NetSecurity security{};
    const char *admission_file{};uint32_t admission_pending{};uint64_t admission_timeout_ms{};
    ProjectionLimits projection_limits{};size_t projection_pending_bytes{};};
LocalTransport *transport_open(MatchRuntime *,LocalTransportConfig,uint16_t *bound_port);
// Explicitly loopback-only development transport. Optional TLS verifies the
// server certificate. The optional credential roster independently binds an
// authenticated principal to its explicit seat; without it, development
// peers remain unauthenticated and take the first free configured seat.
// All requests are pumped in one fixed-tick owner thread before match_tick.
bool transport_tick(LocalTransport *,uint64_t monotonic_ms);
TransportStats transport_stats(const LocalTransport *);
void transport_close(LocalTransport *);
} // namespace veingine::examples::veinbash::server
