#include "remote_client.hpp"
#include <stdlib.h>
#include <string.h>
#include <math.h>
namespace veingine::examples::veinbash::server {
namespace {
enum class MutationKind:uint8_t {order,placement,production};
struct Pending {
    union {PortableOrderRequest intent;PortablePlacementRequest placement;PortableProductionRequest production;};
    uint64_t sequence,call,queued_at;RemoteOrderState state;MutationKind kind;
};
const char *method(const Pending &q){return q.kind==MutationKind::placement?placement_method:q.kind==MutationKind::production?production_method:order_method;}

bool same(session::NetPeerId a,session::NetPeerId b){return a.generation&&a.slot==b.slot&&a.generation==b.generation;}
}
struct RemoteClient {
    RemoteConfig cfg;
    session::NetClient net;
    rpc::Rpc rpc;
    rpc::TypedMethods *methods;
    session::NetPeerId peer;
    Projection projection;
    ProjectionInbox inbox;
    Pending *queue;
    RemoteOrderResult *history;
    uint32_t count,history_count,history_next;
    uint64_t next_sequence,info_call,last_poll,last_snapshot,projection_time,authority_order,authority_tick,auth_call;
    AdmissionRequest auth_request;bool auth_required;
    char player[sizeof(PeerInfo::player)];
    StockRequest stock_request;StockReply stock_reply;uint64_t stock_call;RemoteStockState stock_state;
    RemoteState state;
    RemoteFailure failure;
    RemoteFaultDetail detail;uint64_t last_call{},call_started{};
};
namespace {
void remember(RemoteClient &,uint64_t,RemoteOrderState);
void finish(RemoteClient &c,RemoteState state){
    // Ambiguous commands are never resubmitted across disconnect/reconnect.
    if(c.auth_required){admission_request_clear(&c.auth_request);rpc::typed_clear_sensitive(c.methods,&c.rpc);c.auth_call=0;}
    rpc::rpc_close(&c.rpc);session::net_client_close(&c.net);
    for(uint32_t i=0;i<c.count;++i)remember(c,c.queue[i].sequence,RemoteOrderState::abandoned);
    c.count=0;c.info_call=0;
    c.stock_call=0;c.stock_reply={};if(c.stock_state!=RemoteStockState::unknown)c.stock_state=RemoteStockState::abandoned;projection_inbox_destroy(&c.inbox);c.state=state;
    projection_destroy(&c.projection);
}
bool fault(RemoteClient &c,RemoteFailure reason=RemoteFailure::transport,RemoteFaultStage stage=RemoteFaultStage::protocol){
    c.failure=reason;c.detail.stage=stage;c.detail.last_call=c.last_call;
    c.detail.call_age_ms=c.last_call&&c.last_poll>=c.call_started?c.last_poll-c.call_started:0;
    finish(c,RemoteState::fault);return false;
}
void remember(RemoteClient &c,uint64_t seq,RemoteOrderState state){
    c.history[c.history_next]={seq,state};
    c.history_next=(c.history_next+1)%c.cfg.queue_capacity;
    if(c.history_count<c.cfg.queue_capacity)++c.history_count;
}
void retire(RemoteClient &c,RemoteOrderState state){
    remember(c,c.queue[0].sequence,state);
    --c.count;memmove(c.queue,c.queue+1,c.count*sizeof(Pending));
}
bool call(RemoteClient &c,const char *method,const void *value,uint64_t now,uint64_t *id){
    rpc::RpcCallId call{};auto result=rpc::typed_call(c.methods,&c.rpc,c.peer,method,value,now,call_timeout_ms,&call);
    if(result.status==net::net_backpressure||result.status==net::net_would_block)return true;
    if(result.status!=net::net_ok||!call.value){c.detail.network=result.status;return fault(c,RemoteFailure::transport,RemoteFaultStage::dispatch);}
    *id=call.value;c.last_call=call.value;c.call_started=now;return true;
}
bool receive(RemoteClient &c,const rpc::TypedEvent &e,uint64_t now){
    const auto &r=e.transport;
    c.detail.event=r.kind;c.detail.status=r.status;c.detail.session=r.session.kind;
    c.detail.network=r.kind==rpc::rpc_session_event?r.session.result.status:r.transport.status;c.detail.event_call=r.call.value;
    if(r.kind==rpc::rpc_timeout)return fault(c,RemoteFailure::transport,RemoteFaultStage::deadline);
    if(r.kind==rpc::rpc_session_event){
        if(r.session.kind==session::net_session_connected){
            if(c.state!=RemoteState::connecting||!r.peer.generation)return fault(c);
            c.peer=r.peer;c.state=c.auth_required?RemoteState::authenticating:RemoteState::verifying;return true;
        }
        if(!same(c.peer,r.peer)&&c.peer.generation)return fault(c);
        if(r.session.kind==session::net_session_message)return projection_inbox_frame(&c.inbox,e)||fault(c,RemoteFailure::transport,RemoteFaultStage::snapshot_chunk);
        if(r.session.kind==session::net_session_disconnected){c.detail.stage=RemoteFaultStage::session;finish(c,RemoteState::closed);return false;}
        if(r.session.kind==session::net_session_fault&&r.session.result.status==net::net_tls_verify_failed)
            return fault(c,RemoteFailure::certificate_verification,RemoteFaultStage::session);
        return fault(c,RemoteFailure::transport,RemoteFaultStage::session);
    }
    if(r.kind!=rpc::rpc_response||!same(c.peer,r.peer)||!e.valid||!e.method)return fault(c);
    if(c.auth_call&&r.call.value==c.auth_call){
        rpc::typed_clear_sensitive(c.methods,&c.rpc);net::net_peer_clear_unused(&c.net.session.peer);
        if(strcmp(e.method->key,admission_method)||r.status!=rpc::rpc_success||e.value)return fault(c,RemoteFailure::admission_denied);
        c.auth_call=0;c.state=RemoteState::verifying;return true;
    }
    if(c.info_call&&r.call.value==c.info_call){
        if(!strcmp(e.method->key,info_method)&&r.status==rpc::rpc_application_error)return fault(c,RemoteFailure::admission_denied);
        if(strcmp(e.method->key,info_method)||r.status!=rpc::rpc_success||!e.value)return fault(c);
        const auto &info=*static_cast<const PeerInfo *>(e.value);
        if(!info.player[0]||!projection_limits_valid(info.projection_limits))return fault(c);
        if(info.authority_fingerprint!=c.cfg.authority_fingerprint)return fault(c,RemoteFailure::content_mismatch);
        c.cfg.projection_limits=projection_limits_min(c.cfg.projection_limits,info.projection_limits);
        c.projection.limits=c.cfg.projection_limits;
        memcpy(c.player,info.player,sizeof(c.player));c.authority_tick=info.tick;c.info_call=0;c.state=RemoteState::synchronizing;return true;
    }
    if(c.stock_call&&r.call.value==c.stock_call){
        if(strcmp(e.method->key,stock_method)||c.stock_state!=RemoteStockState::sent)return fault(c);
        c.stock_call=0;
        if(r.status==rpc::rpc_busy||r.status==rpc::rpc_application_error){c.stock_state=RemoteStockState::denied;return true;}
        if(r.status!=rpc::rpc_success||!e.value)return fault(c);
        const auto &reply=*static_cast<const StockReply *>(e.value);
        if(reply.tick<c.authority_tick)return fault(c);
        c.authority_tick=reply.tick;c.stock_reply=reply;c.stock_state=RemoteStockState::ready;return true;
    }
    if(c.inbox.call.value&&r.call.value==c.inbox.call.value){
        const auto result=projection_inbox_finish(&c.inbox,&c.projection,e);
        if(result==ProjectionReceive::fault)return fault(c,RemoteFailure::transport,RemoteFaultStage::snapshot_decode);
        if(result==ProjectionReceive::rejected){if(r.status!=rpc::rpc_busy)return fault(c,RemoteFailure::transport,RemoteFaultStage::snapshot_reject);c.last_snapshot=now;return true;}
        if(c.projection.tick<c.authority_tick||c.projection.processed_order!=c.authority_order)return fault(c,RemoteFailure::transport,RemoteFaultStage::snapshot_order);
        c.authority_tick=c.projection.tick;c.last_snapshot=now;c.projection_time=now;c.state=RemoteState::ready;
        if(c.count&&c.queue[0].state==RemoteOrderState::accepted){
            if(c.projection.processed_order!=c.queue[0].call)return fault(c,RemoteFailure::transport,RemoteFaultStage::snapshot_order);
            retire(c,RemoteOrderState::reconciled);
        }
        return true;
    }
    if(!c.count||c.queue[0].state!=RemoteOrderState::sent||c.queue[0].call!=r.call.value||strcmp(e.method->key,method(c.queue[0])))return fault(c);
    if(r.status==rpc::rpc_busy){retire(c,RemoteOrderState::rejected);return true;}
    if(r.status!=rpc::rpc_success||!e.value)return fault(c);
    const auto &reply=*static_cast<const OrderReply *>(e.value);
    if(reply.tick<c.authority_tick||reply.processed_order!=r.call.value||reply.processed_order<=c.authority_order)return fault(c);
    c.authority_order=reply.processed_order;c.authority_tick=reply.tick;
    if(!reply.accepted)retire(c,RemoteOrderState::rejected);
    else c.queue[0].state=RemoteOrderState::accepted;
    return true;
}
}
RemoteClient *remote_open(uint16_t port,RemoteConfig cfg,uint64_t now){
    const bool auth=cfg.admission.principal&&cfg.admission.ticket_file;
    net::NetAddress address{};
    if(net::net_tcp_endpoint(&address,cfg.address,port,false).status!=net::net_ok||
       (!net::net_address_is_loopback(&address)&&!auth)||
       bool(cfg.admission.principal)!=bool(cfg.admission.ticket_file)||(auth&&cfg.security.mode!=net::NetSecurityMode::tls)||
       !port||!cfg.authority_fingerprint||!cfg.snapshot_interval_ms||!cfg.queue_capacity||cfg.queue_capacity>calls_per_peer||!projection_limits_valid(cfg.projection_limits)||!net::net_security_valid(cfg.security,net::NetTlsRole::client))return nullptr;
    auto *c=static_cast<RemoteClient *>(calloc(1,sizeof(RemoteClient)));
    if(!c)return nullptr;
    c->net.session.peer.socket.fd=-1;c->cfg=cfg;c->state=RemoteState::connecting;c->last_poll=now;c->auth_required=auth;
    if(auth&&!admission_client_read(cfg.admission,&c->auth_request)){remote_close(c);return nullptr;}
    c->cfg.admission={};
    c->queue=static_cast<Pending *>(calloc(cfg.queue_capacity,sizeof(Pending)));
    c->history=static_cast<RemoteOrderResult *>(calloc(cfg.queue_capacity,sizeof(RemoteOrderResult)));
    c->methods=local_methods();rpc::RpcConfig rpc_cfg{};
    auto session_cfg=local_session_config();session_cfg.security=cfg.security;
    if(!c->queue||!c->history||!c->methods||!projection_init(&c->projection,cfg.authority_fingerprint,cfg.projection_limits)||
       !local_rpc_config(c->methods,1,&rpc_cfg)||
       session::net_client_open(&c->net,&address,session_cfg,now).status!=net::net_ok||
       rpc::rpc_open(&c->rpc,&c->net,rpc_cfg).status!=net::net_ok){remote_close(c);return nullptr;}
    c->cfg.security={};c->cfg.address=nullptr; // the active peer owns its retained context; text is not retained
    return c;
}
void remote_close(RemoteClient *c){if(c){finish(*c,RemoteState::closed);rpc::typed_methods_destroy(c->methods);free(c->queue);free(c->history);free(c);}}
RemoteState remote_state(const RemoteClient *c){return c?c->state:RemoteState::closed;}
RemoteFailure remote_failure(const RemoteClient *c){return c?c->failure:RemoteFailure::none;}
RemoteFaultDetail remote_fault_detail(const RemoteClient *c){return c?c->detail:RemoteFaultDetail{};}
const Projection *remote_projection(const RemoteClient *c){return c&&c->state==RemoteState::ready?&c->projection:nullptr;}
const char *remote_player(const RemoteClient *c){return remote_projection(c)?c->player:nullptr;}
bool remote_call_pending(const RemoteClient *c,uint64_t now,uint64_t *remaining){
    if(!c||!remaining||c->state==RemoteState::closed||c->state==RemoteState::fault)return false;
    if(!c->auth_call&&!c->info_call&&!c->stock_call&&!c->inbox.call.value&&
       !(c->count&&c->queue[0].state==RemoteOrderState::sent))return false;
    const uint64_t age=now>=c->call_started?now-c->call_started:call_timeout_ms;
    *remaining=age<call_timeout_ms?call_timeout_ms-age:0;return true;
}
bool remote_poll_only(RemoteClient *c,uint64_t now){
    if(!c||c->state==RemoteState::closed||c->state==RemoteState::fault)return false;
    c->detail={};
    if(now<c->last_poll)return fault(*c,RemoteFailure::transport,RemoteFaultStage::clock);
    c->detail.poll_gap_ms=now-c->last_poll;c->last_poll=now;
    for(uint32_t i=0;i<events_per_peer_tick;++i){
        rpc::TypedEvent event{};const auto result=rpc::typed_poll(c->methods,&c->rpc,now,&event);
        if(result.status!=net::net_ok){c->detail.network=result.status;return fault(*c,RemoteFailure::transport,RemoteFaultStage::poll);}
        if(event.transport.kind==rpc::rpc_none)break;
        if(!receive(*c,event,now))return false;
    }
    return true;
}
bool remote_tick(RemoteClient *c,uint64_t now){
    if(!remote_poll_only(c,now))return false;
    if(c->state==RemoteState::authenticating&&!c->auth_call){
        const bool sent=call(*c,admission_method,&c->auth_request,now,&c->auth_call);
        rpc::typed_clear_sensitive(c->methods,&c->rpc);
        if(c->auth_call||!sent)admission_request_clear(&c->auth_request);
        return sent;
    }
    if(c->state==RemoteState::verifying&&!c->info_call)return call(*c,info_method,nullptr,now,&c->info_call);
    if(c->state!=RemoteState::synchronizing&&c->state!=RemoteState::ready)return true;
    if(c->inbox.call.value||c->stock_call)return true;
    const bool awaiting=c->count&&c->queue[0].state==RemoteOrderState::accepted;
    if(c->count&&c->queue[0].state==RemoteOrderState::sent)return true;
    // Refresh before sending further orders after an acceptance. A rejection
    // also advances the server processed ordinal and the next pull verifies it.
    // A queued stock query must not starve under a slower render/poll cadence.
    if(c->state==RemoteState::synchronizing||awaiting||c->projection.processed_order!=c->authority_order||
       (!c->count&&c->stock_state!=RemoteStockState::queued&&now-c->last_snapshot>=c->cfg.snapshot_interval_ms)){
        // Rate-limited pulls are retried on later ticks, not busy-spun.
        if(c->last_snapshot==now)return true;
        SnapshotRequest request{c->cfg.authority_fingerprint,c->cfg.projection_limits};uint64_t id{};
        if(!call(*c,snapshot_method,&request,now,&id))return false;
        return !id||projection_inbox_begin(&c->inbox,c->peer,{id},c->cfg.projection_limits)||fault(*c);
    }
    if(c->count){
        auto &q=c->queue[0];uint64_t id{};
        if(q.kind==MutationKind::order){
            const auto *actor=projection_find(c->projection,q.intent.actor);
            if(!actor||!actor->owned||!actor->movable){retire(*c,RemoteOrderState::rejected);return true;}
        }
        if(q.kind==MutationKind::production){
            const auto *building=projection_find(c->projection,q.production.building);
            if(!building||!building->owned||!building->building){retire(*c,RemoteOrderState::rejected);return true;}
        }
        const void *value=q.kind==MutationKind::placement?static_cast<const void *>(&q.placement):
            q.kind==MutationKind::production?static_cast<const void *>(&q.production):static_cast<const void *>(&q.intent);
        if(!call(*c,method(q),value,now,&id))return false;
        if(id){q.call=id;q.state=RemoteOrderState::sent;}
        return true;
    }
    if(c->stock_state==RemoteStockState::queued){
        const auto *building=projection_find(c->projection,c->stock_request.building);
        if(!building||!building->owned||!building->building||!building->has_stock){c->stock_state=RemoteStockState::denied;return true;}
        uint64_t id{};if(!call(*c,stock_method,&c->stock_request,now,&id))return false;
        if(id){c->stock_call=id;c->stock_state=RemoteStockState::sent;}return true;
    }
    return true;
}
bool remote_order(RemoteClient *c,const PortableOrderRequest &request,uint64_t *sequence){
    if(!remote_projection(c)||!sequence||!request.actor||!memchr(request.key,0,sizeof(request.key))||
       !memchr(request.resource,0,sizeof(request.resource))||!isfinite(request.x)||!isfinite(request.z)||
       c->count==c->cfg.queue_capacity||c->next_sequence==UINT64_MAX)return false;
    auto *actor=projection_find(c->projection,request.actor);
    if(!actor||!actor->owned||!actor->movable)return false;
    auto &q=c->queue[c->count++];q={};q.intent=request;q.sequence=++c->next_sequence;q.queued_at=c->last_poll;q.state=RemoteOrderState::queued;
    *sequence=q.sequence;return true;
}
bool remote_place(RemoteClient *c,const PortablePlacementRequest &request,uint64_t *sequence){
    if(!remote_projection(c)||!sequence||!schema::schema_value_valid(portable_placement_schema,&request)||
       c->count==c->cfg.queue_capacity||c->next_sequence==UINT64_MAX)return false;
    auto &q=c->queue[c->count++];q={};q.kind=MutationKind::placement;q.placement=request;q.sequence=++c->next_sequence;q.state=RemoteOrderState::queued;
    *sequence=q.sequence;return true;
}
bool remote_production(RemoteClient *c,const PortableProductionRequest &request,uint64_t *sequence){
    if(!remote_projection(c)||!sequence||!schema::schema_value_valid(portable_production_schema,&request)||
       c->count==c->cfg.queue_capacity||c->next_sequence==UINT64_MAX)return false;
    const auto *building=projection_find(c->projection,request.building);
    if(!building||!building->owned||!building->building)return false;
    auto &q=c->queue[c->count++];q={};q.kind=MutationKind::production;q.production=request;
    q.sequence=++c->next_sequence;q.state=RemoteOrderState::queued;*sequence=q.sequence;return true;
}
RemoteOrderResult remote_order_result(const RemoteClient *c,uint64_t seq){
    if(c&&seq){
        for(uint32_t i=0;i<c->count;++i)if(c->queue[i].sequence==seq)return {seq,c->queue[i].state};
        for(uint32_t i=0;i<c->history_count;++i)if(c->history[i].sequence==seq)return c->history[i];
    }
    return {seq,RemoteOrderState::unknown};
}
bool remote_stock_request(RemoteClient *c,uint64_t building,const char *resource){
    if(!remote_projection(c)||!resource||!resource[0]||strlen(resource)>=sizeof(StockRequest::resource)||
       c->stock_state==RemoteStockState::queued||c->stock_state==RemoteStockState::sent)return false;
    const auto *row=projection_find(c->projection,building);
    if(!row||!row->owned||!row->building||!row->has_stock)return false;
    c->stock_request={};c->stock_request.authority_fingerprint=c->cfg.authority_fingerprint;c->stock_request.building=building;
    strcpy(c->stock_request.resource,resource);c->stock_reply={};c->stock_call=0;c->stock_state=RemoteStockState::queued;return true;
}
RemoteStockResult remote_stock_result(const RemoteClient *c){
    RemoteStockResult result{};
    if(!c)return result;
    result.state=c->stock_state;
    if(!remote_projection(c)){if(result.state!=RemoteStockState::unknown)result.state=RemoteStockState::abandoned;return result;}
    const auto *row=projection_find(c->projection,c->stock_request.building);
    if(!row||!row->owned||!row->building||!row->has_stock){if(result.state!=RemoteStockState::unknown)result.state=RemoteStockState::denied;return result;}
    result.building=c->stock_request.building;strcpy(result.resource,c->stock_request.resource);
    if(result.state==RemoteStockState::ready){result.tick=c->stock_reply.tick;result.quantity=c->stock_reply.quantity;}
    return result;
}
uint64_t remote_interpolation_ms(const RemoteClient *c){return c?c->cfg.snapshot_interval_ms:0;}
void remote_read_status(const RemoteClient *c,RemoteReadStatus *out){
    if(!out)return;
    *out={};
    if(!c){out->state=RemoteState::closed;return;}
    out->state=c->state;out->failure=c->failure;out->detail=c->detail;
    if(remote_projection(c))memcpy(out->player,c->player,sizeof(out->player));
    out->stock=remote_stock_result(c);
    for(uint32_t i=0;i<c->count;++i)out->orders[out->count++]={c->queue[i].sequence,c->queue[i].state};
    for(uint32_t i=0;i<c->history_count;++i)out->orders[out->count++]=c->history[i];
}
RemoteOrderResult remote_read_order(const RemoteReadStatus &status,uint64_t seq){
    if(seq)for(uint32_t i=0;i<status.count;++i)if(status.orders[i].sequence==seq)return status.orders[i];
    return {seq,RemoteOrderState::unknown};
}
bool remote_replay_capture(const RemoteClient *c,RemoteReplay *out){
    if(!out)return false;
    *out={};
    if(!remote_projection(c))return false;
    out->ordinal=c->projection.ordinal;out->projection_time=c->projection_time;out->limit_ms=c->cfg.prediction_limit_ms;
    for(uint32_t i=0;i<c->count;++i){
        const auto &q=c->queue[i];
        if(q.kind!=MutationKind::order||q.intent.append||
           (q.state!=RemoteOrderState::queued&&q.state!=RemoteOrderState::sent&&q.state!=RemoteOrderState::accepted))continue;
        const auto kind=!strcmp(q.intent.key,order_key(ORDER_MOVE))?RemotePreviewKind::move:
                        !strcmp(q.intent.key,order_key(ORDER_STOP))?RemotePreviewKind::stop:RemotePreviewKind::other;
        out->intents[out->count++]={q.intent.actor,q.sequence,q.queued_at,q.intent.x,q.intent.z,kind};
    }
    return true;
}
bool remote_preview_read(const Projection &p,const RemoteReplay &replay,uint64_t actor,uint64_t now,
                         scene::Transform *out,uint64_t *predicted_sequence){
    if(!out||!p.ordinal||replay.ordinal!=p.ordinal||replay.count>calls_per_peer)return false;
    const auto *row=projection_find(p,actor);if(!row||!isfinite(row->effective_speed)||row->effective_speed<0)return false;
    const float speed=row->effective_speed;
    *out=row->transform;if(predicted_sequence)*predicted_sequence=0;
    if(!row->owned||!row->movable||!replay.count||!replay.limit_ms)return true;
    const RemotePreviewIntent *move{};uint64_t cursor{},end{},sequence{};
    auto advance=[&](uint64_t until){
        if(!move||until<=cursor)return;
        const double seconds=double(until-cursor)/1000.0;
        const double dx=double(move->x)-out->translation.x,dz=double(move->z)-out->translation.z;
        const double length=hypot(dx,dz);
        if(length>0){
            const double step=double(speed)*seconds;
            const double fraction=step<length?step/length:1.0;
            out->translation.x=float(double(out->translation.x)+dx*fraction);
            out->translation.z=float(double(out->translation.z)+dz*fraction);
        }
    };
    for(uint32_t i=0;i<replay.count;++i){
        const auto &q=replay.intents[i];
        if(q.actor!=actor||q.queued_at>now)continue;
        const bool moving=q.kind==RemotePreviewKind::move,stopping=q.kind==RemotePreviewKind::stop;
        if(!moving&&!stopping){move=nullptr;sequence=0;*out=row->transform;continue;}
        const uint64_t at=q.queued_at>replay.projection_time?q.queued_at:replay.projection_time;
        if(at>now)continue;
        if(!sequence){
            cursor=at;
            const uint64_t remaining=UINT64_MAX-at;
            end=at+(replay.limit_ms<remaining?replay.limit_ms:remaining);
        }
        const uint64_t until=at<end?at:end;
        advance(until);
        cursor=until;move=moving?&q:nullptr;sequence=q.sequence;
    }
    if(sequence){advance(now<end?now:end);if(predicted_sequence)*predicted_sequence=sequence;}
    return true;
}
bool remote_preview(const RemoteClient *c,uint64_t actor,uint64_t now,scene::Transform *out,uint64_t *predicted_sequence){
    RemoteReplay replay{};
    return remote_replay_capture(c,&replay)&&remote_preview_read(c->projection,replay,actor,now,out,predicted_sequence);
}
}
