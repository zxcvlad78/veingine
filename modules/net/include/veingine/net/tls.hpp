#pragma once
#include <stdint.h>
#include <stddef.h>
namespace veingine::net {
// Optional established TLS provider. Contexts are immutable after creation.
// Context creation/file loading is cold, caller-owned, never in the poll loop.
// Connections retain their context; server listeners retain it for future peers.
struct NetTlsContext;
enum class NetTlsRole:uint8_t {client,server};
enum class NetSecurityMode:uint8_t {plaintext,tls};
struct NetSecurity {
    NetSecurityMode mode{};
    NetTlsContext *context{};
};
bool net_tls_available();
// Non-optimizable erasure for caller-owned sensitive temporary bytes.
void net_secure_clear(void *,size_t);
NetTlsContext *net_tls_server_context(const char *certificate_chain_pem,const char *private_key_pem);
// Explicit trust anchor file and exact expected DNS name or numeric IP. No
// system trust fallback, insecure verification option, or TLS downgrade.
NetTlsContext *net_tls_client_context(const char *trust_pem,const char *expected_peer_name);
// Each caller owns or borrows a live reference from a synchronized owner.
// Concurrent retain/release of independent owned references is supported;
// a stale raw pointer cannot be retained. Release consumes one owned ref.
bool net_tls_context_retain(NetTlsContext *);
void net_tls_context_release(NetTlsContext *);
bool net_security_valid(NetSecurity,NetTlsRole);
} // namespace veingine::net
