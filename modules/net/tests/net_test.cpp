#include "veingine/net/peer.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>

using veingine::net::NetAddress;
using veingine::net::NetMessage;
using veingine::net::NetPeer;
using veingine::net::NetPeerConfig;
using veingine::net::NetResult;
using veingine::net::NetSocket;
using veingine::net::net_address;
using veingine::net::net_backpressure;
using veingine::net::net_close;
using veingine::net::net_closed;
using veingine::net::net_error;
using veingine::net::net_hangup;
using veingine::net::net_invalid;
using veingine::net::net_local_address;
using veingine::net::net_ok;
using veingine::net::net_peer_attach;
using veingine::net::net_peer_close;
using veingine::net::net_peer_flush;
using veingine::net::net_peer_queue;
using veingine::net::net_peer_receive;
using veingine::net::net_poll;
using veingine::net::net_port;
using veingine::net::net_protocol_error;
using veingine::net::net_readable;
using veingine::net::net_tcp_accept;
using veingine::net::net_tcp_connect;
using veingine::net::net_tcp_finish_connect;
using veingine::net::net_tcp_listen;
using veingine::net::net_tcp_receive;
using veingine::net::net_tcp_send;
using veingine::net::net_truncated;
using veingine::net::net_udp_open;
using veingine::net::net_udp_receive;
using veingine::net::net_udp_send;
using veingine::net::net_would_block;
using veingine::net::net_writable;

#define CHECK(expression)                                                                                    \
    do {                                                                                                     \
        if (!(expression)) {                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression);                                 \
            abort();                                                                                         \
        }                                                                                                    \
    } while (false)

static void wait_for_at(NetSocket socket, unsigned interests, int line) {
    unsigned events{};
    CHECK(net_poll(socket, interests, 1000, &events).status == net_ok);
    if (!(events & (interests | net_hangup | net_error)))
        fprintf(stderr, "Native readiness timeout at caller line %d, interests=%u events=%u\n", line, interests, events);
    CHECK(events & (interests | net_hangup | net_error));
}
#define wait_for(socket, interests) wait_for_at(socket, interests, __LINE__)

static NetSocket listener_at(NetAddress *address) {
    NetSocket listener{};
    CHECK(net_address(address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_tcp_listen(&listener, address, 8).status == net_ok);
    CHECK(net_local_address(listener, address).status == net_ok);
    CHECK(net_port(address) != 0);
    return listener;
}

static void pair_at(NetSocket listener, const NetAddress *address, NetSocket *client, NetSocket *server) {
    const NetResult connection = net_tcp_connect(client, address);
    CHECK(connection.status == net_ok || connection.status == net_would_block);
    if (connection.status == net_would_block) {
        wait_for(*client, net_writable);
        CHECK(net_tcp_finish_connect(*client).status == net_ok);
    }
    wait_for(listener, net_readable);
    CHECK(net_tcp_accept(listener, server, nullptr).status == net_ok);
}

static NetMessage receive(NetPeer *peer) {
    NetMessage message{};
    for (unsigned attempt = 0; attempt < 50; ++attempt) {
        const NetResult r = net_peer_receive(peer, &message);
        if (r.status == net_ok)
            return message;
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
        CHECK(message.channel == 23 && message.type == 24 && message.size == 5 &&
              memcmp(message.data, "abcde", 5) == 0);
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
    const uint8_t bytes[] = {0, 0, 0, 3, 1, 2, 3, 4, 'a', 'b', 'c', 0, 0, 0, 9, 0, 0, 0, 0};
    NetMessage message{};
    CHECK(net_tcp_send(raw, bytes, 2).bytes == 2);
    wait_for(peer.socket, net_readable);
    CHECK(net_peer_receive(&peer, &message).status == net_would_block && peer.rx_count == 2);
    CHECK(net_tcp_send(raw, bytes + 2, 7).bytes == 7);
    wait_for(peer.socket, net_readable);
    CHECK(net_peer_receive(&peer, &message).status == net_would_block && peer.rx_count == 9);
    CHECK(net_tcp_send(raw, bytes + 9, sizeof(bytes) - 9).bytes == sizeof(bytes) - 9);
    message = receive(&peer);
    CHECK(message.channel == 0x0102 && message.type == 0x0304 && message.size == 3 &&
          memcmp(message.data, "abc", 3) == 0);
    wait_for(peer.socket, net_readable);
    CHECK(net_peer_receive(&peer, &message).status == net_protocol_error);
    CHECK(!message.data && !message.size && !message.channel && !message.type);
    message = {1, 2, bytes, 3};
    CHECK(net_peer_receive(&peer, &message).status == net_protocol_error);
    CHECK(!message.data && !message.size && !message.channel && !message.type);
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
    uint8_t *payload = static_cast<uint8_t *>(malloc(payload_size));
    CHECK(payload);
    for (size_t i = 0; i < payload_size; ++i)
        payload[i] = static_cast<uint8_t>(i * 13);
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
            if (!r.bytes)
                usleep(1000);
        }
    }
    CHECK(complete && sender.tx_count == 0);
    free(payload);
    net_peer_close(&sender);
    net_peer_close(&receiver);
    net_close(&listener);
}

static uint64_t clock_ns() {
    timespec timestamp{};
    CHECK(clock_gettime(CLOCK_MONOTONIC, &timestamp) == 0);
    return static_cast<uint64_t>(timestamp.tv_sec) * 1000000000ull + static_cast<uint64_t>(timestamp.tv_nsec);
}

static int compare_latency(const void *lhs, const void *rhs) {
    const uint64_t a = *static_cast<const uint64_t *>(lhs);
    const uint64_t b = *static_cast<const uint64_t *>(rhs);
    return (a > b) - (a < b);
}

template <size_t N> static void print_latency(const char *label, uint64_t (&samples)[N]) {
    qsort(samples, N, sizeof(uint64_t), compare_latency);
    const size_t p50 = (N * 50 + 99) / 100 - 1;
    const size_t p95 = (N * 95 + 99) / 100 - 1;
    const size_t p99 = (N * 99 + 99) / 100 - 1;
    printf("%s: %zu loopback RTT samples, p50 %.3f us, p95 %.3f us, p99 %.3f us, max %.3f us\n", label, N,
           static_cast<double>(samples[p50]) / 1000, static_cast<double>(samples[p95]) / 1000,
           static_cast<double>(samples[p99]) / 1000, static_cast<double>(samples[N - 1]) / 1000);
}

static void send_exact(NetSocket socket, const void *data, size_t size) {
    const auto *bytes = static_cast<const uint8_t *>(data);
    for (size_t offset = 0; offset < size;) {
        const NetResult r = net_tcp_send(socket, bytes + offset, size - offset);
        if (r.status == net_would_block)
            wait_for(socket, net_writable);
        else {
            CHECK(r.status == net_ok && r.bytes);
            offset += r.bytes;
        }
    }
}

static void recv_exact(NetSocket socket, void *data, size_t size) {
    auto *bytes = static_cast<uint8_t *>(data);
    for (size_t offset = 0; offset < size;) {
        const NetResult r = net_tcp_receive(socket, bytes + offset, size - offset);
        if (r.status == net_would_block)
            wait_for(socket, net_readable);
        else {
            CHECK(r.status == net_ok && r.bytes);
            offset += r.bytes;
        }
    }
}

static void low_level_latency_test() {
    NetAddress address{};
    NetSocket listener = listener_at(&address), c{}, s{};
    pair_at(listener, &address, &c, &s);
    uint64_t samples[256]{};
    for (uint32_t i = 0; i < 288; ++i) {
        uint32_t echo{};
        const uint64_t before = clock_ns();
        send_exact(c, &i, sizeof(i));
        recv_exact(s, &echo, sizeof(echo));
        CHECK(echo == i);
        send_exact(s, &echo, sizeof(echo));
        recv_exact(c, &echo, sizeof(echo));
        CHECK(echo == i);
        const uint64_t elapsed = clock_ns() - before;
        if (i >= 32)
            samples[i - 32] = elapsed;
    }
    print_latency("low-level TCP", samples);
    net_close(&c);
    net_close(&s);
    net_close(&listener);
}

static void fragmented_order_test() {
    NetAddress address{};
    NetSocket listener = listener_at(&address), raw{}, stream{};
    pair_at(listener, &address, &raw, &stream);
    NetPeer peer{};
    CHECK(net_peer_attach(&peer, &stream, {32, 64}).status == net_ok);
    constexpr unsigned frame_count = 64;
    uint8_t frames[frame_count * 40]{};
    size_t size = 0;
    for (unsigned i = 0; i < frame_count; ++i) {
        const auto length = static_cast<uint8_t>(i % 33);
        frames[size + 3] = length;
        frames[size + 5] = 9;
        frames[size + 7] = static_cast<uint8_t>(i);
        for (unsigned j = 0; j < length; ++j)
            frames[size + 8 + j] = static_cast<uint8_t>(i + j);
        size += 8 + length;
    }
    unsigned received = 0;
    for (size_t offset = 0; offset < size;) {
        // Deterministic fragmentation crossing both frame headers and payload boundaries.
        const size_t proposed = 1 + offset % 17;
        const size_t chunk = proposed < size - offset ? proposed : size - offset;
        send_exact(raw, frames + offset, chunk);
        offset += chunk;
        wait_for(peer.socket, net_readable);
        for (;;) {
            NetMessage message{};
            const NetResult r = net_peer_receive(&peer, &message);
            if (r.status == net_would_block)
                break;
            CHECK(r.status == net_ok && received < frame_count);
            CHECK(message.channel == 9 && message.type == received && message.size == received % 33);
            for (size_t j = 0; j < message.size; ++j)
                CHECK(message.data[j] == static_cast<uint8_t>(received + j));
            ++received;
        }
    }
    while (received < frame_count) {
        const NetMessage message = receive(&peer);
        CHECK(message.channel == 9 && message.type == received && message.size == received % 33);
        for (size_t j = 0; j < message.size; ++j)
            CHECK(message.data[j] == static_cast<uint8_t>(received + j));
        ++received;
    }
    net_close(&raw);
    net_peer_close(&peer);
    net_close(&listener);
}

static void udp_injected_fault_test() {
    NetAddress local{}, remote{};
    NetSocket tx{}, rx{};
    CHECK(net_address(&local, "127.0.0.1", 0).status == net_ok);
    CHECK(net_udp_open(&tx, &local).status == net_ok);
    CHECK(net_udp_open(&rx, &local).status == net_ok);
    CHECK(net_local_address(rx, &remote).status == net_ok);
    // Controlled sender injection, not actual network degradation:
    // sequence 1 omitted, sequences 2 and 3 swapped, sequence 4 duplicated.
    const uint8_t injected[] = {0, 3, 2, 4, 4, 5};
    for (uint8_t seq : injected) {
        const NetResult r = net_udp_send(tx, &remote, &seq, 1);
        CHECK(r.status == net_ok && r.bytes == 1);
    }
    unsigned seen[6]{};
    for (uint8_t expected : injected) {
        uint8_t seq{};
        wait_for(rx, net_readable);
        const NetResult r = net_udp_receive(rx, nullptr, &seq, 1);
        CHECK(r.status == net_ok && r.bytes == 1 && seq == expected);
        ++seen[seq];
    }
    CHECK(seen[1] == 0 && seen[4] == 2);
    uint8_t byte{};
    CHECK(net_udp_receive(rx, nullptr, &byte, 1).status == net_would_block);
    net_close(&tx);
    net_close(&rx);
}

static void attach_validation_test() {
    NetAddress local{};
    NetSocket udp{};
    CHECK(net_address(&local, "127.0.0.1", 0).status == net_ok);
    CHECK(net_udp_open(&udp, &local).status == net_ok);
    NetPeer peer{};
    const int udp_fd = udp.fd;
    CHECK(net_peer_attach(&peer, &udp, {8, 24}).status == net_invalid);
    CHECK(udp.fd == udp_fd && peer.socket.fd < 0 && !peer.rx && !peer.tx);
    net_close(&udp);
    int unix_pair[2]{};
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, unix_pair) == 0);
    NetSocket non_tcp{unix_pair[0]};
    const int unix_flags = fcntl(non_tcp.fd, F_GETFL);
    CHECK(unix_flags >= 0 && fcntl(non_tcp.fd, F_SETFL, unix_flags | O_NONBLOCK) == 0);
    CHECK(net_peer_attach(&peer, &non_tcp, {8, 24}).status == net_invalid);
    CHECK(non_tcp.fd == unix_pair[0] && peer.socket.fd < 0 && !peer.rx && !peer.tx);
    net_close(&non_tcp);close(unix_pair[1]);
    NetSocket listener = listener_at(&local), c{}, s{};
    const int listener_fd = listener.fd;
    CHECK(net_peer_attach(&peer, &listener, {8, 24}).status == net_invalid);
    CHECK(listener.fd == listener_fd && peer.socket.fd < 0);
    pair_at(listener, &local, &c, &s);
    const int flags = fcntl(c.fd, F_GETFL);
    CHECK(flags >= 0);
    CHECK(fcntl(c.fd, F_SETFL, flags & ~O_NONBLOCK) == 0);
    const int tcp_fd = c.fd;
    CHECK(net_peer_attach(&peer, &c, {8, 24}).status == net_invalid);
    CHECK(c.fd == tcp_fd && peer.socket.fd < 0);
    CHECK(fcntl(c.fd, F_SETFL, flags) == 0);
    const int fd_flags = fcntl(c.fd, F_GETFD);
    CHECK(fd_flags >= 0);
    CHECK(fcntl(c.fd, F_SETFD, fd_flags & ~FD_CLOEXEC) == 0);
    CHECK(net_peer_attach(&peer, &c, {8, 24}).status == net_ok);
    CHECK(c.fd < 0 && peer.socket.fd == tcp_fd);
    CHECK(fcntl(peer.socket.fd, F_GETFD) & FD_CLOEXEC);
    net_peer_close(&peer);
    net_close(&s);
    net_close(&listener);
}

static void ipv6_loopback_test() {
    NetAddress local{}, remote{};
    CHECK(net_address(&local, "::1", 0).status == net_ok);
    NetSocket tx{}, rx{};
    const auto opened = net_udp_open(&rx, &local);
    if (opened.status == veingine::net::net_system_error &&
        (opened.error == EAFNOSUPPORT || opened.error == EADDRNOTAVAIL)) {
        puts("IPv6 loopback unavailable on this host; skipped");
        return;
    }
    CHECK(opened.status == net_ok && net_udp_open(&tx, &local).status == net_ok);
    CHECK(net_local_address(rx, &remote).status == net_ok && net_port(&remote) != 0);
    CHECK(net_udp_send(tx, &remote, "v6", 2).status == net_ok);
    char bytes[8]{};
    NetAddress from{};
    wait_for(rx, net_readable);
    auto r = net_udp_receive(rx, &from, bytes, sizeof(bytes));
    CHECK(r.status == net_ok && r.bytes == 2 && memcmp(bytes, "v6", 2) == 0);
    CHECK(from.storage.ss_family == AF_INET6 && net_port(&from) != 0);
    CHECK(net_udp_send(rx, &from, bytes, 2).status == net_ok);
    wait_for(tx, net_readable);
    r = net_udp_receive(tx, nullptr, bytes, sizeof(bytes));
    CHECK(r.status == net_ok && r.bytes == 2 && memcmp(bytes, "v6", 2) == 0);
    net_close(&rx);
    net_close(&tx);

    NetSocket listener{}, c{}, s{};
    CHECK(net_tcp_listen(&listener, &local, 2).status == net_ok);
    CHECK(net_local_address(listener, &remote).status == net_ok && net_port(&remote) != 0);
    pair_at(listener, &remote, &c, &s);
    send_exact(c, "tcp6", 4);
    recv_exact(s, bytes, 4);
    CHECK(memcmp(bytes, "tcp6", 4) == 0);
    send_exact(s, bytes, 4);
    recv_exact(c, bytes, 4);
    CHECK(memcmp(bytes, "tcp6", 4) == 0);
    net_close(&c);
    net_close(&s);
    net_close(&listener);
    puts("IPv6 UDP and TCP loopback passed");
}

static void connect_completion_test() {
    // Linux marks an idle TCP socket writable/hung-up with SO_ERROR=0.
    // That is not a successful connection.
    NetSocket idle{socket(AF_INET, SOCK_STREAM, 0)};
    CHECK(idle.fd >= 0);
    const int status_flags = fcntl(idle.fd, F_GETFL);
    const int descriptor_flags = fcntl(idle.fd, F_GETFD);
    CHECK(status_flags >= 0 && descriptor_flags >= 0);
    CHECK(fcntl(idle.fd, F_SETFL, status_flags | O_NONBLOCK) == 0);
    CHECK(fcntl(idle.fd, F_SETFD, descriptor_flags | FD_CLOEXEC) == 0);
    CHECK(net_tcp_finish_connect(idle).status != net_ok);
    unsigned events = net_readable;
    CHECK(net_poll({}, net_readable, 0, &events).status == net_invalid && !events);

    // Keep an ephemeral port bound without listening so no other process can
    // race this deterministic refused connection.
    NetAddress local{};
    CHECK(net_address(&local, "127.0.0.1", 0).status == net_ok);
    CHECK(bind(idle.fd, reinterpret_cast<const sockaddr *>(&local.storage), local.size) == 0);
    CHECK(net_local_address(idle, &local).status == net_ok);
    NetSocket pending{};
    const auto initial = net_tcp_connect(&pending, &local);
    CHECK(initial.status != net_ok);
    if (initial.status == net_would_block) {
        wait_for(pending, net_writable);
        CHECK(net_tcp_finish_connect(pending).status != net_ok);
        // SO_ERROR has now been consumed; the old implementation returned success.
        CHECK(net_tcp_finish_connect(pending).status != net_ok);
    }
    net_close(&pending);
    net_close(&idle);
}

static void native_admission_boundary_test(){
    namespace n=veingine::net;
    const auto header=n::net_frame_header_size;
    CHECK(n::net_peer_config_valid({0,header})&&n::net_peer_config_valid({32,header}));
    CHECK(!n::net_peer_config_valid({0,header-1})&&!n::net_peer_config_valid({SIZE_MAX,header})&&
          !n::net_peer_config_valid({0,SIZE_MAX}));
    NetAddress address{};NetSocket listener=listener_at(&address),udp{};
    CHECK(n::net_socket_assigned(listener)&&!n::net_socket_assigned(udp));
    CHECK(net_address(&address,"127.0.0.1",0).status==net_ok&&net_udp_open(&udp,&address).status==net_ok);
    CHECK(n::net_tcp_admission_retryable(listener,{n::net_system_error,0,EMFILE})&&
          n::net_tcp_admission_retryable(listener,{n::net_closed,0,ECONNRESET}));
    // EOPNOTSUPP is a pending admission error only for a native listener.
    const NetResult operation{n::net_system_error,0,EOPNOTSUPP};
    CHECK(n::net_tcp_admission_retryable(listener,operation)&&
          !n::net_tcp_admission_retryable(udp,operation)&&
          !n::net_tcp_admission_retryable({},operation));
    CHECK(!n::net_tcp_admission_retryable(listener,{n::net_system_error,0,EBADF})&&
          !n::net_tcp_admission_retryable(listener,{n::net_invalid,0,EMFILE})&&
          !n::net_tcp_admission_retryable(listener,{n::net_would_block,0,EAGAIN}));
    net_close(&udp);net_close(&listener);
    CHECK(!n::net_socket_assigned(listener)&&!n::net_socket_assigned(udp));
    puts("Native admission classification and shared frame buffer bounds passed");
}
int main() {
    native_admission_boundary_test();
    connect_completion_test();
    attach_validation_test();
    ipv6_loopback_test();
    udp_test();
    peers_test();
    fragmentation_test();
    partial_write_test();
    udp_injected_fault_test();
    fragmented_order_test();
    low_level_latency_test();
    puts("TCP/UDP transport, framing, backpressure and latency passed");
}
