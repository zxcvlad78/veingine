#include "rpc_internal.hpp"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::rpc {

static constexpr size_t wire_header = 12;
enum : uint16_t { request_type = 1, response_type, cancel_type };
enum SlotState : uint8_t { slot_pending, slot_typed_pending, slot_auto_reply, slot_disconnected };

struct RpcSlot {
    veingine::session::NetPeerId peer;
    RpcCallId call;
    uint64_t start;
    uint64_t timeout;
    RpcMethodId method;
    RpcStatus status;
    SlotState state;
};

struct RpcRemote {
    uint64_t generation;
    uint64_t last_request;
};

static veingine::net::NetResult result(veingine::net::NetStatus status, size_t bytes = 0, int error = 0) {
    return {status, bytes, error};
}

static bool same_peer(veingine::session::NetPeerId a, veingine::session::NetPeerId b) {
    return a.slot == b.slot && a.generation == b.generation;
}

static bool valid_rpc(const Rpc* rpc) {
    return rpc && rpc->outgoing && rpc->incoming && rpc->remotes && rpc->scratch &&
           ((rpc->server && rpc->server->poll_owner == rpc) ||
            (rpc->client && rpc->client->poll_owner == rpc));
}

static RpcRemote* remote_find(Rpc* rpc, veingine::session::NetPeerId id) {
    if (!valid_rpc(rpc) || id.slot >= rpc->remote_count || !id.generation ||
        rpc->remotes[id.slot].generation != id.generation)
        return nullptr;
    return &rpc->remotes[id.slot];
}

static bool valid_status(uint32_t status) {
    return status <= rpc_timed_out;
}

static bool known_method(const Rpc* rpc, RpcMethodId method) {
    size_t first = 0, last = rpc->config.method_count;
    while (first < last) {
        const size_t middle = first + (last - first) / 2;
        const uint32_t candidate = rpc->config.methods[middle].value;
        if (candidate == method.value) return true;
        if (candidate < method.value) first = middle + 1;
        else last = middle;
    }
    return false;
}

static void write_be(uint8_t* bytes, uint64_t value, size_t width) {
    for (size_t i = 0; i < width; ++i) {
        bytes[width - 1 - i] = static_cast<uint8_t>(value);
        value >>= 8;
    }
}

static uint64_t read_be(const uint8_t* bytes, size_t width) {
    uint64_t value = 0;
    for (size_t i = 0; i < width; ++i) value = (value << 8) | bytes[i];
    return value;
}

static veingine::net::NetResult send_frame(Rpc* rpc, veingine::session::NetPeerId peer, uint16_t type, RpcCallId call,
                            uint32_t field, const void* data, size_t size) {
    if (!remote_find(rpc, peer) || !call.value || (!data && size) || size > rpc->config.max_payload)
        return result(veingine::net::net_invalid);
    write_be(rpc->scratch, call.value, 8);
    write_be(rpc->scratch + 8, field, 4);
    if (size) memcpy(rpc->scratch + wire_header, data, size);
    if (rpc->server)
        return veingine::session::net_server_send(rpc->server, peer, rpc->config.channel, type, rpc->scratch, wire_header + size);
    return veingine::session::net_client_send(rpc->client, rpc->config.channel, type, rpc->scratch, wire_header + size);
}

// Live records are packed in [0,count); insertion and swap-removal do not
// search capacity, allocate memory or retain pointers into a removed record.
static RpcSlot* slot_find(RpcSlot* slots, uint32_t count, veingine::session::NetPeerId peer, RpcCallId call) {
    for (uint32_t i = 0; i < count; ++i)
        if (slots[i].call.value == call.value && same_peer(slots[i].peer, peer))
            return &slots[i];
    return nullptr;
}

static void slot_remove(RpcSlot* slots, uint32_t& count, RpcSlot* slot) {
    const uint32_t last = --count;
    if (slot != &slots[last])
        *slot = slots[last];
}

static veingine::net::NetResult open_common(Rpc* rpc, RpcConfig config, veingine::net::NetPeerConfig buffers, uint32_t remotes) {
    if (!rpc || rpc->outgoing || rpc->incoming || rpc->scratch || rpc->remotes || rpc->server || rpc->client ||
        !config.channel || !config.max_calls || !config.incoming_timeout_ms ||
        (!config.methods && config.method_count) || !remotes ||
        sizeof(RpcSlot) > SIZE_MAX / config.max_calls || sizeof(RpcRemote) > SIZE_MAX / remotes ||
        config.max_payload > SIZE_MAX - wire_header || config.max_payload + wire_header > buffers.max_payload ||
        config.max_payload + wire_header > SIZE_MAX - veingine::net::net_frame_header_size ||
        config.max_payload + wire_header + veingine::net::net_frame_header_size > buffers.tx_capacity)
        return result(veingine::net::net_invalid);
    for (size_t i = 0; i < config.method_count; ++i) {
        if (!config.methods[i].value || (i && config.methods[i - 1].value >= config.methods[i].value))
            return result(veingine::net::net_invalid);
    }
    rpc->outgoing = static_cast<RpcSlot*>(malloc(size_t(config.max_calls) * sizeof(RpcSlot)));
    rpc->incoming = static_cast<RpcSlot*>(malloc(size_t(config.max_calls) * sizeof(RpcSlot)));
    rpc->remotes = static_cast<RpcRemote*>(calloc(remotes, sizeof(RpcRemote)));
    rpc->scratch = static_cast<uint8_t*>(malloc(config.max_payload + wire_header));
    if (!rpc->outgoing || !rpc->incoming || !rpc->remotes || !rpc->scratch) {
        rpc_close(rpc);
        return result(veingine::net::net_system_error, 0, ENOMEM);
    }
    rpc->config = config;
    rpc->remote_count = remotes;
    rpc->outgoing_count = rpc->incoming_count = 0;
    rpc->next_call = 1;
    return result(veingine::net::net_ok);
}

veingine::net::NetResult rpc_open(Rpc* rpc, veingine::session::NetServer* server, RpcConfig config) {
    if (!server || !server->slots || server->stopping || server->poll_owner ||
        veingine::session::net_server_peer_count(server))
        return result(veingine::net::net_invalid);
    veingine::net::NetResult r = open_common(rpc, config, server->config.buffers, server->capacity);
    if (r.status == veingine::net::net_ok) {
        rpc->server = server;
        server->poll_owner = rpc;
    }
    return r;
}

veingine::net::NetResult rpc_open(Rpc* rpc, veingine::session::NetClient* client, RpcConfig config) {
    if (!client || client->poll_owner || (client->session.state != veingine::session::net_session_connecting &&
                    client->session.state != veingine::session::net_session_wait_welcome &&
                    client->session.state != veingine::session::net_session_tls_client))
        return result(veingine::net::net_invalid);
    veingine::net::NetResult r = open_common(rpc, config, client->config.buffers, 1);
    if (r.status == veingine::net::net_ok) {
        rpc->client = client;
        rpc->client_transport_generation = client->session.generation;
        client->poll_owner = rpc;
    }
    return r;
}

void rpc_clear_scratch(Rpc* rpc) {
    if(rpc&&!rpc->authorizing&&rpc->scratch)veingine::net::net_secure_clear(rpc->scratch,rpc->config.max_payload+wire_header);
}

void rpc_close(Rpc* rpc) {
    if (!rpc || rpc->authorizing) return;
    if (rpc->server && rpc->server->poll_owner == rpc) rpc->server->poll_owner = nullptr;
    if (rpc->client && rpc->client->poll_owner == rpc) rpc->client->poll_owner = nullptr;
    free(rpc->outgoing);
    free(rpc->incoming);
    free(rpc->remotes);
    free(rpc->scratch);
    *rpc = {};
}

size_t rpc_pending(const Rpc* rpc, bool incoming) {
    return valid_rpc(rpc) ? (incoming ? rpc->incoming_count : rpc->outgoing_count) : 0;
}

veingine::net::NetResult rpc_call(Rpc* rpc, veingine::session::NetPeerId peer, RpcMethodId method, const void* data, size_t size,
                   uint64_t now, uint64_t timeout, RpcCallId* call) {
    if (!remote_find(rpc, peer) || rpc->authorizing || !call || !method.value || !timeout || !rpc->next_call ||
        (!data && size) || size > rpc->config.max_payload)
        return result(veingine::net::net_invalid);
    if (rpc->outgoing_count == rpc->config.max_calls) return result(veingine::net::net_backpressure);
    const RpcCallId id{rpc->next_call};
    veingine::net::NetResult r = send_frame(rpc, peer, request_type, id, method.value, data, size);
    if (r.status != veingine::net::net_ok) return r;
    ++rpc->next_call; // never reuse IDs; after integer wrap, new calls are rejected.
    rpc->outgoing[rpc->outgoing_count++] = {peer, id, now, timeout, method, rpc_success, slot_pending};
    *call = id;
    return result(veingine::net::net_ok, size);
}

static RpcSlot* incoming_slot(Rpc* rpc, session::NetPeerId peer, RpcCallId call) {
    return remote_find(rpc, peer) && !rpc->authorizing ?
        slot_find(rpc->incoming, rpc->incoming_count, peer, call) : nullptr;
}

static net::NetResult reply_slot(Rpc* rpc, RpcSlot* slot, RpcStatus status, const void* data, size_t size) {
    if (!slot || !valid_status(status) || (!data && size) || size > rpc->config.max_payload)
        return result(net::net_invalid);
    const auto r = send_frame(rpc, slot->peer, response_type, slot->call, status, data, size);
    if (r.status != net::net_ok) return r;
    slot_remove(rpc->incoming, rpc->incoming_count, slot);
    return result(net::net_ok, size);
}

static net::NetResult reject_slot(Rpc* rpc, RpcSlot* slot, RpcStatus status) {
    const auto r = reply_slot(rpc, slot, status, nullptr, 0);
    if (r.status != net::net_ok) {
        slot->status = status;
        slot->state = slot_auto_reply;
    }
    return r;
}

net::NetResult rpc_reply(Rpc* rpc, session::NetPeerId peer, RpcCallId call, RpcStatus status,
                        const void* data, size_t size) {
    auto* slot = incoming_slot(rpc, peer, call);
    if (!slot || (slot->state != slot_pending && slot->state != slot_typed_pending)) return result(net::net_invalid);
    return reply_slot(rpc, slot, status, data, size);
}

namespace detail {
bool rpc_admit_typed(Rpc* rpc, session::NetPeerId peer, RpcCallId call, RpcMethodId method) {
    auto* slot = incoming_slot(rpc, peer, call);
    if (!slot || slot->state != slot_pending || slot->method.value != method.value) return false;
    slot->state = slot_typed_pending;
    return true;
}
net::NetResult rpc_reject_typed(Rpc* rpc, session::NetPeerId peer, RpcCallId call, RpcMethodId method) {
    auto* slot = incoming_slot(rpc, peer, call);
    if (!slot || slot->state != slot_pending || slot->method.value != method.value) return result(net::net_invalid);
    return reject_slot(rpc, slot, rpc_application_error);
}
net::NetResult rpc_reply_typed(Rpc* rpc, session::NetPeerId peer, RpcCallId call, RpcMethodId method,
                               RpcStatus status, const void* data, size_t size) {
    auto* slot = incoming_slot(rpc, peer, call);
    if (!slot || slot->state != slot_typed_pending || slot->method.value != method.value) return result(net::net_invalid);
    return reply_slot(rpc, slot, status, data, size);
}
} // namespace detail

veingine::net::NetResult rpc_cancel(Rpc* rpc, veingine::session::NetPeerId peer, RpcCallId call) {
    if (!remote_find(rpc, peer) || rpc->authorizing) return result(veingine::net::net_invalid);
    RpcSlot* slot = slot_find(rpc->outgoing, rpc->outgoing_count, peer, call);
    if (!slot || slot->state != slot_pending) return result(veingine::net::net_invalid);
    veingine::net::NetResult r = send_frame(rpc, peer, cancel_type, call, 0, nullptr, 0);
    if (r.status != veingine::net::net_ok) return r;
    slot_remove(rpc->outgoing, rpc->outgoing_count, slot);
    return result(veingine::net::net_ok);
}

static void from_slot(RpcEvent* event, RpcEventKind kind, const RpcSlot* slot, bool incoming) {
    event->kind = kind;
    event->peer = slot->peer;
    event->call = slot->call;
    event->method = slot->method;
    event->status = slot->status;
    event->incoming = incoming;
}

static bool process_slots(Rpc* rpc, uint64_t now, RpcEvent* event) {
    for (unsigned direction = 0; direction < 2; ++direction) {
        RpcSlot* slots = direction ? rpc->incoming : rpc->outgoing;
        uint32_t& count = direction ? rpc->incoming_count : rpc->outgoing_count;
        for (uint32_t i = 0; i < count;) {
            RpcSlot* slot = &slots[i];
            if (slot->state == slot_disconnected) {
                from_slot(event, rpc_disconnected, slot, direction != 0);
                slot_remove(slots, count, slot);
                return true;
            }
            if (now >= slot->start && now - slot->start >= slot->timeout) {
                from_slot(event, rpc_timeout, slot, direction != 0);
                event->status = rpc_timed_out;
                event->transport = direction ?
                    send_frame(rpc, slot->peer, response_type, slot->call, rpc_timed_out, nullptr, 0) :
                    send_frame(rpc, slot->peer, cancel_type, slot->call, 0, nullptr, 0);
                slot_remove(slots, count, slot);
                return true;
            }
            if (slot->state == slot_auto_reply) {
                const veingine::net::NetResult r = send_frame(rpc, slot->peer, response_type, slot->call, slot->status, nullptr, 0);
                if (r.status == veingine::net::net_ok) {
                    slot_remove(slots, count, slot);
                    continue; // process the record swapped into this index
                }
                else if (r.status != veingine::net::net_backpressure) {
                    from_slot(event, rpc_disconnected, slot, true);
                    event->transport = r;
                    slot_remove(slots, count, slot);
                    return true;
                }
            }
            ++i;
        }
    }
    return false;
}

static void mark_disconnect(Rpc* rpc, veingine::session::NetPeerId peer) {
    RpcRemote* remote = remote_find(rpc, peer);
    if (!remote) return;
    *remote = {};
    for (uint32_t i = 0; i < rpc->outgoing_count; ++i)
        if (same_peer(rpc->outgoing[i].peer, peer))
            rpc->outgoing[i].state = slot_disconnected;
    for (uint32_t i = 0; i < rpc->incoming_count; ++i)
        if (same_peer(rpc->incoming[i].peer, peer))
            rpc->incoming[i].state = slot_disconnected;
}

static void invalid_wire(RpcEvent* event) {
    event->kind = rpc_invalid_wire;
    event->transport = result(veingine::net::net_protocol_error);
}

static void process_frame(Rpc* rpc, veingine::session::NetPeerId peer, veingine::net::NetMessage msg, uint64_t now, RpcEvent* event) {
    event->peer = peer;
    RpcRemote* remote = remote_find(rpc, peer);
    if (!remote || msg.size < wire_header || msg.size - wire_header > rpc->config.max_payload) {
        invalid_wire(event);
        return;
    }
    const RpcCallId id{read_be(msg.data, 8)};
    const uint32_t field = static_cast<uint32_t>(read_be(msg.data + 8, 4));
    event->call = id;
    if (!id.value) { invalid_wire(event); return; }
    const uint8_t* payload = msg.data + wire_header;
    const size_t size = msg.size - wire_header;
    if (msg.type == request_type) {
        if (!field || id.value <= remote->last_request) { invalid_wire(event); return; }
        remote->last_request = id.value;
        const RpcMethodId method{field};
        event->incoming = true;
        event->method = method;
        if (rpc->incoming_count == rpc->config.max_calls) {
            event->kind = rpc_overloaded;
            event->status = rpc_busy;
            event->transport = send_frame(rpc, peer, response_type, id, rpc_busy, nullptr, 0);
            return;
        }
        RpcSlot* slot = &rpc->incoming[rpc->incoming_count++];
        *slot = {peer, id, now, rpc->config.incoming_timeout_ms, method, rpc_success, slot_pending};
        if (!known_method(rpc, method)) {
            event->kind = rpc_unknown_method;
            event->status = rpc_method_not_found;
            event->transport = reject_slot(rpc, slot, rpc_method_not_found);
        } else {
            event->kind = rpc_request;
            event->data = payload;
            event->size = size;
        }
        return;
    }
    if (msg.type == response_type) {
        if (!valid_status(field)) { invalid_wire(event); return; }
        RpcSlot* slot = slot_find(rpc->outgoing, rpc->outgoing_count, peer, id);
        if (!slot || slot->state != slot_pending) {
            event->kind = rpc_orphan_response;
            return;
        }
        from_slot(event, rpc_response, slot, false);
        event->status = static_cast<RpcStatus>(field);
        event->data = payload;
        event->size = size;
        slot_remove(rpc->outgoing, rpc->outgoing_count, slot);
        return;
    }
    if (msg.type == cancel_type) {
        if (field || size) { invalid_wire(event); return; }
        RpcSlot* slot = slot_find(rpc->incoming, rpc->incoming_count, peer, id);
        if (!slot || slot->state == slot_disconnected) return; // delayed cancellation after reply
        from_slot(event, rpc_cancelled, slot, true);
        slot_remove(rpc->incoming, rpc->incoming_count, slot);
        return;
    }
    invalid_wire(event);
}

veingine::net::NetResult rpc_poll(Rpc* rpc, uint64_t now, RpcEvent* event) {
    if (!event || (rpc && rpc->authorizing)) return result(veingine::net::net_invalid);
    *event = {};
    if (!valid_rpc(rpc) || rpc->authorizing) return result(veingine::net::net_invalid);
    // The session is borrowed. Detect invalid server capacity before indexing remote storage,
    // and account for an abrupt local-client close (which has no underlying close event).
    if (rpc->server && rpc->server->slots && rpc->server->capacity != rpc->remote_count)
        return result(veingine::net::net_invalid);
    if (rpc->server && !rpc->server->slots) {
        // A directly closed server no longer produces transport events.
        // Drain every remote and pending call before returning idle.
        for (uint32_t slot = 0; slot < rpc->remote_count; ++slot) {
            if (!rpc->remotes[slot].generation) continue;
            const veingine::session::NetPeerId peer{slot, rpc->remotes[slot].generation};
            mark_disconnect(rpc, peer);
            event->kind = rpc_session_event;
            event->peer = peer;
            event->session.kind = veingine::session::net_session_disconnected;
            event->session.peer = peer;
            event->session.result = result(veingine::net::net_closed);
            return result(veingine::net::net_ok);
        }
        process_slots(rpc, now, event);
        return result(veingine::net::net_ok);
    }
    if (rpc->client && rpc->client->session.state == veingine::session::net_session_empty &&
        rpc->client_transport_generation) {
        // A client owns an identified transport even before its welcome arrives.
        // Do not activate the RPC remote until connected; still report a local close once.
        const veingine::session::NetPeerId peer{0, rpc->client_transport_generation};
        rpc->client_transport_generation = 0;
        mark_disconnect(rpc, peer);
        event->kind = rpc_session_event;
        event->peer = peer;
        event->session.kind = veingine::session::net_session_disconnected;
        event->session.peer = peer;
        event->session.result = result(veingine::net::net_closed);
        return result(veingine::net::net_ok);
    }
    if (process_slots(rpc, now, event)) return result(veingine::net::net_ok);
    veingine::session::NetSessionEvent session{};
    const veingine::net::NetResult r = rpc->server ? veingine::session::net_server_poll(rpc->server, now, &session, rpc) :
                                      veingine::session::net_client_poll(rpc->client, now, &session, rpc);
    if (r.status != veingine::net::net_ok) return r;
    if (session.kind == veingine::session::net_session_none) return result(veingine::net::net_ok);
    if (session.kind == veingine::session::net_session_connected) {
        if (session.peer.slot >= rpc->remote_count || !session.peer.generation)
            return result(veingine::net::net_invalid);
        rpc->remotes[session.peer.slot] = {session.peer.generation, 0};
    } else if (session.kind == veingine::session::net_session_disconnected || session.kind == veingine::session::net_session_timeout ||
               session.kind == veingine::session::net_session_fault || session.kind == veingine::session::net_session_version_mismatch) {
        mark_disconnect(rpc, session.peer);
        if (rpc->client)
            rpc->client_transport_generation = 0;
    } else if (session.kind == veingine::session::net_session_message && session.message.channel == rpc->config.channel) {
        process_frame(rpc, session.peer, session.message, now, event);
        return result(veingine::net::net_ok);
    }
    event->kind = rpc_session_event;
    event->peer = session.peer;
    event->session = session;
    return result(veingine::net::net_ok);
}

} // namespace veingine::rpc
