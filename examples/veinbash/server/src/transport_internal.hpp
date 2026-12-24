#pragma once
#include "transport.hpp"
#include "projection_chunk.hpp"
// Private transport storage; production callers see only the opaque API.
// Regression tests use this header to induce actual socket backpressure and
// stale-generation failures without adding any diagnostic production endpoint.
namespace veingine::examples::veinbash::server::detail {
inline constexpr uint32_t no_seat=UINT32_MAX;
struct Seat {ecs::EcsEntity owner;uint32_t player;bool assigned;};
enum ReplyKind:uint8_t {NONE,AUTH,INFO,ORDER,SNAPSHOT,STOCK,ERROR};
struct Pending {
    rpc::TypedEvent event{};
    ReplyKind kind{};
    rpc::RpcStatus status{};
    PeerInfo info{};
    OrderReply order{};
    SnapshotReply snapshot{};
    StockReply stock{};
};
struct SnapshotFlight {uint8_t *logical{};uint32_t next{};uint64_t started_ms{};Pending ack{};};
struct Connection {
    session::NetPeerId peer{};
    uint32_t seat{no_seat},requests{};
    Pending pending{};SnapshotFlight snapshot{};
    uint64_t processed_order{},snapshot_ordinal{},admission_started{};
    bool close_after_reply{},synchronized{}; // matching snapshot successfully enqueued for this peer generation
};
}
namespace veingine::examples::veinbash::server {
struct LocalTransport {
    MatchRuntime *match;
    session::NetServer listener;
    rpc::Rpc endpoint;
    rpc::TypedMethods *methods;
    detail::Seat *seats;
    detail::Connection *connections;
    ProjectionWriter *projection;
    ProjectionLimits projection_limits;
    uint8_t chunk_frame[projection_wire_limit]; // shared frame scratch, never logical capacity
    uint64_t authority_fingerprint;
    AdmissionTable *admission;
    uint64_t admission_timeout_ms;
    uint32_t count,seat_count; // physical peers vs authored seats
    TransportStats stats;
};
}
