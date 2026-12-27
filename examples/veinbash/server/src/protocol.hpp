#pragma once
#include "simulation/match/portable_order.hpp"
#include "admission.hpp"
#include "simulation/match/portable_placement.hpp"
#include "simulation/match/portable_production.hpp"
#include "projection.hpp"
#include "veingine/rpc/typed.hpp"
namespace veingine::examples::veinbash::server {
struct PeerInfo {char player[128];uint64_t tick,authority_fingerprint;ProjectionLimits projection_limits{};};
struct OrderReply {bool accepted;uint64_t tick,processed_order;};
struct SnapshotRequest {uint64_t authority_fingerprint;ProjectionLimits limits{};};
struct SnapshotReply {uint64_t tick,ordinal,processed_order;uint32_t bytes,chunks;};
inline constexpr char stock_method[]="veinbash.stock.read";
inline constexpr char snapshot_method[]="veinbash.snapshot.pull";
inline constexpr char admission_method[]="veinbash.session.authenticate";
inline constexpr char info_method[]="veinbash.session.info";
inline constexpr char placement_method[]="veinbash.command.placement";
inline constexpr char production_method[]="veinbash.command.production";
inline constexpr char order_method[]="veinbash.command.order";
// Technical local transport bounds; one versioned protocol for both ends.
// No native handles, owner fields or arbitrary state write methods.
inline constexpr uint32_t local_protocol_version=14;
inline constexpr uint32_t calls_per_peer=16;
inline constexpr uint32_t requests_per_tick=4;
inline constexpr uint32_t events_per_peer_tick=16;
inline constexpr size_t rpc_payload_limit=512;
inline constexpr uint64_t call_timeout_ms=3000;
enum MethodAccess : uint32_t { awaiting_admission=1, assigned_seat=2 };
rpc::TypedMethods *local_methods(rpc::TypedAuthorization={});
session::NetSessionConfig local_session_config();
bool local_rpc_config(const rpc::TypedMethods *,uint32_t seats,rpc::RpcConfig *);
} // namespace veingine::examples::veinbash::server
