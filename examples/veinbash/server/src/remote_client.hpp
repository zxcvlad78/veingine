#pragma once
#include "projection_client.hpp"
namespace veingine::examples::veinbash::server {
struct RemoteClient;
enum class RemoteState:uint8_t {connecting,verifying,synchronizing,ready,closed,fault,authenticating};
struct RemoteConfig {
    uint64_t authority_fingerprint;
    uint64_t snapshot_interval_ms;
    uint64_t prediction_limit_ms; // bounded presentation horizon
    uint32_t queue_capacity; // bounded by protocol call capacity
    net::NetSecurity security{}; // explicit server-verified TLS, or intentional local plaintext
    AdmissionClientFiles admission{};
    ProjectionLimits projection_limits{}; // explicit client opt-in; graphical default unchanged
};
enum class RemoteFailure:uint8_t {none,transport,content_mismatch,certificate_verification,admission_denied};
// Local diagnostic only: no payloads, admission fields or authority IDs.
enum class RemoteFaultStage:uint8_t {none,clock,poll,dispatch,session,deadline,protocol,snapshot_chunk,snapshot_reject,snapshot_decode,snapshot_order};
struct RemoteFaultDetail {
    RemoteFaultStage stage{};rpc::RpcEventKind event{};rpc::RpcStatus status{};
    session::NetSessionEventKind session{};net::NetStatus network{};
    uint64_t event_call{},last_call{},call_age_ms{},poll_gap_ms{};
};
enum class RemoteOrderState:uint8_t {unknown,queued,sent,accepted,rejected,reconciled,abandoned};
enum class RemoteStockState:uint8_t {unknown,queued,sent,ready,denied,abandoned};
struct RemoteStockResult {RemoteStockState state;uint64_t building,tick,quantity;char resource[128];};
struct RemoteOrderResult {uint64_t sequence;RemoteOrderState state;};
// Explicitly loopback transport; optional verified TLS and seat admission. Client owns no MatchRuntime.
// Poll from one owner thread with nondecreasing monotonic milliseconds.
RemoteClient *remote_open(uint16_t port,RemoteConfig,uint64_t now_ms);
void remote_close(RemoteClient *);
RemoteState remote_state(const RemoteClient *);
RemoteFailure remote_failure(const RemoteClient *);
RemoteFaultDetail remote_fault_detail(const RemoteClient *);
// Poll and flush only already-issued calls. No periodic refresh, auth,
// queued order or follow-up reconciliation is dispatched by this operation.
bool remote_poll_only(RemoteClient *,uint64_t now_ms);
// Remaining real wall-clock deadline of the one issued call, if any.
// A queued but unissued intent is not a call. No deadline is extended.
bool remote_call_pending(const RemoteClient *,uint64_t now_ms,uint64_t *remaining_ms);
bool remote_tick(RemoteClient *,uint64_t now_ms);
const Projection *remote_projection(const RemoteClient *);
const char *remote_player(const RemoteClient *);
bool remote_order(RemoteClient *,const PortableOrderRequest &,uint64_t *sequence);
// Uses the same bounded mutation queue, result history and snapshot reconciliation.
bool remote_place(RemoteClient *,const PortablePlacementRequest &,uint64_t *sequence);
bool remote_production(RemoteClient *,const PortableProductionRequest &,uint64_t *sequence);
RemoteOrderResult remote_order_result(const RemoteClient *,uint64_t sequence);
// At most one read outstanding, separate from mutation sequence. No cached
// quantity exposed for a foreign/retired entity or disconnected client.
bool remote_stock_request(RemoteClient *,uint64_t building,const char *resource);
RemoteStockResult remote_stock_result(const RemoteClient *);
// Replay only unacknowledged, non-append Move/Stop intents over the last
// published authority pose. Queue timestamps are local monotonic milliseconds;
// prediction is bounded, never modifies authority or extrapolates foreign actors.
// Speed is authored presentation metres/second; no physics/path claim.
bool remote_preview(const RemoteClient *,uint64_t actor,float speed,uint64_t now_ms,scene::Transform *,
                    uint64_t *predicted_sequence=nullptr);
uint64_t remote_interpolation_ms(const RemoteClient *);
}
