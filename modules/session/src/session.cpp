#include "veingine/session/server.hpp"
#include "veingine/session/client.hpp"
#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
namespace veingine::session {
static veingine::net::NetResult result(veingine::net::NetStatus status, size_t bytes = 0, int error = 0) { return {status, bytes, error}; }
// Transport identities never repeat, including across independent servers and reopens.
static uint64_t last_generation;
static uint64_t allocate_generation() {
    uint64_t id = __atomic_load_n(&last_generation, __ATOMIC_RELAXED);
    while (id != UINT64_MAX) {
        if (__atomic_compare_exchange_n(&last_generation, &id, id + 1, false,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            return id + 1;
    }
    return 0;
}
static constexpr uint16_t control_channel = 0;
enum : uint16_t { control_hello = 1, control_welcome, control_reject, control_disconnect };

static bool valid_session_config(NetSessionConfig config) {
    return config.buffers.max_payload >= sizeof(uint32_t) && config.buffers.max_payload <= UINT32_MAX &&
           config.buffers.max_payload <= SSIZE_MAX - veingine::net::net_frame_header_size &&
           config.buffers.tx_capacity >= veingine::net::net_frame_header_size + sizeof(uint32_t) &&
           config.buffers.tx_capacity <= SSIZE_MAX && config.handshake_timeout_ms && config.close_timeout_ms;
}

static void session_clear(NetSession *session) {
    veingine::net::net_peer_close(&session->peer);
    const uint64_t generation = session->generation;
    *session = {};
    session->generation = generation;
}

static veingine::net::NetResult session_queue_version(NetSession *session, uint16_t type, uint32_t version) {
    const uint32_t wire = htonl(version);
    return veingine::net::net_peer_queue(&session->peer, control_channel, type, &wire, sizeof(wire));
}

static bool expired(uint64_t now, uint64_t start, uint64_t timeout) {
    return now >= start && now - start >= timeout;
}

static veingine::net::NetResult session_event(NetSession *session, NetSessionEvent *event, NetSessionEventKind kind,
                               veingine::net::NetResult reason, bool clear) {
    event->kind = kind;
    event->result = reason;
    if (clear)
        session_clear(session);
    return result(veingine::net::net_ok);
}

static veingine::net::NetResult session_fault(NetSession *session, NetSessionEvent *event, veingine::net::NetResult reason) {
    return session_event(session, event,
                         reason.status == veingine::net::net_closed ? net_session_disconnected : net_session_fault, reason,
                         true);
}

static veingine::net::NetResult session_step(NetSession *session, NetSessionConfig config, uint64_t now,
                              NetSessionEvent *event) {
    if (session->state == net_session_empty)
        return result(veingine::net::net_ok);
    if (session->state == net_session_connecting || session->state == net_session_wait_hello ||
        session->state == net_session_wait_welcome || session->state == net_session_tls_client ||
        session->state == net_session_tls_server) {
        if (expired(now, session->started_ms, config.handshake_timeout_ms))
            return session_event(session, event, net_session_timeout, result(veingine::net::net_system_error, 0, ETIMEDOUT),
                                 true);
    }
    const bool closing = session->state == net_session_closing || session->state == net_session_rejecting;
    if (closing && expired(now, session->started_ms, config.close_timeout_ms))
        return session_event(session, event, net_session_timeout, result(veingine::net::net_system_error, 0, ETIMEDOUT),
                             true);

    if (session->state == net_session_connecting) {
        veingine::net::NetResult r = veingine::net::net_tcp_finish_connect(session->peer.socket);
        if (r.status == veingine::net::net_would_block)
            return result(veingine::net::net_ok);
        if (r.status != veingine::net::net_ok)
            return session_fault(session, event, r);
        if(session->peer.tls)session->state=net_session_tls_client;
        else {
            r=session_queue_version(session,control_hello,config.version);
            if(r.status!=veingine::net::net_ok)return session_fault(session,event,r);
            session->state=net_session_wait_welcome;
        }
    }
    if(session->state==net_session_tls_client||session->state==net_session_tls_server){
        const auto r=veingine::net::net_peer_handshake(&session->peer);
        if(r.status==veingine::net::net_would_block)return result(veingine::net::net_ok);
        if(r.status!=veingine::net::net_ok)return session_fault(session,event,r);
        if(session->state==net_session_tls_client){
            const auto hello=session_queue_version(session,control_hello,config.version);
            if(hello.status!=veingine::net::net_ok)return session_fault(session,event,hello);
            session->state=net_session_wait_welcome;
        }else session->state=net_session_wait_hello;
    }

    veingine::net::NetResult r = veingine::net::net_peer_flush(&session->peer);
    if (r.status != veingine::net::net_ok && r.status != veingine::net::net_would_block)
        return session_fault(session, event, r);
    if (closing) {
        if (session->disconnect_pending) {
            // Reserve no extra memory. Queue the disconnect frame as soon as the existing
            // bounded TX buffer has room, even if it was completely full at close request.
            r = veingine::net::net_peer_queue(&session->peer, control_channel, control_disconnect, nullptr, 0);
            if (r.status == veingine::net::net_ok)
                session->disconnect_pending = false;
            else if (r.status != veingine::net::net_backpressure)
                return session_fault(session, event, r);
        }
        if (!session->peer.tx_count && !session->disconnect_pending && !session->write_shutdown) {
            r=veingine::net::net_peer_shutdown_write(&session->peer);
            if(r.status==veingine::net::net_ok)session->write_shutdown=true;
            else if(r.status!=veingine::net::net_would_block)return session_fault(session,event,r);
        }
        // Drain incoming bytes during half-close, so two peers can close simultaneously
        // even when both send buffers are full. No new application data is accepted.
        if (!session->read_shutdown) {
            r=veingine::net::net_peer_drain(&session->peer);
            if (r.status == veingine::net::net_closed && !r.error) {
                session->read_shutdown = true;
            } else if (r.status != veingine::net::net_ok && r.status != veingine::net::net_would_block) {
                return session_fault(session, event, r);
            }
        }
        if (session->write_shutdown && session->read_shutdown) {
            if (session->state == net_session_rejecting) {
                session_clear(session);
                return result(veingine::net::net_ok);
            }
            return session_event(session, event, net_session_disconnected, result(veingine::net::net_closed), true);
        }
        return result(veingine::net::net_ok);
    }

    veingine::net::NetMessage message{};
    r = veingine::net::net_peer_receive(&session->peer, &message);
    if (r.status == veingine::net::net_would_block)
        return result(veingine::net::net_ok);
    if(session->peer.tls&&r.status==veingine::net::net_closed&&!r.error&&session->state==net_session_active){
        session->state=net_session_closing;session->started_ms=now;session->read_shutdown=true;
        return result(veingine::net::net_ok);
    }
    if (r.status != veingine::net::net_ok)
        return session_fault(session, event, r);
    if (message.channel != control_channel) {
        if (session->state != net_session_active)
            return session_fault(session, event, result(veingine::net::net_protocol_error));
        event->message = message;
        return session_event(session, event, net_session_message, result(veingine::net::net_ok, message.size), false);
    }
    if (session->state == net_session_active && message.type == control_disconnect && !message.size) {
        // The remote requested graceful close. Drain already queued data; EOF after our
        // own half-close is the acknowledgement at the transport level.
        session->state = net_session_closing;
        session->started_ms = now;
        return result(veingine::net::net_ok);
    }

    if (message.size != sizeof(uint32_t))
        return session_fault(session, event, result(veingine::net::net_protocol_error));
    uint32_t version{};
    memcpy(&version, message.data, sizeof(version));
    version = ntohl(version);

    if (session->state == net_session_wait_hello && message.type == control_hello) {
        if (version != config.version) {
            r = session_queue_version(session, control_reject, config.version);
            if (r.status != veingine::net::net_ok)
                return session_fault(session, event, r);
            session->state = net_session_rejecting;
            session->started_ms = now;
            return session_event(session, event, net_session_version_mismatch, result(veingine::net::net_protocol_error),
                                 false);
        }
        r = session_queue_version(session, control_welcome, config.version);
        if (r.status != veingine::net::net_ok)
            return session_fault(session, event, r);
        session->state = net_session_active;
        return session_event(session, event, net_session_connected, result(veingine::net::net_ok), false);
    }
    if (session->state == net_session_wait_welcome) {
        if (message.type == control_reject || (message.type == control_welcome && version != config.version))
            return session_event(session, event, net_session_version_mismatch, result(veingine::net::net_protocol_error),
                                 true);
        if (message.type == control_welcome) {
            session->state = net_session_active;
            return session_event(session, event, net_session_connected, result(veingine::net::net_ok), false);
        }
    }
    return session_fault(session, event, result(veingine::net::net_protocol_error));
}

static veingine::net::NetResult session_send(NetSession *session, uint16_t channel, uint16_t type, const void *data,
                              size_t size) {
    if (!session || session->state != net_session_active || channel == control_channel)
        return result(veingine::net::net_invalid);
    return veingine::net::net_peer_queue(&session->peer, channel, type, data, size);
}

static veingine::net::NetResult session_disconnect(NetSession *session, uint64_t now) {
    if (!session)
        return result(veingine::net::net_invalid);
    if (session->state == net_session_closing)
        return result(veingine::net::net_ok);
    if (session->state != net_session_active)
        return result(veingine::net::net_invalid);
    const veingine::net::NetResult r = veingine::net::net_peer_queue(&session->peer, control_channel, control_disconnect, nullptr, 0);
    if (r.status != veingine::net::net_ok && r.status != veingine::net::net_backpressure)
        return r;
    session->disconnect_pending = r.status == veingine::net::net_backpressure;
    session->state = net_session_closing;
    session->started_ms = now;
    return result(veingine::net::net_ok);
}

static NetSession *server_find(NetServer *server, NetPeerId peer) {
    if (!server || !server->slots || peer.slot >= server->capacity || !peer.generation)
        return nullptr;
    NetSession *session = &server->slots[peer.slot];
    return session->state != net_session_empty && session->generation == peer.generation ? session : nullptr;
}

veingine::net::NetResult net_server_open(NetServer *server, const veingine::net::NetAddress *local, int backlog, uint32_t max_peers,
                          NetSessionConfig config) {
    if (!server || server->listener.fd >= 0 || server->slots || server->poll_owner || !max_peers ||
        sizeof(NetSession) > SIZE_MAX / max_peers || !config.accept_retry_ms || config.pending_admission_limit>max_peers || !valid_session_config(config) ||
        !veingine::net::net_security_valid(config.security,veingine::net::NetTlsRole::server))
        return result(veingine::net::net_invalid);
    NetSession *slots = static_cast<NetSession *>(calloc(max_peers, sizeof(NetSession)));
    if (!slots)
        return result(veingine::net::net_system_error, 0, ENOMEM);
    for (uint32_t i = 0; i < max_peers; ++i)
        slots[i] = {};
    veingine::net::NetResult r = veingine::net::net_tcp_listen(&server->listener, local, backlog);
    if (r.status != veingine::net::net_ok) {
        free(slots);
        return r;
    }
    if(config.security.context&&!veingine::net::net_tls_context_retain(config.security.context)){
        veingine::net::net_close(&server->listener);free(slots);return result(veingine::net::net_invalid);
    }
    server->slots = slots;
    server->capacity = max_peers;
    server->cursor = 0;
    server->config = config;
    server->stopping = false;
    return result(veingine::net::net_ok);
}

void net_server_close(NetServer *server) {
    if (!server)
        return;
    veingine::net::net_close(&server->listener);
    for (uint32_t i = 0; i < server->capacity; ++i)
        session_clear(&server->slots[i]);
    free(server->slots);
    veingine::net::net_tls_context_release(server->config.security.context);
    const void *poll_owner = server->poll_owner;
    *server = {};
    // Closing transport storage does not release a higher-level owner's borrow.
    server->poll_owner = poll_owner;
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

// Linux accept4 can report resource pressure or a pending error on the
// incoming connection. These are not failures of an established peer or
// the listening socket. Do not mask invalid descriptors/configuration.
static bool retryable_admission(veingine::net::NetResult r, veingine::net::NetSocket listener) {
    if (r.status != veingine::net::net_system_error && r.status != veingine::net::net_closed)
        return false;
    switch (r.error) {
        case EMFILE: case ENFILE: case ENOBUFS: case ENOMEM:
        case ECONNABORTED: case ECONNRESET: case EPROTO: case ENETDOWN:
        case ENOPROTOOPT: case EHOSTDOWN: case ENONET: case EHOSTUNREACH:
        case ENETUNREACH:
            return true;
        case EOPNOTSUPP: {
            // Linux can report this as a pending connection error, but it
            // also indicates an invalid non-listening socket. Check on error.
            int listening{}; socklen_t size = sizeof(listening);
            return getsockopt(listener.fd, SOL_SOCKET, SO_ACCEPTCONN, &listening, &size) == 0 && listening;
        }
        default: return false;
    }
}

static void defer_admission(NetServer *server, uint64_t now, veingine::net::NetResult reason) {
    server->admission_delayed = true;
    server->admission_retry_started_ms = now;
    server->pending_accept_error = reason;
}

veingine::net::NetResult net_server_poll(NetServer *server, uint64_t now, NetSessionEvent *event,
                                         const void *poll_owner) {
    if (!event)
        return result(veingine::net::net_invalid);
    *event = {};
    if (!server || !server->slots || server->poll_owner != poll_owner)
        return result(veingine::net::net_invalid);
    veingine::net::NetResult accept_error = result(veingine::net::net_ok);
    if (!server->stopping && server->listener.fd < 0)
        accept_error = result(veingine::net::net_invalid);
    else if (!server->stopping && (!server->config.pending_admission_limit||
             server->pending_admissions<server->config.pending_admission_limit) && (!server->admission_delayed ||
             expired(now, server->admission_retry_started_ms, server->config.accept_retry_ms))) {
        server->admission_delayed = false;
        // Accept at most one peer per poll; when full, let the bounded OS backlog reject or wait.
        for (uint32_t i = 0; i < server->capacity; ++i) {
            NetSession *session = &server->slots[i];
            if (session->state != net_session_empty)
                continue;
            veingine::net::NetSocket socket{};
            veingine::net::NetResult r = veingine::net::net_tcp_accept(server->listener, &socket, nullptr);
            if (r.status == veingine::net::net_would_block)
                break;
            if (r.status != veingine::net::net_ok) {
                if (retryable_admission(r, server->listener)) defer_admission(server, now, r);
                else accept_error = r;
                break;
            }
            r = veingine::net::net_peer_attach(&session->peer, &socket, server->config.buffers,server->config.security);
            if (r.status != veingine::net::net_ok) {
                veingine::net::net_close(&socket);
                if (retryable_admission(r, server->listener)) defer_admission(server, now, r);
                else accept_error = r;
                break;
            }
            const uint64_t generation = allocate_generation();
            if (!generation) {
                veingine::net::net_peer_close(&session->peer);
                accept_error = result(veingine::net::net_system_error, 0, EOVERFLOW);
                break;
            }
            session->generation = generation;
            session->state = session->peer.tls?net_session_tls_server:net_session_wait_hello;
            session->started_ms = now;
            if(server->config.pending_admission_limit)++server->pending_admissions;
            break;
        }
    }
    for (uint32_t count = 0; count < server->capacity; ++count) {
        const uint32_t i = server->cursor;
        server->cursor = i == server->capacity - 1 ? 0 : i + 1;
        NetSession *session = &server->slots[i];
        const NetPeerId id{i, session->generation};
        const bool reserved=server->config.pending_admission_limit&&session->state!=net_session_empty&&!session->admitted;
        veingine::net::NetResult r = session_step(session, server->config, now, event);
        if(reserved&&session->state==net_session_empty){if(!server->pending_admissions)return result(veingine::net::net_invalid);--server->pending_admissions;}
        if (r.status != veingine::net::net_ok)
            return r;
        if (event->kind != net_session_none) {
            event->peer = id;
            return result(veingine::net::net_ok);
        }
    }
    // A real session event takes priority. Report retryable admission
    // faults once without aborting callers' authority loops or busy-spinning.
    if (accept_error.status != veingine::net::net_ok)
        return accept_error;
    if (server->pending_accept_error.status != veingine::net::net_ok) {
        event->kind = net_session_accept_deferred;
        event->result = server->pending_accept_error;
        server->pending_accept_error = {};
    }
    return result(veingine::net::net_ok);
}

veingine::net::NetResult net_server_admit(NetServer *server, NetPeerId peer) {
    auto *session=server_find(server,peer);
    if(!session||!server->config.pending_admission_limit||!server->pending_admissions||
       session->state!=net_session_active||session->admitted)return result(veingine::net::net_invalid);
    session->admitted=true;--server->pending_admissions;
    return result(veingine::net::net_ok);
}

veingine::net::NetResult net_server_send(NetServer *server, NetPeerId id, uint16_t channel, uint16_t type, const void *data,
                          size_t size) {
    return session_send(server_find(server, id), channel, type, data, size);
}

veingine::net::NetResult net_server_broadcast(NetServer *server, uint16_t channel, uint16_t type, const void *data,
                               size_t size) {
    if (!server || !server->slots || channel == control_channel || (!data && size) ||
        size > server->config.buffers.max_payload ||
        size + veingine::net::net_frame_header_size > server->config.buffers.tx_capacity)
        return result(veingine::net::net_invalid);
    for (uint32_t i = 0; i < server->capacity; ++i) {
        const NetSession *session = &server->slots[i];
        if (session->state != net_session_active)
            continue;
        if (size + veingine::net::net_frame_header_size > session->peer.tx_capacity - session->peer.tx_count)
            return result(veingine::net::net_backpressure);
    }
    for (uint32_t i = 0; i < server->capacity; ++i) {
        NetSession *session = &server->slots[i];
        if (session->state == net_session_active) {
            const veingine::net::NetResult r = session_send(session, channel, type, data, size);
            if (r.status != veingine::net::net_ok)
                return r;
        }
    }
    return result(veingine::net::net_ok, size);
}

veingine::net::NetResult net_server_disconnect(NetServer *server, NetPeerId id, uint64_t now) {
    return session_disconnect(server_find(server, id), now);
}

veingine::net::NetResult net_server_shutdown(NetServer *server, uint64_t now) {
    if (!server || !server->slots)
        return result(veingine::net::net_invalid);
    server->stopping = true;
    server->pending_accept_error = {};
    server->admission_delayed = false;
    veingine::net::net_close(&server->listener);
    for (uint32_t i = 0; i < server->capacity; ++i) {
        NetSession *session = &server->slots[i];
        if (session->state == net_session_active) {
            const veingine::net::NetResult r = session_disconnect(session, now);
            if (r.status != veingine::net::net_ok)
                return r;
        } else if (session->state != net_session_empty && session->state != net_session_closing &&
                   session->state != net_session_rejecting) {
            if(server->config.pending_admission_limit&&!session->admitted&&server->pending_admissions)--server->pending_admissions;
            session_clear(session);
        }
    }
    return result(veingine::net::net_ok);
}

veingine::net::NetResult net_client_open(NetClient *client, const veingine::net::NetAddress *remote, NetSessionConfig config,
                          uint64_t now) {
    if (!client || client->session.state != net_session_empty || client->poll_owner || !valid_session_config(config) ||
        !veingine::net::net_security_valid(config.security,veingine::net::NetTlsRole::client))
        return result(veingine::net::net_invalid);
    veingine::net::NetSocket socket{};
    veingine::net::NetResult r = veingine::net::net_tcp_connect(&socket, remote);
    if (r.status != veingine::net::net_ok && r.status != veingine::net::net_would_block)
        return r;
    const bool pending = r.status == veingine::net::net_would_block;
    r = veingine::net::net_peer_attach(&client->session.peer, &socket, config.buffers,config.security);
    if (r.status != veingine::net::net_ok) {
        veingine::net::net_close(&socket);
        return r;
    }
    const uint64_t generation = allocate_generation();
    if (!generation) {
        veingine::net::net_peer_close(&client->session.peer);
        return result(veingine::net::net_system_error, 0, EOVERFLOW);
    }
    client->session.generation = generation;
    client->config = config;
    // The active peer retains the context. Clear this view when it ends.
    client->session.started_ms = now;
    client->session.state = net_session_connecting;
    if(!pending&&client->session.peer.tls)client->session.state=net_session_tls_client;
    else if (!pending) {
        r = session_queue_version(&client->session, control_hello, config.version);
        if (r.status != veingine::net::net_ok) {
            session_clear(&client->session);
            return r;
        }
        client->session.state = net_session_wait_welcome;
    }
    return result(veingine::net::net_ok);
}

void net_client_close(NetClient *client) {
    if(client){session_clear(&client->session);client->config.security={};}
}

veingine::net::NetResult net_client_poll(NetClient *client, uint64_t now, NetSessionEvent *event,
                                         const void *poll_owner) {
    if (!event)
        return result(veingine::net::net_invalid);
    *event = {};
    if (!client || client->poll_owner != poll_owner)
        return result(veingine::net::net_invalid);
    const NetPeerId id{0, client->session.generation};
    const auto r = session_step(&client->session, client->config, now, event);
    if(client->session.state==net_session_empty)client->config.security={};
    if (r.status == veingine::net::net_ok && event->kind != net_session_none)
        event->peer = id;
    return r;
}

veingine::net::NetResult net_client_send(NetClient *client, uint16_t channel, uint16_t type, const void *data, size_t size) {
    return session_send(client ? &client->session : nullptr, channel, type, data, size);
}

veingine::net::NetResult net_client_disconnect(NetClient *client, uint64_t now) {
    return session_disconnect(client ? &client->session : nullptr, now);
}

} // namespace veingine::session
