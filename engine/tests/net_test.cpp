#include "veingine/net.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

using namespace veingine;

#define CHECK(expression) do { if (!(expression)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); abort(); } } while (false)

static void wait_for(NetSocket socket, unsigned interests) {
    unsigned events{};
    CHECK(net_poll(socket, interests, 1000, &events).status == net_ok);
    CHECK(events & (interests | net_hangup | net_error));
}

static NetSocket listener_at(NetAddress* address) {
    NetSocket listener{};
    CHECK(net_address(address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_tcp_listen(&listener, address, 8).status == net_ok);
    CHECK(net_local_address(listener, address).status == net_ok);
    CHECK(net_port(address) != 0);
    return listener;
}

static void pair_at(NetSocket listener, const NetAddress* address, NetSocket* client, NetSocket* server) {
    const NetResult connection = net_tcp_connect(client, address);
    CHECK(connection.status == net_ok || connection.status == net_would_block);
    if (connection.status == net_would_block) {
        wait_for(*client, net_writable);
        CHECK(net_tcp_finish_connect(*client).status == net_ok);
    }
    wait_for(listener, net_readable);
    CHECK(net_tcp_accept(listener, server, nullptr).status == net_ok);
}

static NetMessage receive(NetPeer* peer) {
    NetMessage message{};
    for (unsigned attempt = 0; attempt < 50; ++attempt) {
        const NetResult r = net_peer_receive(peer, &message);
        if (r.status == net_ok) return message;
        CHECK(r.status == net_would_block);
        wait_for(peer->socket, net_readable);
    }
    CHECK(false);
    return {};
}

static void udp_test() {
    NetSocket a{}, b{};
    NetAddress address{}, aa{}, bb{}, source{};
    CHECK(net_address(&address, "not-an-address", 0).status == net_invalid);
    CHECK(net_address(&address, "::1", 123).status == net_ok);
    CHECK(net_port(&address) == 123);
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_udp_open(&a, &address).status == net_ok);
    CHECK(net_udp_open(&b, &address).status == net_ok);
    CHECK(net_local_address(a, &aa).status == net_ok);
    CHECK(net_local_address(b, &bb).status == net_ok);
    char data[8]{};
    CHECK(net_udp_receive(b, &source, data, sizeof(data)).status == net_would_block);
    CHECK(net_udp_send(a, &bb, "abcdef", 6).bytes == 6);
    wait_for(b, net_readable);
    NetResult r = net_udp_receive(b, &source, data, sizeof(data));
    CHECK(r.status == net_ok && r.bytes == 6 && memcmp(data, "abcdef", 6) == 0);
    CHECK(net_port(&source) == net_port(&aa));
    CHECK(net_udp_send(a, &bb, "abcdef", 6).status == net_ok);
    wait_for(b, net_readable);
    r = net_udp_receive(b, nullptr, data, 3);
    CHECK(r.status == net_truncated && r.bytes == 3 && memcmp(data, "abc", 3) == 0);
    CHECK(net_udp_send(b, &aa, nullptr, 0).status == net_ok);
    wait_for(a, net_readable);
    r = net_udp_receive(a, nullptr, nullptr, 0);
    CHECK(r.status == net_ok && r.bytes == 0);
    net_close(&a);
    net_close(&b);
    CHECK(a.fd < 0 && b.fd < 0);
}

static void peers_test() {
    NetAddress address{};
    NetSocket listener = listener_at(&address), c1{}, s1{}, c2{}, s2{};
    CHECK(net_tcp_accept(listener, &s1, nullptr).status == net_would_block);
    pair_at(listener, &address, &c1, &s1);
    pair_at(listener, &address, &c2, &s2);
    NetPeer clients[2]{}, servers[2]{};
    NetPeerConfig config{16, 24};
    CHECK(net_peer_attach(&clients[0], &c1, config).status == net_ok && c1.fd < 0);
    CHECK(net_peer_attach(&clients[1], &c2, config).status == net_ok);
    CHECK(net_peer_attach(&servers[0], &s1, config).status == net_ok);
    CHECK(net_peer_attach(&servers[1], &s2, config).status == net_ok);
    NetMessage message{};
    CHECK(net_peer_receive(&servers[0], &message).status == net_would_block);
    for (unsigned i = 0; i < 2; ++i) {
        const char payload = static_cast<char>('a' + i);
        CHECK(net_peer_queue(&clients[i], static_cast<uint16_t>(i), 41, &payload, 1).status == net_ok);
        CHECK(net_peer_queue(&clients[i], 11, 99, nullptr, 0).status == net_ok);
        CHECK(net_peer_queue(&clients[i], 5, 6, &payload, 1).status == net_backpressure);
        CHECK(net_peer_flush(&clients[i]).status == net_ok);
        message = receive(&servers[i]);
        CHECK(message.channel == i && message.type == 41 && message.size == 1 && message.data[0] == payload);
        message = receive(&servers[i]);
        CHECK(message.channel == 11 && message.type == 99 && message.size == 0);
        // Head now starts near end of ring; this frame wraps both header and payload.
        CHECK(net_peer_queue(&clients[i], 23, 24, "abcde", 5).status == net_ok);
        CHECK(net_peer_flush(&clients[i]).status == net_ok);
        message = receive(&servers[i]);
        CHECK(message.channel == 23 && message.type == 24 && message.size == 5 && memcmp(message.data, "abcde", 5) == 0);
        CHECK(net_peer_queue(&servers[i], 1, 2, "reply", 5).status == net_ok);
        CHECK(net_peer_flush(&servers[i]).status == net_ok);
        message = receive(&clients[i]);
        CHECK(message.size == 5 && memcmp(message.data, "reply", 5) == 0);
        net_peer_close(&clients[i]);
        wait_for(servers[i].socket, net_readable);
        CHECK(net_peer_receive(&servers[i], &message).status == net_closed);
        CHECK(net_peer_receive(&servers[i], &message).status == net_closed);
        net_peer_close(&servers[i]);
    }
    net_close(&listener);
}

static void fragmentation_test() {
    NetAddress address{};
    NetSocket listener = listener_at(&address);
    NetSocket raw{}, stream{};
    pair_at(listener, &address, &raw, &stream);
    NetPeer peer{};
    CHECK(net_peer_attach(&peer, &stream, {8, 24}).status == net_ok);
    // 3-byte payload, channel 0x0102, type 0x0304, followed by invalid length.
    const uint8_t bytes[] = {0,0,0,3,1,2,3,4,'a','b','c', 0,0,0,9,0,0,0,0};
    NetMessage message{};
    CHECK(net_tcp_send(raw, bytes, 2).bytes == 2);
    wait_for(peer.socket, net_readable);
    CHECK(net_peer_receive(&peer, &message).status == net_would_block && peer.rx_count == 2);
    CHECK(net_tcp_send(raw, bytes + 2, 7).bytes == 7);
    wait_for(peer.socket, net_readable);
    CHECK(net_peer_receive(&peer, &message).status == net_would_block && peer.rx_count == 9);
    CHECK(net_tcp_send(raw, bytes + 9, sizeof(bytes) - 9).bytes == sizeof(bytes) - 9);
    message = receive(&peer);
    CHECK(message.channel == 0x0102 && message.type == 0x0304 && message.size == 3 && memcmp(message.data, "abc", 3) == 0);
    wait_for(peer.socket, net_readable);
    CHECK(net_peer_receive(&peer, &message).status == net_protocol_error);
    CHECK(net_peer_queue(&peer, 1, 2, nullptr, 0).status == net_protocol_error);
    net_close(&raw);
    net_peer_close(&peer);
    pair_at(listener, &address, &raw, &stream);
    CHECK(net_peer_attach(&peer, &stream, {8, 24}).status == net_ok);
    CHECK(net_tcp_send(raw, bytes, 10).bytes == 10);
    net_close(&raw);
    wait_for(peer.socket, net_readable);
    CHECK(net_peer_receive(&peer, &message).status == net_protocol_error);
    net_peer_close(&peer);
    net_close(&listener);
}

static void partial_write_test() {
    NetAddress address{};
    NetSocket listener = listener_at(&address), c{}, s{};
    pair_at(listener, &address, &c, &s);
    const int send_buffer = 4096;
    CHECK(setsockopt(c.fd, SOL_SOCKET, SO_SNDBUF, &send_buffer, sizeof(send_buffer)) == 0);
    constexpr size_t payload_size = 512 * 1024;
    NetPeer sender{}, receiver{};
    CHECK(net_peer_attach(&sender, &c, {payload_size, payload_size + 8}).status == net_ok);
    CHECK(net_peer_attach(&receiver, &s, {payload_size, 8}).status == net_ok);
    uint8_t* payload = static_cast<uint8_t*>(malloc(payload_size));
    CHECK(payload);
    for (size_t i = 0; i < payload_size; ++i) payload[i] = static_cast<uint8_t>(i * 13);
    CHECK(net_peer_queue(&sender, 11, 12, payload, payload_size).status == net_ok);
    CHECK(net_peer_queue(&sender, 0, 0, nullptr, 0).status == net_backpressure);
    NetResult r = net_peer_flush(&sender);
    CHECK(r.status == net_would_block && r.bytes > 0 && sender.tx_count > 0);
    bool complete = false;
    for (int attempt = 0; attempt < 1000 && !complete; ++attempt) {
        NetMessage message{};
        r = net_peer_receive(&receiver, &message);
        if (r.status == net_ok) {
            CHECK(message.channel == 11 && message.type == 12 && message.size == payload_size);
            CHECK(memcmp(message.data, payload, payload_size) == 0);
            complete = true;
        } else {
            CHECK(r.status == net_would_block);
            r = net_peer_flush(&sender);
            CHECK(r.status == net_ok || r.status == net_would_block);
            if (!r.bytes) usleep(1000);
        }
    }
    CHECK(complete && sender.tx_count == 0);
    free(payload);
    net_peer_close(&sender);
    net_peer_close(&receiver);
    net_close(&listener);
}

int main() {
    udp_test();
    peers_test();
    fragmentation_test();
    partial_write_test();
    puts("network: UDP, TCP, two peers, ring wrap, fragmentation, malformed/truncated frames and backpressure passed");
}
