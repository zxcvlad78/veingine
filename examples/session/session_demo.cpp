#include "veingine/session/server.hpp"
#include "veingine/session/client.hpp"
#include <arpa/inet.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

using veingine::net::NetAddress;
using veingine::net::net_address;
using veingine::net::net_local_address;
using veingine::net::net_ok;
using veingine::session::NetClient;
using veingine::session::NetServer;
using veingine::session::NetSessionConfig;
using veingine::session::NetSessionEvent;
using veingine::session::net_client_close;
using veingine::session::net_client_open;
using veingine::session::net_client_poll;
using veingine::session::net_client_send;
using veingine::session::net_server_close;
using veingine::session::net_server_open;
using veingine::session::net_server_peer_count;
using veingine::session::net_server_poll;
using veingine::session::net_server_send;
using veingine::session::net_server_shutdown;
using veingine::session::net_session_connected;
using veingine::session::net_session_accept_deferred;
using veingine::session::net_session_message;
using veingine::session::net_session_none;

static void check(bool valid) {
    if (!valid)
        abort();
}

static uint64_t now_ms() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
    return uint64_t(t.tv_sec) * 1000 + uint64_t(t.tv_nsec) / 1000000;
}

int main() {
    NetServer server{};
    NetClient clients[2]{};
    NetAddress bound{};
    NetSessionConfig config{{64, 256}, 1, 2000, 1000};
    check(net_address(&bound, "127.0.0.1", 0).status == net_ok);
    check(net_server_open(&server, &bound, 4, 2, config).status == net_ok);
    check(net_local_address(server.listener, &bound).status == net_ok);
    for (auto &client : clients)
        check(net_client_open(&client, &bound, config, now_ms()).status == net_ok);

    unsigned received = 0;
    bool sent[2]{}, echoed[2]{};
    const uint64_t deadline = now_ms() + 5000;
    while (received < 2 && now_ms() < deadline) {
        NetSessionEvent event{};
        check(net_server_poll(&server, now_ms(), &event).status == net_ok);
        if (event.kind == net_session_message) {
            check(event.message.channel == 1 && event.message.type == 1);
            check(event.message.size == sizeof(uint32_t));
            // Echo the opaque serialized payload only to the sender.
            check(net_server_send(&server, event.peer, 1, 2, event.message.data, event.message.size).status ==
                  net_ok);
        } else {
            check(event.kind == net_session_none || event.kind == net_session_connected ||
                  event.kind == net_session_accept_deferred);
        }
        for (unsigned i = 0; i < 2; ++i) {
            check(net_client_poll(&clients[i], now_ms(), &event).status == net_ok);
            if (event.kind == net_session_connected) {
                const uint32_t wire = htonl(i + 100);
                check(!sent[i]);
                check(net_client_send(&clients[i], 1, 1, &wire, sizeof(wire)).status == net_ok);
                sent[i] = true;
            } else if (event.kind == net_session_message) {
                uint32_t wire{};
                check(!echoed[i] && event.message.channel == 1 && event.message.type == 2);
                check(event.message.size == sizeof(wire));
                memcpy(&wire, event.message.data, sizeof(wire));
                check(ntohl(wire) == i + 100);
                echoed[i] = true;
                ++received;
            } else
                check(event.kind == net_session_none);
        }
        usleep(1000);
    }
    check(received == 2);
    check(net_server_shutdown(&server, now_ms()).status == net_ok);
    const uint64_t close_deadline = now_ms() + config.close_timeout_ms + 1000;
    while (net_server_peer_count(&server) && now_ms() < close_deadline) {
        NetSessionEvent event{};
        check(net_server_poll(&server, now_ms(), &event).status == net_ok);
        for (auto &client : clients)
            check(net_client_poll(&client, now_ms(), &event).status == net_ok);
        usleep(1000);
    }
    check(net_server_peer_count(&server) == 0);
    for (auto &client : clients)
        net_client_close(&client);
    net_server_close(&server);
    puts("two independent clients echoed");
}
