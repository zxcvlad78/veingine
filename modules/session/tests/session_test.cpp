#include "veingine/session/server.hpp"
#include "veingine/session/client.hpp"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/resource.h>

using veingine::net::NetAddress;
using veingine::net::NetResult;
using veingine::net::NetSocket;
using veingine::net::net_address;
using veingine::net::net_backpressure;
using veingine::net::net_close;
using veingine::net::net_error;
using veingine::net::net_hangup;
using veingine::net::net_invalid;
using veingine::net::net_local_address;
using veingine::net::net_ok;
using veingine::net::net_poll;
using veingine::net::net_readable;
using veingine::net::net_tcp_connect;
using veingine::net::net_would_block;
using veingine::session::NetClient;
using veingine::session::NetPeerId;
using veingine::session::NetServer;
using veingine::session::net_session_accept_deferred;
using veingine::session::NetSessionConfig;
using veingine::session::NetSessionEvent;
using veingine::session::net_client_close;
using veingine::session::net_client_disconnect;
using veingine::session::net_client_open;
using veingine::session::net_client_poll;
using veingine::session::net_client_send;
using veingine::session::net_server_broadcast;
using veingine::session::net_server_close;
using veingine::session::net_server_disconnect;
using veingine::session::net_server_open;
using veingine::session::net_server_peer_count;
using veingine::session::net_server_poll;
using veingine::session::net_server_send;
using veingine::session::net_server_shutdown;
using veingine::session::net_session_connected;
using veingine::session::net_session_disconnected;
using veingine::session::net_session_message;
using veingine::session::net_session_none;
using veingine::session::net_session_timeout;
using veingine::session::net_session_version_mismatch;

#define CHECK(expression)                                                                                    \
    do {                                                                                                     \
        if (!(expression)) {                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression);                                 \
            abort();                                                                                         \
        }                                                                                                    \
    } while (false)

static void wait_for(NetSocket socket, unsigned interests) {
    unsigned events{};
    CHECK(net_poll(socket, interests, 1000, &events).status == net_ok);
    CHECK(events & (interests | net_hangup | net_error));
}

static bool same_id(NetPeerId a, NetPeerId b) { return a.slot == b.slot && a.generation == b.generation; }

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
    for (; now < 900 &&
           !(a_up && b_up && bad_down && server_up == 2 && rejected && net_server_peer_count(&server) == 2);
         ++now) {
        CHECK(net_server_poll(&server, now, &event).status == net_ok);
        if (event.kind == net_session_connected) {
            CHECK(server_up < 2);
            ids[server_up++] = event.peer;
        } else if (event.kind == net_session_version_mismatch)
            rejected = true;
        else
            CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&a, now, &event).status == net_ok);
        if (event.kind == net_session_connected)
            a_up = true;
        else
            CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&b, now, &event).status == net_ok);
        if (event.kind == net_session_connected)
            b_up = true;
        else
            CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&bad, now, &event).status == net_ok);
        if (event.kind == net_session_version_mismatch)
            bad_down = true;
        else
            CHECK(event.kind == net_session_none);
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
            if (*event.message.data == 'a')
                aid = event.peer;
            else if (*event.message.data == 'b')
                bid = event.peer;
            else
                CHECK(false);
        } else
            CHECK(event.kind == net_session_none);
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
            if (seen_a == 0)
                CHECK(event.message.type == 22 && event.message.size == 6 &&
                      memcmp(event.message.data, "only-a", 6) == 0);
            else
                CHECK(seen_a == 1 && event.message.type == 23 && event.message.size == 4 &&
                      memcmp(event.message.data, "both", 4) == 0);
            ++seen_a;
        } else
            CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&b, now, &event).status == net_ok);
        if (event.kind == net_session_message) {
            CHECK(seen_b == 0 && event.message.type == 23 && event.message.size == 4 &&
                  memcmp(event.message.data, "both", 4) == 0);
            ++seen_b;
        } else
            CHECK(event.kind == net_session_none);
        usleep(1000);
    }
    CHECK(seen_a == 2 && seen_b == 1);
    CHECK(net_client_disconnect(&a, now).status == net_ok);
    bool a_down = false, server_a_down = false;
    const uint64_t close_deadline = now + 800;
    for (; now < close_deadline && !(a_down && server_a_down); ++now) {
        CHECK(net_client_poll(&a, now, &event).status == net_ok);
        if (event.kind == net_session_disconnected)
            a_down = true;
        else
            CHECK(event.kind == net_session_none);
        CHECK(net_server_poll(&server, now, &event).status == net_ok);
        if (event.kind == net_session_disconnected) {
            CHECK(same_id(event.peer, aid));
            server_a_down = true;
        } else
            CHECK(event.kind == net_session_none);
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
        if (event.kind == net_session_connected)
            replacement_id = event.peer;
        else
            CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&replacement, now, &event).status == net_ok);
        if (event.kind == net_session_connected)
            replacement_up = true;
        else
            CHECK(event.kind == net_session_none);
        usleep(1000);
    }
    CHECK(replacement_up && replacement_id.slot == aid.slot && replacement_id.generation != aid.generation);
    CHECK(net_server_send(&server, aid, 1, 1, nullptr, 0).status == net_invalid);
    CHECK(net_server_shutdown(&server, now).status == net_ok);
    bool b_down = false, replacement_down = false;
    const uint64_t shutdown_deadline = now + 800;
    for (; now < shutdown_deadline && !(b_down && replacement_down && !net_server_peer_count(&server));
         ++now) {
        CHECK(net_server_poll(&server, now, &event).status == net_ok);
        CHECK(event.kind == net_session_none || event.kind == net_session_disconnected);
        CHECK(net_client_poll(&b, now, &event).status == net_ok);
        if (event.kind == net_session_disconnected)
            b_down = true;
        else
            CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&replacement, now, &event).status == net_ok);
        if (event.kind == net_session_disconnected)
            replacement_down = true;
        else
            CHECK(event.kind == net_session_none);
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

static void session_pair(NetServer *server, NetClient *client, NetSessionConfig config,
                         const NetAddress *address, NetPeerId *id, uint64_t now) {
    CHECK(net_client_open(client, address, config, now).status == net_ok);
    bool client_ready = false;
    NetSessionEvent event{};
    for (unsigned attempt = 0; attempt < 2000; ++attempt) {
        CHECK(net_client_poll(client, now, &event).status == net_ok);
        if (event.kind == net_session_connected) {
            CHECK(event.peer.slot == 0 && event.peer.generation == client->session.generation);
            client_ready = true;
        } else
            CHECK(event.kind == net_session_none);
        CHECK(net_server_poll(server, now, &event).status == net_ok);
        if (event.kind == net_session_connected)
            *id = event.peer;
        else
            CHECK(event.kind == net_session_none);
        if (client_ready && id->generation)
            return;
        usleep(1000);
    }
    CHECK(false);
}

static void high_level_latency_test() {
    NetServer server{};
    NetClient client{};
    NetAddress address{};
    const NetSessionConfig config{{64, 256}, 1, 2000, 2000};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&server, &address, 2, 1, config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    NetPeerId id{};
    session_pair(&server, &client, config, &address, &id, 0);
    uint64_t samples[256]{};
    for (uint32_t i = 0; i < 288; ++i) {
        const uint64_t before = clock_ns();
        CHECK(net_client_send(&client, 1, 1, &i, sizeof(i)).status == net_ok);
        NetSessionEvent event{};
        CHECK(net_client_poll(&client, 1, &event).status == net_ok && event.kind == net_session_none);
        do {
            wait_for(server.slots[id.slot].peer.socket, net_readable);
            CHECK(net_server_poll(&server, 1, &event).status == net_ok);
            CHECK(event.kind == net_session_none || event.kind == net_session_message);
        } while (event.kind == net_session_none);
        CHECK(same_id(event.peer, id) && event.message.size == sizeof(i));
        CHECK(memcmp(event.message.data, &i, sizeof(i)) == 0);
        CHECK(net_server_send(&server, event.peer, event.message.channel, event.message.type,
                              event.message.data, event.message.size)
                  .status == net_ok);
        CHECK(net_server_poll(&server, 1, &event).status == net_ok && event.kind == net_session_none);
        do {
            wait_for(client.session.peer.socket, net_readable);
            CHECK(net_client_poll(&client, 1, &event).status == net_ok);
            CHECK(event.kind == net_session_none || event.kind == net_session_message);
        } while (event.kind == net_session_none);
        CHECK(event.message.size == sizeof(i) && memcmp(event.message.data, &i, sizeof(i)) == 0);
        const uint64_t elapsed = clock_ns() - before;
        if (i >= 32)
            samples[i - 32] = elapsed;
    }
    print_latency("high-level TCP session", samples);
    net_client_close(&client);
    net_server_close(&server);
}

static void slow_peer_test() {
    NetServer server{};
    NetClient slow{}, fast{};
    NetAddress address{};
    constexpr size_t payload_size = 512 * 1024;
    NetSessionConfig config{{payload_size, payload_size + 8}, 1, 1000, 50};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&server, &address, 2, 2, config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    NetPeerId slow_id{}, fast_id{};
    session_pair(&server, &slow, config, &address, &slow_id, 0);
    session_pair(&server, &fast, config, &address, &fast_id, 0);
    const int buffer = 4096;
    CHECK(setsockopt(server.slots[slow_id.slot].peer.socket.fd, SOL_SOCKET, SO_SNDBUF, &buffer,
                     sizeof(buffer)) == 0);
    CHECK(setsockopt(slow.session.peer.socket.fd, SOL_SOCKET, SO_RCVBUF, &buffer, sizeof(buffer)) == 0);
    uint8_t *payload = static_cast<uint8_t *>(calloc(1, payload_size));
    CHECK(payload);
    CHECK(net_server_send(&server, slow_id, 1, 1, payload, payload_size).status == net_ok);
    NetSessionEvent event{};
    CHECK(net_server_poll(&server, 1, &event).status == net_ok && event.kind == net_session_none);
    const size_t remaining = server.slots[slow_id.slot].peer.tx_count;
    CHECK(remaining > 0 && remaining < payload_size + 8);
    CHECK(net_server_send(&server, slow_id, 1, 1, payload, payload_size).status == net_backpressure);
    // Keep the slow client entirely unpumped. Fast peer must continue to exchange ordered messages.
    for (uint32_t sequence = 0; sequence < 32; ++sequence) {
        CHECK(net_client_send(&fast, 2, 2, &sequence, sizeof(sequence)).status == net_ok);
        bool got = false;
        for (unsigned attempt = 0; attempt < 2000 && !got; ++attempt) {
            CHECK(net_client_poll(&fast, 2, &event).status == net_ok);
            if (event.kind == net_session_message) {
                CHECK(event.message.size == sizeof(sequence) &&
                      memcmp(event.message.data, &sequence, sizeof(sequence)) == 0);
                got = true;
            } else
                CHECK(event.kind == net_session_none);
            CHECK(net_server_poll(&server, 2, &event).status == net_ok);
            if (event.kind == net_session_message) {
                CHECK(same_id(event.peer, fast_id) && event.message.size == sizeof(sequence));
                CHECK(memcmp(event.message.data, &sequence, sizeof(sequence)) == 0);
                CHECK(
                    net_server_send(&server, fast_id, 2, 2, event.message.data, event.message.size).status ==
                    net_ok);
            } else
                CHECK(event.kind == net_session_none);
            CHECK(server.slots[slow_id.slot].peer.tx_count <= config.buffers.tx_capacity);
            if (!got && attempt > 32)
                usleep(100);
        }
        CHECK(got);
    }
    CHECK(net_server_disconnect(&server, slow_id, 3).status == net_ok);
    CHECK(net_server_poll(&server, 52, &event).status == net_ok && event.kind == net_session_none);
    CHECK(net_server_poll(&server, 53, &event).status == net_ok && event.kind == net_session_timeout);
    CHECK(same_id(event.peer, slow_id) && net_server_peer_count(&server) == 1);
    CHECK(net_server_send(&server, slow_id, 1, 2, nullptr, 0).status == net_invalid);
    CHECK(net_server_shutdown(&server, 54).status == net_ok);
    bool closed = false;
    for (unsigned attempt = 0; attempt < 1000; ++attempt) {
        CHECK(net_server_poll(&server, 54, &event).status == net_ok);
        CHECK(event.kind == net_session_none || event.kind == net_session_disconnected);
        CHECK(net_client_poll(&fast, 54, &event).status == net_ok);
        if (event.kind == net_session_disconnected)
            closed = true;
        else
            CHECK(event.kind == net_session_none);
        if (closed && !net_server_peer_count(&server))
            break;
        usleep(1000);
    }
    CHECK(closed && !net_server_peer_count(&server));
    free(payload);
    net_client_close(&slow);
    net_client_close(&fast);
    net_server_close(&server);
}

static void saturated_shutdown_test() {
    NetServer server{};
    NetClient client{};
    NetAddress address{};
    constexpr size_t payload_size = 512 * 1024;
    NetSessionConfig config{{payload_size, payload_size + 8}, 1, 1000, 50};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&server, &address, 2, 1, config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    NetPeerId id{};
    session_pair(&server, &client, config, &address, &id, 0);
    const int buffer = 4096;
    CHECK(setsockopt(server.slots[id.slot].peer.socket.fd, SOL_SOCKET, SO_SNDBUF, &buffer,
                     sizeof(buffer)) == 0);
    CHECK(setsockopt(client.session.peer.socket.fd, SOL_SOCKET, SO_RCVBUF, &buffer,
                     sizeof(buffer)) == 0);
    void *payload = calloc(1, payload_size);
    CHECK(payload);
    CHECK(net_server_send(&server, id, 1, 1, payload, payload_size).status == net_ok);
    CHECK(server.slots[id.slot].peer.tx_count == config.buffers.tx_capacity);
    // Server shutdown must start even with a full TX queue.
    CHECK(net_server_shutdown(&server, 1).status == net_ok);
    CHECK(net_server_send(&server, id, 1, 2, nullptr, 0).status == net_invalid);
    NetSessionEvent event{};
    CHECK(net_server_poll(&server, 50, &event).status == net_ok && event.kind == net_session_none);
    CHECK(net_server_poll(&server, 51, &event).status == net_ok && event.kind == net_session_timeout);
    CHECK(same_id(event.peer, id) && net_server_peer_count(&server) == 0);
    free(payload);
    net_client_close(&client);
    net_server_close(&server);
}

static void saturated_shutdown_draining_test() {
    NetServer server{};
    NetClient client{};
    NetAddress address{};
    const NetSessionConfig config{{32, 40}, 1, 1000, 1000};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&server, &address, 2, 1, config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    NetPeerId id{};
    session_pair(&server, &client, config, &address, &id, 0);
    uint8_t bytes[32]{};
    for (unsigned i = 0; i < sizeof(bytes); ++i)
        bytes[i] = static_cast<uint8_t>(i);
    CHECK(net_server_send(&server, id, 1, 1, bytes, sizeof(bytes)).status == net_ok);
    CHECK(server.slots[id.slot].peer.tx_count == config.buffers.tx_capacity);
    CHECK(net_server_shutdown(&server, 1).status == net_ok);
    bool delivered = false, client_closed = false, server_closed = false;
    NetSessionEvent event{};
    for (unsigned attempt = 0; attempt < 2000; ++attempt) {
        CHECK(net_server_poll(&server, 1, &event).status == net_ok);
        if (event.kind == net_session_disconnected) {
            CHECK(same_id(event.peer, id));
            server_closed = true;
        } else CHECK(event.kind == net_session_none);
        CHECK(net_client_poll(&client, 1, &event).status == net_ok);
        if (event.kind == net_session_message) {
            CHECK(!delivered && event.message.size == sizeof(bytes) &&
                  memcmp(event.message.data, bytes, sizeof(bytes)) == 0);
            delivered = true;
        } else if (event.kind == net_session_disconnected) {
            CHECK(delivered);
            client_closed = true;
        } else CHECK(event.kind == net_session_none);
        if (delivered && client_closed && server_closed)
            break;
        usleep(1000);
    }
    CHECK(delivered && client_closed && server_closed && net_server_peer_count(&server) == 0);
    net_client_close(&client);
    net_server_close(&server);
}

static void accept_exhaustion_test() {
    NetServer server{};
    NetClient client{};
    NetAddress address{};
    const NetSessionConfig config{{32, 64}, 1, 1000, 1000, 25};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&server, &address, 2, 2, config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    NetPeerId id{};
    session_pair(&server, &client, config, &address, &id, 0);

    NetSocket pending{};
    const NetResult connection = net_tcp_connect(&pending, &address);
    CHECK(connection.status == net_ok || connection.status == net_would_block);
    wait_for(server.listener, net_readable);

    // Per-process descriptor exhaustion only; do not change system limits.
    rlimit original{}, limited{};
    CHECK(getrlimit(RLIMIT_NOFILE, &original) == 0);
    limited = original;
    if (limited.rlim_cur > 64) limited.rlim_cur = 64;
    CHECK(setrlimit(RLIMIT_NOFILE, &limited) == 0);
    int fillers[64]{};
    size_t count = 0;
    for (;;) {
        const int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            CHECK(errno == EMFILE);
            break;
        }
        CHECK(count < sizeof(fillers) / sizeof(fillers[0]));
        fillers[count++] = fd;
    }

    CHECK(net_client_send(&client, 1, 7, "request", 7).status == net_ok);
    NetSessionEvent event{};
    CHECK(net_client_poll(&client, 1, &event).status == net_ok && event.kind == net_session_none);
    bool deferred = false;
    for (;;) {
        wait_for(server.slots[id.slot].peer.socket, net_readable);
        const auto r = net_server_poll(&server, 1, &event);
        if (event.kind == net_session_message) {
            CHECK(r.status == net_ok && same_id(event.peer, id));
            break;
        }
        CHECK(r.status == net_ok);
        if (event.kind == net_session_accept_deferred) {
            CHECK(!deferred && !event.peer.generation && event.result.error == EMFILE);
            deferred = true;
        } else CHECK(event.kind == net_session_none);
    }
    CHECK(event.message.size == 7 && memcmp(event.message.data, "request", 7) == 0);
    CHECK(net_server_send(&server, id, 1, 8, "reply", 5).status == net_ok);
    const auto accepted = net_server_poll(&server, 1, &event);
    CHECK(accepted.status == net_ok);
    if (event.kind == net_session_accept_deferred) {
        CHECK(!deferred && !event.peer.generation && event.result.status == veingine::net::net_system_error &&
              event.result.error == EMFILE);
        deferred = true;
    } else CHECK(event.kind == net_session_none);
    CHECK(deferred);
    for (unsigned i = 0; i < 10; ++i)
        CHECK(net_server_poll(&server, 1, &event).status == net_ok && event.kind == net_session_none);
    do {
        wait_for(client.session.peer.socket, net_readable);
        CHECK(net_client_poll(&client, 1, &event).status == net_ok);
        CHECK(event.kind == net_session_none || event.kind == net_session_message);
    } while (event.kind == net_session_none);
    CHECK(event.message.type == 8 && event.message.size == 5 && memcmp(event.message.data, "reply", 5) == 0);

    for (size_t i = 0; i < count; ++i) close(fillers[i]);
    CHECK(setrlimit(RLIMIT_NOFILE, &original) == 0);
    // Capacity is again available, but retry is not attempted until the
    // configured monotonic deadline. The existing peer stays connected.
    CHECK(net_server_poll(&server, config.accept_retry_ms, &event).status == net_ok &&
          event.kind == net_session_none && net_server_peer_count(&server) == 1);
    CHECK(net_server_poll(&server, 1 + config.accept_retry_ms, &event).status == net_ok &&
          net_server_peer_count(&server) == 2);
    net_close(&server.listener); // actual invalid listener remains fatal
    CHECK(net_server_poll(&server, 2 + config.accept_retry_ms, &event).status == net_invalid);
    net_close(&pending);
    net_client_close(&client);
    net_server_close(&server);

    // Independent actual OS error, not merely an invalid sentinel. The
    // kernel reports EBADF when the descriptor has been closed behind the
    // server. This must not be classified as temporary admission pressure.
    NetServer broken{};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&broken, &address, 1, 1, config).status == net_ok);
    CHECK(close(broken.listener.fd) == 0);
    const auto fatal = net_server_poll(&broken, 1, &event);
    CHECK(fatal.status == veingine::net::net_system_error && fatal.error == EBADF &&
          event.kind == net_session_none && !broken.admission_delayed);
    broken.listener.fd = -1;
    net_server_close(&broken);
}

static void transport_identity_test() {
    NetServer a{}, b{};
    NetClient ca{}, cb{};
    NetAddress local{}, addr_a{}, addr_b{};
    const NetSessionConfig config{{32, 64}, 1, 1000, 1000};
    CHECK(net_address(&local, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&a, &local, 2, 1, config).status == net_ok);
    CHECK(net_server_open(&b, &local, 2, 1, config).status == net_ok);
    CHECK(net_local_address(a.listener, &addr_a).status == net_ok);
    CHECK(net_local_address(b.listener, &addr_b).status == net_ok);
    NetPeerId aid{}, bid{};
    session_pair(&a, &ca, config, &addr_a, &aid, 0);
    session_pair(&b, &cb, config, &addr_b, &bid, 0);
    CHECK(aid.slot == bid.slot && aid.generation != bid.generation);
    const uint64_t old_client_generation = ca.session.generation;
    CHECK(old_client_generation && old_client_generation != aid.generation &&
          old_client_generation != bid.generation && old_client_generation != cb.session.generation);
    CHECK(net_server_send(&a, bid, 1, 1, nullptr, 0).status == net_invalid);
    CHECK(net_server_disconnect(&b, aid, 1).status == net_invalid);
    CHECK(net_server_send(&b, {0, old_client_generation}, 1, 1, nullptr, 0).status == net_invalid);

    net_client_close(&ca);
    net_server_close(&a);
    CHECK(net_server_open(&a, &local, 2, 1, config).status == net_ok);
    CHECK(net_local_address(a.listener, &addr_a).status == net_ok);
    NetPeerId replacement{};
    session_pair(&a, &ca, config, &addr_a, &replacement, 1);
    CHECK(replacement.slot == aid.slot && replacement.generation > aid.generation &&
          replacement.generation > bid.generation && ca.session.generation > old_client_generation);
    CHECK(net_server_send(&a, aid, 1, 1, nullptr, 0).status == net_invalid);
    CHECK(net_server_disconnect(&a, aid, 2).status == net_invalid);
    CHECK(net_server_send(&a, replacement, 1, 1, nullptr, 0).status == net_ok);
    net_client_close(&ca);
    net_client_close(&cb);
    net_server_close(&a);
    net_server_close(&b);
}

static void explicit_secure_mode_test() {
    CHECK(veingine::net::net_tls_available()==bool(VEINGINE_EXPECT_TLS));
    NetServer server{}; NetClient client{}; NetAddress addr{};
    NetSessionConfig config{{32,64},1,1000,1000};
    config.security.mode=veingine::net::NetSecurityMode::tls;
    CHECK(net_address(&addr,"127.0.0.1",0).status==net_ok);
    CHECK(net_server_open(&server,&addr,1,1,config).status==net_invalid&&server.listener.fd<0&&!server.slots);
    CHECK(net_client_open(&client,&addr,config,0).status==net_invalid&&client.session.peer.socket.fd<0);
}
int main() {
    explicit_secure_mode_test();
    transport_identity_test();
    accept_exhaustion_test();
    saturated_shutdown_test();
    saturated_shutdown_draining_test();
    sessions_test();
    session_timeout_test();
    high_level_latency_test();
    slow_peer_test();
    puts("Session handshake, routing, shutdown, timeout and latency passed");
}
