#include "veingine/rpc/endpoint.hpp"
#include <arpa/inet.h>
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
using veingine::session::net_client_close;
using veingine::session::net_client_open;
using veingine::session::net_server_close;
using veingine::session::net_server_open;
using veingine::session::net_session_connected;
using veingine::rpc::Rpc;
using veingine::rpc::RpcCallId;
using veingine::rpc::RpcConfig;
using veingine::rpc::RpcEvent;
using veingine::rpc::RpcMethodId;
using veingine::rpc::rpc_call;
using veingine::rpc::rpc_close;
using veingine::rpc::rpc_none;
using veingine::rpc::rpc_open;
using veingine::rpc::rpc_poll;
using veingine::rpc::rpc_reply;
using veingine::rpc::rpc_request;
using veingine::rpc::rpc_response;
using veingine::rpc::rpc_session_event;
using veingine::rpc::rpc_success;

static void check(bool valid) {
    if (!valid) abort();
}

static uint64_t now_ms() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
    return uint64_t(t.tv_sec) * 1000 + uint64_t(t.tv_nsec) / 1000000;
}

int main() {
    NetServer server{};
    NetClient client{};
    NetAddress address{};
    Rpc server_rpc{}, client_rpc{};
    const NetSessionConfig net_config{{128, 512}, 1, 2000, 1000};
    const RpcMethodId echo{1};
    const RpcConfig rpc_config{5, 4, 32, 2000, &echo, 1};
    check(net_address(&address, "127.0.0.1", 0).status == net_ok);
    check(net_server_open(&server, &address, 2, 1, net_config).status == net_ok);
    check(net_local_address(server.listener, &address).status == net_ok);
    check(rpc_open(&server_rpc, &server, rpc_config).status == net_ok);
    check(net_client_open(&client, &address, net_config, now_ms()).status == net_ok);
    check(rpc_open(&client_rpc, &client, rpc_config).status == net_ok);

    Rpc* endpoints[]{&server_rpc, &client_rpc};
    RpcCallId calls[2]{};
    bool sent[2]{}, received[2]{};
    const uint64_t deadline = now_ms() + 5000;
    while ((!received[0] || !received[1]) && now_ms() < deadline) {
        for (unsigned i = 0; i < 2; ++i) {
            RpcEvent event{};
            check(rpc_poll(endpoints[i], now_ms(), &event).status == net_ok);
            if (event.kind == rpc_session_event) {
                if (i == 0 && event.session.kind == veingine::session::net_session_accept_deferred) continue;
                check(event.session.kind == net_session_connected);
                const uint32_t wire = htonl(100u + i);
                check(!sent[i]);
                check(rpc_call(endpoints[i], event.peer, echo, &wire, sizeof(wire),
                               now_ms(), 2000, &calls[i]).status == net_ok);
                sent[i] = true;
            } else if (event.kind == rpc_request) {
                check(event.method.value == echo.value && event.size == sizeof(uint32_t));
                // Application serialization is independent from the RPC transport.
                uint32_t wire{};
                memcpy(&wire, event.data, sizeof(wire));
                check(ntohl(wire) == 100u + (1u - i));
                check(rpc_reply(endpoints[i], event.peer, event.call, rpc_success,
                                &wire, sizeof(wire)).status == net_ok);
            } else if (event.kind == rpc_response) {
                check(!received[i] && event.call.value == calls[i].value &&
                      event.status == rpc_success && event.size == sizeof(uint32_t));
                uint32_t wire{};
                memcpy(&wire, event.data, sizeof(wire));
                check(ntohl(wire) == 100u + i);
                received[i] = true;
            } else check(event.kind == rpc_none);
        }
        usleep(1000);
    }
    check(received[0] && received[1]);
    rpc_close(&server_rpc);
    rpc_close(&client_rpc);
    net_client_close(&client);
    net_server_close(&server);
    puts("RPC bidirectional demo: both calls completed");
}
