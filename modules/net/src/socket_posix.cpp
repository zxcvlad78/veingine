#include "socket_internal.hpp"
#include "socket_address_internal.hpp"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/tcp.h>
#if defined(__APPLE__)
#include <netinet/tcp_fsm.h>
#endif
#include <poll.h>
#include <string.h>
#include <unistd.h>

namespace veingine::net {

using detail::result;
using detail::valid_address;
using detail::native_address;

static NetResult failed(int error) {
    if (error == EAGAIN || error == EWOULDBLOCK || error == EINPROGRESS || error == EALREADY ||
        error == EINTR)
        return result(net_would_block, 0, error);
    if (error == EPIPE || error == ECONNRESET || error == ENOTCONN)
        return result(net_closed, 0, error);
    return result(net_system_error, 0, error);
}

namespace {
// Prefer the native per-send flag where available; otherwise use the
// native socket option. Ordinary, scatter and TLS ciphertext sends agree.
#if defined(MSG_NOSIGNAL)
constexpr int send_flags = MSG_NOSIGNAL;
#elif defined(SO_NOSIGPIPE)
constexpr int send_flags = 0;
#else
#error "Net requires native per-send or per-socket SIGPIPE suppression"
#endif

// Darwin does not implement SO_ACCEPTCONN as a getsockopt query.
// Its TCP_CONNECTION_INFO reports the native TCP state for listeners,
// connecting sockets and established sockets. Keep the same ownership checks.
NetResult listening_state(int fd, bool *listening) {
#if defined(__APPLE__)
    tcp_connection_info info{};
    socklen_t size = sizeof(info);
    if (getsockopt(fd, IPPROTO_TCP, TCP_CONNECTION_INFO, &info, &size) < 0)
        return failed(errno);
    if (size < sizeof(info.tcpi_state))
        return result(net_system_error, 0, EIO);
    *listening = info.tcpi_state == TCPS_LISTEN;
#else
    int value{};
    socklen_t size = sizeof(value);
    if (getsockopt(fd, SOL_SOCKET, SO_ACCEPTCONN, &value, &size) < 0)
        return failed(errno);
    *listening = value != 0;
#endif
    return result(net_ok);
}

NetResult close_on_exec(int fd) {
    const int flags = fcntl(fd, F_GETFD);
    if (flags < 0 ||
        (!(flags & FD_CLOEXEC) && fcntl(fd, F_SETFD, flags | FD_CLOEXEC) < 0))
        return failed(errno);
    return result(net_ok);
}
#if !defined(MSG_NOSIGNAL)
NetResult suppress_sigpipe(int fd) {
    const int enabled = 1;
    return setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled)) == 0
        ? result(net_ok) : failed(errno);
}
#endif
#if !VEINGINE_NET_POSIX_ATOMIC_SOCKET || !defined(MSG_NOSIGNAL)
NetResult prepare_owned_socket(int fd) {
#if !VEINGINE_NET_POSIX_ATOMIC_SOCKET
    // Ownership is not published until both flags are installed. Unlike
    // atomic accept4/socket flags, concurrent external fork+exec needs the
    // documented host process descriptor allowlist/coordination.
    auto r = close_on_exec(fd);
    if (r.status != net_ok)
        return r;
    const int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || (!(flags & O_NONBLOCK) && fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0))
        return failed(errno);
#endif
#if !defined(MSG_NOSIGNAL)
    return suppress_sigpipe(fd);
#else
    return result(net_ok);
#endif
}
#endif
} // namespace

NetResult net_local_address(NetSocket socket, NetAddress *out) {
    if (socket.fd < 0 || !out)
        return result(net_invalid);
    NetAddress address{};
    address.size = sizeof(address.storage);
    if (getsockname(socket.fd, reinterpret_cast<sockaddr *>(&address.storage), &address.size) < 0)
        return failed(errno);
    *out = address;
    return result(net_ok);
}

void net_close(NetSocket *socket) {
    if (!socket)
        return;
    if (socket->fd >= 0)
        close(socket->fd);
    socket->fd = -1;
}

static NetResult open_socket(NetSocket *out, const NetAddress *address, int type) {
    if (!out || out->fd >= 0 || !valid_address(address))
        return result(net_invalid);
#if VEINGINE_NET_POSIX_ATOMIC_SOCKET
    const int fd = socket(address->storage.ss_family, type | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
#else
    const int fd = socket(address->storage.ss_family, type, 0);
#endif
    if (fd < 0)
        return failed(errno);
#if !VEINGINE_NET_POSIX_ATOMIC_SOCKET || !defined(MSG_NOSIGNAL)
    const auto prepared = prepare_owned_socket(fd);
    if (prepared.status != net_ok) {
        close(fd);
        return prepared;
    }
#endif
    out->fd = fd;
    return result(net_ok);
}

static NetResult bind_socket(NetSocket *out, const NetAddress *local, int type) {
    NetResult r = open_socket(out, local, type);
    if (r.status != net_ok)
        return r;
    if (bind(out->fd, native_address(local), local->size) < 0) {
        r = failed(errno);
        net_close(out);
    }
    return r;
}

NetResult net_udp_open(NetSocket *out, const NetAddress *local) {
    return bind_socket(out, local, SOCK_DGRAM);
}

NetResult net_udp_send(NetSocket socket, const NetAddress *destination, const void *data, size_t size) {
    if (socket.fd < 0 || !valid_address(destination) || (!data && size) || size > detail::socket_io_limit)
        return result(net_invalid);
    const char empty{};
    const ssize_t count =
        sendto(socket.fd, size ? data : &empty, size, send_flags, native_address(destination), destination->size);
    return count < 0 ? failed(errno) : result(net_ok, static_cast<size_t>(count));
}

NetResult net_udp_receive(NetSocket socket, NetAddress *source, void *data, size_t capacity) {
    if (socket.fd < 0 || (!data && capacity) || capacity > detail::socket_io_limit)
        return result(net_invalid);
    NetAddress address{};
    // A real one-byte buffer also consumes an empty datagram on POSIX
    // implementations that do not handle zero-length recvmsg iovecs.
    char discarded{};
    iovec iov{capacity ? data : &discarded, capacity ? capacity : sizeof(discarded)};
    msghdr message{};
    message.msg_name = &address.storage;
    message.msg_namelen = sizeof(address.storage);
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    const ssize_t count = recvmsg(socket.fd, &message, 0);
    if (count < 0)
        return failed(errno);
    address.size = message.msg_namelen;
    if (source)
        *source = address;
    const bool truncated = (message.msg_flags & MSG_TRUNC) || (!capacity && count != 0);
    return result(truncated ? net_truncated : net_ok, capacity ? static_cast<size_t>(count) : 0);
}

NetResult net_tcp_listen(NetSocket *out, const NetAddress *local, int backlog) {
    if (backlog <= 0)
        return result(net_invalid);
    NetResult r = bind_socket(out, local, SOCK_STREAM);
    if (r.status != net_ok)
        return r;
    if (listen(out->fd, backlog) < 0) {
        r = failed(errno);
        net_close(out);
    }
    return r;
}

NetResult net_tcp_connect(NetSocket *out, const NetAddress *remote) {
    NetResult r = open_socket(out, remote, SOCK_STREAM);
    if (r.status != net_ok)
        return r;
    if (connect(out->fd, native_address(remote), remote->size) == 0)
        return result(net_ok);
    r = failed(errno);
    if (r.status != net_would_block)
        net_close(out);
    return r;
}

NetResult net_tcp_finish_connect(NetSocket socket) {
    if (socket.fd < 0)
        return result(net_invalid);
    unsigned events{};
    NetResult r = net_poll(socket, net_writable, 0, &events);
    if (r.status != net_ok)
        return r;
    if (!events)
        return result(net_would_block);
    int error = 0;
    socklen_t size = sizeof(error);
    if (getsockopt(socket.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0)
        return failed(errno);
    if (error)
        return failed(error);
    // SO_ERROR reads consume pending failures; zero alone does not establish
    // a connection (an idle or previously failed socket may also be writable).
    sockaddr_storage remote{};
    socklen_t remote_size = sizeof(remote);
    if (getpeername(socket.fd, reinterpret_cast<sockaddr *>(&remote), &remote_size) < 0)
        return failed(errno);
    return result(net_ok);
}

NetResult net_tcp_accept(NetSocket listener, NetSocket *out, NetAddress *remote) {
    if (listener.fd < 0 || !out || out->fd >= 0)
        return result(net_invalid);
    NetAddress address{};
    address.size = sizeof(address.storage);
#if VEINGINE_NET_POSIX_ATOMIC_SOCKET
    const int fd = accept4(listener.fd, reinterpret_cast<sockaddr *>(&address.storage), &address.size,
                           SOCK_NONBLOCK | SOCK_CLOEXEC);
#else
    const int fd = accept(listener.fd, reinterpret_cast<sockaddr *>(&address.storage), &address.size);
#endif
    if (fd < 0)
        return failed(errno);
#if !VEINGINE_NET_POSIX_ATOMIC_SOCKET || !defined(MSG_NOSIGNAL)
    const auto prepared = prepare_owned_socket(fd);
    if (prepared.status != net_ok) {
        close(fd);
        return prepared;
    }
#endif
    out->fd = fd;
    if (remote)
        *remote = address;
    return result(net_ok);
}

NetResult net_tcp_send(NetSocket socket, const void *data, size_t size) {
    if (socket.fd < 0 || (!data && size) || size > detail::socket_io_limit)
        return result(net_invalid);
    if (!size)
        return result(net_ok);
    const ssize_t count = send(socket.fd, data, size, send_flags);
    if (count < 0)
        return failed(errno);
    return count == 0 ? result(net_closed) : result(net_ok, static_cast<size_t>(count));
}

NetResult net_tcp_shutdown_write(NetSocket socket) {
    if (socket.fd < 0)
        return result(net_invalid);
    return shutdown(socket.fd, SHUT_WR) < 0 ? failed(errno) : result(net_ok);
}
NetResult net_tcp_receive(NetSocket socket, void *data, size_t capacity) {
    if (socket.fd < 0 || !data || !capacity || capacity > detail::socket_io_limit)
        return result(net_invalid);
    const ssize_t count = recv(socket.fd, data, capacity, 0);
    if (count < 0)
        return failed(errno);
    return count == 0 ? result(net_closed) : result(net_ok, static_cast<size_t>(count));
}

NetResult net_poll(NetSocket socket, unsigned interests, int timeout_ms, unsigned *events) {
    if (!events)
        return result(net_invalid);
    *events = 0;
    if (socket.fd < 0 || timeout_ms < -1 || (interests & ~(net_readable | net_writable)))
        return result(net_invalid);
    pollfd fd{socket.fd, 0, 0};
    if (interests & net_readable)
        fd.events |= POLLIN;
    if (interests & net_writable)
        fd.events |= POLLOUT;
    if (poll(&fd, 1, timeout_ms) < 0)
        return failed(errno);
    if (fd.revents & POLLIN)
        *events |= net_readable;
    if (fd.revents & POLLOUT)
        *events |= net_writable;
    if (fd.revents & POLLHUP)
        *events |= net_hangup;
    if (fd.revents & (POLLERR | POLLNVAL))
        *events |= net_error;
    return result(net_ok);
}

// Linux accept4 can report resource pressure or a pending error on the
// incoming connection. These are not failures of an established peer or
// the listening socket. Do not mask invalid descriptors/configuration.
bool net_tcp_admission_retryable(NetSocket listener,NetResult r) {
    if (r.status != net_system_error && r.status != net_closed)
        return false;
    switch (r.error) {
        case EMFILE: case ENFILE: case ENOBUFS: case ENOMEM:
        case ECONNABORTED: case ECONNRESET: case EPROTO: case ENETDOWN:
        case ENOPROTOOPT: case EHOSTDOWN:
#ifdef ENONET
        case ENONET:
#endif
        case EHOSTUNREACH: case ENETUNREACH:
            return true;
        case EOPNOTSUPP: {
            // Linux can report this as a pending connection error, but it
            // also indicates an invalid non-listening socket. Check on error.
            bool listening{};
            return listening_state(listener.fd, &listening).status == net_ok && listening;
        }
        default: return false;
    }
}


namespace detail {
NetResult validate_peer_socket(NetSocket socket){
    // Session pumps must never block or reinterpret datagrams as TCP frames.
    int value{};
    socklen_t value_size = sizeof(value);
#if VEINGINE_NET_POSIX_SO_PROTOCOL
    if (getsockopt(socket.fd, SOL_SOCKET, SO_PROTOCOL, &value, &value_size) < 0)
        return failed(errno);
    if (value != IPPROTO_TCP)
        return result(net_invalid);
#else
    // SO_TYPE alone is insufficient: AF_UNIX and other stream protocols
    // are not TCP. Check Internet family and a native TCP-level query.
    if (getsockopt(socket.fd, SOL_SOCKET, SO_TYPE, &value, &value_size) < 0)
        return failed(errno);
    if (value != SOCK_STREAM)
        return result(net_invalid);
    sockaddr_storage local{};
    socklen_t local_size = sizeof(local);
    if (getsockname(socket.fd, reinterpret_cast<sockaddr *>(&local), &local_size) < 0)
        return failed(errno);
    if (local.ss_family != AF_INET && local.ss_family != AF_INET6)
        return result(net_invalid);
    value_size = sizeof(value);
    if (getsockopt(socket.fd, IPPROTO_TCP, TCP_NODELAY, &value, &value_size) < 0)
        return errno == ENOPROTOOPT || errno == EOPNOTSUPP ? result(net_invalid) : failed(errno);
#endif
    bool listening{};
    const auto state = listening_state(socket.fd, &listening);
    if (state.status != net_ok)
        return state;
    if (listening)
        return result(net_invalid);
    const int flags = fcntl(socket.fd, F_GETFL);
    if (flags < 0)
        return failed(errno);
    if (!(flags & O_NONBLOCK))
        return result(net_invalid);
    return result(net_ok);
}
NetResult peer_socket_close_on_exec(NetSocket socket){
    const auto r = close_on_exec(socket.fd);
#if !defined(MSG_NOSIGNAL)
    if (r.status == net_ok)
        return suppress_sigpipe(socket.fd);
#endif
    return r;
}
NetResult tcp_send_pair(NetSocket socket,uint8_t *first,size_t first_size,uint8_t *second,size_t second_size){
    iovec vectors[2]{{first,first_size},{second,second_size}};
    msghdr message{};
    message.msg_iov=vectors;
    message.msg_iovlen=2;
    const ssize_t count=sendmsg(socket.fd,&message,send_flags);
    return count<0?failed(errno):count==0?result(net_closed):result(net_ok,static_cast<size_t>(count));
}
} // namespace detail

} // namespace veingine::net
