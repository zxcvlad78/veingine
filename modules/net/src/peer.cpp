#include "socket_internal.hpp"
#include "tls_internal.hpp"
#include "veingine/net/peer.hpp"
#include "veingine/net/wire.hpp"
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

namespace veingine::net {
using detail::result;

bool net_peer_config_valid(NetPeerConfig config){
    return config.max_payload<=UINT32_MAX&&config.max_payload<=detail::socket_io_limit-net_frame_header_size&&
        config.tx_capacity>=net_frame_header_size&&config.tx_capacity<=detail::socket_io_limit;
}

static NetResult peer_state(NetPeer *peer) {
    if (!peer || !net_socket_assigned(peer->socket) || !peer->rx || !peer->tx)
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
    if (!peer || !socket || !net_socket_assigned(*socket) || net_socket_assigned(peer->socket) || peer->rx || peer->tx || peer->tls ||
        (security.mode==NetSecurityMode::plaintext ? security.context!=nullptr :
         security.mode!=NetSecurityMode::tls || !security.context) ||
        !net_peer_config_valid(config))
        return result(net_invalid);
    const auto valid=detail::validate_peer_socket(*socket);
    if(valid.status!=net_ok)return valid;
    uint8_t *rx = static_cast<uint8_t *>(malloc(config.max_payload + net_frame_header_size));
    uint8_t *tx = static_cast<uint8_t *>(malloc(config.tx_capacity));
    if (!rx || !tx) {
        free(rx);
        free(tx);
        return result(net_system_error, 0, ENOMEM);
    }
    const auto cloexec=detail::peer_socket_close_on_exec(*socket);
    if(cloexec.status!=net_ok){
        free(rx);free(tx);return cloexec;
    }
    NetTlsStream *tls{};
    if(security.mode==NetSecurityMode::tls){
        const auto secured=tls_stream_create(&tls,security.context,*socket);
        if(secured.status!=net_ok){free(rx);free(tx);return secured;}
    }
    *peer = {};
    peer->tls=tls;
    peer->socket = *socket;
    *socket = {};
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
    wire_write_u32_be(header,static_cast<uint32_t>(size));
    wire_write_u16_be(header+sizeof(uint32_t),channel);
    wire_write_u16_be(header+sizeof(uint32_t)+sizeof(uint16_t),type);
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
            r = detail::tcp_send_pair(peer->socket,peer->tx+peer->tx_head,chunk,peer->tx,peer->tx_count-chunk);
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
            const auto length=wire_read_u32_be(peer->rx);
            if (length > peer->max_payload)
                return peer_fail(peer, result(net_protocol_error));
            peer->rx_target = net_frame_header_size + length;
            if (length)
                continue;
        }
        message->channel=wire_read_u16_be(peer->rx+sizeof(uint32_t));
        message->type=wire_read_u16_be(peer->rx+sizeof(uint32_t)+sizeof(uint16_t));
        message->size = peer->rx_target - net_frame_header_size;
        message->data = peer->rx + net_frame_header_size;
        if(peer->tls)peer->rx_published_size=peer->rx_target;
        peer->rx_count = 0;
        peer->rx_target = net_frame_header_size;
        return result(net_ok, message->size);
    }
}

} // namespace veingine::net
