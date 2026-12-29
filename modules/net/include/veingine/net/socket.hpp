#pragma once

#include <stddef.h>
#include <stdint.h>
#if defined(_WIN32)
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

namespace veingine::net {

enum NetStatus : uint8_t {
    net_ok,
    net_would_block,
    net_closed,
    net_backpressure,
    net_invalid,
    net_protocol_error,
    net_system_error,
    net_truncated,
    net_tls_error,
    net_tls_verify_failed // error is the provider certificate verification code
};

struct NetResult {
    NetStatus status;
    size_t bytes;
    int error;
};

struct NetAddress {
    sockaddr_storage storage{};
#if defined(_WIN32)
    int size{};
#else
    socklen_t size{};
#endif
};

struct NetSocket {
#if defined(_WIN32)
    SOCKET fd = INVALID_SOCKET;
    // Windows accepts only sockets acquired by this module; the owner
    // carries one matched Winsock runtime reference. Never assign either
    // field manually or copy ownership. Borrowed copies do not close.
    bool runtime_owned{};
#else
    // Owned module descriptors, or nonblocking TCP descriptors transferred
    // through net_peer_attach. On targets without atomic socket/accept flags,
    // a host spawning processes concurrently must coordinate descriptor
    // inheritance. Where MSG_NOSIGNAL is absent, external raw direct sends
    // require preconfigured SO_NOSIGPIPE.
    int fd = -1;
#endif
};
// Sentinel check only, not a query of kernel descriptor validity.
inline constexpr bool net_socket_assigned(NetSocket socket){
#if defined(_WIN32)
    return socket.fd!=INVALID_SOCKET;
#else
    return socket.fd>=0;
#endif
}

enum NetEvents : unsigned { net_readable = 1u, net_writable = 2u, net_hangup = 4u, net_error = 8u };

NetResult net_address(NetAddress *out, const char *ip, uint16_t port);
inline constexpr char loopback_ipv4[]="127.0.0.1";
// TCP endpoint text: numeric IPv4/IPv6 or the explicit localhost alias.
// No DNS lookup, URI, zone ID or embedded port. Listener port 0 is ephemeral;
// only listeners may use an unspecified address. No multicast, mapped IPv4
// or link-local IPv6 (requires an unsupported zone ID).
NetResult net_tcp_endpoint(NetAddress *out,const char *host,uint16_t port,bool listener);
bool net_address_is_loopback(const NetAddress *);
uint16_t net_port(const NetAddress *address);
NetResult net_local_address(NetSocket socket, NetAddress *out);
void net_close(NetSocket *socket);
NetResult net_udp_open(NetSocket *out, const NetAddress *local);
NetResult net_udp_send(NetSocket socket, const NetAddress *destination, const void *data, size_t size);
NetResult net_udp_receive(NetSocket socket, NetAddress *source, void *data, size_t capacity);
NetResult net_tcp_listen(NetSocket *out, const NetAddress *local, int backlog);
NetResult net_tcp_connect(NetSocket *out, const NetAddress *remote);
// Confirms an actual connected peer, not just a writable descriptor with no pending error.
NetResult net_tcp_finish_connect(NetSocket socket);
NetResult net_tcp_accept(NetSocket listener, NetSocket *out, NetAddress *remote);
// Classify a returned TCP admission/attach error without consuming or
// mutating the listener. Higher layers own retry timing and admission policy.
bool net_tcp_admission_retryable(NetSocket listener,NetResult);
NetResult net_tcp_send(NetSocket socket, const void *data, size_t size);
NetResult net_tcp_shutdown_write(NetSocket socket);
NetResult net_tcp_receive(NetSocket socket, void *data, size_t capacity);
NetResult net_poll(NetSocket socket, unsigned interests, int timeout_ms, unsigned *events);

} // namespace veingine::net
