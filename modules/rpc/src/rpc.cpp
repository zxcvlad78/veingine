#include "veingine/rpc.hpp"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

namespace veingine {

static constexpr size_t wire_header = 12;
enum : uint16_t { request_type = 1, response_type, cancel_type };
enum SlotState : uint8_t { slot_free, slot_pending, slot_auto_reply, slot_disconnected };

struct RpcSlot {
    SlotState state;
    NetPeerId peer;
    RpcCallId call;
    RpcMethodId method;
    uint64_t start;
    uint64_t timeout;
    RpcStatus status;
};

struct RpcRemote {
    uint64_t generation;
    uint64_t last_request;
};

static NetResult result(NetStatus status, size_t bytes = 0, int error = 0) {
    return {status, bytes, error};
}

static bool same_peer(NetPeerId a, NetPeerId b) {
    return a.slot == b.slot && a.generation == b.generation;
}

static bool valid_rpc(const Rpc* rpc) {
    return rpc && rpc->outgoing && rpc->incoming && rpc->remotes && rpc->scratch &&
           (rpc->server || rpc->client);
}

static RpcRemote* remote_find(Rpc* rpc, NetPeerId id) {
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

static NetResult send_frame(Rpc* rpc, NetPeerId peer, uint16_t type, RpcCallId call,
                            uint32_t field, const void* data, size_t size) {
    if (!remote_find(rpc, peer) || !call.value || (!data && size) || size > rpc->config.max_payload)
        return result(net_invalid);
    write_be(rpc->scratch, call.value, 8);
    write_be(rpc->scratch + 8, field, 4);
    if (size) memcpy(rpc->scratch + wire_header, data, size);
    if (rpc->server)
        return net_server_send(rpc->server, peer, rpc->config.channel, type, rpc->scratch, wire_header + size);
    return net_client_send(rpc->client, rpc->config.channel, type, rpc->scratch, wire_header + size);
}

static RpcSlot* slot_find(RpcSlot* slots, uint32_t count, NetPeerId peer, RpcCallId call) {
    for (uint32_t i = 0; i < count; ++i)
        if (slots[i].state != slot_free && slots[i].call.value == call.value && same_peer(slots[i].peer, peer))
            return &slots[i];
    return nullptr;
}

static RpcSlot* slot_free_find(RpcSlot* slots, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i)
        if (slots[i].state == slot_free) return &slots[i];
    return nullptr;
}

static NetResult open_common(Rpc* rpc, RpcConfig config, NetPeerConfig buffers, uint32_t remotes) {
    if (!rpc || rpc->outgoing || rpc->incoming || rpc->scratch || rpc->remotes || rpc->server || rpc->client ||
        !config.channel || !config.max_calls || !config.incoming_timeout_ms ||
        (!config.methods && config.method_count) || !remotes ||
        sizeof(RpcSlot) > SIZE_MAX / config.max_calls || sizeof(RpcRemote) > SIZE_MAX / remotes ||
        config.max_payload > SIZE_MAX - wire_header || config.max_payload + wire_header > buffers.max_payload ||
        config.max_payload + wire_header > SIZE_MAX - net_frame_header_size ||
        config.max_payload + wire_header + net_frame_header_size > buffers.tx_capacity)
        return result(net_invalid);
    for (size_t i = 0; i < config.method_count; ++i) {
        if (!config.methods[i].value || (i && config.methods[i - 1].value >= config.methods[i].value))
            return result(net_invalid);
    }
    rpc->outgoing = static_cast<RpcSlot*>(calloc(config.max_calls, sizeof(RpcSlot)));
    rpc->incoming = static_cast<RpcSlot*>(calloc(config.max_calls, sizeof(RpcSlot)));
    rpc->remotes = static_cast<RpcRemote*>(calloc(remotes, sizeof(RpcRemote)));
    rpc->scratch = static_cast<uint8_t*>(malloc(config.max_payload + wire_header));
    if (!rpc->outgoing || !rpc->incoming || !rpc->remotes || !rpc->scratch) {
        rpc_close(rpc);
        return result(net_system_error, 0, ENOMEM);
    }
    rpc->config = config;
    rpc->remote_count = remotes;
    rpc->next_call = 1;
    return result(net_ok);
}

NetResult rpc_open(Rpc* rpc, NetServer* server, RpcConfig config) {
    if (!server || !server->slots || server->stopping || net_server_peer_count(server))
        return result(net_invalid);
    NetResult r = open_common(rpc, config, server->config.buffers, server->capacity);
    if (r.status == net_ok) rpc->server = server;
    return r;
}

NetResult rpc_open(Rpc* rpc, NetClient* client, RpcConfig config) {
    if (!client || (client->session.state != net_session_connecting &&
                    client->session.state != net_session_wait_welcome))
        return result(net_invalid);
    NetResult r = open_common(rpc, config, client->config.buffers, 1);
    if (r.status == net_ok) rpc->client = client;
    return r;
}

void rpc_close(Rpc* rpc) {
    if (!rpc) return;
    free(rpc->outgoing);
    free(rpc->incoming);
    free(rpc->remotes);
    free(rpc->scratch);
    *rpc = {};
}

size_t rpc_pending(const Rpc* rpc, bool incoming) {
    if (!valid_rpc(rpc)) return 0;
    size_t count = 0;
    const RpcSlot* slots = incoming ? rpc->incoming : rpc->outgoing;
    for (uint32_t i = 0; i < rpc->config.max_calls; ++i)
        if (slots[i].state != slot_free) ++count;
    return count;
}

NetResult rpc_call(Rpc* rpc, NetPeerId peer, RpcMethodId method, const void* data, size_t size,
                   uint64_t now, uint64_t timeout, RpcCallId* call) {
    if (!remote_find(rpc, peer) || !call || !method.value || !timeout || !rpc->next_call ||
        (!data && size) || size > rpc->config.max_payload)
        return result(net_invalid);
    RpcSlot* slot = slot_free_find(rpc->outgoing, rpc->config.max_calls);
    if (!slot) return result(net_backpressure);
    const RpcCallId id{rpc->next_call};
    NetResult r = send_frame(rpc, peer, request_type, id, method.value, data, size);
    if (r.status != net_ok) return r;
    ++rpc->next_call; // never reuse IDs; after integer wrap, new calls are rejected.
    *slot = {slot_pending, peer, id, method, now, timeout, rpc_success};
    *call = id;
    return result(net_ok, size);
}

NetResult rpc_reply(Rpc* rpc, NetPeerId peer, RpcCallId call, RpcStatus status,
                    const void* data, size_t size) {
    if (!remote_find(rpc, peer) || !valid_status(status) || (!data && size) || size > rpc->config.max_payload)
        return result(net_invalid);
    RpcSlot* slot = slot_find(rpc->incoming, rpc->config.max_calls, peer, call);
    if (!slot || slot->state != slot_pending) return result(net_invalid);
    NetResult r = send_frame(rpc, peer, response_type, call, status, data, size);
    if (r.status != net_ok) return r;
    *slot = {};
    return result(net_ok, size);
}

NetResult rpc_cancel(Rpc* rpc, NetPeerId peer, RpcCallId call) {
    if (!remote_find(rpc, peer)) return result(net_invalid);
    RpcSlot* slot = slot_find(rpc->outgoing, rpc->config.max_calls, peer, call);
    if (!slot || slot->state != slot_pending) return result(net_invalid);
    NetResult r = send_frame(rpc, peer, cancel_type, call, 0, nullptr, 0);
    if (r.status != net_ok) return r;
    *slot = {};
    return result(net_ok);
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
        for (uint32_t i = 0; i < rpc->config.max_calls; ++i) {
            RpcSlot* slot = &slots[i];
            if (slot->state == slot_free) continue;
            if (slot->state == slot_disconnected) {
                from_slot(event, rpc_disconnected, slot, direction != 0);
                *slot = {};
                return true;
            }
            if (now >= slot->start && now - slot->start >= slot->timeout) {
                from_slot(event, rpc_timeout, slot, direction != 0);
                event->status = rpc_timed_out;
                event->transport = direction ?
                    send_frame(rpc, slot->peer, response_type, slot->call, rpc_timed_out, nullptr, 0) :
                    send_frame(rpc, slot->peer, cancel_type, slot->call, 0, nullptr, 0);
                *slot = {};
                return true;
            }
            if (slot->state == slot_auto_reply) {
                const NetResult r = send_frame(rpc, slot->peer, response_type, slot->call, slot->status, nullptr, 0);
                if (r.status == net_ok) *slot = {};
                else if (r.status != net_backpressure) {
                    from_slot(event, rpc_disconnected, slot, true);
                    event->transport = r;
                    *slot = {};
                    return true;
                }
            }
        }
    }
    return false;
}

static void mark_disconnect(Rpc* rpc, NetPeerId peer) {
    RpcRemote* remote = remote_find(rpc, peer);
    if (!remote) return;
    *remote = {};
    for (uint32_t i = 0; i < rpc->config.max_calls; ++i) {
        if (rpc->outgoing[i].state != slot_free && same_peer(rpc->outgoing[i].peer, peer))
            rpc->outgoing[i].state = slot_disconnected;
        if (rpc->incoming[i].state != slot_free && same_peer(rpc->incoming[i].peer, peer))
            rpc->incoming[i].state = slot_disconnected;
    }
}

static void invalid_wire(RpcEvent* event) {
    event->kind = rpc_invalid_wire;
    event->transport = result(net_protocol_error);
}

static void process_frame(Rpc* rpc, NetPeerId peer, NetMessage msg, uint64_t now, RpcEvent* event) {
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
        RpcSlot* slot = slot_free_find(rpc->incoming, rpc->config.max_calls);
        if (!slot) {
            event->kind = rpc_overloaded;
            event->status = rpc_busy;
            event->transport = send_frame(rpc, peer, response_type, id, rpc_busy, nullptr, 0);
            return;
        }
        *slot = {slot_pending, peer, id, method, now, rpc->config.incoming_timeout_ms, rpc_success};
        if (!known_method(rpc, method)) {
            event->kind = rpc_unknown_method;
            event->status = rpc_method_not_found;
            event->transport = send_frame(rpc, peer, response_type, id, rpc_method_not_found, nullptr, 0);
            if (event->transport.status == net_ok) *slot = {};
            else {
                slot->state = slot_auto_reply;
                slot->status = rpc_method_not_found;
            }
        } else {
            event->kind = rpc_request;
            event->data = payload;
            event->size = size;
        }
        return;
    }
    if (msg.type == response_type) {
        if (!valid_status(field)) { invalid_wire(event); return; }
        RpcSlot* slot = slot_find(rpc->outgoing, rpc->config.max_calls, peer, id);
        if (!slot || slot->state != slot_pending) {
            event->kind = rpc_orphan_response;
            return;
        }
        from_slot(event, rpc_response, slot, false);
        event->status = static_cast<RpcStatus>(field);
        event->data = payload;
        event->size = size;
        *slot = {};
        return;
    }
    if (msg.type == cancel_type) {
        if (field || size) { invalid_wire(event); return; }
        RpcSlot* slot = slot_find(rpc->incoming, rpc->config.max_calls, peer, id);
        if (!slot || slot->state == slot_disconnected) return; // delayed cancellation after reply
        from_slot(event, rpc_cancelled, slot, true);
        *slot = {};
        return;
    }
    invalid_wire(event);
}

NetResult rpc_poll(Rpc* rpc, uint64_t now, RpcEvent* event) {
    if (!valid_rpc(rpc) || !event) return result(net_invalid);
    *event = {};
    if (process_slots(rpc, now, event)) return result(net_ok);
    NetSessionEvent session{};
    const NetResult r = rpc->server ? net_server_poll(rpc->server, now, &session) :
                                      net_client_poll(rpc->client, now, &session);
    if (r.status != net_ok) return r;
    if (session.kind == net_session_none) return result(net_ok);
    if (rpc->client) {
        if (session.kind == net_session_connected) {
            if (++rpc->client_generation == 0) ++rpc->client_generation;
        }
        session.peer = {0, rpc->client_generation};
    }
    if (session.kind == net_session_connected) {
        rpc->remotes[session.peer.slot] = {session.peer.generation, 0};
    } else if (session.kind == net_session_disconnected || session.kind == net_session_timeout ||
               session.kind == net_session_fault || session.kind == net_session_version_mismatch) {
        mark_disconnect(rpc, session.peer);
    } else if (session.kind == net_session_message && session.message.channel == rpc->config.channel) {
        process_frame(rpc, session.peer, session.message, now, event);
        return result(net_ok);
    }
    event->kind = rpc_session_event;
    event->peer = session.peer;
    event->session = session;
    return result(net_ok);
}

} // namespace veingine
