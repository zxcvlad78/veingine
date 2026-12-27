#pragma once
#include "veingine/rpc/endpoint.hpp"
#include "veingine/schema/registry.hpp"
namespace veingine::rpc {
// Portable method keys and actual request/response schemas. The low-level
// RPC transport remains usable for opaque protocol bytes. Typed methods derive
// numeric projection IDs from sorted stable keys and validate using ECSDB's
// exact schema codec. Direction is transport-level; access is opaque local policy metadata, not on the wire.
enum class Direction:uint8_t {client_to_server=1,server_to_client=2,both=3};
struct MethodSchema {const char *key;const schema::Schema *request,*response;Direction direction;uint32_t access{};};
// Host-owned read-only authorization callback. Invoked after exact decode, before
// publishing a request. Nonzero access without an authorizer fails closed.
// Borrowed value and context; must not mutate/poll/destroy the registry or endpoint.
struct TypedAuthorization {bool (*authorize)(void *,session::NetPeerId,const MethodSchema &,const void *){};void *user{};};
struct TypedMethods;
// Borrow immutable descriptors until destroy. One owner thread, one registry
// scratch buffer; use a registry per concurrently serviced endpoint.
TypedMethods *typed_methods_create(const MethodSchema *,uint32_t count,size_t max_wire_bytes,size_t max_native_bytes,TypedAuthorization={});
void typed_methods_destroy(TypedMethods *);
// Populate method list from the registry; caller still owns transport limits.
// Config.max_payload must fit typed_methods_wire_bytes().
bool typed_methods_config(const TypedMethods *,RpcConfig *);
size_t typed_methods_wire_bytes(const TypedMethods *);
// Erases endpoint and registry scratch following a sensitive call/decode.
// Invalidates the borrowed native value; call only after consuming it.
void typed_clear_sensitive(TypedMethods *,Rpc *);
struct TypedEvent {RpcEvent transport;const MethodSchema *method{};const void *value{};bool valid{};const Rpc *endpoint{};};
net::NetResult typed_call(TypedMethods *,Rpc *,session::NetPeerId,const char *method,const void *request,
                           uint64_t now_ms,uint64_t timeout_ms,RpcCallId *);
// Validated value is borrowed until next typed poll on this registry. Malformed
// request/response yields rpc_invalid_wire; policy denial yields rpc_denied.
// Neither exposes payload/value; error reply retries within the existing bounded slot.
net::NetResult typed_poll(TypedMethods *,Rpc *,uint64_t now_ms,TypedEvent *);
// Only a previously validated request event may be answered. For an error
// status, response must be null; success requires the schema's native value.
net::NetResult typed_reply(TypedMethods *,Rpc *,const TypedEvent &,RpcStatus,const void *response);
} // namespace veingine::rpc
