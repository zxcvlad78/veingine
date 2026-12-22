#include "veingine/net.hpp"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

namespace veingine {

static constexpr size_t header_size = 8;

static NetResult result(NetStatus status, size_t bytes = 0, int error = 0) {
    return {status, bytes, error};
}

static NetResult failed(int error) {
    if (error == EAGAIN || error == EWOULDBLOCK || error == EINPROGRESS || error == EALREADY || error == EINTR)
        return result(net_would_block, 0, error);
    if (error == EPIPE || error == ECONNRESET || error == ENOTCONN)
        return result(net_closed, 0, error);
    return result(net_system_error, 0, error);
}

static bool valid_address(const NetAddress* address) {
    return address &&
        ((address->storage.ss_family == AF_INET && address->size == sizeof(sockaddr_in)) ||
         (address->storage.ss_family == AF_INET6 && address->size == sizeof(sockaddr_in6)));
}

static const sockaddr* native_address(const NetAddress* address) {
    return reinterpret_cast<const sockaddr*>(&address->storage);
}

NetResult net_address(NetAddress* out, const char* ip, uint16_t port) {
    if (!out || !ip) return result(net_invalid);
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

uint16_t net_port(const NetAddress* address) {
    if (!valid_address(address)) return 0;
    if (address->storage.ss_family == AF_INET) {
        sockaddr_in v4{};
        memcpy(&v4, &address->storage, sizeof(v4));
        return ntohs(v4.sin_port);
    }
    sockaddr_in6 v6{};
    memcpy(&v6, &address->storage, sizeof(v6));
    return ntohs(v6.sin6_port);
}

NetResult net_local_address(NetSocket socket, NetAddress* out) {
    if (socket.fd < 0 || !out) return result(net_invalid);
    NetAddress address{};
    address.size = sizeof(address.storage);
    if (getsockname(socket.fd, reinterpret_cast<sockaddr*>(&address.storage), &address.size) < 0)
        return failed(errno);
    *out = address;
    return result(net_ok);
}

void net_close(NetSocket* socket) {
    if (!socket) return;
    if (socket->fd >= 0) close(socket->fd);
    socket->fd = -1;
}

static NetResult open_socket(NetSocket* out, const NetAddress* address, int type) {
    if (!out || out->fd >= 0 || !valid_address(address)) return result(net_invalid);
    int fd = socket(address->storage.ss_family, type | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return failed(errno);
    out->fd = fd;
    return result(net_ok);
}

static NetResult bind_socket(NetSocket* out, const NetAddress* local, int type) {
    NetResult r = open_socket(out, local, type);
    if (r.status != net_ok) return r;
    if (bind(out->fd, native_address(local), local->size) < 0) {
        r = failed(errno);
        net_close(out);
    }
    return r;
}

NetResult net_udp_open(NetSocket* out, const NetAddress* local) {
    return bind_socket(out, local, SOCK_DGRAM);
}

NetResult net_udp_send(NetSocket socket, const NetAddress* destination, const void* data, size_t size) {
    if (socket.fd < 0 || !valid_address(destination) || (!data && size) || size > SSIZE_MAX)
        return result(net_invalid);
    const ssize_t count = sendto(socket.fd, data, size, MSG_NOSIGNAL, native_address(destination), destination->size);
    return count < 0 ? failed(errno) : result(net_ok, static_cast<size_t>(count));
}

NetResult net_udp_receive(NetSocket socket, NetAddress* source, void* data, size_t capacity) {
    if (socket.fd < 0 || (!data && capacity) || capacity > SSIZE_MAX) return result(net_invalid);
    NetAddress address{};
    iovec iov{data, capacity};
    msghdr message{};
    message.msg_name = &address.storage;
    message.msg_namelen = sizeof(address.storage);
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    const ssize_t count = recvmsg(socket.fd, &message, 0);
    if (count < 0) return failed(errno);
    address.size = message.msg_namelen;
    if (source) *source = address;
    return result(message.msg_flags & MSG_TRUNC ? net_truncated : net_ok, static_cast<size_t>(count));
}

NetResult net_tcp_listen(NetSocket* out, const NetAddress* local, int backlog) {
    if (backlog <= 0) return result(net_invalid);
    NetResult r = bind_socket(out, local, SOCK_STREAM);
    if (r.status != net_ok) return r;
    if (listen(out->fd, backlog) < 0) {
        r = failed(errno);
        net_close(out);
    }
    return r;
}

NetResult net_tcp_connect(NetSocket* out, const NetAddress* remote) {
    NetResult r = open_socket(out, remote, SOCK_STREAM);
    if (r.status != net_ok) return r;
    if (connect(out->fd, native_address(remote), remote->size) == 0) return result(net_ok);
    r = failed(errno);
    if (r.status != net_would_block) net_close(out);
    return r;
}

NetResult net_tcp_finish_connect(NetSocket socket) {
    if (socket.fd < 0) return result(net_invalid);
    unsigned events{};
    NetResult r = net_poll(socket, net_writable, 0, &events);
    if (r.status != net_ok) return r;
    if (!events) return result(net_would_block);
    int error = 0;
    socklen_t size = sizeof(error);
    if (getsockopt(socket.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0) return failed(errno);
    return error ? failed(error) : result(net_ok);
}

NetResult net_tcp_accept(NetSocket listener, NetSocket* out, NetAddress* remote) {
    if (listener.fd < 0 || !out || out->fd >= 0) return result(net_invalid);
    NetAddress address{};
    address.size = sizeof(address.storage);
    const int fd = accept4(listener.fd, reinterpret_cast<sockaddr*>(&address.storage), &address.size, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) return failed(errno);
    out->fd = fd;
    if (remote) *remote = address;
    return result(net_ok);
}

NetResult net_tcp_send(NetSocket socket, const void* data, size_t size) {
    if (socket.fd < 0 || (!data && size) || size > SSIZE_MAX) return result(net_invalid);
    if (!size) return result(net_ok);
    const ssize_t count = send(socket.fd, data, size, MSG_NOSIGNAL);
    if (count < 0) return failed(errno);
    return count == 0 ? result(net_closed) : result(net_ok, static_cast<size_t>(count));
}

NetResult net_tcp_receive(NetSocket socket, void* data, size_t capacity) {
    if (socket.fd < 0 || !data || !capacity || capacity > SSIZE_MAX) return result(net_invalid);
    const ssize_t count = recv(socket.fd, data, capacity, 0);
    if (count < 0) return failed(errno);
    return count == 0 ? result(net_closed) : result(net_ok, static_cast<size_t>(count));
}

NetResult net_poll(NetSocket socket, unsigned interests, int timeout_ms, unsigned* events) {
    if (socket.fd < 0 || !events || timeout_ms < -1 || (interests & ~(net_readable | net_writable)))
        return result(net_invalid);
    *events = 0;
    pollfd fd{socket.fd, 0, 0};
    if (interests & net_readable) fd.events |= POLLIN;
    if (interests & net_writable) fd.events |= POLLOUT;
    if (poll(&fd, 1, timeout_ms) < 0) return failed(errno);
    if (fd.revents & POLLIN) *events |= net_readable;
    if (fd.revents & POLLOUT) *events |= net_writable;
    if (fd.revents & POLLHUP) *events |= net_hangup;
    if (fd.revents & (POLLERR | POLLNVAL)) *events |= net_error;
    return result(net_ok);
}

static NetResult peer_state(NetPeer* peer) {
    if (!peer || peer->socket.fd < 0 || !peer->rx || !peer->tx) return result(net_invalid);
    return result(peer->terminal, 0, peer->error);
}

static NetResult peer_fail(NetPeer* peer, NetResult r) {
    if (r.status != net_ok && r.status != net_would_block) {
        peer->terminal = r.status;
        peer->error = r.error;
    }
    return r;
}

NetResult net_peer_attach(NetPeer* peer, NetSocket* socket, NetPeerConfig config) {
    if (!peer || !socket || socket->fd < 0 || peer->socket.fd >= 0 || peer->rx || peer->tx ||
        config.max_payload > UINT32_MAX || config.max_payload > SIZE_MAX - header_size ||
        config.tx_capacity < header_size || config.tx_capacity > SSIZE_MAX)
        return result(net_invalid);
    uint8_t* rx = static_cast<uint8_t*>(malloc(config.max_payload + header_size));
    uint8_t* tx = static_cast<uint8_t*>(malloc(config.tx_capacity));
    if (!rx || !tx) {
        free(rx);
        free(tx);
        return result(net_system_error, 0, ENOMEM);
    }
    *peer = {};
    peer->socket = *socket;
    socket->fd = -1;
    peer->rx = rx;
    peer->tx = tx;
    peer->max_payload = config.max_payload;
    peer->tx_capacity = config.tx_capacity;
    peer->rx_target = header_size;
    return result(net_ok);
}

void net_peer_close(NetPeer* peer) {
    if (!peer) return;
    net_close(&peer->socket);
    free(peer->rx);
    free(peer->tx);
    *peer = {};
}

static void ring_append(NetPeer* peer, const void* data, size_t size) {
    if (!size) return;
    const size_t tail = (peer->tx_head + peer->tx_count) % peer->tx_capacity;
    const size_t available = peer->tx_capacity - tail;
    const size_t first = size < available ? size : available;
    memcpy(peer->tx + tail, data, first);
    if (first < size) memcpy(peer->tx, static_cast<const uint8_t*>(data) + first, size - first);
    peer->tx_count += size;
}

NetResult net_peer_queue(NetPeer* peer, uint16_t channel, uint16_t type, const void* data, size_t size) {
    NetResult r = peer_state(peer);
    if (r.status != net_ok) return r;
    if ((!data && size) || size > peer->max_payload || size + header_size > peer->tx_capacity)
        return result(net_invalid);
    if (size + header_size > peer->tx_capacity - peer->tx_count) return result(net_backpressure);
    uint8_t header[header_size];
    const uint32_t length = htonl(static_cast<uint32_t>(size));
    channel = htons(channel);
    type = htons(type);
    memcpy(header, &length, 4);
    memcpy(header + 4, &channel, 2);
    memcpy(header + 6, &type, 2);
    ring_append(peer, header, header_size);
    ring_append(peer, data, size);
    return result(net_ok, size);
}

NetResult net_peer_flush(NetPeer* peer) {
    NetResult r = peer_state(peer);
    if (r.status != net_ok) return r;
    size_t sent = 0;
    while (peer->tx_count) {
        const size_t available = peer->tx_capacity - peer->tx_head;
        const size_t chunk = peer->tx_count < available ? peer->tx_count : available;
        r = net_tcp_send(peer->socket, peer->tx + peer->tx_head, chunk);
        if (r.status != net_ok) {
            r.bytes = sent;
            return peer_fail(peer, r);
        }
        peer->tx_head = (peer->tx_head + r.bytes) % peer->tx_capacity;
        peer->tx_count -= r.bytes;
        sent += r.bytes;
    }
    return result(net_ok, sent);
}

NetResult net_peer_receive(NetPeer* peer, NetMessage* message) {
    NetResult r = peer_state(peer);
    if (r.status != net_ok) return r;
    if (!message) return result(net_invalid);
    *message = {};
    for (;;) {
        while (peer->rx_count < peer->rx_target) {
            r = net_tcp_receive(peer->socket, peer->rx + peer->rx_count, peer->rx_target - peer->rx_count);
            if (r.status != net_ok) {
                if (r.status == net_closed && peer->rx_count)
                    r.status = net_protocol_error;
                return peer_fail(peer, r);
            }
            peer->rx_count += r.bytes;
        }
        if (peer->rx_target == header_size) {
            uint32_t length;
            memcpy(&length, peer->rx, 4);
            length = ntohl(length);
            if (length > peer->max_payload) return peer_fail(peer, result(net_protocol_error));
            peer->rx_target = header_size + length;
            if (length) continue;
        }
        uint16_t channel, type;
        memcpy(&channel, peer->rx + 4, 2);
        memcpy(&type, peer->rx + 6, 2);
        message->channel = ntohs(channel);
        message->type = ntohs(type);
        message->size = peer->rx_target - header_size;
        message->data = peer->rx + header_size;
        peer->rx_count = 0;
        peer->rx_target = header_size;
        return result(net_ok, message->size);
    }
}

static constexpr uint16_t control_channel = 0;
enum : uint16_t {
    control_hello = 1, control_welcome, control_reject, control_disconnect
};

static bool valid_session_config(NetSessionConfig config) {
    return config.buffers.max_payload >= sizeof(uint32_t) &&
        config.buffers.max_payload <= UINT32_MAX &&
        config.buffers.max_payload <= SIZE_MAX - header_size &&
        config.buffers.tx_capacity >= header_size + sizeof(uint32_t) &&
        config.buffers.tx_capacity <= SSIZE_MAX &&
        config.handshake_timeout_ms && config.close_timeout_ms;
}

static void session_clear(NetSession* session) {
    net_peer_close(&session->peer);
    const uint64_t generation = session->generation;
    *session = {};
    session->generation = generation;
}

static NetResult session_queue_version(NetSession* session, uint16_t type, uint32_t version) {
    const uint32_t wire = htonl(version);
    return net_peer_queue(&session->peer, control_channel, type, &wire, sizeof(wire));
}

static bool expired(uint64_t now, uint64_t start, uint64_t timeout) {
    return now >= start && now - start >= timeout;
}

static NetResult session_event(NetSession* session, NetSessionEvent* event,
                               NetSessionEventKind kind, NetResult reason, bool clear) {
    event->kind = kind;
    event->result = reason;
    if (clear) session_clear(session);
    return result(net_ok);
}

static NetResult session_fault(NetSession* session, NetSessionEvent* event, NetResult reason) {
    return session_event(session, event, reason.status == net_closed ? net_session_disconnected : net_session_fault,
                         reason, true);
}

static NetResult session_step(NetSession* session, NetSessionConfig config, uint64_t now,
                              NetSessionEvent* event) {
    if (session->state == net_session_empty) return result(net_ok);
    if (session->state == net_session_connecting || session->state == net_session_wait_hello ||
        session->state == net_session_wait_welcome) {
        if (expired(now, session->started_ms, config.handshake_timeout_ms))
            return session_event(session, event, net_session_timeout, result(net_system_error, 0, ETIMEDOUT), true);
    }
    const bool closing = session->state == net_session_closing || session->state == net_session_rejecting;
    if (closing && expired(now, session->started_ms, config.close_timeout_ms))
        return session_event(session, event, net_session_timeout, result(net_system_error, 0, ETIMEDOUT), true);

    if (session->state == net_session_connecting) {
        NetResult r = net_tcp_finish_connect(session->peer.socket);
        if (r.status == net_would_block) return result(net_ok);
        if (r.status != net_ok) return session_fault(session, event, r);
        r = session_queue_version(session, control_hello, config.version);
        if (r.status != net_ok) return session_fault(session, event, r);
        session->state = net_session_wait_welcome;
    }

    NetResult r = net_peer_flush(&session->peer);
    if (r.status != net_ok && r.status != net_would_block) return session_fault(session, event, r);
    if (closing) {
        if (!session->peer.tx_count && !session->write_shutdown) {
            if (shutdown(session->peer.socket.fd, SHUT_WR) < 0)
                return session_fault(session, event, failed(errno));
            session->write_shutdown = true;
        }
        // Drain incoming bytes during half-close, so two peers can close simultaneously
        // even when both send buffers are full. No new application data is accepted.
        if (!session->read_shutdown) {
            r = net_tcp_receive(session->peer.socket, session->peer.rx,
                                session->peer.max_payload + header_size);
            if (r.status == net_closed && !r.error) {
                session->read_shutdown = true;
            } else if (r.status != net_ok && r.status != net_would_block) {
                return session_fault(session, event, r);
            }
        }
        if (session->write_shutdown && session->read_shutdown) {
            if (session->state == net_session_rejecting) {
                session_clear(session);
                return result(net_ok);
            }
            return session_event(session, event, net_session_disconnected, result(net_closed), true);
        }
        return result(net_ok);
    }

    NetMessage message{};
    r = net_peer_receive(&session->peer, &message);
    if (r.status == net_would_block) return result(net_ok);
    if (r.status != net_ok) return session_fault(session, event, r);
    if (message.channel != control_channel) {
        if (session->state != net_session_active)
            return session_fault(session, event, result(net_protocol_error));
        event->message = message;
        return session_event(session, event, net_session_message, result(net_ok, message.size), false);
    }
    if (session->state == net_session_active && message.type == control_disconnect && !message.size) {
        // The remote requested graceful close. Drain already queued data; EOF after our
        // own half-close is the acknowledgement at the transport level.
        session->state = net_session_closing;
        session->started_ms = now;
        return result(net_ok);
    }

    if (message.size != sizeof(uint32_t))
        return session_fault(session, event, result(net_protocol_error));
    uint32_t version{};
    memcpy(&version, message.data, sizeof(version));
    version = ntohl(version);

    if (session->state == net_session_wait_hello && message.type == control_hello) {
        if (version != config.version) {
            r = session_queue_version(session, control_reject, config.version);
            if (r.status != net_ok) return session_fault(session, event, r);
            session->state = net_session_rejecting;
            session->started_ms = now;
            return session_event(session, event, net_session_version_mismatch, result(net_protocol_error), false);
        }
        r = session_queue_version(session, control_welcome, config.version);
        if (r.status != net_ok) return session_fault(session, event, r);
        session->state = net_session_active;
        return session_event(session, event, net_session_connected, result(net_ok), false);
    }
    if (session->state == net_session_wait_welcome) {
        if (message.type == control_reject ||
            (message.type == control_welcome && version != config.version))
            return session_event(session, event, net_session_version_mismatch, result(net_protocol_error), true);
        if (message.type == control_welcome) {
            session->state = net_session_active;
            return session_event(session, event, net_session_connected, result(net_ok), false);
        }
    }
    return session_fault(session, event, result(net_protocol_error));
}

static NetResult session_send(NetSession* session, uint16_t channel, uint16_t type,
                              const void* data, size_t size) {
    if (!session || session->state != net_session_active || channel == control_channel)
        return result(net_invalid);
    return net_peer_queue(&session->peer, channel, type, data, size);
}

static NetResult session_disconnect(NetSession* session, uint64_t now) {
    if (!session) return result(net_invalid);
    if (session->state == net_session_closing) return result(net_ok);
    if (session->state != net_session_active) return result(net_invalid);
    const NetResult r = net_peer_queue(&session->peer, control_channel, control_disconnect, nullptr, 0);
    if (r.status != net_ok) return r;
    session->state = net_session_closing;
    session->started_ms = now;
    return result(net_ok);
}

static NetSession* server_find(NetServer* server, NetPeerId peer) {
    if (!server || !server->slots || peer.slot >= server->capacity || !peer.generation)
        return nullptr;
    NetSession* session = &server->slots[peer.slot];
    return session->state != net_session_empty && session->generation == peer.generation ? session : nullptr;
}

NetResult net_server_open(NetServer* server, const NetAddress* local, int backlog,
                          uint32_t max_peers, NetSessionConfig config) {
    if (!server || server->listener.fd >= 0 || server->slots || !max_peers ||
        sizeof(NetSession) > SIZE_MAX / max_peers || !valid_session_config(config))
        return result(net_invalid);
    NetSession* slots = static_cast<NetSession*>(calloc(max_peers, sizeof(NetSession)));
    if (!slots) return result(net_system_error, 0, ENOMEM);
    for (uint32_t i = 0; i < max_peers; ++i) slots[i] = {};
    NetResult r = net_tcp_listen(&server->listener, local, backlog);
    if (r.status != net_ok) {
        free(slots);
        return r;
    }
    server->slots = slots;
    server->capacity = max_peers;
    server->cursor = 0;
    server->config = config;
    server->stopping = false;
    return result(net_ok);
}

void net_server_close(NetServer* server) {
    if (!server) return;
    net_close(&server->listener);
    for (uint32_t i = 0; i < server->capacity; ++i) session_clear(&server->slots[i]);
    free(server->slots);
    *server = {};
}

size_t net_server_peer_count(const NetServer* server) {
    if (!server || !server->slots) return 0;
    size_t count = 0;
    for (uint32_t i = 0; i < server->capacity; ++i)
        if (server->slots[i].state != net_session_empty) ++count;
    return count;
}

NetResult net_server_poll(NetServer* server, uint64_t now, NetSessionEvent* event) {
    if (!server || !server->slots || !event) return result(net_invalid);
    *event = {};
    if (!server->stopping) {
        // Accept at most one peer per poll; when full, let the bounded OS backlog reject or wait.
        for (uint32_t i = 0; i < server->capacity; ++i) {
            NetSession* session = &server->slots[i];
            if (session->state != net_session_empty) continue;
            NetSocket socket{};
            NetResult r = net_tcp_accept(server->listener, &socket, nullptr);
            if (r.status == net_would_block) break;
            if (r.status != net_ok) return r;
            r = net_peer_attach(&session->peer, &socket, server->config.buffers);
            if (r.status != net_ok) {
                net_close(&socket);
                return r;
            }
            if (++session->generation == 0) ++session->generation;
            session->state = net_session_wait_hello;
            session->started_ms = now;
            break;
        }
    }
    for (uint32_t count = 0; count < server->capacity; ++count) {
        const uint32_t i = server->cursor;
        server->cursor = i == server->capacity - 1 ? 0 : i + 1;
        NetSession* session = &server->slots[i];
        const NetPeerId id{i, session->generation};
        NetResult r = session_step(session, server->config, now, event);
        if (r.status != net_ok) return r;
        if (event->kind != net_session_none) {
            event->peer = id;
            return result(net_ok);
        }
    }
    return result(net_ok);
}

NetResult net_server_send(NetServer* server, NetPeerId id, uint16_t channel,
                          uint16_t type, const void* data, size_t size) {
    return session_send(server_find(server, id), channel, type, data, size);
}

NetResult net_server_broadcast(NetServer* server, uint16_t channel, uint16_t type,
                               const void* data, size_t size) {
    if (!server || !server->slots || channel == control_channel || (!data && size) ||
        size > server->config.buffers.max_payload || size + header_size > server->config.buffers.tx_capacity)
        return result(net_invalid);
    for (uint32_t i = 0; i < server->capacity; ++i) {
        const NetSession* session = &server->slots[i];
        if (session->state != net_session_active) continue;
        if (size + header_size > session->peer.tx_capacity - session->peer.tx_count)
            return result(net_backpressure);
    }
    for (uint32_t i = 0; i < server->capacity; ++i) {
        NetSession* session = &server->slots[i];
        if (session->state == net_session_active) {
            const NetResult r = session_send(session, channel, type, data, size);
            if (r.status != net_ok) return r;
        }
    }
    return result(net_ok, size);
}

NetResult net_server_disconnect(NetServer* server, NetPeerId id, uint64_t now) {
    return session_disconnect(server_find(server, id), now);
}

NetResult net_server_shutdown(NetServer* server, uint64_t now) {
    if (!server || !server->slots) return result(net_invalid);
    server->stopping = true;
    net_close(&server->listener);
    bool blocked = false;
    for (uint32_t i = 0; i < server->capacity; ++i) {
        NetSession* session = &server->slots[i];
        if (session->state == net_session_active) {
            const NetResult r = session_disconnect(session, now);
            if (r.status == net_backpressure) blocked = true;
            else if (r.status != net_ok) return r;
        } else if (session->state != net_session_empty && session->state != net_session_closing &&
                   session->state != net_session_rejecting) {
            session_clear(session);
        }
    }
    return result(blocked ? net_backpressure : net_ok);
}

NetResult net_client_open(NetClient* client, const NetAddress* remote,
                          NetSessionConfig config, uint64_t now) {
    if (!client || client->session.state != net_session_empty || !valid_session_config(config))
        return result(net_invalid);
    NetSocket socket{};
    NetResult r = net_tcp_connect(&socket, remote);
    if (r.status != net_ok && r.status != net_would_block) return r;
    const bool pending = r.status == net_would_block;
    r = net_peer_attach(&client->session.peer, &socket, config.buffers);
    if (r.status != net_ok) {
        net_close(&socket);
        return r;
    }
    client->config = config;
    client->session.started_ms = now;
    client->session.state = net_session_connecting;
    if (!pending) {
        r = session_queue_version(&client->session, control_hello, config.version);
        if (r.status != net_ok) {
            session_clear(&client->session);
            return r;
        }
        client->session.state = net_session_wait_welcome;
    }
    return result(net_ok);
}

void net_client_close(NetClient* client) {
    if (client) session_clear(&client->session);
}

NetResult net_client_poll(NetClient* client, uint64_t now, NetSessionEvent* event) {
    if (!client || !event) return result(net_invalid);
    *event = {};
    return session_step(&client->session, client->config, now, event);
}

NetResult net_client_send(NetClient* client, uint16_t channel, uint16_t type, const void* data, size_t size) {
    return session_send(client ? &client->session : nullptr, channel, type, data, size);
}

NetResult net_client_disconnect(NetClient* client, uint64_t now) {
    return session_disconnect(client ? &client->session : nullptr, now);
}

} // namespace veingine
