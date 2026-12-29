#include "veingine/ecs/component.hpp"
#include "veingine/ecs/entity.hpp"
#include "veingine/ecs/world.hpp"
#include "veingine/session/replication.hpp"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
using namespace veingine::ecs;
using namespace veingine::net;
using namespace veingine::session;
static void check(bool valid, const char *label) {
    if (!valid) {
        fprintf(stderr, "Net ECS: %s\n", label);
        exit(1);
    }
}
namespace sc=veingine::schema;
static bool valid_counter(const void *p){return *static_cast<const uint32_t *>(p)<=1000;}
constexpr sc::Property counter_fields[]{{"value","Value",sc::PropertyType::u32,0,0}};
constexpr sc::Schema counter_sparse{"counter","Counter",counter_fields,nullptr,{4,4,ECS_SPARSE},1,false,valid_counter};
constexpr sc::Schema counter_table{"counter","Counter",counter_fields,nullptr,{4,4,ECS_ARCHETYPE},1,false,valid_counter};
static uint64_t now() {
    timespec t{};
    check(clock_gettime(CLOCK_MONOTONIC, &t) == 0, "clock");
    return uint64_t(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}
static EcsEntity spawn(EcsWorld *w, EcsComponent id, EcsComponent value, uint64_t network, uint32_t v) {
    EcsEntity e{};
    NetworkIdentity identity{network};
    check(ecs_spawn(w, {&id, 1}, &e) == ECS_OK && ecs_set(w, e, id, &identity) == ECS_OK &&
              ecs_add(w, e, value, &v) == ECS_OK,
          "spawn");
    return e;
}
int main() {
    auto *server_world = ecs_create({8, 8, 8}), *client_world = ecs_create({8, 8, 8});
    EcsComponent si{}, ci{}, sv{}, cv{}, dummy{};
    check(server_world && client_world && net_register_identity(server_world, &si) == ECS_OK &&
              ecs_register(client_world, {0, 1, ECS_ARCHETYPE}, &dummy) == ECS_OK &&
              net_register_identity(client_world, &ci) == ECS_OK &&
              ecs_register(server_world, {4, 4, ECS_SPARSE}, &sv) == ECS_OK &&
              ecs_register(client_world, {4, 4, ECS_ARCHETYPE}, &cv) == ECS_OK,
          "schema");
    auto se = spawn(server_world, si, sv, 100, 42);
    spawn(server_world, si, sv, 200, 99);
    auto ce2 = spawn(client_world, ci, cv, 200, 0);
    auto ce = spawn(client_world, ci, cv, 100, 0);
    check(se.index != ce.index && sv != cv, "different local entity/component IDs");
    const sc::ComponentBinding sf{&counter_sparse,sv}, cf{&counter_table,cv};
    auto *s = replica_create(server_world, si, &sf, 1, {8, 8, 256, 256});
    auto *c = replica_create(client_world, ci, &cf, 1, {8, 8, 256, 256});
    check(s && c, "replicators");
    uint8_t packet[256]{};
    size_t written{};
    check(replica_encode(s, 1, packet, sizeof(packet), &written) == REPLICA_OK && written > 0, "encode");
    packet[written - 1] = 255; // still-valid different value; force malformed/truncation instead
    check(replica_apply(c, packet, written - 1) == REPLICA_INVALID &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 0,
          "truncation atomic");
    check(replica_encode(s, 1, packet, sizeof(packet), &written) == REPLICA_OK, "regenerate");
    packet[written - 1] = 255; // decoder rejects out-of-range final value after first patch staged
    check(replica_apply(c, packet, written) == REPLICA_INVALID &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 0,
          "decoder error atomic");
    check(replica_encode(s, 1, packet, sizeof(packet), &written) == REPLICA_OK &&
              replica_apply(c, packet, written) == REPLICA_OK &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 42 &&
              *static_cast<uint32_t *>(ecs_get(client_world, ce2, cv)) == 99 &&
              replica_apply(c, packet, written) == REPLICA_STALE,
          "snapshot plus stale replay");
    NetServer server{};
    NetClient client{};
    NetAddress bound{};
    NetSessionConfig cfg{{256, 512}, 1, 2000, 1000};
    check(net_address(&bound, "127.0.0.1", 0).status == net_ok &&
              net_server_open(&server, &bound, 4, 1, cfg).status == net_ok &&
              net_local_address(server.listener, &bound).status == net_ok &&
              net_client_open(&client, &bound, cfg, now()).status == net_ok,
          "loopback start");
    uint32_t value = 123;
    check(ecs_set(server_world, se, sv, &value) == ECS_OK, "server update");
    bool received = false, sent = false;NetPeerId authority{};
    const auto deadline = now() + 5000;
    while (!received && now() < deadline) {
        NetSessionEvent event{};
        check(net_server_poll(&server, now(), &event).status == net_ok, "poll server");
        if (event.kind == net_session_connected) {
            check(replica_send_server(s, &server, event.peer, 4, 8, 2).status == net_ok, "send snapshot");
            sent = true;
        }
        check(net_client_poll(&client, now(), &event).status == net_ok, "poll client");
        if(event.kind==net_session_connected)authority=event.peer;
        if (event.kind == net_session_message) {
            auto wrong=authority;++wrong.generation;
            check(authority.generation&&replica_receive(c,event,wrong,4,8)==REPLICA_INVALID&&replica_stats(c).last_sequence==1, "wrong transport authority cannot mutate replica");
            check(replica_receive(c,event,{},4,8)==REPLICA_INVALID&&replica_stats(c).last_sequence==1,"unpinned authority rejected");
            check(replica_receive(c, event, authority,4,8) == REPLICA_OK, "apply received snapshot");
            received = true;
        }
        usleep(1000);
    }
    check(sent && received && *static_cast<uint32_t *>(ecs_get(client_world, ce, cv)) == 123 &&
              replica_stats(c).last_sequence == 2,
          "real network ECS data");
    check(ecs_despawn(client_world, ce2) == ECS_OK &&
              replica_encode(s, 3, packet, sizeof(packet), &written) == REPLICA_OK &&
              replica_apply(c, packet, written) == REPLICA_UNKNOWN && replica_stats(c).last_sequence == 2,
          "unknown entity no partial writes");
    net_client_close(&client);
    net_server_close(&server);
    replica_destroy(s);
    replica_destroy(c);
    ecs_destroy(server_world);
    ecs_destroy(client_world);
    puts("ECS snapshots: explicit codecs, atomic rejection, generations/IDs and real TCP loopback passed");
}
