#include "veingine/rpc/endpoint.hpp"
#include "veingine/rpc/typed.hpp"
#include "../src/rpc_internal.hpp"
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

static void open_fixture(Fixture* fixture, RpcConfig rpc_config = config) {
    NetAddress address{};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&fixture->server, &address, 4, 2, net_config).status == net_ok);
    CHECK(net_local_address(fixture->server.listener, &address).status == net_ok);
    CHECK(rpc_open(&fixture->rpcs[0], &fixture->server, rpc_config).status == net_ok);
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(net_client_open(&fixture->client[i], &address, net_config, 0).status == net_ok);
        CHECK(rpc_open(&fixture->rpcs[i+1], &fixture->client[i], rpc_config).status == net_ok);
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

static void exclusive_poll_owner_test() {
    NetServer server{};
    NetClient client{};
    NetAddress address{};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&server, &address, 2, 1, net_config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    Rpc first{}, second{};
    CHECK(rpc_open(&first, &server, config).status == net_ok);
    CHECK(rpc_open(&second, &server, config).status == net_invalid);
    veingine::session::NetSessionEvent session_event{};
    const uint8_t sentinel = 7;
    session_event.kind = net_session_message;
    session_event.message = {1, 2, &sentinel, 1};
    CHECK(veingine::session::net_server_poll(&server, 0, &session_event).status == net_invalid);
    CHECK(session_event.kind == veingine::session::net_session_none && !session_event.message.data);
    RpcEvent rpc_event{};
    rpc_event.kind = rpc_response;
    rpc_event.data = &sentinel;
    rpc_event.size = 1;
    CHECK(rpc_poll(&second, 0, &rpc_event).status == net_invalid);
    CHECK(rpc_event.kind == rpc_none && !rpc_event.data && !rpc_event.size);
    rpc_close(&second);
    CHECK(server.poll_owner == &first);
    rpc_close(&first);
    CHECK(!server.poll_owner && rpc_open(&second, &server, config).status == net_ok);
    CHECK(net_client_open(&client, &address, net_config, 0).status == net_ok);
    Rpc client_rpc{}, duplicate{};
    CHECK(rpc_open(&client_rpc, &client, config).status == net_ok);
    CHECK(rpc_open(&duplicate, &client, config).status == net_invalid);
    session_event.kind = net_session_message;
    session_event.message = {1, 2, &sentinel, 1};
    CHECK(veingine::session::net_client_poll(&client, 0, &session_event).status == net_invalid);
    CHECK(session_event.kind == veingine::session::net_session_none && !session_event.message.data);
    rpc_close(&duplicate);
    CHECK(client.poll_owner == &client_rpc);
    // Closed transports remain borrowed until RPC closes; re-opening cannot silently replace them.
    net_client_close(&client);
    CHECK(net_client_open(&client, &address, net_config, 0).status == net_invalid);
    net_server_close(&server);
    CHECK(net_server_open(&server, &address, 2, 1, net_config).status == net_invalid);
    rpc_close(&client_rpc);
    rpc_close(&second);
    CHECK(!client.poll_owner && !server.poll_owner);
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&server, &address, 2, 1, net_config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    CHECK(net_client_open(&client, &address, net_config, 0).status == net_ok);
    CHECK(rpc_open(&first, &server, config).status == net_ok);
    CHECK(rpc_open(&client_rpc, &client, config).status == net_ok);
    rpc_close(&first);
    rpc_close(&client_rpc);
    net_client_close(&client);
    net_server_close(&server);
}

static void pre_handshake_close_test() {
    NetServer server{};
    NetClient client{};
    NetAddress address{};
    CHECK(net_address(&address, "127.0.0.1", 0).status == net_ok);
    CHECK(net_server_open(&server, &address, 2, 1, net_config).status == net_ok);
    CHECK(net_local_address(server.listener, &address).status == net_ok);
    CHECK(net_client_open(&client, &address, net_config, 0).status == net_ok);
    Rpc rpc{};
    CHECK(rpc_open(&rpc, &client, config).status == net_ok);
    const NetPeerId attempted{0, client.session.generation};
    RpcCallId call{};
    // Remembering the transport identity must not permit application calls before welcome.
    CHECK(rpc_call(&rpc, attempted, echo, nullptr, 0, 0, 100, &call).status == net_invalid);
    net_client_close(&client);
    RpcEvent event{};
    CHECK(rpc_poll(&rpc, 0, &event).status == net_ok);
    CHECK(event.kind == rpc_session_event && event.session.kind == net_session_disconnected);
    CHECK(same(event.peer, attempted) && same(event.session.peer, attempted));
    CHECK(!rpc_pending(&rpc, true) && !rpc_pending(&rpc, false));
    CHECK(rpc_poll(&rpc, 0, &event).status == net_ok && event.kind == rpc_none);
    rpc_close(&rpc);

    // A genuine handshake terminal event must not produce an artificial second close.
    CHECK(net_client_open(&client, &address, net_config, 0).status == net_ok);
    CHECK(rpc_open(&rpc, &client, config).status == net_ok);
    const NetPeerId timed_out{0, client.session.generation};
    CHECK(rpc_poll(&rpc, net_config.handshake_timeout_ms, &event).status == net_ok);
    CHECK(event.kind == rpc_session_event && event.session.kind == veingine::session::net_session_timeout);
    CHECK(same(event.peer, timed_out));
    CHECK(rpc_poll(&rpc, net_config.handshake_timeout_ms, &event).status == net_ok && event.kind == rpc_none);
    rpc_close(&rpc);
    net_server_close(&server);
}

static void stale_transport_identity_test() {
    Fixture first{}, second{};
    open_fixture(&first);
    open_fixture(&second);
    const NetPeerId old_server = first.server_peer[0], old_client = first.client_peer[0];
    CHECK(old_client.generation == first.client[0].session.generation);
    CHECK(second.client_peer[0].generation == second.client[0].session.generation);
    RpcCallId rejected{999};
    CHECK(rpc_call(&second.rpcs[0], old_server, echo, nullptr, 0, 1, 100, &rejected).status == net_invalid);
    CHECK(rpc_call(&second.rpcs[1], old_client, echo, nullptr, 0, 1, 100, &rejected).status == net_invalid);
    CHECK(rejected.value == 999);
    close_fixture(&first);
    open_fixture(&first);
    CHECK(first.server_peer[0].generation != old_server.generation &&
          first.client_peer[0].generation != old_client.generation);
    CHECK(rpc_call(&first.rpcs[0], old_server, echo, nullptr, 0, 1, 100, &rejected).status == net_invalid);
    CHECK(rpc_call(&first.rpcs[1], old_client, echo, nullptr, 0, 1, 100, &rejected).status == net_invalid);
    CHECK(rejected.value == 999);
    CHECK(rpc_call(&first.rpcs[1], first.client_peer[0], echo, nullptr, 0, 1, 100, &rejected).status == net_ok);
    close_fixture(&first);
    close_fixture(&second);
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
    CHECK(net_server_send(&fixture.server, fixture.server_peer[0], config.channel, 2, wire, 11).status == net_ok);
    event = await(&fixture, 1, rpc_invalid_wire, 1);
    CHECK(event.transport.status == net_protocol_error);
    wire[7] = static_cast<uint8_t>(second.value);
    wire[11] = 255; // invalid response status
    CHECK(net_server_send(&fixture.server, fixture.server_peer[0], config.channel, 2, wire, sizeof(wire)).status == net_ok);
    event = await(&fixture, 1, rpc_invalid_wire, 1);
    CHECK(event.transport.status == net_protocol_error && rpc_pending(&client, false) == 1);
    CHECK(net_server_send(&fixture.server, fixture.server_peer[0], config.channel, 3, wire, sizeof(wire)).status == net_ok);
    event = await(&fixture, 1, rpc_invalid_wire, 1);
    CHECK(event.transport.status == net_protocol_error);
    CHECK(net_server_send(&fixture.server, fixture.server_peer[0], config.channel, 99, wire, sizeof(wire)).status == net_ok);
    event = await(&fixture, 1, rpc_invalid_wire, 1);
    CHECK(event.transport.status == net_protocol_error && rpc_pending(&client, false) == 1);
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

static void typed_rejection_backpressure_test() {
    namespace d=veingine::rpc::detail;
    Fixture fixture{};
    open_fixture(&fixture);
    Rpc& client=fixture.rpcs[1];Rpc& server=fixture.rpcs[0];
    RpcCallId call{};
    CHECK(rpc_call(&client,fixture.client_peer[0],echo,nullptr,0,1,100,&call).status==net_ok);
    auto event=await(&fixture,0,rpc_request,1);
    const auto peer=event.peer;
    uint8_t bytes[64]{};
    CHECK(net_server_send(&fixture.server,peer,9,1,bytes,64).status==net_ok);
    CHECK(net_server_send(&fixture.server,peer,9,2,bytes,48).status==net_ok);
    CHECK(d::rpc_reject_typed(&server,peer,call,fail).status==net_invalid);
    CHECK(d::rpc_reject_typed(&server,peer,call,echo).status==net_backpressure);
    CHECK(rpc_pending(&server,true)==1);
    CHECK(!d::rpc_admit_typed(&server,peer,call,echo));
    CHECK(rpc_reply(&server,peer,call,rpc_success,nullptr,0).status==net_invalid);
    event=await(&fixture,1,rpc_session_event,1);
    CHECK(event.session.message.channel==9&&event.session.message.type==1);
    event=await(&fixture,1,rpc_session_event,1);
    CHECK(event.session.message.channel==9&&event.session.message.type==2);
    event=await(&fixture,1,rpc_response,2);
    CHECK(event.call.value==call.value&&event.status==rpc_application_error&&!event.size);
    CHECK(!rpc_pending(&client,false)&&!rpc_pending(&server,true));
    close_fixture(&fixture);
}

static void cancel_backpressure_test() {
    Fixture fixture{};
    open_fixture(&fixture);
    Rpc& client = fixture.rpcs[1];
    RpcCallId call{};
    const NetPeerId peer = fixture.client_peer[0];
    CHECK(rpc_call(&client, peer, echo, nullptr, 0, 1, 100, &call).status == net_ok);
    RpcEvent event = await(&fixture, 0, rpc_request, 1);
    CHECK(event.call.value == call.value);
    uint8_t bytes[64]{};
    CHECK(net_client_send(&fixture.client[0], 9, 1, bytes, 64).status == net_ok);
    CHECK(net_client_send(&fixture.client[0], 9, 2, bytes, 48).status == net_ok);
    CHECK(rpc_cancel(&client, peer, call).status == net_backpressure && rpc_pending(&client, false) == 1);
    event = await(&fixture, 0, rpc_session_event, 1);
    CHECK(event.session.message.channel == 9 && event.session.message.type == 1);
    event = await(&fixture, 0, rpc_session_event, 1);
    CHECK(event.session.message.channel == 9 && event.session.message.type == 2);
    CHECK(rpc_cancel(&client, peer, call).status == net_ok && rpc_pending(&client, false) == 0);
    event = await(&fixture, 0, rpc_cancelled, 1);
    CHECK(event.call.value == call.value && rpc_pending(&fixture.rpcs[0], true) == 0);
    close_fixture(&fixture);
}

static void direct_server_close_test() {
    Fixture fixture{};
    open_fixture(&fixture);
    RpcCallId call{};
    CHECK(rpc_call(&fixture.rpcs[0], fixture.server_peer[0], echo, nullptr, 0, 1, 100, &call).status == net_ok);
    RpcEvent event = await(&fixture, 1, rpc_request, 1);
    CHECK(event.call.value == call.value);
    net_server_close(&fixture.server);
    bool down[2]{}, pending_down = false;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        CHECK(rpc_poll(&fixture.rpcs[0], 1, &event).status == net_ok);
        if (event.kind == rpc_session_event) {
            CHECK(event.session.kind == net_session_disconnected);
            const unsigned i = same(event.peer, fixture.server_peer[0]) ? 0u : 1u;
            CHECK(same(event.peer, fixture.server_peer[i]) && !down[i]);
            down[i] = true;
        } else if (event.kind == rpc_disconnected) {
            CHECK(!pending_down && !event.incoming && event.call.value == call.value);
            pending_down = true;
        } else CHECK(event.kind == rpc_none);
    }
    CHECK(down[0] && down[1] && pending_down && !rpc_pending(&fixture.rpcs[0], false));
    close_fixture(&fixture);
}

static void sparse_slot_churn_test() {
    Fixture fixture{};
    RpcConfig sparse = config;
    sparse.max_calls = 4096;
    open_fixture(&fixture, sparse);
    Rpc& client = fixture.rpcs[1];
    Rpc& server = fixture.rpcs[0];
    const NetPeerId client_peer = fixture.client_peer[0], server_peer = fixture.server_peer[0];
    for (unsigned repeat = 0; repeat < 32; ++repeat) {
        RpcCallId calls[3]{};
        for (auto& call : calls)
            CHECK(rpc_call(&client, client_peer, echo, nullptr, 0, 1, 100, &call).status == net_ok);
        for (const auto& call : calls) {
            const RpcEvent event = await(&fixture, 0, rpc_request, 1);
            CHECK(event.call.value == call.value && same(event.peer, server_peer));
        }
        CHECK(rpc_pending(&client, false) == 3 && rpc_pending(&server, true) == 3);
        // Remove a middle entry, then its first and swapped-tail neighbours using IDs.
        CHECK(rpc_reply(&server, server_peer, calls[1], rpc_success, nullptr, 0).status == net_ok);
        RpcEvent event = await(&fixture, 1, rpc_response, 1);
        CHECK(event.call.value == calls[1].value);
        CHECK(rpc_pending(&client, false) == 2 && rpc_pending(&server, true) == 2);
        CHECK(rpc_cancel(&client, client_peer, calls[0]).status == net_ok);
        event = await(&fixture, 0, rpc_cancelled, 1);
        CHECK(event.call.value == calls[0].value);
        CHECK(rpc_pending(&client, false) == 1 && rpc_pending(&server, true) == 1);
        CHECK(rpc_reply(&server, server_peer, calls[2], rpc_success, nullptr, 0).status == net_ok);
        event = await(&fixture, 1, rpc_response, 1);
        CHECK(event.call.value == calls[2].value);
        CHECK(rpc_pending(&client, false) == 0 && rpc_pending(&server, true) == 0);
        CHECK(rpc_reply(&server, server_peer, calls[1], rpc_success, nullptr, 0).status == net_invalid);
    }
    for (unsigned i = 0; i < 128; ++i) {
        RpcEvent event{};
        CHECK(rpc_poll(&server, 1, &event).status == net_ok && event.kind == rpc_none);
        CHECK(rpc_poll(&client, 1, &event).status == net_ok && event.kind == rpc_none);
    }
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
    bool session_down[2]{}, outgoing_down[2]{}, incoming_down[2]{};
    for (unsigned attempt = 0; attempt < 4000; ++attempt) {
        for (unsigned i = 0; i < 2; ++i) {
            CHECK(rpc_poll(&fixture.rpcs[i], 1, &event).status == net_ok);
            if (event.kind == rpc_none)
                continue;
            const NetPeerId expected_peer = i ? fixture.client_peer[0] : fixture.server_peer[0];
            CHECK(same(event.peer, expected_peer));
            if (event.kind == rpc_session_event) {
                CHECK(!session_down[i] && event.session.kind == net_session_disconnected);
                session_down[i] = true;
            } else {
                CHECK(event.kind == rpc_disconnected && session_down[i]);
                if (event.incoming) {
                    CHECK(!incoming_down[i] && event.call.value == (i ? call.value : inbound.value));
                    incoming_down[i] = true;
                } else {
                    CHECK(!outgoing_down[i] && event.call.value == (i ? inbound.value : call.value));
                    outgoing_down[i] = true;
                }
            }
        }
        if (session_down[0] && session_down[1] && outgoing_down[0] && outgoing_down[1] &&
            incoming_down[0] && incoming_down[1])
            break;
        usleep(100);
    }
    for (unsigned i = 0; i < 2; ++i) {
        CHECK(session_down[i] && outgoing_down[i] && incoming_down[i]);
        CHECK(!rpc_pending(&fixture.rpcs[i], true) && !rpc_pending(&fixture.rpcs[i], false));
    }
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

static void idle_capacity_benchmark() {
    Fixture small{}, large{};
    RpcConfig sparse = config;
    sparse.max_calls = 4096;
    open_fixture(&small);
    open_fixture(&large, sparse);
    uint64_t times[2][128]{};
    Fixture* fixtures[]{&small, &large};
    for (unsigned sample = 0; sample < 144; ++sample) {
        for (unsigned step = 0; step < 2; ++step) {
            const unsigned mode = (sample + step) % 2;
            RpcEvent event{};
            const uint64_t start = ns();
            for (unsigned poll = 0; poll < 32; ++poll) {
                CHECK(rpc_poll(&fixtures[mode]->rpcs[0], 1, &event).status == net_ok &&
                      event.kind == rpc_none);
                CHECK(rpc_pending(&fixtures[mode]->rpcs[0], false) == 0);
            }
            const uint64_t elapsed = ns() - start;
            if (sample >= 16) times[mode][sample - 16] = elapsed;
        }
    }
    for (unsigned mode = 0; mode < 2; ++mode) {
        qsort(times[mode], 128, sizeof(uint64_t), compare);
        printf("RPC idle capacity %u: p50 %.3f us, p95 %.3f us per poll + pending count\n",
               fixtures[mode]->rpcs[0].config.max_calls, times[mode][63] / 32000.0,
               times[mode][121] / 32000.0);
    }
    close_fixture(&small);
    close_fixture(&large);
}

namespace typed_test {
namespace r=veingine::rpc;
namespace sc=veingine::schema;
struct alignas(64) Request {uint32_t count;};
struct alignas(64) Response {uint64_t total;};
bool positive(const void *p){return p&&uintptr_t(p)%alignof(Request)==0&&static_cast<const Request *>(p)->count>0;}
constexpr sc::Property request_fields[]{{"count","Count",sc::PropertyType::u32,offsetof(Request,count),0}};
constexpr sc::Property response_fields[]{{"total","Total",sc::PropertyType::u64,offsetof(Response,total),0}};
constexpr sc::Schema request{"gather.request","Request",request_fields,nullptr,{sizeof(Request),alignof(Request),veingine::ecs::ECS_ARCHETYPE},1,false,positive};
constexpr sc::Schema response{"gather.response","Response",response_fields,nullptr,{sizeof(Response),alignof(Response),veingine::ecs::ECS_ARCHETYPE},1,false};
struct Policy {
    r::TypedMethods *methods{};
    Rpc *endpoint{};
    NetPeerId granted{};
    uint32_t calls{};
    bool throw_now{};
};
bool authorize(void *opaque,NetPeerId peer,const r::MethodSchema &method,const void *value){
    auto &policy=*static_cast<Policy *>(opaque);++policy.calls;
    CHECK(method.access==17&&value);
    const auto count=static_cast<const Request *>(value)->count;
    // Accidental reentry cannot invalidate the decoded native scratch or live slot.
    r::TypedEvent typed{};RpcEvent raw{};RpcCallId call{999};
    CHECK(r::typed_poll(policy.methods,policy.endpoint,1,&typed).status==net_invalid);
    CHECK(r::rpc_poll(policy.endpoint,1,&raw).status==net_invalid);
    CHECK(r::rpc_call(policy.endpoint,peer,{1},nullptr,0,1,100,&call).status==net_invalid&&call.value==999);
    CHECK(r::rpc_reply(policy.endpoint,peer,{1},rpc_success,nullptr,0).status==net_invalid);
    CHECK(r::rpc_cancel(policy.endpoint,peer,{1}).status==net_invalid);
    r::typed_clear_sensitive(policy.methods,policy.endpoint);
    r::rpc_close(policy.endpoint);r::typed_methods_destroy(policy.methods);
    CHECK(static_cast<const Request *>(value)->count==count);
    if(policy.throw_now)throw 1;
    return same(peer,policy.granted)&&count<=8;
}
void verify(veingine::net::NetSecurity server_security={},veingine::net::NetSecurity client_security={}){
    const r::MethodSchema server_methods[]{{"gather",&request,&response,r::Direction::client_to_server,17},{"another",&request,&response,r::Direction::both,17}};
    const r::MethodSchema client_methods[]{{"another",&request,&response,r::Direction::both,23},{"gather",&request,&response,r::Direction::client_to_server}};
    Policy policy{};
    auto *sm=r::typed_methods_create(server_methods,2,64,64,{authorize,&policy}),*cm=r::typed_methods_create(client_methods,2,64,64);
    CHECK(sm&&cm&&r::typed_methods_wire_bytes(sm)==16);
    r::RpcConfig scfg{5,4,64,2000,nullptr,0},ccfg=scfg;
    CHECK(r::typed_methods_config(sm,&scfg)&&r::typed_methods_config(cm,&ccfg));
    NetServer server{};NetClient client{};NetAddress address{};Rpc sr{},cr{};
    policy.methods=sm;policy.endpoint=&sr;
    NetSessionConfig server_config{{128,256},1,2000,1000},client_config=server_config;
    server_config.security=server_security;client_config.security=client_security;
    CHECK(net_address(&address,"127.0.0.1",0).status==net_ok&&net_server_open(&server,&address,4,1,server_config).status==net_ok&&net_local_address(server.listener,&address).status==net_ok&&net_client_open(&client,&address,client_config,(ns()/1000000ull)).status==net_ok);
    if(client_security.mode==veingine::net::NetSecurityMode::tls){
        // TCP can establish before the server polls its listener. Binding
        // RPC in the real TLS-client pre-welcome state must also be valid.
        const auto until=ns()/1000000ull+1000;
        while(client.session.state==veingine::session::net_session_connecting&&ns()/1000000ull<until){
            veingine::session::NetSessionEvent event{};
            CHECK(veingine::session::net_client_poll(&client,ns()/1000000ull,&event).status==net_ok&&
                event.kind==veingine::session::net_session_none);
            usleep(1000);
        }
        CHECK(client.session.state==veingine::session::net_session_tls_client);
    }
    CHECK(r::rpc_open(&sr,&server,scfg).status==net_ok&&r::rpc_open(&cr,&client,ccfg).status==net_ok);
    NetPeerId sp{},cp{};auto deadline=(ns()/1000000ull)+5000;
    while((!sp.generation||!cp.generation)&&(ns()/1000000ull)<deadline){r::TypedEvent a{},b{};CHECK(r::typed_poll(sm,&sr,(ns()/1000000ull),&a).status==net_ok&&r::typed_poll(cm,&cr,(ns()/1000000ull),&b).status==net_ok);if(a.transport.kind==r::rpc_session_event&&a.transport.session.kind==net_session_connected)sp=a.transport.peer;if(b.transport.kind==r::rpc_session_event&&b.transport.session.kind==net_session_connected)cp=b.transport.peer;usleep(1000);}
    CHECK(sp.generation&&cp.generation);
    Request bad{0},good{7};RpcCallId call{};
    CHECK(r::typed_call(cm,&cr,cp,"gather",&bad,(ns()/1000000ull),1000,&call).status==net_invalid);
    CHECK(r::typed_call(sm,&sr,sp,"gather",&good,(ns()/1000000ull),1000,&call).status==net_invalid);
    // No grant, wrong generation, request-specific denial, and policy exception.
    auto denied=[&](r::TypedMethods *caller,Rpc *source,NetPeerId peer,r::TypedMethods *receiver,Rpc *target,const char *key,const Request &input){
        CHECK(r::typed_call(caller,source,peer,key,&input,ns()/1000000ull,2000,&call).status==net_ok);
        bool seen=false,reply=false;const auto until=ns()/1000000ull+3000;
        while(!reply&&ns()/1000000ull<until){
            r::TypedEvent a{},b{};
            CHECK(r::typed_poll(receiver,target,ns()/1000000ull,&a).status==net_ok);
            if(a.transport.kind==r::rpc_denied){
                CHECK(!a.valid&&!a.value&&!a.transport.data&&!a.transport.size&&a.method&&a.transport.status==rpc_application_error);
                CHECK(r::typed_reply(receiver,target,a,rpc_success,nullptr).status==net_invalid);
                seen=true;
            }else CHECK(a.transport.kind!=rpc_request);
            CHECK(r::typed_poll(caller,source,ns()/1000000ull,&b).status==net_ok);
            if(b.transport.kind==rpc_response){
                CHECK(b.valid&&b.transport.call.value==call.value&&b.transport.status==rpc_application_error&&!b.value&&!b.transport.data&&!b.transport.size);reply=true;
            }
            usleep(1000);
        }
        CHECK(seen&&reply&&!rpc_pending(target,true)&&!rpc_pending(source,false));
    };
    denied(cm,&cr,cp,sm,&sr,"gather",good);
    policy.granted={sp.slot,sp.generation+1};
    denied(cm,&cr,cp,sm,&sr,"gather",good);
    policy.granted=sp;
    const Request excessive{9};denied(cm,&cr,cp,sm,&sr,"gather",excessive);
    policy.throw_now=true;denied(cm,&cr,cp,sm,&sr,"gather",good);policy.throw_now=false;
    // Nonzero access with no policy on the receiving client fails closed.
    denied(sm,&sr,sp,cm,&cr,"another",good);
    CHECK(policy.calls==4);
    CHECK(r::typed_call(cm,&cr,cp,"gather",&good,(ns()/1000000ull),2000,&call).status==net_ok);
    bool handled=false,received=false;deadline=(ns()/1000000ull)+3000;
    while(!received&&(ns()/1000000ull)<deadline){r::TypedEvent a{},b{};CHECK(r::typed_poll(sm,&sr,(ns()/1000000ull),&a).status==net_ok);
        if(a.transport.kind==r::rpc_request){CHECK(a.valid&&a.method&&!strcmp(a.method->key,"gather")&&static_cast<const Request *>(a.value)->count==7);Response result{49};auto wrong=a;wrong.transport.method={1};wrong.method=&server_methods[1];CHECK(r::typed_reply(sm,&sr,wrong,r::rpc_success,&result).status==net_invalid);CHECK(rpc_pending(&sr,true)==1);wrong=a;wrong.endpoint=&cr;CHECK(r::typed_reply(sm,&sr,wrong,r::rpc_success,&result).status==net_invalid);CHECK(r::typed_reply(sm,&sr,a,r::rpc_success,&result).status==net_ok);CHECK(r::typed_reply(sm,&sr,a,r::rpc_success,&result).status==net_invalid);handled=true;}
        CHECK(r::typed_poll(cm,&cr,(ns()/1000000ull),&b).status==net_ok);if(b.transport.kind==r::rpc_response){CHECK(b.valid&&b.transport.call.value==call.value&&b.transport.status==rpc_success&&static_cast<const Response *>(b.value)->total==49);received=true;}usleep(1000);}
    CHECK(handled&&received&&policy.calls==5);
    // Raw transport may deliver opaque bytes, but a typed method never executes
    // without exact signature/direction/schema validation.
    unsigned char malformed[12]{};CHECK(r::rpc_call(&cr,cp,{2},malformed,sizeof(malformed),(ns()/1000000ull),2000,&call).status==net_ok);
    bool rejected=false,answered=false;deadline=(ns()/1000000ull)+3000;
    while(!answered&&(ns()/1000000ull)<deadline){r::TypedEvent a{},b{};CHECK(r::typed_poll(sm,&sr,(ns()/1000000ull),&a).status==net_ok);if(a.transport.kind==r::rpc_invalid_wire){CHECK(!a.valid&&!a.value&&!a.transport.data&&!a.transport.size);rejected=true;}else CHECK(a.transport.kind!=r::rpc_request);CHECK(r::typed_poll(cm,&cr,(ns()/1000000ull),&b).status==net_ok);if(b.transport.kind==r::rpc_response){CHECK(b.valid&&b.transport.status==r::rpc_application_error&&!b.value);answered=true;}usleep(1000);}
    CHECK(rejected&&answered&&policy.calls==5);
    // Raw requests have not passed typed authorization. Even a locally
    // constructed event with matching metadata cannot answer through typed_reply.
    CHECK(r::rpc_call(&cr,cp,{2},malformed,sizeof(malformed),ns()/1000000ull,2000,&call).status==net_ok);
    bool raw_seen=false;deadline=ns()/1000000ull+3000;
    while(!raw_seen&&ns()/1000000ull<deadline){
        RpcEvent raw{},pump{};
        CHECK(r::rpc_poll(&cr,ns()/1000000ull,&pump).status==net_ok&&pump.kind==rpc_none);
        CHECK(r::rpc_poll(&sr,ns()/1000000ull,&raw).status==net_ok);
        if(raw.kind==rpc_request){
            r::TypedEvent fake{};fake.transport=raw;fake.method=&server_methods[0];fake.valid=true;fake.endpoint=&sr;
            Response result{49};
            CHECK(r::typed_reply(sm,&sr,fake,rpc_success,&result).status==net_invalid);
            CHECK(rpc_pending(&sr,true)==1);
            // Legacy raw reply is unchanged; malformed typed error payload is
            // rejected at the receiver and its bytes are not exposed.
            CHECK(r::rpc_reply(&sr,raw.peer,raw.call,rpc_application_error,malformed,sizeof(malformed)).status==net_ok);
            raw_seen=true;
        }
        usleep(1000);
    }
    CHECK(raw_seen);
    bool invalid_response=false;deadline=ns()/1000000ull+3000;
    while(!invalid_response&&ns()/1000000ull<deadline){
        r::TypedEvent a{},b{};
        CHECK(r::typed_poll(sm,&sr,ns()/1000000ull,&a).status==net_ok&&a.transport.kind==rpc_none);
        CHECK(r::typed_poll(cm,&cr,ns()/1000000ull,&b).status==net_ok);
        if(b.transport.kind==rpc_invalid_wire){CHECK(b.transport.call.value==call.value&&!b.valid&&!b.value&&!b.transport.data&&!b.transport.size);invalid_response=true;}
        usleep(1000);
    }
    CHECK(invalid_response&&policy.calls==5&&!rpc_pending(&cr,false)&&!rpc_pending(&sr,true));
    r::rpc_close(&cr);r::rpc_close(&sr);net_client_close(&client);net_server_close(&server);r::typed_methods_destroy(cm);r::typed_methods_destroy(sm);
}
} // namespace typed_test
int main(int argc, char **argv) {
    if(argc==7){
        namespace n=veingine::net;
        auto *server=n::net_tls_server_context(argv[3],argv[4]);
        auto *client=n::net_tls_client_context(argv[1],"localhost");
        CHECK(server&&client);
        typed_test::verify({n::NetSecurityMode::tls,server},{n::NetSecurityMode::tls,client});
        n::net_tls_context_release(server);n::net_tls_context_release(client);
        puts("Existing typed RPC schema/direction/invalid-wire checks over verified TLS PASS");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--bench")) {
        benchmark();
        idle_capacity_benchmark();
        return 0;
    }
    if (argc != 1)
        return 2;
    typed_test::verify();
    stale_transport_identity_test();
    exclusive_poll_owner_test();
    pre_handshake_close_test();
    bidirectional_test();
    error_timeout_cancel_test();
    wire_and_bounds_test();
    transport_backpressure_test();
    typed_rejection_backpressure_test();
    cancel_backpressure_test();
    direct_server_close_test();
    sparse_slot_churn_test();
    disconnect_test();
    puts("RPC bidirectional requests, errors, bounded slots, cancellation, timeout, isolation and wire validation passed");
}
