#include "protocol.hpp"
namespace veingine::examples::veinbash::server {
namespace {
using schema::Property;using schema::PropertyType;
constexpr Property admission_fields[]{
    {"principal","Operator principal",PropertyType::text,offsetof(AdmissionRequest,principal),sizeof(AdmissionRequest::principal)},
    {"ticket","Private admission ticket",PropertyType::text,offsetof(AdmissionRequest,ticket),sizeof(AdmissionRequest::ticket)}};
constexpr schema::Schema admission_request{"veinbash.session.authenticate.request","Admission request",admission_fields,nullptr,
    {sizeof(AdmissionRequest),alignof(AdmissionRequest),ecs::ECS_ARCHETYPE},2,false,admission_request_valid};
constexpr schema::Schema admission_reply{"veinbash.session.authenticate.reply","Admission acknowledged",nullptr,nullptr,
    {0,1,ecs::ECS_ARCHETYPE},0,false};
constexpr schema::Schema info_request{"veinbash.session.info.request","Session info request",nullptr,nullptr,
    {0,1,ecs::ECS_ARCHETYPE},0,false};
constexpr Property info_fields[]{
    {"player","Assigned player",PropertyType::text,offsetof(PeerInfo,player),sizeof(PeerInfo::player)},
    {"tick","Authority tick",PropertyType::u64,offsetof(PeerInfo,tick),0},
    {"authority","Authority fingerprint",PropertyType::u64,offsetof(PeerInfo,authority_fingerprint),0},
    {"projection_rows","Server entity row budget",PropertyType::u32,offsetof(PeerInfo,projection_limits)+offsetof(ProjectionLimits,entity_rows),0},
    {"projection_bytes","Server logical byte budget",PropertyType::u32,offsetof(PeerInfo,projection_limits)+offsetof(ProjectionLimits,logical_bytes),0}};
constexpr schema::Schema info_reply{"veinbash.session.info.reply","Session info reply",info_fields,nullptr,
    {sizeof(PeerInfo),alignof(PeerInfo),ecs::ECS_ARCHETYPE},uint32_t(sizeof(info_fields)/sizeof(*info_fields)),false};
constexpr Property order_fields[]{
    {"accepted","Accepted",PropertyType::boolean,offsetof(OrderReply,accepted),0},
    {"tick","Authority tick",PropertyType::u64,offsetof(OrderReply,tick),0},
    {"processed","Processed order RPC ordinal",PropertyType::u64,offsetof(OrderReply,processed_order),0}};
constexpr schema::Schema order_reply{"veinbash.command.order.reply","Order reply",order_fields,nullptr,
    {sizeof(OrderReply),alignof(OrderReply),ecs::ECS_ARCHETYPE},3,false};
constexpr Property snapshot_request_fields[]{
    {"authority","Expected authority fingerprint",PropertyType::u64,offsetof(SnapshotRequest,authority_fingerprint),0},
    {"rows","Client entity row budget",PropertyType::u32,offsetof(SnapshotRequest,limits)+offsetof(ProjectionLimits,entity_rows),0},
    {"bytes","Client logical byte budget",PropertyType::u32,offsetof(SnapshotRequest,limits)+offsetof(ProjectionLimits,logical_bytes),0}};
bool snapshot_request_valid(const void *value){return value&&projection_limits_valid(static_cast<const SnapshotRequest *>(value)->limits);}
constexpr schema::Schema snapshot_request{"veinbash.snapshot.pull.request","Snapshot pull request",snapshot_request_fields,nullptr,{sizeof(SnapshotRequest),alignof(SnapshotRequest),ecs::ECS_ARCHETYPE},uint32_t(sizeof(snapshot_request_fields)/sizeof(*snapshot_request_fields)),false,snapshot_request_valid};
constexpr Property snapshot_fields[]{
    {"tick","Authority tick",PropertyType::u64,offsetof(SnapshotReply,tick),0},
    {"ordinal","Snapshot ordinal",PropertyType::u64,offsetof(SnapshotReply,ordinal),0},
    {"processed","Processed order ordinal",PropertyType::u64,offsetof(SnapshotReply,processed_order),0},
    {"bytes","Logical snapshot bytes",PropertyType::u32,offsetof(SnapshotReply,bytes),0},
    {"chunks","Snapshot chunk count",PropertyType::u32,offsetof(SnapshotReply,chunks),0}};
constexpr schema::Schema snapshot_reply{"veinbash.snapshot.pull.reply","Snapshot pull reply",snapshot_fields,nullptr,{sizeof(SnapshotReply),alignof(SnapshotReply),ecs::ECS_ARCHETYPE},uint32_t(sizeof(snapshot_fields)/sizeof(*snapshot_fields)),false};
constexpr Property stock_request_fields[]{
    {"authority","Expected authority fingerprint",PropertyType::u64,offsetof(StockRequest,authority_fingerprint),0},
    {"building","Stable building identity",PropertyType::u64,offsetof(StockRequest,building),0},
    {"resource","Authored resource key",PropertyType::text,offsetof(StockRequest,resource),sizeof(StockRequest::resource)}};
constexpr schema::Schema stock_request{"veinbash.stock.read.request","Stock query",stock_request_fields,nullptr,{sizeof(StockRequest),alignof(StockRequest),ecs::ECS_ARCHETYPE},3,false};
constexpr Property stock_reply_fields[]{
    {"tick","Authority tick",PropertyType::u64,offsetof(StockReply,tick),0},
    {"quantity","Actual quantity",PropertyType::u64,offsetof(StockReply,quantity),0}};
constexpr schema::Schema stock_reply{"veinbash.stock.read.reply","Stock reply",stock_reply_fields,nullptr,{sizeof(StockReply),alignof(StockReply),ecs::ECS_ARCHETYPE},2,false};
// No remote state mutation or privileged metadata. Both endpoints borrow
// these same immutable descriptors. Typed RPC validates schema, direction and local phase policy.
const rpc::MethodSchema methods[]{
    {admission_method,&admission_request,&admission_reply,rpc::Direction::client_to_server,awaiting_admission},
    {info_method,&info_request,&info_reply,rpc::Direction::client_to_server,assigned_seat},
    {order_method,&portable_order_schema,&order_reply,rpc::Direction::client_to_server,assigned_seat},
    {placement_method,&portable_placement_schema,&order_reply,rpc::Direction::client_to_server,assigned_seat},
    {production_method,&portable_production_schema,&order_reply,rpc::Direction::client_to_server,assigned_seat},
    {snapshot_method,&snapshot_request,&snapshot_reply,rpc::Direction::client_to_server,assigned_seat},
    {stock_method,&stock_request,&stock_reply,rpc::Direction::client_to_server,assigned_seat}};
}
rpc::TypedMethods *local_methods(rpc::TypedAuthorization policy){
    constexpr size_t order_info_limit=sizeof(PortableOrderRequest)>sizeof(PeerInfo)?sizeof(PortableOrderRequest):sizeof(PeerInfo);
    constexpr size_t native_limit=sizeof(StockRequest)>order_info_limit?sizeof(StockRequest):order_info_limit;
    constexpr size_t command_limit=sizeof(PortablePlacementRequest)>native_limit?sizeof(PortablePlacementRequest):native_limit;
    constexpr size_t production_limit=sizeof(PortableProductionRequest)>command_limit?sizeof(PortableProductionRequest):command_limit;
    return rpc::typed_methods_create(methods,sizeof(methods)/sizeof(*methods),rpc_payload_limit,sizeof(AdmissionRequest)>production_limit?sizeof(AdmissionRequest):production_limit,policy);
}
session::NetSessionConfig local_session_config(){
    // Session wire budget includes framing and RPC envelope, and permits
    // multiple bounded responses to drain without per-request allocations.
    constexpr size_t session_payload=projection_wire_limit;
    return {{session_payload,session_payload*2+rpc_payload_limit*calls_per_peer},local_protocol_version,call_timeout_ms,1000};
}
bool local_rpc_config(const rpc::TypedMethods *methods,uint32_t seats,rpc::RpcConfig *out){
    if(!out||!seats||seats>UINT32_MAX/calls_per_peer)return false;
    rpc::RpcConfig config{1,seats*calls_per_peer,rpc_payload_limit,call_timeout_ms,nullptr,0};
    if(!rpc::typed_methods_config(methods,&config))return false;
    *out=config;return true;
}
} // namespace veingine::examples::veinbash::server
