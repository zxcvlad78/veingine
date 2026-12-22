#include "veingine/session.hpp"
#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
namespace veingine {
static NetResult result(NetStatus status, size_t bytes = 0, int error = 0) { return {status, bytes, error}; }
static constexpr uint16_t control_channel = 0;
enum : uint16_t { control_hello = 1, control_welcome, control_reject, control_disconnect };

static bool valid_session_config(NetSessionConfig config) {
    return config.buffers.max_payload >= sizeof(uint32_t) && config.buffers.max_payload <= UINT32_MAX &&
           config.buffers.max_payload <= SSIZE_MAX - net_frame_header_size &&
           config.buffers.tx_capacity >= net_frame_header_size + sizeof(uint32_t) &&
           config.buffers.tx_capacity <= SSIZE_MAX && config.handshake_timeout_ms && config.close_timeout_ms;
}

static void session_clear(NetSession *session) {
    net_peer_close(&session->peer);
    const uint64_t generation = session->generation;
    *session = {};
    session->generation = generation;
}

static NetResult session_queue_version(NetSession *session, uint16_t type, uint32_t version) {
    const uint32_t wire = htonl(version);
    return net_peer_queue(&session->peer, control_channel, type, &wire, sizeof(wire));
}

static bool expired(uint64_t now, uint64_t start, uint64_t timeout) {
    return now >= start && now - start >= timeout;
}

static NetResult session_event(NetSession *session, NetSessionEvent *event, NetSessionEventKind kind,
                               NetResult reason, bool clear) {
    event->kind = kind;
    event->result = reason;
    if (clear)
        session_clear(session);
    return result(net_ok);
}

static NetResult session_fault(NetSession *session, NetSessionEvent *event, NetResult reason) {
    return session_event(session, event,
                         reason.status == net_closed ? net_session_disconnected : net_session_fault, reason,
                         true);
}

static NetResult session_step(NetSession *session, NetSessionConfig config, uint64_t now,
                              NetSessionEvent *event) {
    if (session->state == net_session_empty)
        return result(net_ok);
    if (session->state == net_session_connecting || session->state == net_session_wait_hello ||
        session->state == net_session_wait_welcome) {
        if (expired(now, session->started_ms, config.handshake_timeout_ms))
            return session_event(session, event, net_session_timeout, result(net_system_error, 0, ETIMEDOUT),
                                 true);
    }
    const bool closing = session->state == net_session_closing || session->state == net_session_rejecting;
    if (closing && expired(now, session->started_ms, config.close_timeout_ms))
        return session_event(session, event, net_session_timeout, result(net_system_error, 0, ETIMEDOUT),
                             true);

    if (session->state == net_session_connecting) {
        NetResult r = net_tcp_finish_connect(session->peer.socket);
        if (r.status == net_would_block)
            return result(net_ok);
        if (r.status != net_ok)
            return session_fault(session, event, r);
        r = session_queue_version(session, control_hello, config.version);
        if (r.status != net_ok)
            return session_fault(session, event, r);
        session->state = net_session_wait_welcome;
    }

    NetResult r = net_peer_flush(&session->peer);
    if (r.status != net_ok && r.status != net_would_block)
        return session_fault(session, event, r);
    if (closing) {
        if (session->disconnect_pending) {
            // Reserve no extra memory. Queue the disconnect frame as soon as the existing
            // bounded TX buffer has room, even if it was completely full at close request.
            r = net_peer_queue(&session->peer, control_channel, control_disconnect, nullptr, 0);
            if (r.status == net_ok)
                session->disconnect_pending = false;
            else if (r.status != net_backpressure)
                return session_fault(session, event, r);
        }
        if (!session->peer.tx_count && !session->disconnect_pending && !session->write_shutdown) {
            r = net_tcp_shutdown_write(session->peer.socket);
            if (r.status != net_ok)
                return session_fault(session, event, r);
            session->write_shutdown = true;
        }
        // Drain incoming bytes during half-close, so two peers can close simultaneously
        // even when both send buffers are full. No new application data is accepted.
        if (!session->read_shutdown) {
            r = net_tcp_receive(session->peer.socket, session->peer.rx,
                                session->peer.max_payload + net_frame_header_size);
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
    if (r.status == net_would_block)
        return result(net_ok);
    if (r.status != net_ok)
        return session_fault(session, event, r);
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
            if (r.status != net_ok)
                return session_fault(session, event, r);
            session->state = net_session_rejecting;
            session->started_ms = now;
            return session_event(session, event, net_session_version_mismatch, result(net_protocol_error),
                                 false);
        }
        r = session_queue_version(session, control_welcome, config.version);
        if (r.status != net_ok)
            return session_fault(session, event, r);
        session->state = net_session_active;
        return session_event(session, event, net_session_connected, result(net_ok), false);
    }
    if (session->state == net_session_wait_welcome) {
        if (message.type == control_reject || (message.type == control_welcome && version != config.version))
            return session_event(session, event, net_session_version_mismatch, result(net_protocol_error),
                                 true);
        if (message.type == control_welcome) {
            session->state = net_session_active;
            return session_event(session, event, net_session_connected, result(net_ok), false);
        }
    }
    return session_fault(session, event, result(net_protocol_error));
}

static NetResult session_send(NetSession *session, uint16_t channel, uint16_t type, const void *data,
                              size_t size) {
    if (!session || session->state != net_session_active || channel == control_channel)
        return result(net_invalid);
    return net_peer_queue(&session->peer, channel, type, data, size);
}

static NetResult session_disconnect(NetSession *session, uint64_t now) {
    if (!session)
        return result(net_invalid);
    if (session->state == net_session_closing)
        return result(net_ok);
    if (session->state != net_session_active)
        return result(net_invalid);
    const NetResult r = net_peer_queue(&session->peer, control_channel, control_disconnect, nullptr, 0);
    if (r.status != net_ok && r.status != net_backpressure)
        return r;
    session->disconnect_pending = r.status == net_backpressure;
    session->state = net_session_closing;
    session->started_ms = now;
    return result(net_ok);
}

static NetSession *server_find(NetServer *server, NetPeerId peer) {
    if (!server || !server->slots || peer.slot >= server->capacity || !peer.generation)
        return nullptr;
    NetSession *session = &server->slots[peer.slot];
    return session->state != net_session_empty && session->generation == peer.generation ? session : nullptr;
}

NetResult net_server_open(NetServer *server, const NetAddress *local, int backlog, uint32_t max_peers,
                          NetSessionConfig config) {
    if (!server || server->listener.fd >= 0 || server->slots || !max_peers ||
        sizeof(NetSession) > SIZE_MAX / max_peers || !valid_session_config(config))
        return result(net_invalid);
    NetSession *slots = static_cast<NetSession *>(calloc(max_peers, sizeof(NetSession)));
    if (!slots)
        return result(net_system_error, 0, ENOMEM);
    for (uint32_t i = 0; i < max_peers; ++i)
        slots[i] = {};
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

void net_server_close(NetServer *server) {
    if (!server)
        return;
    net_close(&server->listener);
    for (uint32_t i = 0; i < server->capacity; ++i)
        session_clear(&server->slots[i]);
    free(server->slots);
    *server = {};
}

size_t net_server_peer_count(const NetServer *server) {
    if (!server || !server->slots)
        return 0;
    size_t count = 0;
    for (uint32_t i = 0; i < server->capacity; ++i)
        if (server->slots[i].state != net_session_empty)
            ++count;
    return count;
}

NetResult net_server_poll(NetServer *server, uint64_t now, NetSessionEvent *event) {
    if (!server || !server->slots || !event)
        return result(net_invalid);
    *event = {};
    if (!server->stopping) {
        // Accept at most one peer per poll; when full, let the bounded OS backlog reject or wait.
        for (uint32_t i = 0; i < server->capacity; ++i) {
            NetSession *session = &server->slots[i];
            if (session->state != net_session_empty)
                continue;
            NetSocket socket{};
            NetResult r = net_tcp_accept(server->listener, &socket, nullptr);
            if (r.status == net_would_block)
                break;
            if (r.status != net_ok)
                return r;
            r = net_peer_attach(&session->peer, &socket, server->config.buffers);
            if (r.status != net_ok) {
                net_close(&socket);
                return r;
            }
            if (++session->generation == 0)
                ++session->generation;
            session->state = net_session_wait_hello;
            session->started_ms = now;
            break;
        }
    }
    for (uint32_t count = 0; count < server->capacity; ++count) {
        const uint32_t i = server->cursor;
        server->cursor = i == server->capacity - 1 ? 0 : i + 1;
        NetSession *session = &server->slots[i];
        const NetPeerId id{i, session->generation};
        NetResult r = session_step(session, server->config, now, event);
        if (r.status != net_ok)
            return r;
        if (event->kind != net_session_none) {
            event->peer = id;
            return result(net_ok);
        }
    }
    return result(net_ok);
}

NetResult net_server_send(NetServer *server, NetPeerId id, uint16_t channel, uint16_t type, const void *data,
                          size_t size) {
    return session_send(server_find(server, id), channel, type, data, size);
}

NetResult net_server_broadcast(NetServer *server, uint16_t channel, uint16_t type, const void *data,
                               size_t size) {
    if (!server || !server->slots || channel == control_channel || (!data && size) ||
        size > server->config.buffers.max_payload ||
        size + net_frame_header_size > server->config.buffers.tx_capacity)
        return result(net_invalid);
    for (uint32_t i = 0; i < server->capacity; ++i) {
        const NetSession *session = &server->slots[i];
        if (session->state != net_session_active)
            continue;
        if (size + net_frame_header_size > session->peer.tx_capacity - session->peer.tx_count)
            return result(net_backpressure);
    }
    for (uint32_t i = 0; i < server->capacity; ++i) {
        NetSession *session = &server->slots[i];
        if (session->state == net_session_active) {
            const NetResult r = session_send(session, channel, type, data, size);
            if (r.status != net_ok)
                return r;
        }
    }
    return result(net_ok, size);
}

NetResult net_server_disconnect(NetServer *server, NetPeerId id, uint64_t now) {
    return session_disconnect(server_find(server, id), now);
}

NetResult net_server_shutdown(NetServer *server, uint64_t now) {
    if (!server || !server->slots)
        return result(net_invalid);
    server->stopping = true;
    net_close(&server->listener);
    for (uint32_t i = 0; i < server->capacity; ++i) {
        NetSession *session = &server->slots[i];
        if (session->state == net_session_active) {
            const NetResult r = session_disconnect(session, now);
            if (r.status != net_ok)
                return r;
        } else if (session->state != net_session_empty && session->state != net_session_closing &&
                   session->state != net_session_rejecting) {
            session_clear(session);
        }
    }
    return result(net_ok);
}

NetResult net_client_open(NetClient *client, const NetAddress *remote, NetSessionConfig config,
                          uint64_t now) {
    if (!client || client->session.state != net_session_empty || !valid_session_config(config))
        return result(net_invalid);
    NetSocket socket{};
    NetResult r = net_tcp_connect(&socket, remote);
    if (r.status != net_ok && r.status != net_would_block)
        return r;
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

void net_client_close(NetClient *client) {
    if (client)
        session_clear(&client->session);
}

NetResult net_client_poll(NetClient *client, uint64_t now, NetSessionEvent *event) {
    if (!client || !event)
        return result(net_invalid);
    *event = {};
    return session_step(&client->session, client->config, now, event);
}

NetResult net_client_send(NetClient *client, uint16_t channel, uint16_t type, const void *data, size_t size) {
    return session_send(client ? &client->session : nullptr, channel, type, data, size);
}

NetResult net_client_disconnect(NetClient *client, uint64_t now) {
    return session_disconnect(client ? &client->session : nullptr, now);
}

} // namespace veingine
