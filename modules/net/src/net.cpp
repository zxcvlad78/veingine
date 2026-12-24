#include "tls_internal.hpp"
#include "veingine/net/peer.hpp"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace veingine::net {

static NetResult result(NetStatus status, size_t bytes = 0, int error = 0) { return {status, bytes, error}; }

static NetResult failed(int error) {
    if (error == EAGAIN || error == EWOULDBLOCK || error == EINPROGRESS || error == EALREADY ||
        error == EINTR)
        return result(net_would_block, 0, error);
    if (error == EPIPE || error == ECONNRESET || error == ENOTCONN)
        return result(net_closed, 0, error);
    return result(net_system_error, 0, error);
}

static bool valid_address(const NetAddress *address) {
    return address && ((address->storage.ss_family == AF_INET && address->size == sizeof(sockaddr_in)) ||
                       (address->storage.ss_family == AF_INET6 && address->size == sizeof(sockaddr_in6)));
}

static const sockaddr *native_address(const NetAddress *address) {
    return reinterpret_cast<const sockaddr *>(&address->storage);
}

NetResult net_address(NetAddress *out, const char *ip, uint16_t port) {
    if (!out || !ip)
        return result(net_invalid);
    NetAddress address{};
    sockaddr_in v4{};
    v4.sin_family = AF_INET;
    v4.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &v4.sin_addr) == 1) {
        memcpy(&address.storage, &v4, sizeof(v4));
        address.size = sizeof(v4);
        *out = address;
        return result(net_ok);
    }
    sockaddr_in6 v6{};
    v6.sin6_family = AF_INET6;
    v6.sin6_port = htons(port);
    if (inet_pton(AF_INET6, ip, &v6.sin6_addr) == 1) {
        memcpy(&address.storage, &v6, sizeof(v6));
        address.size = sizeof(v6);
        *out = address;
        return result(net_ok);
    }
    return result(net_invalid);
}

NetResult net_tcp_endpoint(NetAddress *out,const char *host,uint16_t port,bool listener){
    if(!out||!host||(!listener&&!port))return result(net_invalid);
    NetAddress address{};
    if(net_address(&address,!strcmp(host,"localhost")?loopback_ipv4:host,port).status!=net_ok)return result(net_invalid);
    if(address.storage.ss_family==AF_INET){
        sockaddr_in ip{};memcpy(&ip,&address.storage,sizeof(ip));
        const uint32_t v=ntohl(ip.sin_addr.s_addr);
        if((!listener&&!v)||v==UINT32_MAX||(v>>28)==0xe)return result(net_invalid);
    }else{
        sockaddr_in6 ip{};memcpy(&ip,&address.storage,sizeof(ip));
        if((!listener&&IN6_IS_ADDR_UNSPECIFIED(&ip.sin6_addr))||IN6_IS_ADDR_MULTICAST(&ip.sin6_addr)||
           IN6_IS_ADDR_V4MAPPED(&ip.sin6_addr)||IN6_IS_ADDR_LINKLOCAL(&ip.sin6_addr))return result(net_invalid);
    }
    *out=address;return result(net_ok);
}
bool net_address_is_loopback(const NetAddress *address){
    if(!valid_address(address))return false;
    if(address->storage.ss_family==AF_INET){
        sockaddr_in ip{};memcpy(&ip,&address->storage,sizeof(ip));
        return (ntohl(ip.sin_addr.s_addr)>>24)==127;
    }
    sockaddr_in6 ip{};memcpy(&ip,&address->storage,sizeof(ip));
    return IN6_IS_ADDR_LOOPBACK(&ip.sin6_addr);
}

uint16_t net_port(const NetAddress *address) {
    if (!valid_address(address))
        return 0;
    if (address->storage.ss_family == AF_INET) {
        sockaddr_in v4{};
        memcpy(&v4, &address->storage, sizeof(v4));
        return ntohs(v4.sin_port);
    }
    sockaddr_in6 v6{};
    memcpy(&v6, &address->storage, sizeof(v6));
    return ntohs(v6.sin6_port);
}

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
    int fd = socket(address->storage.ss_family, type | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return failed(errno);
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
    if (socket.fd < 0 || !valid_address(destination) || (!data && size) || size > SSIZE_MAX)
        return result(net_invalid);
    const ssize_t count =
        sendto(socket.fd, data, size, MSG_NOSIGNAL, native_address(destination), destination->size);
    return count < 0 ? failed(errno) : result(net_ok, static_cast<size_t>(count));
}

NetResult net_udp_receive(NetSocket socket, NetAddress *source, void *data, size_t capacity) {
    if (socket.fd < 0 || (!data && capacity) || capacity > SSIZE_MAX)
        return result(net_invalid);
    NetAddress address{};
    iovec iov{data, capacity};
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
    return result(message.msg_flags & MSG_TRUNC ? net_truncated : net_ok, static_cast<size_t>(count));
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
    const int fd = accept4(listener.fd, reinterpret_cast<sockaddr *>(&address.storage), &address.size,
                           SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0)
        return failed(errno);
    out->fd = fd;
    if (remote)
        *remote = address;
    return result(net_ok);
}

NetResult net_tcp_send(NetSocket socket, const void *data, size_t size) {
    if (socket.fd < 0 || (!data && size) || size > SSIZE_MAX)
        return result(net_invalid);
    if (!size)
        return result(net_ok);
    const ssize_t count = send(socket.fd, data, size, MSG_NOSIGNAL);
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
    if (socket.fd < 0 || !data || !capacity || capacity > SSIZE_MAX)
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

static NetResult peer_state(NetPeer *peer) {
    if (!peer || peer->socket.fd < 0 || !peer->rx || !peer->tx)
        return result(net_invalid);
    return result(peer->terminal, 0, peer->error);
}

static NetResult peer_fail(NetPeer *peer, NetResult r) {
    if (r.status != net_ok && r.status != net_would_block) {
        peer->terminal = r.status;
        peer->error = r.error;
    }
    return r;
}

NetResult net_peer_attach(NetPeer *peer, NetSocket *socket, NetPeerConfig config,NetSecurity security) {
    if (!peer || !socket || socket->fd < 0 || peer->socket.fd >= 0 || peer->rx || peer->tx || peer->tls ||
        (security.mode==NetSecurityMode::plaintext ? security.context!=nullptr :
         security.mode!=NetSecurityMode::tls || !security.context) ||
        config.max_payload > UINT32_MAX || config.max_payload > SSIZE_MAX - net_frame_header_size ||
        config.tx_capacity < net_frame_header_size || config.tx_capacity > SSIZE_MAX)
        return result(net_invalid);
    // Session pumps must never block or reinterpret datagrams as TCP frames.
    int value{};
    socklen_t value_size = sizeof(value);
    if (getsockopt(socket->fd, SOL_SOCKET, SO_PROTOCOL, &value, &value_size) < 0)
        return failed(errno);
    if (value != IPPROTO_TCP)
        return result(net_invalid);
    value_size = sizeof(value);
    if (getsockopt(socket->fd, SOL_SOCKET, SO_ACCEPTCONN, &value, &value_size) < 0)
        return failed(errno);
    if (value)
        return result(net_invalid);
    const int flags = fcntl(socket->fd, F_GETFL);
    if (flags < 0)
        return failed(errno);
    if (!(flags & O_NONBLOCK))
        return result(net_invalid);
    uint8_t *rx = static_cast<uint8_t *>(malloc(config.max_payload + net_frame_header_size));
    uint8_t *tx = static_cast<uint8_t *>(malloc(config.tx_capacity));
    if (!rx || !tx) {
        free(rx);
        free(tx);
        return result(net_system_error, 0, ENOMEM);
    }
    const int descriptor_flags = fcntl(socket->fd, F_GETFD);
    if (descriptor_flags < 0 ||
        (!(descriptor_flags & FD_CLOEXEC) && fcntl(socket->fd, F_SETFD, descriptor_flags | FD_CLOEXEC) < 0)) {
        const int error = errno;
        free(rx);
        free(tx);
        return failed(error);
    }
    NetTlsStream *tls{};
    if(security.mode==NetSecurityMode::tls){
        const auto secured=tls_stream_create(&tls,security.context,socket->fd);
        if(secured.status!=net_ok){free(rx);free(tx);return secured;}
    }
    *peer = {};
    peer->tls=tls;
    peer->socket = *socket;
    socket->fd = -1;
    peer->rx = rx;
    peer->tx = tx;
    peer->max_payload = config.max_payload;
    peer->tx_capacity = config.tx_capacity;
    peer->rx_target = net_frame_header_size;
    return result(net_ok);
}

void net_peer_close(NetPeer *peer) {
    if (!peer)
        return;
    if(peer->tls){net_secure_clear(peer->rx,peer->max_payload+net_frame_header_size);net_secure_clear(peer->tx,peer->tx_capacity);}
    tls_stream_destroy(peer->tls);
    net_close(&peer->socket);
    free(peer->rx);
    free(peer->tx);
    *peer = {};
}

void net_peer_clear_unused(NetPeer *peer) {
    if(!peer||!peer->tls||!peer->rx||!peer->tx||!peer->tx_capacity)return;
    if(peer->rx_published_size){net_secure_clear(peer->rx,peer->rx_published_size);peer->rx_published_size=0;}
    const size_t unused=peer->tx_capacity-peer->tx_count;
    const size_t tail=(peer->tx_head+peer->tx_count)%peer->tx_capacity;
    const size_t first=unused<peer->tx_capacity-tail?unused:peer->tx_capacity-tail;
    net_secure_clear(peer->tx+tail,first);net_secure_clear(peer->tx,unused-first);
}
NetResult net_peer_handshake(NetPeer *peer) {
    auto r=peer_state(peer);if(r.status!=net_ok||!peer->tls)return r;
    return peer_fail(peer,tls_stream_handshake(peer->tls));
}
NetResult net_peer_shutdown_write(NetPeer *peer) {
    auto r=peer_state(peer);if(r.status!=net_ok)return r;
    if(peer->tx_count)return result(net_backpressure);
    if(!peer->tls)return net_tcp_shutdown_write(peer->socket);
    r=tls_stream_shutdown_write(peer->tls);
    return peer_fail(peer,r);
}
NetResult net_peer_drain(NetPeer *peer) {
    auto r=peer_state(peer);if(r.status!=net_ok)return r;
    const auto size=peer->max_payload+net_frame_header_size;
    if(!peer->tls)return net_tcp_receive(peer->socket,peer->rx,size);
    r=tls_stream_read(peer->tls,peer->rx,size,true);
    return r.status==net_closed?r:peer_fail(peer,r);
}
static void ring_append(NetPeer *peer, const void *data, size_t size) {
    if (!size)
        return;
    const size_t tail = (peer->tx_head + peer->tx_count) % peer->tx_capacity;
    const size_t available = peer->tx_capacity - tail;
    const size_t first = size < available ? size : available;
    memcpy(peer->tx + tail, data, first);
    if (first < size)
        memcpy(peer->tx, static_cast<const uint8_t *>(data) + first, size - first);
    peer->tx_count += size;
}

NetResult net_peer_queue(NetPeer *peer, uint16_t channel, uint16_t type, const void *data, size_t size) {
    NetResult r = peer_state(peer);
    if (r.status != net_ok)
        return r;
    if(peer->tls&&!tls_stream_ready(peer->tls))return result(net_would_block);
    if ((!data && size) || size > peer->max_payload || size + net_frame_header_size > peer->tx_capacity)
        return result(net_invalid);
    if (size + net_frame_header_size > peer->tx_capacity - peer->tx_count)
        return result(net_backpressure);
    uint8_t header[net_frame_header_size];
    const uint32_t length = htonl(static_cast<uint32_t>(size));
    channel = htons(channel);
    type = htons(type);
    memcpy(header, &length, 4);
    memcpy(header + 4, &channel, 2);
    memcpy(header + 6, &type, 2);
    ring_append(peer, header, net_frame_header_size);
    ring_append(peer, data, size);
    return result(net_ok, size);
}

NetResult net_peer_flush(NetPeer *peer) {
    NetResult r = peer_state(peer);
    if (r.status != net_ok)
        return r;
    if(peer->tls&&!tls_stream_ready(peer->tls))return result(net_would_block);
    if(peer->tls){
        const auto pumped=tls_stream_pump(peer->tls);
        if(pumped.status!=net_ok&&pumped.status!=net_would_block)return peer_fail(peer,pumped);
    }
    size_t sent = 0;
    while (peer->tx_count) {
        const size_t available = peer->tx_capacity - peer->tx_head;
        const size_t chunk = peer->tx_count < available ? peer->tx_count : available;
        if(peer->tls){
            r=tls_stream_write(peer->tls,peer->tx+peer->tx_head,chunk);
        }else if (chunk == peer->tx_count) {
            r = net_tcp_send(peer->socket, peer->tx + peer->tx_head, chunk);
        } else {
            // A wrapped frame must not be split into two tiny writes; use scatter/gather
            // to avoid delayed-ACK/Nagle stalls while preserving partial-write semantics.
            iovec vectors[2]{{peer->tx + peer->tx_head, chunk}, {peer->tx, peer->tx_count - chunk}};
            msghdr message{};
            message.msg_iov = vectors;
            message.msg_iovlen = 2;
            const ssize_t count = sendmsg(peer->socket.fd, &message, MSG_NOSIGNAL);
            r = count < 0    ? failed(errno)
                : count == 0 ? result(net_closed)
                             : result(net_ok, static_cast<size_t>(count));
        }
        if (r.status != net_ok) {
            r.bytes = sent;
            return peer_fail(peer, r);
        }
        peer->tx_head = (peer->tx_head + r.bytes) % peer->tx_capacity;
        peer->tx_count -= r.bytes;
        sent += r.bytes;
    }
    if(peer->tls){
        auto pumped=tls_stream_pump(peer->tls);pumped.bytes=sent;
        return peer_fail(peer,pumped);
    }
    return result(net_ok, sent);
}

NetResult net_peer_receive(NetPeer *peer, NetMessage *message) {
    if (!message)
        return result(net_invalid);
    *message = {};
    NetResult r = peer_state(peer);
    if (r.status != net_ok)
        return r;
    if(peer->tls&&!tls_stream_ready(peer->tls))return result(net_would_block);
    peer->rx_published_size=0; // previous borrowed message invalidated
    for (;;) {
        while (peer->rx_count < peer->rx_target) {
            r = peer->tls?tls_stream_read(peer->tls,peer->rx+peer->rx_count,peer->rx_target-peer->rx_count):
                net_tcp_receive(peer->socket, peer->rx + peer->rx_count, peer->rx_target - peer->rx_count);
            if (r.status != net_ok) {
                if(r.status==net_closed&&peer->rx_count)r.status=net_protocol_error;
                // Authenticated TLS close_notify at a frame boundary still
                // permits our reciprocal alert; do not make the peer terminal.
                if(peer->tls&&r.status==net_closed&&!r.error)return r;
                return peer_fail(peer,r);
            }
            peer->rx_count += r.bytes;
        }
        if (peer->rx_target == net_frame_header_size) {
            uint32_t length;
            memcpy(&length, peer->rx, 4);
            length = ntohl(length);
            if (length > peer->max_payload)
                return peer_fail(peer, result(net_protocol_error));
            peer->rx_target = net_frame_header_size + length;
            if (length)
                continue;
        }
        uint16_t channel, type;
        memcpy(&channel, peer->rx + 4, 2);
        memcpy(&type, peer->rx + 6, 2);
        message->channel = ntohs(channel);
        message->type = ntohs(type);
        message->size = peer->rx_target - net_frame_header_size;
        message->data = peer->rx + net_frame_header_size;
        if(peer->tls)peer->rx_published_size=peer->rx_target;
        peer->rx_count = 0;
        peer->rx_target = net_frame_header_size;
        return result(net_ok, message->size);
    }
}

} // namespace veingine::net
