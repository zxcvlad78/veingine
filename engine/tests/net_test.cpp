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

static bool same_id(NetPeerId a, NetPeerId b) {
    return a.slot == b.slot && a.generation == b.generation;
}

static void sessions_test() {
    NetServer server{};
    NetClient a{}, b{}, bad{}, replacement{};
    NetAddress address{};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    const NetSessionConfig config{{32, 48}, 7, 1000, 1000};
    CHECK(net_server_open(&server, &address, 4, 3, config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    CHECK(net_client_open(&a, &address, config, 0).status == net_ok);
    CHECK(net_client_open(&b, &address, config, 0).status == net_ok);
    NetSessionConfig wrong = config;
    ++wrong.version;
    CHECK(net_client_open(&bad, &address, wrong, 0).status == net_ok);
    NetSessionEvent event{};
    NetPeerId ids[2]{};
    bool a_up = false, b_up = false, bad_down = false, rejected = false;
    unsigned server_up = 0;
    uint64_t now = 0;
    for (; now < 900 && !(a_up && b_up && bad_down && server_up == 2 && rejected && net_server_peer_count(&server) == 2); ++now) {
        CHECK(net_server_poll(&server, now, &event).status == net_ok);
        if (event.kind == net_session_connected) {
            CHECK(server_up < 2);
            ids[server_up++] = event.peer;
        } else if (event.kind == net_session_version_mismatch) rejected = true;
        else CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&a, now, &event).status == net_ok);
        if (event.kind == net_session_connected) a_up = true;
        else CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&b, now, &event).status == net_ok);
        if (event.kind == net_session_connected) b_up = true;
        else CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&bad, now, &event).status == net_ok);
        if (event.kind == net_session_version_mismatch) bad_down = true;
        else CHECK(event.kind == net_session_none);
        usleep(1000);
    }
    CHECK(a_up && b_up && bad_down && rejected && server_up == 2);
    CHECK(net_server_peer_count(&server) == 2 && !same_id(ids[0], ids[1]));
    CHECK(net_client_send(&a, 0, 1, nullptr, 0).status == net_invalid);
    CHECK(net_client_send(&a, 1, 21, "a", 1).status == net_ok);
    CHECK(net_client_send(&b, 1, 21, "b", 1).status == net_ok);
    NetPeerId aid{}, bid{};
    const uint64_t route_deadline = now + 800;
    for (; now < route_deadline && (!aid.generation || !bid.generation); ++now) {
        CHECK(net_client_poll(&a, now, &event).status == net_ok && event.kind == net_session_none);
        CHECK(net_client_poll(&b, now, &event).status == net_ok && event.kind == net_session_none);
        CHECK(net_server_poll(&server, now, &event).status == net_ok);
        if (event.kind == net_session_message) {
            CHECK(event.message.channel == 1 && event.message.type == 21 && event.message.size == 1);
            if (*event.message.data == 'a') aid = event.peer;
            else if (*event.message.data == 'b') bid = event.peer;
            else CHECK(false);
        } else CHECK(event.kind == net_session_none);
        usleep(1000);
    }
    CHECK(aid.generation && bid.generation && !same_id(aid, bid));
    CHECK(net_server_send(&server, aid, 2, 22, "only-a", 6).status == net_ok);
    char big[32]{};
    CHECK(net_server_broadcast(&server, 3, 23, big, sizeof(big)).status == net_backpressure);
    CHECK(net_server_broadcast(&server, 3, 23, "both", 4).status == net_ok);
    unsigned seen_a = 0, seen_b = 0;
    const uint64_t delivery_deadline = now + 800;
    for (; now < delivery_deadline && (seen_a != 2 || seen_b != 1); ++now) {
        CHECK(net_server_poll(&server, now, &event).status == net_ok && event.kind == net_session_none);
        CHECK(net_client_poll(&a, now, &event).status == net_ok);
        if (event.kind == net_session_message) {
            if (seen_a == 0) CHECK(event.message.type == 22 && event.message.size == 6 && memcmp(event.message.data, "only-a", 6) == 0);
            else CHECK(seen_a == 1 && event.message.type == 23 && event.message.size == 4 && memcmp(event.message.data, "both", 4) == 0);
            ++seen_a;
        } else CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&b, now, &event).status == net_ok);
        if (event.kind == net_session_message) {
            CHECK(seen_b == 0 && event.message.type == 23 && event.message.size == 4 && memcmp(event.message.data, "both", 4) == 0);
            ++seen_b;
        } else CHECK(event.kind == net_session_none);
        usleep(1000);
    }
    CHECK(seen_a == 2 && seen_b == 1);
    CHECK(net_client_disconnect(&a, now).status == net_ok);
    bool a_down = false, server_a_down = false;
    const uint64_t close_deadline = now + 800;
    for (; now < close_deadline && !(a_down && server_a_down); ++now) {
        CHECK(net_client_poll(&a, now, &event).status == net_ok);
        if (event.kind == net_session_disconnected) a_down = true;
        else CHECK(event.kind == net_session_none);
        CHECK(net_server_poll(&server, now, &event).status == net_ok);
        if (event.kind == net_session_disconnected) {
            CHECK(same_id(event.peer, aid));
            server_a_down = true;
        } else CHECK(event.kind == net_session_none);
        usleep(1000);
    }
    CHECK(a_down && server_a_down);
    CHECK(net_server_send(&server, aid, 1, 1, nullptr, 0).status == net_invalid);
    CHECK(net_client_open(&replacement, &address, config, now).status == net_ok);
    bool replacement_up = false;
    NetPeerId replacement_id{};
    const uint64_t replacement_deadline = now + 800;
    for (; now < replacement_deadline && (!replacement_up || !replacement_id.generation); ++now) {
        CHECK(net_server_poll(&server, now, &event).status == net_ok);
        if (event.kind == net_session_connected) replacement_id = event.peer;
        else CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&replacement, now, &event).status == net_ok);
        if (event.kind == net_session_connected) replacement_up = true;
        else CHECK(event.kind == net_session_none);
        usleep(1000);
    }
    CHECK(replacement_up && replacement_id.slot == aid.slot && replacement_id.generation != aid.generation);
    CHECK(net_server_send(&server, aid, 1, 1, nullptr, 0).status == net_invalid);
    CHECK(net_server_shutdown(&server, now).status == net_ok);
    bool b_down = false, replacement_down = false;
    const uint64_t shutdown_deadline = now + 800;
    for (; now < shutdown_deadline && !(b_down && replacement_down && !net_server_peer_count(&server)); ++now) {
        CHECK(net_server_poll(&server, now, &event).status == net_ok);
        CHECK(event.kind == net_session_none || event.kind == net_session_disconnected);
        CHECK(net_client_poll(&b, now, &event).status == net_ok);
        if (event.kind == net_session_disconnected) b_down = true;
        else CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&replacement, now, &event).status == net_ok);
        if (event.kind == net_session_disconnected) replacement_down = true;
        else CHECK(event.kind == net_session_none);
        usleep(1000);
    }
    CHECK(b_down && replacement_down && net_server_peer_count(&server) == 0);
    CHECK(server.listener.fd < 0);
    net_client_close(&a);
    net_client_close(&b);
    net_client_close(&bad);
    net_client_close(&replacement);
    net_server_close(&server);
}

static void session_timeout_test() {
    NetServer server{};
    NetSocket raw{};
    NetAddress address{};
    NetSessionConfig config{{8, 24}, 1, 20, 20};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&server, &address, 2, 1, config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    NetResult r = net_tcp_connect(&raw, &address);
    CHECK(r.status == net_ok || r.status == net_would_block);
    wait_for(server.listener, net_readable);
    NetSessionEvent event{};
    CHECK(net_server_poll(&server, 10, &event).status == net_ok && event.kind == net_session_none);
    CHECK(net_server_peer_count(&server) == 1);
    CHECK(net_server_poll(&server, 29, &event).status == net_ok && event.kind == net_session_none);
    CHECK(net_server_poll(&server, 30, &event).status == net_ok && event.kind == net_session_timeout);
    CHECK(net_server_peer_count(&server) == 0);
    net_close(&raw);
    net_server_close(&server);
}

int main() {
    udp_test();
    peers_test();
    fragmentation_test();
    partial_write_test();
    sessions_test();
    session_timeout_test();
    puts("network: UDP, TCP, two peers, ring wrap, fragmentation, malformed/truncated frames, backpressure, session handshake, routing, shutdown and timeout passed");
}
