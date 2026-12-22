#include "veingine/rpc/endpoint.hpp"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

using veingine::net::NetAddress;
using veingine::net::net_address;
using veingine::net::net_backpressure;
using veingine::net::net_invalid;
using veingine::net::net_local_address;
using veingine::net::net_ok;
using veingine::net::net_protocol_error;
using veingine::session::NetClient;
using veingine::session::NetPeerId;
using veingine::session::NetServer;
using veingine::session::NetSessionConfig;
using veingine::session::net_client_close;
using veingine::session::net_client_open;
using veingine::session::net_client_send;
using veingine::session::net_server_close;
using veingine::session::net_server_open;
using veingine::session::net_server_send;
using veingine::session::net_session_connected;
using veingine::session::net_session_disconnected;
using veingine::session::net_session_message;
using veingine::rpc::Rpc;
using veingine::rpc::RpcCallId;
using veingine::rpc::RpcConfig;
using veingine::rpc::RpcEvent;
using veingine::rpc::RpcEventKind;
using veingine::rpc::RpcMethodId;
using veingine::rpc::rpc_application_error;
using veingine::rpc::rpc_busy;
using veingine::rpc::rpc_call;
using veingine::rpc::rpc_cancel;
using veingine::rpc::rpc_cancelled;
using veingine::rpc::rpc_close;
using veingine::rpc::rpc_disconnected;
using veingine::rpc::rpc_invalid_wire;
using veingine::rpc::rpc_method_not_found;
using veingine::rpc::rpc_none;
using veingine::rpc::rpc_open;
using veingine::rpc::rpc_orphan_response;
using veingine::rpc::rpc_overloaded;
using veingine::rpc::rpc_pending;
using veingine::rpc::rpc_poll;
using veingine::rpc::rpc_reply;
using veingine::rpc::rpc_request;
using veingine::rpc::rpc_response;
using veingine::rpc::rpc_session_event;
using veingine::rpc::rpc_success;
using veingine::rpc::rpc_timed_out;
using veingine::rpc::rpc_timeout;
using veingine::rpc::rpc_unknown_method;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); abort(); } } while (false)

static constexpr RpcMethodId echo{7}, fail{8};
static constexpr RpcMethodId methods[]{echo, fail};
static constexpr RpcConfig config{42, 2, 32, 50, methods, 2};
static constexpr NetSessionConfig net_config{{64, 128}, 1, 2000, 1000};

struct Fixture {
    NetServer server{};
    NetClient client[2]{};
    Rpc rpcs[3]{}; // server at index zero
    NetPeerId client_peer[2]{};
    NetPeerId server_peer[2]{};
};

static bool same(NetPeerId a, NetPeerId b) {
    return a.slot == b.slot && a.generation == b.generation;
}

static void open_fixture(Fixture* fixture) {
    NetAddress address{};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&fixture->server, &address, 4, 2, net_config).status == net_ok);
    CHECK(net_local_address(fixture->server.listener, &address).status == net_ok);
    CHECK(rpc_open(&fixture->rpcs[0], &fixture->server, config).status == net_ok);
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(net_client_open(&fixture->client[i], &address, net_config, 0).status == net_ok);
        CHECK(rpc_open(&fixture->rpcs[i+1], &fixture->client[i], config).status == net_ok);
        bool server_up = false, client_up = false;
        for (unsigned attempt = 0; attempt < 2000; ++attempt) {
            RpcEvent event{};
            CHECK(rpc_poll(&fixture->rpcs[0], 0, &event).status == net_ok);
            if (event.kind == rpc_session_event) {
                CHECK(event.session.kind == net_session_connected);
                fixture->server_peer[i] = event.peer;
                server_up = true;
            } else CHECK(event.kind == rpc_none);
            CHECK(rpc_poll(&fixture->rpcs[i+1], 0, &event).status == net_ok);
            if (event.kind == rpc_session_event) {
                CHECK(event.session.kind == net_session_connected);
                fixture->client_peer[i] = event.peer;
                client_up = true;
            } else CHECK(event.kind == rpc_none);
            if (server_up && client_up) break;
            usleep(1000);
        }
        CHECK(server_up && client_up);
    }
    CHECK(!same(fixture->server_peer[0], fixture->server_peer[1]));
}

static void close_fixture(Fixture* fixture) {
    for (auto& rpc : fixture->rpcs) rpc_close(&rpc);
    for (auto& client : fixture->client) net_client_close(&client);
    net_server_close(&fixture->server);
}

// Until a single expected event appears, all other endpoints are pumped.
// No unrelated events should appear during sequential tests.
static RpcEvent await(Fixture* fixture, unsigned endpoint, RpcEventKind kind, uint64_t now) {
    for (unsigned attempt = 0; attempt < 4000; ++attempt) {
        for (unsigned i = 0; i < 3; ++i) {
            RpcEvent event{};
            CHECK(rpc_poll(&fixture->rpcs[i], now, &event).status == net_ok);
            if (event.kind == rpc_none) continue;
            CHECK(i == endpoint && event.kind == kind);
            return event;
        }
        usleep(100);
    }
    CHECK(false);
    return {};
}

static void bidirectional_test() {
    Fixture fixture{};
    open_fixture(&fixture);
    RpcCallId calls[3]{};
    const uint8_t payloads[3]{11, 12, 13};
    CHECK(rpc_call(&fixture.rpcs[1], fixture.client_peer[0], echo, &payloads[0], 1, 1, 100, &calls[0]).status == net_ok);
    CHECK(rpc_call(&fixture.rpcs[2], fixture.client_peer[1], echo, &payloads[1], 1, 1, 100, &calls[1]).status == net_ok);
    CHECK(rpc_call(&fixture.rpcs[0], fixture.server_peer[0], fail, &payloads[2], 1, 1, 100, &calls[2]).status == net_ok);
    CHECK(calls[0].value == calls[1].value); // request IDs are scoped by sender/peer
    unsigned requests = 0, responses = 0;
    for (unsigned attempt = 0; attempt < 4000 && responses != 3; ++attempt) {
        for (unsigned i = 0; i < 3; ++i) {
            RpcEvent event{};
            CHECK(rpc_poll(&fixture.rpcs[i], 1, &event).status == net_ok);
            if (event.kind == rpc_request) {
                CHECK(event.size == 1);
                ++requests;
                if (i == 0) {
                    const unsigned j = same(event.peer, fixture.server_peer[0]) ? 0u : 1u;
                    CHECK(same(event.peer, fixture.server_peer[j]) && event.data[0] == payloads[j]);
                    CHECK(rpc_reply(&fixture.rpcs[i], event.peer, event.call, rpc_success,
                                    event.data, event.size).status == net_ok);
                } else {
                    CHECK(i == 1 && event.method.value == fail.value && event.data[0] == payloads[2]);
                    CHECK(rpc_reply(&fixture.rpcs[i], event.peer, event.call, rpc_application_error,
                                    event.data, event.size).status == net_ok);
                }
            } else if (event.kind == rpc_response) {
                const unsigned expected = i ? i - 1 : 2;
                CHECK(event.call.value == calls[expected].value && event.data[0] == payloads[expected] &&
                      event.size == 1 && event.status == (i ? rpc_success : rpc_application_error));
                ++responses;
            } else CHECK(event.kind == rpc_none);
        }
        usleep(100);
    }
    CHECK(requests == 3 && responses == 3);
    for (auto& rpc : fixture.rpcs) CHECK(!rpc_pending(&rpc, true) && !rpc_pending(&rpc, false));
    close_fixture(&fixture);
}

static void error_timeout_cancel_test() {
    Fixture fixture{};
    open_fixture(&fixture);
    RpcCallId call{};
    Rpc& client = fixture.rpcs[1];
    Rpc& server = fixture.rpcs[0];
    NetPeerId peer = fixture.client_peer[0];
    CHECK(rpc_call(&client, peer, {999}, nullptr, 0, 1, 100, &call).status == net_ok);
    RpcEvent event = await(&fixture, 0, rpc_unknown_method, 1);
    CHECK(event.call.value == call.value && event.status == rpc_method_not_found);
    event = await(&fixture, 1, rpc_response, 1);
    CHECK(event.status == rpc_method_not_found && event.call.value == call.value);
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 2, 100, &call).status == net_ok);
    event = await(&fixture, 0, rpc_request, 2);
    CHECK(rpc_cancel(&client, peer, call).status == net_ok);
    event = await(&fixture, 0, rpc_cancelled, 2);
    CHECK(event.call.value == call.value && !rpc_pending(&server, true));
    CHECK(rpc_reply(&server, event.peer, event.call, rpc_success, nullptr, 0).status == net_invalid);
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 3, 10, &call).status == net_ok);
    event = await(&fixture, 0, rpc_request, 3);
    event = await(&fixture, 1, rpc_timeout, 13);
    CHECK(event.call.value == call.value && !rpc_pending(&client, false));
    event = await(&fixture, 0, rpc_cancelled, 13);
    CHECK(event.call.value == call.value);
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 20, 200, &call).status == net_ok);
    event = await(&fixture, 0, rpc_request, 20);
    event = await(&fixture, 0, rpc_timeout, 70);
    CHECK(event.incoming && event.call.value == call.value);
    event = await(&fixture, 1, rpc_response, 70);
    CHECK(event.status == rpc_timed_out && event.call.value == call.value);
    close_fixture(&fixture);
}

static void wire_and_bounds_test() {
    Fixture fixture{};
    open_fixture(&fixture);
    RpcCallId call{}, second{}, third{};
    Rpc& client = fixture.rpcs[1];
    Rpc& server = fixture.rpcs[0];
    NetPeerId peer = fixture.client_peer[0];
    CHECK(rpc_call(&client, peer, echo, nullptr, 1, 1, 100, &call).status == net_invalid);
    CHECK(rpc_call(&client, peer, {0}, nullptr, 0, 1, 100, &call).status == net_invalid);
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 1, 0, &call).status == net_invalid);
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 1, 100, &call).status == net_ok);
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 1, 100, &second).status == net_ok);
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 1, 100, &third).status == net_backpressure);
    RpcEvent event = await(&fixture, 0, rpc_request, 1);
    CHECK(event.call.value == call.value);
    event = await(&fixture, 0, rpc_request, 1);
    CHECK(event.call.value == second.value);
    CHECK(rpc_pending(&server, true) == 2);
    CHECK(rpc_call(&fixture.rpcs[2], fixture.client_peer[1], echo, nullptr, 0, 1, 100, &third).status == net_ok);
    event = await(&fixture, 0, rpc_overloaded, 1);
    CHECK(event.status == rpc_busy && event.transport.status == net_ok);
    event = await(&fixture, 2, rpc_response, 1);
    CHECK(event.call.value == third.value && event.status == rpc_busy);
    CHECK(rpc_reply(&server, fixture.server_peer[0], call, rpc_success, nullptr, 0).status == net_ok);
    event = await(&fixture, 1, rpc_response, 1);
    CHECK(event.call.value == call.value);
    // Duplicate wire response: accepted once, duplicate must never complete another call.
    uint8_t wire[12]{};
    wire[7] = static_cast<uint8_t>(call.value);
    CHECK(net_server_send(&fixture.server, fixture.server_peer[0], config.channel, 2, wire, sizeof(wire)).status == net_ok);
    event = await(&fixture, 1, rpc_orphan_response, 1);
    CHECK(event.call.value == call.value && rpc_pending(&client, false) == 1);
    wire[7] = 0;
    CHECK(net_server_send(&fixture.server, fixture.server_peer[0], config.channel, 2, wire, sizeof(wire)).status == net_ok);
    event = await(&fixture, 1, rpc_invalid_wire, 1);
    CHECK(event.transport.status == net_protocol_error);
    // Duplicate inbound request ID from the same peer.
    wire[7] = static_cast<uint8_t>(call.value);
    wire[11] = static_cast<uint8_t>(echo.value);
    CHECK(net_client_send(&fixture.client[0], config.channel, 1, wire, sizeof(wire)).status == net_ok);
    event = await(&fixture, 0, rpc_invalid_wire, 1);
    CHECK(event.transport.status == net_protocol_error);
    // Wire response from a different peer cannot hijack a server-originated call.
    RpcCallId outbound{};
    CHECK(rpc_call(&server, fixture.server_peer[0], echo, nullptr, 0, 1, 100, &outbound).status == net_ok);
    event = await(&fixture, 1, rpc_request, 1);
    memset(wire, 0, sizeof(wire));
    wire[7] = static_cast<uint8_t>(outbound.value);
    CHECK(net_client_send(&fixture.client[1], config.channel, 2, wire, sizeof(wire)).status == net_ok);
    event = await(&fixture, 0, rpc_orphan_response, 1);
    CHECK(rpc_pending(&server, false) == 1);
    CHECK(rpc_reply(&client, peer, outbound, rpc_success, nullptr, 0).status == net_ok);
    event = await(&fixture, 0, rpc_response, 1);
    CHECK(same(event.peer, fixture.server_peer[0]) && event.call.value == outbound.value);
    // Non-RPC channels pass through untouched.
    CHECK(net_server_send(&fixture.server, fixture.server_peer[1], 9, 3, "x", 1).status == net_ok);
    event = await(&fixture, 2, rpc_session_event, 1);
    CHECK(event.session.kind == net_session_message && event.session.message.channel == 9 &&
          event.session.message.size == 1 && *event.session.message.data == 'x');
    close_fixture(&fixture);
}

static void transport_backpressure_test() {
    Fixture fixture{};
    open_fixture(&fixture);
    Rpc& client = fixture.rpcs[1];
    Rpc& server = fixture.rpcs[0];
    const NetPeerId peer = fixture.client_peer[0];
    uint8_t bytes[64]{};
    // Queue unrelated data to leave space for only one maximum-sized RPC.
    CHECK(net_client_send(&fixture.client[0], 9, 1, bytes, 64).status == net_ok);
    RpcCallId first{}, rejected{777};
    CHECK(rpc_call(&client, peer, echo, bytes, 32, 1, 100, &first).status == net_ok);
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 1, 100, &rejected).status == net_backpressure);
    CHECK(rejected.value == 777 && rpc_pending(&client, false) == 1);
    RpcEvent event = await(&fixture, 0, rpc_session_event, 1);
    CHECK(event.session.message.channel == 9 && event.session.message.size == 64);
    event = await(&fixture, 0, rpc_request, 1);
    CHECK(event.call.value == first.value);
    const NetPeerId server_peer = event.peer;
    // Fill server transport too. A response must fail atomically and retain the request.
    CHECK(net_server_send(&fixture.server, server_peer, 9, 1, bytes, 64).status == net_ok);
    CHECK(net_server_send(&fixture.server, server_peer, 9, 2, bytes, 48).status == net_ok);
    CHECK(rpc_reply(&server, server_peer, first, rpc_success, bytes, 32).status == net_backpressure);
    CHECK(rpc_pending(&server, true) == 1);
    event = await(&fixture, 1, rpc_session_event, 1);
    CHECK(event.session.message.channel == 9 && event.session.message.type == 1);
    event = await(&fixture, 1, rpc_session_event, 1);
    CHECK(event.session.message.channel == 9 && event.session.message.type == 2);
    CHECK(rpc_reply(&server, server_peer, first, rpc_success, bytes, 32).status == net_ok);
    event = await(&fixture, 1, rpc_response, 1);
    CHECK(event.call.value == first.value && event.size == 32);
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 1, 100, &rejected).status == net_ok);
    CHECK(rejected.value == first.value + 1);
    close_fixture(&fixture);
}

static void disconnect_test() {
    Fixture fixture{};
    open_fixture(&fixture);
    RpcCallId call{};
    CHECK(rpc_call(&fixture.rpcs[0], fixture.server_peer[0], echo, nullptr, 0, 1, 100, &call).status == net_ok);
    RpcEvent event = await(&fixture, 1, rpc_request, 1);
    RpcCallId inbound{};
    CHECK(rpc_call(&fixture.rpcs[1], fixture.client_peer[0], echo, nullptr, 0, 1, 100, &inbound).status == net_ok);
    event = await(&fixture, 0, rpc_request, 1);
    CHECK(event.call.value == inbound.value && event.incoming);
    net_client_close(&fixture.client[0]); // abrupt local disappearance; peer receives EOF
    event = await(&fixture, 0, rpc_session_event, 1);
    CHECK(event.session.kind == net_session_disconnected && same(event.peer, fixture.server_peer[0]));
    event = await(&fixture, 0, rpc_disconnected, 1);
    CHECK(event.call.value == call.value && !event.incoming && !rpc_pending(&fixture.rpcs[0], false));
    event = await(&fixture, 0, rpc_disconnected, 1);
    CHECK(event.call.value == inbound.value && event.incoming && !rpc_pending(&fixture.rpcs[0], true));
    close_fixture(&fixture);
}

static uint64_t ns() {
    timespec t{};
    CHECK(clock_gettime(CLOCK_MONOTONIC, &t) == 0);
    return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
}

static int compare(const void* a, const void* b) {
    const auto x = *static_cast<const uint64_t*>(a), y = *static_cast<const uint64_t*>(b);
    return (x > y) - (x < y);
}

static void benchmark() {
    Fixture fixture{};
    open_fixture(&fixture);
    uint64_t times[256]{};
    for (uint32_t i = 0; i < 288; ++i) {
        const uint64_t start = ns();
        RpcCallId call{};
        CHECK(rpc_call(&fixture.rpcs[1], fixture.client_peer[0], echo, &i, sizeof(i), 1, 100, &call).status == net_ok);
        bool complete = false;
        for (unsigned attempt = 0; attempt < 5000 && !complete; ++attempt) {
            RpcEvent event{};
            CHECK(rpc_poll(&fixture.rpcs[0], 1, &event).status == net_ok);
            if (event.kind == rpc_request) {
                CHECK(event.size == sizeof(i) && memcmp(event.data, &i, sizeof(i)) == 0);
                CHECK(rpc_reply(&fixture.rpcs[0], event.peer, event.call, rpc_success,
                                event.data, event.size).status == net_ok);
            } else CHECK(event.kind == rpc_none);
            CHECK(rpc_poll(&fixture.rpcs[1], 1, &event).status == net_ok);
            if (event.kind == rpc_response) {
                CHECK(event.call.value == call.value && event.size == sizeof(i) && memcmp(event.data, &i, sizeof(i)) == 0);
                complete = true;
            } else CHECK(event.kind == rpc_none);
            if (attempt > 32 && !complete) usleep(100);
        }
        CHECK(complete);
        if (i >= 32) times[i - 32] = ns() - start;
    }
    qsort(times, 256, sizeof(uint64_t), compare);
    printf("RPC loopback RTT 256 samples p50 %.3f us p95 %.3f us p99 %.3f us max %.3f us\n",
           times[127]/1000.0, times[243]/1000.0, times[253]/1000.0, times[255]/1000.0);
    close_fixture(&fixture);
}

int main() {
    bidirectional_test();
    error_timeout_cancel_test();
    wire_and_bounds_test();
    transport_backpressure_test();
    disconnect_test();
    benchmark();
    puts("RPC bidirectional requests, errors, bounded slots, cancellation, timeout, isolation and wire validation passed");
}
