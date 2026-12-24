#pragma once
#include "remote_client.hpp"

namespace veingine::examples::veinbash::server {
struct RemoteService;
// One client-only transport owner. poll_ms is an explicit technical cadence,
// never a replacement for the real RPC timeout or the snapshot interval.
RemoteService *remote_service_open(uint16_t port,RemoteConfig,uint32_t poll_ms);
void remote_service_close(RemoteService *);
bool remote_service_clock(uint64_t *monotonic_ms);
// The previous read lease ends here. The selected frame remains pinned until
// the next begin or close; no network thread writes its arrays. Render may
// hold it through arbitrary GPU/OS presentation stalls without a mutex.
bool remote_service_begin_frame(RemoteService *);
struct RemoteServiceStats {
    uint64_t polls,frames,copied_bytes,max_poll_gap_ms;
    size_t reserved_bytes;
};
RemoteServiceStats remote_service_stats(RemoteService *);
// Frontend overloads; direct RemoteClient APIs remain available for native
// owner-thread tests/tools. Every returned pointer refers only to the pinned
// read frame, never to the mutable decoder or live socket owner.
RemoteState remote_state(const RemoteService *);
RemoteFailure remote_failure(const RemoteService *);
RemoteFaultDetail remote_fault_detail(const RemoteService *);
const Projection *remote_projection(const RemoteService *);
const char *remote_player(const RemoteService *);
bool remote_order(RemoteService *,const PortableOrderRequest &,uint64_t *);
bool remote_place(RemoteService *,const PortablePlacementRequest &,uint64_t *);
bool remote_production(RemoteService *,const PortableProductionRequest &,uint64_t *);
RemoteOrderResult remote_order_result(const RemoteService *,uint64_t);
bool remote_stock_request(RemoteService *,uint64_t,const char *);
RemoteStockResult remote_stock_result(const RemoteService *);
bool remote_preview(const RemoteService *,uint64_t actor,float speed,uint64_t now_ms,scene::Transform *,uint64_t *sequence=nullptr);
uint64_t remote_interpolation_ms(const RemoteService *);
}
