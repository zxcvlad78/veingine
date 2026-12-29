#pragma once
#include "veingine/net/socket.hpp"
#include <limits.h>

namespace veingine::net::detail {
// Native single-transfer size is int on Winsock, ssize_t on POSIX.
#if defined(_WIN32)
inline constexpr size_t socket_io_limit=INT_MAX;
#else
inline constexpr size_t socket_io_limit=SSIZE_MAX;
#endif
inline NetResult result(NetStatus status,size_t bytes=0,int error=0){return {status,bytes,error};}
// Owned descriptor transfer remains in NetPeer; these are native operations
// on a borrowed assigned socket, in the original validation/publication order.
NetResult validate_peer_socket(NetSocket);
NetResult peer_socket_close_on_exec(NetSocket);
NetResult tcp_send_pair(NetSocket,uint8_t *,size_t,uint8_t *,size_t);
} // namespace veingine::net::detail
